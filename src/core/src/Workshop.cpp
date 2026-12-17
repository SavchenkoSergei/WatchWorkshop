#include "Workshop.h"
#include "AccountManager.h"
#include "PartReservationManager.h"

#include <algorithm>
#include <format>
#include <memory>
#include <limits>
#include <ranges>
#include <tuple>

#include <utility>

#include "Dates.h"
#include "Exceptions.h"
#include "Validation.h"

namespace {

    void checkName(const std::string& v, const char* field) {
        if (!validation::isValidName(v)) throw InvalidInputException(field);
    }
    void checkText(const std::string& v, const char* field) {
        if (!validation::isValidText(v)) throw InvalidInputException(field);
    }

    void checkClient(const Client& c) {
        checkName(c.getLastName(), "Фамилия");
        checkName(c.getFirstName(), "Имя");
        if (!validation::isValidPhone(c.getPhone())) throw InvalidInputException("Телефон");
        if (!validation::isValidEmail(c.getEmail())) throw InvalidInputException("Email");
    }

    void checkMaster(const Master& m) {
        checkName(m.getLastName(), "Фамилия");
        checkName(m.getFirstName(), "Имя");
        if (!m.getPhone().empty() && !validation::isValidPhone(m.getPhone()))
            throw InvalidInputException("Телефон");
    }

    void checkPart(const Part& p) {
        checkText(p.getName(), "Наименование");
        if (p.getQuantity() < 0) throw InvalidInputException("Количество");
        if (p.getPrice() < 0) throw InvalidInputException("Цена");
        if (p.getFitments().empty() && p.getOriginalFor().empty())
            throw InvalidInputException("Укажите хотя бы одну оригинальную или совместимую модель часов");
        for (const PartFitment& fitment : p.getOriginalFor()) {
            if (fitment.brand.empty() && fitment.model.empty())
                throw InvalidInputException("Оригинальная применимость не может быть пустой");
            if (!fitment.brand.empty()) checkText(fitment.brand, "Марка оригинальной модели");
            if (!fitment.model.empty()) checkText(fitment.model, "Модель оригинальной модели");
        }
        for (const PartFitment& fitment : p.getFitments()) {
            if (fitment.brand.empty() && fitment.model.empty())
                throw InvalidInputException("Совместимость не может быть пустой (укажите марку и/или модель)");
            if (!fitment.brand.empty()) checkText(fitment.brand, "Марка совместимых часов");
            if (!fitment.model.empty()) checkText(fitment.model, "Модель совместимых часов");
        }
    }

    void checkWatchFields(const Watch& w) {
        checkText(w.getBrand(), "Марка");
        checkText(w.getModel(), "Модель");
        if (!validation::isValidSerial(w.getSerialNumber())) throw InvalidInputException("Серийный номер");
        const auto& types = Watch::mechanismTypes();
        if (std::ranges::find(types, w.getMechanismType()) == types.end())
            throw InvalidInputException("Тип механизма");
    }

    void requireEditable(const Order& order) {
        using enum OrderStatus;
        if (order.getStatus() >= Ready)
            throw InvalidInputException("Заказ готов или выдан: изменять его нельзя");
    }

    std::string personName(const std::string& last, const std::string& first) {
        return std::format("{} {}", last, first);
    }

    std::string orderLabel(const Order& o) {
        return std::format("заказ №{}", o.getId());
    }

    void checkRoles(Role currentRole, std::initializer_list<Role> roles, std::string_view action) {
        if (std::ranges::find(roles, currentRole) == roles.end())
            throw AccessDeniedException(std::string(action));
    }

    void checkOrderAccess(const Workshop::Actor& actor, const Order& order, std::initializer_list<Role> roles, std::string_view action) {
        if (actor.role == Role::Master) {
            if (!order.getMaster() || order.getMaster()->getId() != actor.masterId)
                throw AccessDeniedException(
                    std::format("{}: это может сделать только мастер, взявший заказ", action));
            return;
        }
        checkRoles(actor.role, roles, action);
    }

    void appendLog(LogRepo& actionLog, const Workshop::Actor& actor, std::string_view action, const std::string& details) {
        actionLog.add(LogEntry(actionLog.nextId(), dates::now(), actor.login, actor.role, std::string(action), details));
    }

    struct WorkloadTask {
        int orderId = 0;
        int masterId = 0;
        std::string acceptDate;
        std::string priorityDate;
        double remainingHours = 0.0;
        int progressPriority = 0;
    };

    double remainingWorkShare(OrderStatus status) {
        switch (status) {
            using enum OrderStatus;
        case Accepted: return 1.0;
        case Diagnostics: return 0.70;
        case InProgress: return 0.35;
        case Ready:
        case Issued: return 0.0;
        }
        return 0.0;
    }

    bool hasPendingPartRequest(int orderId, const std::vector<PartRequest>& requests, int ignoredPartId = 0) {
        return std::ranges::any_of(requests, [orderId, ignoredPartId](const PartRequest& request) {
            return request.orderId == orderId && request.partId != ignoredPartId && !request.allocated;
        });
    }

    std::vector<WorkloadTask> collectWorkloadTasks(const OrderRepo& orders,
        const std::vector<PartRequest>& requests, int ignoredPartId = 0) {
        std::vector<WorkloadTask> tasks;
        tasks.reserve(orders.size());
        for (const Order& order : orders) {
            if (!order.getMaster() || order.getStatus() >= OrderStatus::Ready) continue;
            // A repair cannot proceed until every requested part is allocated.
            // For a part queue projection, only requests for that same part are
            // ignored so competing orders can be compared as if it arrived now.
            if (hasPendingPartRequest(order.getId(), requests, ignoredPartId)) continue;
            const double remainingHours = order.estimatedLaborHours() * remainingWorkShare(order.getStatus());
            if (remainingHours <= 0.001) continue;
            tasks.emplace_back(order.getId(), order.getMaster()->getId(), order.getAcceptDate(),
                order.minimumTechnologyDate(), remainingHours, std::to_underlying(order.getStatus()));
        }
        return tasks;
    }

    constexpr std::size_t maxScheduleDays = 100000;
    constexpr double dailyCapacityHours = 8.0;

    bool skipNonWorkingDays(dates::Day& day, std::size_t& safetyDays) {
        while (safetyDays < maxScheduleDays && dates::isNonWorkingDay(day)) {
            day += std::chrono::days{ 1 };
            ++safetyDays;
        }
        return safetyDays < maxScheduleDays;
    }

    void advanceScheduleDay(dates::Day& day, std::size_t& safetyDays) {
        day += std::chrono::days{ 1 };
        ++safetyDays;
    }

    std::string scheduleTaskWork(const WorkloadTask& task, WorkloadSchedule& schedule,
        dates::Day today) {
        dates::Day day = std::max(dates::parse(task.acceptDate).value_or(today), today);
        double remaining = task.remainingHours;
        std::size_t safetyDays = 0;
        std::string completionDate;

        while (remaining > 0.001 && safetyDays < maxScheduleDays) {
            if (!skipNonWorkingDays(day, safetyDays)) break;
            const std::string dayKey = dates::format(day);
            PlannedWorkDay& dailyLoad = schedule.byMaster[task.masterId][dayKey];
            const double available = dailyCapacityHours - dailyLoad.hours;
            if (available <= 0.001) {
                advanceScheduleDay(day, safetyDays);
                continue;
            }

            const double allocated = std::min(remaining, available);
            dailyLoad.hours += allocated;
            remaining = std::max(0.0, remaining - allocated);
            dailyLoad.segments.emplace_back(task.orderId, allocated, remaining);
            completionDate = dayKey;
            if (remaining > 0.001) advanceScheduleDay(day, safetyDays);
        }
        return completionDate;
    }

    std::string projectedCompletionDate(const WorkloadTask& task, const std::string& laborDateText) {
        if (laborDateText.empty()) return {};
        const auto laborDate = dates::parse(laborDateText);
        const auto targetDate = dates::parse(task.priorityDate);
        if (laborDate && targetDate && *targetDate > *laborDate) return task.priorityDate;
        return laborDateText;
    }

    WorkloadSchedule buildWorkloadSchedule(std::vector<WorkloadTask> tasks, const std::string& todayText) {
        const dates::Day today = dates::parse(todayText).value_or(dates::Day{
            std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now()) });
        std::ranges::sort(tasks, [](const WorkloadTask& left, const WorkloadTask& right) {
            if (left.masterId != right.masterId) return left.masterId < right.masterId;
            if (left.priorityDate != right.priorityDate) return left.priorityDate < right.priorityDate;
            if (left.progressPriority != right.progressPriority)
                return left.progressPriority > right.progressPriority;
            return left.orderId < right.orderId;
        });

        WorkloadSchedule schedule;
        for (const WorkloadTask& task : tasks) {
            const std::string laborDate = scheduleTaskWork(task, schedule, today);
            const std::string completion = projectedCompletionDate(task, laborDate);
            if (!completion.empty()) schedule.projectedCompletion[task.orderId] = completion;
        }
        return schedule;
    }

    std::string projectedDateFor(const Order& order, const WorkloadSchedule& schedule) {
        if (!order.getMaster() || order.getStatus() >= OrderStatus::Ready) return {};
        const auto it = schedule.projectedCompletion.find(order.getId());
        return it != schedule.projectedCompletion.end() ? it->second : std::string{};
    }

    std::string reservationPriorityDateFor(const Order& order, const OrderRepo& orders,
        const std::vector<PartRequest>& requests) {
        if (!order.getMaster() || order.getStatus() >= OrderStatus::Ready) return {};

        // For queue comparison only, assume the candidate's outstanding parts
        // arrive together. This gives blocked orders a conditional workload
        // forecast without exposing it as the customer's committed due date.
        std::vector<PartRequest> conditionalRequests;
        conditionalRequests.reserve(requests.size());
        for (const PartRequest& request : requests) {
            if (request.orderId == order.getId() && !request.allocated) continue;
            conditionalRequests.push_back(request);
        }
        const WorkloadSchedule conditionalSchedule = buildWorkloadSchedule(
            collectWorkloadTasks(orders, conditionalRequests), dates::today());
        return projectedDateFor(order, conditionalSchedule);
    }

    struct ReservationCandidate {
        Order* order = nullptr;
        bool allocated = false;
        bool pending = false;
        std::size_t requestIndex = 0;
        bool canStart = false;
        bool hasMaster = false;
        std::string priorityDate;
    };

    struct ReservationContext {
        Part& part;
        std::vector<PartRequest>& requests;
        int partId;
        LogRepo& actionLog;
        const Workshop::Actor& actor;
        PartReservationManager& manager;
        const WorkloadSchedule& workload;
    };

    struct OrderedPartQueueEntry {
        PartQueueEntry entry;
        bool locked = false;
        bool canStart = false;
        std::string priorityDate;
        bool hasMaster = false;
        std::size_t requestSequence = 0;
    };

    std::vector<OrderedPartQueueEntry> collectPartQueueEntries(int partId,
        const OrderRepo& orders, const std::vector<PartRequest>& requests) {
        std::vector<OrderedPartQueueEntry> entries;
        for (std::size_t index = 0; index < requests.size(); ++index) {
            const PartRequest& request = requests[index];
            if (request.partId != partId) continue;
            const auto orderIt = orders.findIf([&request](const Order& order) {
                return order.getId() == request.orderId;
            });
            if (orderIt == orders.end() || orderIt->getStatus() >= OrderStatus::Ready) continue;

            const Order& order = *orderIt;
            const Master* master = order.getMaster();
            const bool waitingForOtherParts = hasPendingPartRequest(order.getId(), requests, partId);
            const bool canStart = !waitingForOtherParts;
            const std::string projected = reservationPriorityDateFor(order, orders, requests);
            PartQueueEntry queueEntry{
                order.getId(), master ? personName(master->getLastName(), master->getFirstName()) : "Не назначен",
                canStart ? projected : std::string{}, statusToString(order.getStatus()),
                request.allocated, waitingForOtherParts
            };
            entries.emplace_back(OrderedPartQueueEntry{
                std::move(queueEntry), request.allocated && order.hasStartedWork(), canStart,
                projected, master != nullptr, index
            });
        }
        return entries;
    }

    bool partQueueGroupHasForecasts(const std::vector<OrderedPartQueueEntry>& entries, bool canStart) {
        bool found = false;
        for (const OrderedPartQueueEntry& entry : entries) {
            if (entry.locked || entry.canStart != canStart) continue;
            found = true;
            if (entry.priorityDate.empty()) return false;
        }
        return found;
    }

    bool partQueueEntryComesFirst(const OrderedPartQueueEntry& left,
        const OrderedPartQueueEntry& right, bool readyForecasts, bool blockedForecasts) {
        if (left.locked != right.locked) return left.locked;
        if (left.canStart != right.canStart) return left.canStart;
        if (const bool compareForecasts = left.canStart ? readyForecasts : blockedForecasts;
            compareForecasts && left.priorityDate != right.priorityDate)
            return left.priorityDate < right.priorityDate;
        if (left.hasMaster != right.hasMaster) return left.hasMaster;
        return left.requestSequence < right.requestSequence;
    }

    void validateStatusChange(const Workshop::Actor& actor, const Order& order,
        OrderStatus previous, OrderStatus next, bool waitingForParts) {
        using enum OrderStatus;
        const bool administratorOverride = actor.role == Role::Admin;
        if (actor.role == Role::Master &&
            (!order.getMaster() || order.getMaster()->getId() != actor.masterId)) {
            throw AccessDeniedException("статус заказа меняет мастер, который его взял");
        }
        if (!Workshop::isStatusAllowed(actor.role, previous, next)) {
            if (previous == Issued)
                throw AccessDeniedException("выданный заказ может изменить только администратор");
            if (next == Issued && actor.role == Role::Reception)
                throw InvalidInputException("Выдать можно только готовый заказ");
            if (next == Issued)
                throw AccessDeniedException("выдачу заказа клиенту оформляет ресепшен");
            throw AccessDeniedException(std::format(
                "эта роль не может установить статус «{}» или выполнить обратный переход", statusToString(next)));
        }
        if (administratorOverride) return;
        if (next >= InProgress && !order.getMaster())
            throw InvalidInputException("Мастер не назначен (нужен для статусов «В работе», «Готов», «Выдан»)");
        if (next >= InProgress && waitingForParts)
            throw InvalidInputException("Заказ приостановлен: нельзя продолжить или завершить ремонт, пока не поступят и не будут зарезервированы все требуемые детали");
        if (next == Issued && previous != Ready)
            throw InvalidInputException("Выдать можно только готовый заказ");
    }

    void applyStatusTransition(Order& order, OrderStatus previous, OrderStatus next,
        std::vector<PartRequest>& requests) {
        using enum OrderStatus;
        order.setStatus(next);
        if (next >= InProgress) order.markWorkStarted();
        if (next >= Ready) {
            for (PartRequest& request : requests) {
                if (request.orderId == order.getId() && request.allocated) request.consumed = true;
            }
            std::erase_if(requests, [&order](const PartRequest& request) {
                return request.orderId == order.getId() && !request.allocated;
            });
        }
        if (next == Issued) order.setIssueDate(dates::today());
        else if (previous == Issued) order.setIssueDate("");
    }

    std::vector<ReservationCandidate> collectReservationCandidates(
        OrderRepo& orders, const std::vector<PartRequest>& requests, int partId) {
        std::vector<ReservationCandidate> candidates;
        for (std::size_t index = 0; index < requests.size(); ++index) {
            const PartRequest& request = requests[index];
            if (request.partId != partId) continue;
            const auto orderIt = orders.findIf([orderId = request.orderId](const Order& order) {
                return order.getId() == orderId;
            });
            if (orderIt == orders.end() || orderIt->getStatus() >= OrderStatus::Ready) continue;
            // A reservation belonging to a repair that has already started is
            // locked. Pending requests of that same order may still compete for
            // the missing component needed to resume the repair.
            if (request.allocated && orderIt->hasStartedWork()) continue;
            candidates.emplace_back(std::to_address(orderIt), request.allocated, !request.allocated,
                index, false, false, std::string{});
        }
        return candidates;
    }


    void notifyPendingReservation(const ReservationCandidate& candidate, int requestingOrderId,
        const Part& part, PartReservationManager& manager) {
        if (!candidate.pending || candidate.order->getId() == requestingOrderId) return;
        if (const Master* master = candidate.order->getMaster()) {
            manager.addMasterNotification(master->getId(), std::format(
                "Деталь «{}» поступила на склад и зарезервирована за заказом №{}.",
                part.getName(), candidate.order->getId()));
        }
    }

    bool allocateWinningReservations(std::vector<ReservationCandidate>& candidates,
        std::size_t winnerCount, int requestingOrderId, ReservationContext& context) {
        bool changed = false;
        // First release losing pre-start reservations. The operation is performed
        // inside one reconciliation pass, so no intermediate state is exposed.
        for (std::size_t index = winnerCount; index < candidates.size(); ++index) {
            ReservationCandidate& candidate = candidates[index];
            if (!candidate.allocated) continue;
            candidate.order->removeUsedPart(&context.part);
            context.part.addStock(1);
            context.requests[candidate.requestIndex].allocated = false;
            candidate.allocated = false;
            changed = true;
            appendLog(context.actionLog, context.actor, "Резерв детали перераспределён",
                std::format("{}: деталь «{}» освобождена из заказа №{} для более приоритетной заявки",
                    orderLabel(*candidate.order), context.part.getName(), candidate.order->getId()));
        }

        for (std::size_t index = 0; index < winnerCount; ++index) {
            ReservationCandidate& candidate = candidates[index];
            if (candidate.allocated) continue;
            context.part.writeOff(1);
            candidate.order->addUsedPart(&context.part);
            context.requests[candidate.requestIndex].allocated = true;
            candidate.allocated = true;
            changed = true;
            notifyPendingReservation(candidate, requestingOrderId, context.part, context.manager);
            appendLog(context.actionLog, context.actor, "Деталь зарезервирована за заказом",
                std::format("{}: заказ №{}, прогноз завершения {}",
                    context.part.getName(), candidate.order->getId(),
                    projectedDateFor(*candidate.order, context.workload)));
        }
        return changed;
    }

}

Workshop::Workshop(std::string dataDir)
    : storage(std::move(dataDir)), partReservationManager(*this), accountManager_(*this) {}

WorkloadSchedule Workshop::workloadSchedule(const std::string& today) const {
    return buildWorkloadSchedule(collectWorkloadTasks(orders, partRequests), today);
}

std::string Workshop::projectedPlannedDate(int orderId, const std::string& today) const {
    const Order& order = orders.findById(orderId);
    if (order.getStatus() >= OrderStatus::Ready)
        return {}; // Completed orders no longer need a future completion forecast.
    if (isWaitingForParts(orderId))
        return {}; // No honest completion date exists until all requested parts arrive.
    if (!order.getMaster())
        return {}; // An active order has no workload forecast until a master is assigned.

    const WorkloadSchedule schedule = workloadSchedule(today);
    return projectedDateFor(order, schedule);
}

bool Workshop::isWaitingForParts(int orderId) const {
    return std::ranges::any_of(partRequests, [orderId](const PartRequest& request) {
        return request.orderId == orderId && !request.allocated;
    });
}

std::vector<std::string> Workshop::waitingPartNamesForOrder(int orderId) const {
    std::vector<std::string> names;
    for (const PartRequest& request : partRequests) {
        if (request.orderId != orderId || request.allocated) continue;
        const Part& part = parts.findById(request.partId);
        if (std::ranges::find(names, part.getName()) == names.end())
            names.push_back(part.getName());
    }
    return names;
}

std::string Workshop::previewPlannedDate(int masterId, const std::string& acceptDate,
    double laborHours, int minimumTechnologyDays, const std::string& today) const {
    if (masterId == 0) return {};
    if (laborHours <= 0.001) return dates::addWorkdays(acceptDate, minimumTechnologyDays);

    std::vector<WorkloadTask> tasks = collectWorkloadTasks(orders, partRequests);
    const std::string targetDate = dates::addWorkdays(acceptDate, minimumTechnologyDays);
    // The next generated order ID sorts after existing orders with the same target date/status.
    tasks.emplace_back(std::numeric_limits<int>::max(), masterId, acceptDate, targetDate,
        laborHours, std::to_underlying(OrderStatus::Accepted));

    const WorkloadSchedule schedule = buildWorkloadSchedule(std::move(tasks), today);
    const auto it = schedule.projectedCompletion.find(std::numeric_limits<int>::max());
    return it != schedule.projectedCompletion.end() ? it->second : targetDate;
}

void Workshop::setActor(const std::string& login, Role role, int masterId) {
    actor = Actor{ login, role, masterId };
    if (role != Role::Guest)
        appendLog(actionLog, actor, "Вход в систему", std::format("роль: {}", roleToString(role)));
}

void Workshop::addClient(const Client& client) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "клиентов добавляет ресепшен");
    checkClient(client);
    Client c(clients.nextId(), client.getLastName(), client.getFirstName(),
        validation::formatPhone(client.getPhone()), client.getEmail());
    const int id = c.getId();
    clients.add(std::move(c));
    appendLog(actionLog, actor, "Клиент добавлен",
        std::format("{} (id {})", personName(client.getLastName(), client.getFirstName()), id));
}

void Workshop::addMaster(const Master& master) {
    checkRoles(actor.role, { Role::Admin }, "мастеров добавляет администратор");
    checkMaster(master);
    Master m(masters.nextId(), master.getLastName(), master.getFirstName(), master.getSpecialization(), validation::formatPhone(master.getPhone()));
    const int id = m.getId();
    masters.add(std::move(m));
    appendLog(actionLog, actor, "Мастер добавлен", std::format("{} (id {})", personName(master.getLastName(), master.getFirstName()), id));
}

void Workshop::acceptWatch(const Watch& watch) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "часы принимает ресепшен");
    checkWatchFields(watch);
    Client& owner = clients.findById(watch.getClientId());
    const std::string& serial = watch.getSerialNumber();
    if (watches.findIf([&serial](const Watch& w) { return w.getSerialNumber() == serial; }) != watches.end())
        throw InvalidInputException("Серийный номер (такие часы уже приняты)");
    Watch w = watch;
    w.setId(watches.nextId());
    w.setClient(&owner);
    const int id = w.getId();
    watches.add(std::move(w));
    appendLog(actionLog, actor, "Часы приняты", std::format("{} {} ({}), владелец: {}, id {}", watch.getBrand(), watch.getModel(), serial,
        personName(owner.getLastName(), owner.getFirstName()), id));
}

void Workshop::updateClient(int id, const Client& client) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "клиентов изменяет ресепшен");
    checkClient(client);
    Client c(id, client.getLastName(), client.getFirstName(), validation::formatPhone(client.getPhone()), client.getEmail());
    clients.update(id, c);
    appendLog(actionLog, actor, "Клиент изменён", std::format("{} (id {})", personName(client.getLastName(), client.getFirstName()), id));
}

void Workshop::updateWatch(int id, const Watch& watch) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "часы изменяет ресепшен");
    checkWatchFields(watch);
    const Watch& current = watches.findById(id);
    if (const bool hasPartReferences = std::ranges::any_of(orders, [this, id](const Order& order) {
        if (!order.getWatch() || order.getWatch()->getId() != id) return false;
        if (!order.getUsedParts().empty()) return true;
        return std::ranges::any_of(partRequests, [&order](const PartRequest& request) {
            return request.orderId == order.getId();
        });
    }); hasPartReferences && (validation::foldCase(current.getBrand()) != validation::foldCase(watch.getBrand()) ||
        validation::foldCase(current.getModel()) != validation::foldCase(watch.getModel())))
        throw InvalidInputException("Марку и модель часов нельзя менять, пока для их заказов назначены или ожидаются детали");
    Client& owner = clients.findById(watch.getClientId());
    const std::string& serial = watch.getSerialNumber();
    if (watches.findIf([id, &serial](const Watch& w) { return w.getId() != id && w.getSerialNumber() == serial; })
        != watches.end())
        throw InvalidInputException("Серийный номер (такие часы уже приняты)");
    Watch w = watch;
    w.setId(id);
    w.setClient(&owner);
    watches.update(id, w);
    appendLog(actionLog, actor, "Часы изменены", std::format("{} {} ({}), id {}", watch.getBrand(), watch.getModel(), serial, id));
}

void Workshop::updateMaster(int id, const Master& master) {
    checkRoles(actor.role, { Role::Admin }, "мастеров изменяет администратор");
    checkMaster(master);
    Master m(id, master.getLastName(), master.getFirstName(), master.getSpecialization(),
        validation::formatPhone(master.getPhone()));
    masters.update(id, m);
    appendLog(actionLog, actor, "Мастер изменён", std::format("{} (id {})", personName(master.getLastName(), master.getFirstName()), id));
}

bool Workshop::addPart(const Part& part) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "детали на склад принимает ресепшен");
    checkPart(part);
    const std::string name = validation::foldCase(part.getName());
    const std::string category = validation::foldCase(part.getCategory());
    if (auto same = parts.findIf([&part, &name, &category](const Part& p) {
        return validation::foldCase(p.getName()) == name &&
            validation::foldCase(p.getCategory()) == category && p.hasSameFitmentDefinition(part);
        });
        same != parts.end()) {
        if (part.getQuantity() <= 0) throw InvalidInputException("Количество (укажите, сколько привезли)");
        same->addStock(part.getQuantity());
        appendLog(actionLog, actor, "Деталь: приём партии (уже была на складе)", std::format("{}, количество +{}, остаток {}",
            same->getName(), part.getQuantity(), same->getQuantity()));
        partReservationManager.reconcileAllPartRequests();
        return true;
    }
    Part p = part;
    p.setId(parts.nextId());
    parts.add(std::move(p));
    appendLog(actionLog, actor, "Деталь добавлена", std::format("{}, количество {}", part.getName(), part.getQuantity()));
    return false;
}

void Workshop::updatePart(int id, const Part& part) {
    checkRoles(actor.role, { Role::Admin }, "детали изменяет администратор");
    checkPart(part);
    const Part& current = parts.findById(id);
    const bool isUsed = std::ranges::any_of(orders, [&current](const Order& order) {
        return std::ranges::find(order.getUsedParts(), &current) != order.getUsedParts().end();
    });
    if (const bool isRequested = std::ranges::any_of(partRequests, [id](const PartRequest& request) {
        return request.partId == id;
    }); (isUsed || isRequested) && !current.hasSameFitmentDefinition(part))
        throw InvalidInputException("Тип и совместимость детали нельзя менять после её назначения заказу");
    const int previousQuantity = current.getQuantity();
    Part p = part;
    p.setId(id);
    parts.update(id, p);
    appendLog(actionLog, actor, "Деталь изменена", std::format("{} (id {}), остаток {}", part.getName(), id, part.getQuantity()));
    if (part.getQuantity() > previousQuantity) partReservationManager.reconcileAllPartRequests();
}

void Workshop::adjustPartStock(int partId, int delta) {
    using enum Role;

    if (delta > 0) {
        checkRoles(actor.role, { Reception, Admin }, "партии принимает ресепшен");
        Part& part = parts.findById(partId);
        part.addStock(delta);
        appendLog(actionLog, actor, "Деталь: приём партии", std::format("{}, количество +{}, остаток {}", part.getName(), delta, part.getQuantity()));
        partReservationManager.reconcileAllPartRequests();
    }
    else if (delta < 0) {
        checkRoles(actor.role, { Master, Admin }, "детали списывает мастер");
        Part& part = parts.findById(partId);
        const int qty = -delta;
        part.writeOff(qty);
        partReservationManager.reconcileAllPartRequests();
        appendLog(actionLog, actor, "Деталь списана", std::format("{}, количество {}, остаток {}", part.getName(), qty, part.getQuantity()));
    }
}

void Workshop::removeClient(int id) {
    checkRoles(actor.role, { Role::Admin }, "удаляет администратор");
    const Client& client = clients.findById(id);
    const std::string who = personName(client.getLastName(), client.getFirstName());
    if (watches.findIf([id](const Watch& w) { return w.getClientId() == id; }) != watches.end())
        throw ObjectInUseException("у клиента есть принятые часы");
    if (orders.findIf([id](const Order& o) { return o.getClient() && o.getClient()->getId() == id; })
        != orders.end())
        throw ObjectInUseException("у клиента есть заказы");
    clients.removeById(id);
    appendLog(actionLog, actor, "Клиент удалён", std::format("{} (id {})", who, id));
}

void Workshop::removeWatch(int id) {
    checkRoles(actor.role, { Role::Admin }, "удаляет администратор");
    const Watch& watch = watches.findById(id);
    const std::string what = std::format("{} {} ({})", watch.getBrand(), watch.getModel(), watch.getSerialNumber());
    if (orders.findIf([id](const Order& o) { return o.getWatch() && o.getWatch()->getId() == id; })
        != orders.end())
        throw ObjectInUseException("эти часы указаны в заказе");
    watches.removeById(id);
    appendLog(actionLog, actor, "Часы удалены", what);
}

void Workshop::removeMaster(int id) {
    checkRoles(actor.role, { Role::Admin }, "удаляет администратор");
    const Master& master = masters.findById(id);
    const std::string who = personName(master.getLastName(), master.getFirstName());
    if (orders.findIf([id](const Order& o) { return o.getMaster() && o.getMaster()->getId() == id; })
        != orders.end())
        throw ObjectInUseException("мастер назначен на заказ");
    if (accounts.findIf([id](const Account& a) { return a.getMasterId() == id; }) != accounts.end())
        throw ObjectInUseException("у мастера есть учётная запись");
    masters.removeById(id);
    appendLog(actionLog, actor, "Мастер удалён", std::format("{} (id {})", who, id));
}

void Workshop::removePart(int id) {
    checkRoles(actor.role, { Role::Admin }, "удаляет администратор");
    const Part& part = parts.findById(id);
    if (std::ranges::any_of(partRequests, [id](const PartRequest& request) { return request.partId == id; }))
        throw ObjectInUseException("деталь ожидается в очереди заказов");
    const Part* ptr = &part;
    const std::string name = part.getName();
    if (orders.findIf([ptr](const Order& o) {
        const auto& used = o.getUsedParts();
        return std::ranges::find(used, ptr) != used.end();
        }) != orders.end())
        throw ObjectInUseException("деталь используется в заказе");
    const int left = part.getQuantity();
    std::erase_if(partRequests, [id](const PartRequest& request) { return request.partId == id; });
    parts.removeById(id);
    appendLog(actionLog, actor, "Деталь удалена", std::format("{}, остаток на момент удаления {}", name, left));
}

void Workshop::removeOrder(int id) {
    checkRoles(actor.role, { Role::Admin }, "удаляет администратор");
    const Order& order = orders.findById(id);
    const std::string label = orderLabel(order);
    int returned = 0;

    // Return only allocated components that have not been marked as installed.
    // Consumed components remain written off even if the order is cancelled.
    for (const PartRequest& request : partRequests) {
        if (request.orderId != id || !request.allocated || request.consumed) continue;
        Part& part = parts.findById(request.partId);
        part.addStock(1);
        ++returned;
    }
    std::erase_if(partRequests, [id](const PartRequest& request) { return request.orderId == id; });
    orders.removeById(id);
    partReservationManager.reconcileAllPartRequests();
    const std::string suffix = returned ? std::format(", возвращено неиспользованных деталей: {}", returned) : "";
    appendLog(actionLog, actor, "Заказ удалён", std::format("{}{}", label, suffix));
}

int Workshop::activeOrderId(int watchId) const {
    using enum OrderStatus;
    const auto it = orders.findIf([watchId](const Order& o) {
        return o.getWatch() && o.getWatch()->getId() == watchId && o.getStatus() != Issued;
        });
    return it == orders.end() ? 0 : it->getId();
}

int Workshop::createOrder(int clientId, int watchId, int masterId, std::shared_ptr<Service> service) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "заказы оформляет ресепшен");
    Client& client = clients.findById(clientId);
    Watch& watch = watches.findById(watchId);
    if (watch.getClientId() != clientId) throw InvalidInputException("Часы (принадлежат другому клиенту)");
    if (const int active = activeOrderId(watchId))
        throw InvalidInputException(
            std::format("На эти часы уже оформлен заказ №{} (он ещё не выдан)", active));
    if (!service) throw InvalidInputException("Услуга");
    Master* master = masterId != 0 ? &masters.findById(masterId) : nullptr;
    const int id = orders.nextId();
    const std::string serviceName = service->getName();
    orders.add(Order(id, &client, &watch, master, std::move(service), dates::today()));
    appendLog(actionLog, actor, "Заказ создан",
        std::format("заказ №{}: {} {}, клиент {}, услуга: {}", id, watch.getBrand(),
            watch.getModel(), personName(client.getLastName(), client.getFirstName()), serviceName));
    return id;
}

void Workshop::assignMaster(int orderId, int masterId) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "мастера назначает ресепшен");
    Order& order = orders.findById(orderId);
    requireEditable(order);
    Master& master = masters.findById(masterId);
    order.assignMaster(&master);
    appendLog(actionLog, actor, "Мастер назначен", std::format("{}: {}", orderLabel(order), personName(master.getLastName(), master.getFirstName())));
    partReservationManager.reconcileAllPartRequests();
}

void Workshop::takeOrder(int orderId) {
    checkRoles(actor.role, { Role::Master }, "брать заказ может только мастер");
    if (actor.masterId == 0) throw InvalidInputException("к вашей учётной записи не привязан мастер");
    Order& order = orders.findById(orderId);
    Master& master = masters.findById(actor.masterId);
    requireEditable(order);
    if (order.getMaster()) throw InvalidInputException("Заказ уже взят мастером");
    if (order.isComplex())
        throw AccessDeniedException("сложный заказ (сложность 4–5) назначает ресепшен");
    order.assignMaster(&master);
    appendLog(actionLog, actor, "Заказ взят мастером", std::format("{}: {}", orderLabel(order), personName(master.getLastName(), master.getFirstName())));
    partReservationManager.reconcileAllPartRequests();
}

void PartReservationManager::reconcileAllPartRequests() {
    const Workshop& workshop = workshop_;
    std::vector<int> partIds;
    partIds.reserve(workshop.partRequests.size());
    for (const PartRequest& request : workshop.partRequests) partIds.push_back(request.partId);
    std::ranges::sort(partIds);
    const auto uniqueRange = std::ranges::unique(partIds);
    partIds.erase(uniqueRange.begin(), uniqueRange.end());
    // Allocating one component may make an order ready to start and thereby
    // change its priority in another component's queue. Repeat until stable.
    const std::size_t maxPasses = std::max<std::size_t>(2, partIds.size() + 1);
    for (std::size_t pass = 0; pass < maxPasses; ++pass) {
        bool changed = false;
        for (const int partId : partIds)
            changed = reconcilePartRequests(partId) || changed;
        if (!changed) break;
    }
}

void Workshop::addService(int orderId, std::shared_ptr<Service> service) {
    Order& order = orders.findById(orderId);
    checkOrderAccess(actor, order, { Role::Reception, Role::Admin }, "услуги добавляет мастер своего заказа или ресепшен");
    requireEditable(order);
    const std::string name = service ? service->getName() : "";
    order.addService(std::move(service));
    appendLog(actionLog, actor, "Услуга добавлена в заказ", std::format("{}: {}", orderLabel(order), name));
    partReservationManager.reconcileAllPartRequests();
}

void Workshop::removeService(int orderId, std::size_t serviceIndex) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "услуги удаляет ресепшен");
    Order& order = orders.findById(orderId);
    requireEditable(order);
    const std::string name = serviceIndex < order.getServices().size()
        ? order.getServices()[serviceIndex]->getName() : "";
    order.removeService(serviceIndex);
    appendLog(actionLog, actor, "Услуга удалена из заказа", std::format("{}: {}", orderLabel(order), name));
    partReservationManager.reconcileAllPartRequests();
}

void PartReservationManager::addMasterNotification(int masterId, std::string message) {
    if (masterId != 0 && !message.empty())
        workshop_.notifications.emplace_back(masterId, std::move(message));
}

std::vector<std::string> PartReservationManager::takeNotifications(int masterId) {
    Workshop& workshop = workshop_;
    std::vector<std::string> result;
    for (auto it = workshop.notifications.begin(); it != workshop.notifications.end();) {
        if (it->masterId == masterId) {
            result.emplace_back(std::move(it->message));
            it = workshop.notifications.erase(it);
        }
        else {
            ++it;
        }
    }
    return result;
}

std::vector<PartQueueEntry> PartReservationManager::getPartQueue(int partId) const {
    const Workshop& workshop = workshop_;
    (void)workshop.parts.findById(partId);
    auto entries = collectPartQueueEntries(partId, workshop.orders, workshop.partRequests);
    const bool readyForecasts = partQueueGroupHasForecasts(entries, true);
    const bool blockedForecasts = partQueueGroupHasForecasts(entries, false);
    std::ranges::stable_sort(entries, [readyForecasts, blockedForecasts](
        const OrderedPartQueueEntry& left, const OrderedPartQueueEntry& right) {
        return partQueueEntryComesFirst(left, right, readyForecasts, blockedForecasts);
    });

    std::vector<PartQueueEntry> result;
    result.reserve(entries.size());
    for (OrderedPartQueueEntry& entry : entries) result.emplace_back(std::move(entry.entry));
    return result;
}

bool PartReservationManager::reconcilePartRequests(int partId, int requestingOrderId) {
    Workshop& workshop = workshop_;
    Part& part = workshop.parts.findById(partId);
    auto candidates = collectReservationCandidates(workshop.orders, workshop.partRequests, partId);
    if (candidates.empty()) return false;

    const WorkloadSchedule workload = buildWorkloadSchedule(
        collectWorkloadTasks(workshop.orders, workshop.partRequests, partId), dates::today());

    // A started repair's allocated parts are locked and omitted from candidates.
    // All other reservations may be moved to a more urgent request. Priority:
    // can start immediately -> earlier forecast (when both exist) -> assigned
    // master (when forecasts tie/are unavailable) -> original FIFO sequence.
    for (ReservationCandidate& candidate : candidates) {
        candidate.canStart = !hasPendingPartRequest(
            candidate.order->getId(), workshop.partRequests, partId);
        candidate.hasMaster = candidate.order->getMaster() != nullptr;
        candidate.priorityDate = reservationPriorityDateFor(
            *candidate.order, workshop.orders, workshop.partRequests);
    }
    const auto allCandidatesHaveForecast = [&candidates](bool canStart) {
        bool found = false;
        for (const ReservationCandidate& candidate : candidates) {
            if (candidate.canStart != canStart) continue;
            found = true;
            if (candidate.priorityDate.empty()) return false;
        }
        return found;
    };
    const bool readyGroupHasForecasts = allCandidatesHaveForecast(true);
    const bool blockedGroupHasForecasts = allCandidatesHaveForecast(false);

    std::ranges::stable_sort(candidates,
        [readyGroupHasForecasts, blockedGroupHasForecasts](
            const ReservationCandidate& left, const ReservationCandidate& right) {
            if (left.canStart != right.canStart) return left.canStart;
            if (const bool compareForecasts = left.canStart ? readyGroupHasForecasts : blockedGroupHasForecasts;
                compareForecasts && left.priorityDate != right.priorityDate)
                return left.priorityDate < right.priorityDate;
            if (left.hasMaster != right.hasMaster) return left.hasMaster;
            return left.requestIndex < right.requestIndex;
        });

    const auto currentlyAllocated = static_cast<std::size_t>(std::ranges::count_if(
        candidates, [](const ReservationCandidate& candidate) { return candidate.allocated; }));
    const auto availableStock = static_cast<std::size_t>(std::max(0, part.getQuantity()));
    const auto winnerCount = std::min(currentlyAllocated + availableStock, candidates.size());

    ReservationContext context{
        part, workshop.partRequests, partId, workshop.actionLog, workshop.actor, *this, workload
    };
    return allocateWinningReservations(candidates, winnerCount, requestingOrderId, context);
}

PartRequestResult PartReservationManager::requestPartForOrder(int orderId, int partId) {
    Workshop& workshop = workshop_;
    Order& order = workshop.orders.findById(orderId);
    Part& part = workshop.parts.findById(partId);
    checkOrderAccess(workshop.actor, order, { Role::Admin }, "деталь запрашивает мастер своего заказа");
    requireEditable(order);
    if (!order.getWatch() || !part.isCompatibleWith(*order.getWatch()))
        throw InvalidInputException("Деталь не указана как совместимая с этой моделью часов");

    if (const auto existing = std::ranges::find_if(workshop.partRequests, [orderId, partId](const PartRequest& request) {
        return request.orderId == orderId && request.partId == partId;
    }); existing != workshop.partRequests.end()) {
        const auto waiting = static_cast<int>(std::ranges::count_if(workshop.partRequests,
            [partId](const PartRequest& request) { return request.partId == partId && !request.allocated; }));
        return { existing->allocated, existing->allocated ? orderId : 0, waiting, workshop.isWaitingForParts(orderId) };
    }
    if (std::ranges::find(order.getUsedParts(), &part) != order.getUsedParts().end())
        return { true, orderId, 0, workshop.isWaitingForParts(orderId) };

    workshop.partRequests.emplace_back(PartRequest{ orderId, partId, false });
    reconcileAllPartRequests();

    const bool allocated = std::ranges::find(order.getUsedParts(), &part) != order.getUsedParts().end();
    const bool stillWaitingForParts = workshop.isWaitingForParts(orderId);
    const std::string projected = workshop.projectedPlannedDate(orderId, dates::today());
    appendLog(workshop.actionLog, workshop.actor, "Запрос детали для заказа",
        std::format("{}: заказ №{}, {}", part.getName(), orderId,
            stillWaitingForParts
                ? "заказ приостановлен до резервирования всех требуемых комплектующих"
                : "деталь зарезервирована; прогноз завершения " + projected));
    const int winnerId = allocated ? orderId : [this, &workshop, &part] {
        for (const PartRequest& request : workshop.partRequests)
            if (request.partId == part.getId() && request.allocated) return request.orderId;
        return 0;
    }();
    const auto waiting = static_cast<int>(std::ranges::count_if(workshop.partRequests,
        [partId](const PartRequest& request) { return request.partId == partId && !request.allocated; }));
    if (!allocated && order.getMaster()) {
        const auto winner = workshop.orders.findIf([winnerId](const Order& candidate) {
            return winnerId != 0 && candidate.getId() == winnerId;
        });
        const bool anotherMasterOwnsThePart = winner != workshop.orders.end() && winner->getMaster() &&
            winner->getMaster()->getId() != order.getMaster()->getId();
        const std::string reason = anotherMasterOwnsThePart
            ? std::format("Сейчас деталь закреплена за заказом №{} другого мастера.", winnerId)
            : "Свободного экземпляра детали сейчас нет.";
        addMasterNotification(order.getMaster()->getId(), std::format(
            "Заказ №{} приостановлен: деталь «{}» ожидает поступления или освобождения. {} "
            "После резервирования всех требуемых комплектующих прогноз готовности будет пересчитан.",
            orderId, part.getName(), reason));
    }
    return { allocated, winnerId, waiting, stillWaitingForParts };
}

void PartReservationManager::removeUsedPart(int orderId, int partId, PartRemovalDisposition disposition) {
    Workshop& workshop = workshop_;
    Order& order = workshop.orders.findById(orderId);
    Part& part = workshop.parts.findById(partId);
    checkOrderAccess(workshop.actor, order, { Role::Admin }, "деталь из заказа убирает мастер своего заказа");
    requireEditable(order);

    const auto request = std::ranges::find_if(workshop.partRequests, [orderId, partId](const PartRequest& item) {
        return item.orderId == orderId && item.partId == partId;
    });
    if (request == workshop.partRequests.end())
        throw InvalidInputException("Запрос детали не найден в этом заказе");
    if (request->consumed)
        throw InvalidInputException("Установленную или израсходованную деталь нельзя убрать из паспорта заказа");

    const bool wasAllocated = request->allocated;
    if (wasAllocated) order.removeUsedPart(&part);
    std::erase_if(workshop.partRequests, [orderId, partId](const PartRequest& item) {
        return item.orderId == orderId && item.partId == partId;
    });

    // A waiting request has not taken a physical item from stock, so cancelling
    // it must not change the inventory regardless of the selected disposition.
    const bool returnedToStock = wasAllocated && disposition == PartRemovalDisposition::ReturnToStock;
    if (returnedToStock) part.addStock(1);

    if (!wasAllocated) {
        appendLog(workshop.actionLog, workshop.actor, "Ожидающий запрос детали отменён",
            std::format("{}: {} (деталь не резервировалась, остаток {})",
                orderLabel(order), part.getName(), part.getQuantity()));
    } else {
        appendLog(workshop.actionLog, workshop.actor,
            returnedToStock ? "Деталь убрана из заказа и возвращена на склад" : "Деталь убрана из заказа и списана",
            std::format("{}: {}, количество 1, остаток {}", orderLabel(order), part.getName(), part.getQuantity()));
    }
    reconcileAllPartRequests();
}

void PartReservationManager::markPartConsumed(int orderId, int partId) {
    Workshop& workshop = workshop_;
    const Order& order = workshop.orders.findById(orderId);
    checkOrderAccess(workshop.actor, order, { Role::Admin }, "установку детали отмечает мастер своего заказа");
    if (!order.hasStartedWork())
        throw InvalidInputException("Отметить деталь установленной можно после начала ремонта");
    const auto request = std::ranges::find_if(workshop.partRequests, [orderId, partId](const PartRequest& item) {
        return item.orderId == orderId && item.partId == partId && item.allocated;
    });
    if (request == workshop.partRequests.end())
        throw InvalidInputException("Деталь не зарезервирована за этим заказом");
    if (request->consumed) return;
    request->consumed = true;
    appendLog(workshop.actionLog, workshop.actor, "Деталь установлена",
        std::format("{}: деталь «{}»", orderLabel(order), workshop.parts.findById(partId).getName()));
}

bool Workshop::isStatusAllowed(Role who, OrderStatus current, OrderStatus next) {
    using enum OrderStatus;
    using enum Role;

    if (who == Admin) return true; // Administrative correction may move either direction.
    if (who == Guest || next <= current || current == Issued) return false;
    if (who == Master)
        return next == Diagnostics || next == InProgress || next == Ready;
    return who == Reception && next == Issued && current == Ready;
}

void Workshop::changeStatus(int orderId, OrderStatus next) {
    Order& order = orders.findById(orderId);
    const OrderStatus previous = order.getStatus();
    if (next == previous) return;

    const bool administratorOverride = actor.role == Role::Admin;
    validateStatusChange(actor, order, previous, next, isWaitingForParts(orderId));
    applyStatusTransition(order, previous, next, partRequests);
    appendLog(actionLog, actor, "Смена статуса",
        std::format("{}: {} → {}{}", orderLabel(order), statusToString(previous), statusToString(next),
            administratorOverride ? " (административное изменение)" : ""));
    partReservationManager.reconcileAllPartRequests();
}



Account AccountManager::login(const std::string& login, const std::string& password) const {
    const auto it = workshop_.accounts.findIf([&login](const Account& account) {
        return account.getLogin() == login;
    });
    if (it == workshop_.accounts.end() || !it->checkPassword(password))
        throw InvalidInputException("неверный логин или пароль");
    return *it;
}

void AccountManager::addAccount(const std::string& login, const std::string& password, Role role, int masterId) {
    checkRoles(workshop_.actor.role, { Role::Admin }, "учётные записи создаёт администратор");
    if (!validation::isValidLogin(login))
        throw InvalidInputException("Логин (3-30 латинских букв, цифр или _)");
    if (password.size() < 4) throw InvalidInputException("Пароль (не короче 4 символов)");
    if (role == Role::Guest) throw InvalidInputException("Роль");
    if (workshop_.accounts.findIf([&login](const Account& account) {
        return account.getLogin() == login;
    }) != workshop_.accounts.end())
        throw InvalidInputException("Логин (уже занят)");

    if (role == Role::Master) {
        workshop_.masters.findById(masterId);
        if (workshop_.accounts.findIf([masterId](const Account& account) {
            return account.getMasterId() == masterId;
        }) != workshop_.accounts.end())
            throw InvalidInputException("Мастер (у него уже есть учётная запись)");
    } else {
        masterId = 0;
    }

    workshop_.accounts.add(Account(workshop_.accounts.nextId(), login,
        Account::hashPassword(login, password), role, masterId));
    appendLog(workshop_.actionLog, workshop_.actor, "Учётная запись создана",
        std::format("{}, роль: {}", login, roleToString(role)));
}

void AccountManager::removeAccount(int id) {
    checkRoles(workshop_.actor.role, { Role::Admin }, "учётные записи удаляет администратор");
    const Account& account = workshop_.accounts.findById(id);
    const std::string login = account.getLogin();
    if (account.getRole() == Role::Admin) {
        const auto admins = std::ranges::count_if(workshop_.accounts, [](const Account& item) {
            return item.getRole() == Role::Admin;
        });
        if (admins <= 1) throw ObjectInUseException("это последний администратор");
    }
    workshop_.accounts.removeById(id);
    appendLog(workshop_.actionLog, workshop_.actor, "Учётная запись удалена", login);
}

void AccountManager::changePassword(int accountId, const std::string& newPassword) {
    Account& account = workshop_.accounts.findById(accountId);
    if (workshop_.actor.role != Role::Admin && workshop_.actor.login != account.getLogin())
        throw AccessDeniedException("пароль можно сменить только свой");
    if (newPassword.size() < 4) throw InvalidInputException("Пароль (не короче 4 символов)");
    account.setPasswordHash(Account::hashPassword(account.getLogin(), newPassword));
    appendLog(workshop_.actionLog, workshop_.actor, "Пароль изменён", account.getLogin());
}

void AccountManager::ensureDefaultAccount() {
    if (workshop_.accounts.size() == 0)
        workshop_.accounts.add(Account(1, "admin", Account::hashPassword("admin", "admin"), Role::Admin, 0));
}
