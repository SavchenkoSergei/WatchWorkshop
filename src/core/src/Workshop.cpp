#include "Workshop.h"
#include "AccountManager.h"
#include "PartReservationManager.h"

#include <algorithm>
#include <format>
#include <memory>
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

    struct ReservationCandidate {
        Order* order = nullptr;
        bool allocated = false;
        bool pending = false;
    };

    struct ReservationContext {
        Part& part;
        std::vector<PartRequest>& requests;
        int partId;
        LogRepo& actionLog;
        const Workshop::Actor& actor;
        PartReservationManager& manager;
    };

    std::vector<ReservationCandidate> collectReservationCandidates(
        OrderRepo& orders, const Part& part, const std::vector<PartRequest>& requests, int partId) {
        std::vector<ReservationCandidate> candidates;
        for (Order& order : orders) {
            if (order.getStatus() >= OrderStatus::Ready) continue;
            const auto usedParts = order.getUsedParts();
            const bool alreadyReserved = std::ranges::find(usedParts, &part) != usedParts.end();
            if (alreadyReserved && order.getStatus() == OrderStatus::Accepted)
                candidates.emplace_back(ReservationCandidate{ &order, true, false });
        }

        for (const PartRequest& request : requests) {
            if (request.partId != partId) continue;
            const auto orderIt = orders.findIf([orderId = request.orderId](const Order& order) {
                return order.getId() == orderId;
            });
            if (orderIt == orders.end() || orderIt->getStatus() >= OrderStatus::Ready) continue;
            const bool alreadyListed = std::ranges::any_of(candidates, [orderId = request.orderId](const ReservationCandidate& candidate) {
                return candidate.order->getId() == orderId;
            });
            if (!alreadyListed)
                candidates.emplace_back(ReservationCandidate{ std::to_address(orderIt), false, true });
        }
        return candidates;
    }

    void releaseReservation(ReservationCandidate& candidate, ReservationContext& context) {
        candidate.order->removeUsedPart(&context.part);
        context.part.addStock(1);
        candidate.allocated = false;
        candidate.pending = true;
        const int orderId = candidate.order->getId();
        if (const bool requestExists = std::ranges::any_of(context.requests,
            [orderId, partId = context.partId](const PartRequest& request) {
                return request.orderId == orderId && request.partId == partId;
            }); !requestExists) {
            context.requests.emplace_back(orderId, context.partId);
        }
        if (const Master* master = candidate.order->getMaster()) {
            context.manager.addMasterNotification(master->getId(), std::format(
                "Деталь «{}» снята с резерва заказа №{}: она передана заказу с более ранним дедлайном.",
                context.part.getName(), orderId));
        }
        appendLog(context.actionLog, context.actor, "Перераспределение детали",
            std::format("{} снята с заказа №{} в пользу более срочного заказа",
                context.part.getName(), orderId));
    }

    void releaseExcessReservations(std::vector<ReservationCandidate>& candidates,
        std::size_t winnerCount, ReservationContext& context) {
        for (std::size_t index = winnerCount; index < candidates.size(); ++index) {
            ReservationCandidate& candidate = candidates[index];
            if (candidate.allocated) releaseReservation(candidate, context);
        }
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

    void allocateWinningReservations(std::vector<ReservationCandidate>& candidates,
        std::size_t winnerCount, int requestingOrderId, ReservationContext& context) {
        for (std::size_t index = 0; index < winnerCount; ++index) {
            ReservationCandidate& candidate = candidates[index];
            if (candidate.allocated) continue;
            context.part.writeOff(1);
            candidate.order->addUsedPart(&context.part);
            notifyPendingReservation(candidate, requestingOrderId, context.part, context.manager);
            appendLog(context.actionLog, context.actor, "Деталь зарезервирована за заказом",
                std::format("{}: заказ №{}, дедлайн {}", context.part.getName(), candidate.order->getId(),
                    candidate.order->plannedDate()));
        }
    }

    void removeResolvedRequests(std::vector<PartRequest>& requests,
        const std::vector<ReservationCandidate>& candidates, std::size_t winnerCount, int partId) {
        const auto winnerEnd = candidates.begin() + static_cast<std::ptrdiff_t>(winnerCount);
        std::erase_if(requests, [partId, &candidates, winnerEnd](const PartRequest& request) {
            if (request.partId != partId) return false;
            const int requestOrderId = request.orderId;
            return std::ranges::any_of(candidates.begin(), winnerEnd, [requestOrderId](const ReservationCandidate& candidate) {
                return candidate.order->getId() == requestOrderId;
            });
        });
    }
}

Workshop::Workshop(std::string dataDir)
    : storage(std::move(dataDir)), partReservationManager(*this), accountManager_(*this) {}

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
        partReservationManager.reconcilePartRequests(same->getId());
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
    if (part.getQuantity() > previousQuantity) partReservationManager.reconcilePartRequests(id);
}

void Workshop::adjustPartStock(int partId, int delta) {
    using enum Role;

    if (delta > 0) {
        checkRoles(actor.role, { Reception, Admin }, "партии принимает ресепшен");
        Part& part = parts.findById(partId);
        part.addStock(delta);
        appendLog(actionLog, actor, "Деталь: приём партии", std::format("{}, количество +{}, остаток {}", part.getName(), delta, part.getQuantity()));
        partReservationManager.reconcilePartRequests(partId);
    }
    else if (delta < 0) {
        checkRoles(actor.role, { Master, Admin }, "детали списывает мастер");
        Part& part = parts.findById(partId);
        const int qty = -delta;
        partReservationManager.reconcilePartRequests(partId);
        part.writeOff(qty);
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
    using enum OrderStatus;
    checkRoles(actor.role, { Role::Admin }, "удаляет администратор");
    Order& order = orders.findById(id);
    const std::string label = orderLabel(order);
    int returned = 0;
    std::vector<int> returnedPartIds;
    if (order.getStatus() < Ready) {
        for (Part* p : order.getUsedParts()) {
            p->addStock(1);
            returnedPartIds.push_back(p->getId());
            ++returned;
        }
    }
    std::erase_if(partRequests, [id](const PartRequest& request) { return request.orderId == id; });
    orders.removeById(id);
    for (const int partId : returnedPartIds) partReservationManager.reconcilePartRequests(partId);
    const std::string suffix = returned ? std::format(", возвращено деталей на склад: {}", returned) : "";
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
}

void PartReservationManager::reconcilePartsForOrder(int orderId) {
    Workshop& workshop = workshop_;
    const Order& order = workshop.orders.findById(orderId);
    std::vector<int> partIds;
    for (const Part* part : order.getUsedParts()) partIds.push_back(part->getId());
    for (const PartRequest& request : workshop.partRequests)
        if (request.orderId == orderId) partIds.push_back(request.partId);
    std::ranges::sort(partIds);
    const auto uniqueRange = std::ranges::unique(partIds);
    partIds.erase(uniqueRange.begin(), uniqueRange.end());
    for (const int partId : partIds) workshop.partReservationManager.reconcilePartRequests(partId);
}

void Workshop::addService(int orderId, std::shared_ptr<Service> service) {
    Order& order = orders.findById(orderId);
    checkOrderAccess(actor, order, { Role::Reception, Role::Admin }, "услуги добавляет мастер своего заказа или ресепшен");
    requireEditable(order);
    const std::string name = service ? service->getName() : "";
    order.addService(std::move(service));
    appendLog(actionLog, actor, "Услуга добавлена в заказ", std::format("{}: {}", orderLabel(order), name));
    partReservationManager.reconcilePartsForOrder(orderId);
}

void Workshop::removeService(int orderId, std::size_t serviceIndex) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "услуги удаляет ресепшен");
    Order& order = orders.findById(orderId);
    requireEditable(order);
    const std::string name = serviceIndex < order.getServices().size()
        ? order.getServices()[serviceIndex]->getName() : "";
    order.removeService(serviceIndex);
    appendLog(actionLog, actor, "Услуга удалена из заказа", std::format("{}: {}", orderLabel(order), name));
    partReservationManager.reconcilePartsForOrder(orderId);
}

void PartReservationManager::addMasterNotification(int masterId, std::string message) {
    if (masterId != 0 && !message.empty())
        workshop_.notifications.emplace_back(masterId, std::move(message));
}

std::vector<std::string> Workshop::takeNotifications(int masterId) {
    std::vector<std::string> result;
    for (auto it = notifications.begin(); it != notifications.end();) {
        if (it->masterId == masterId) {
            result.push_back(std::move(it->message));
            it = notifications.erase(it);
        }
        else {
            ++it;
        }
    }
    return result;
}

std::vector<PartQueueEntry> Workshop::getPartQueue(int partId) const {
    const Part& part = parts.findById(partId);
    struct OrderedEntry {
        PartQueueEntry entry;
        std::string acceptDate;
    };
    std::vector<OrderedEntry> entries;

    const auto addEntry = [&entries](const Order& order, bool allocated) {
        const Master* master = order.getMaster();
        entries.push_back({
            { order.getId(), master ? personName(master->getLastName(), master->getFirstName()) : "Не назначен",
              order.plannedDate(), statusToString(order.getStatus()), allocated },
            order.getAcceptDate()
        });
    };

    for (const Order& order : orders) {
        if (order.getStatus() >= OrderStatus::Ready) continue;
        if (std::ranges::find(order.getUsedParts(), &part) != order.getUsedParts().end())
            addEntry(order, true);
    }

    for (const PartRequest& request : partRequests) {
        if (request.partId != partId) continue;
        const auto it = orders.findIf([&request](const Order& order) {
            return order.getId() == request.orderId;
        });
        if (it == orders.end() || it->getStatus() >= OrderStatus::Ready) continue;
        const bool alreadyAllocated = std::ranges::any_of(entries, [&request](const OrderedEntry& entry) {
            return entry.entry.orderId == request.orderId && entry.entry.allocated;
        });
        if (!alreadyAllocated) addEntry(*it, false);
    }

    std::ranges::sort(entries, [](const OrderedEntry& left, const OrderedEntry& right) {
        return std::tuple{ left.entry.plannedDate, left.acceptDate, left.entry.orderId } <
            std::tuple{ right.entry.plannedDate, right.acceptDate, right.entry.orderId };
    });

    std::vector<PartQueueEntry> result;
    result.reserve(entries.size());
    for (OrderedEntry& entry : entries) result.emplace_back(std::move(entry.entry));
    return result;
}

void PartReservationManager::reconcilePartRequests(int partId, int requestingOrderId) {
    Workshop& workshop = workshop_;
    Part& part = workshop.parts.findById(partId);
    auto candidates = collectReservationCandidates(workshop.orders, part, workshop.partRequests, partId);
    if (candidates.empty()) return;

    std::ranges::sort(candidates, [](const ReservationCandidate& left, const ReservationCandidate& right) {
        return std::tuple{ left.order->plannedDate(), left.order->getAcceptDate(), left.order->getId() } <
            std::tuple{ right.order->plannedDate(), right.order->getAcceptDate(), right.order->getId() };
    });

    const auto reservedCount = static_cast<std::size_t>(std::ranges::count_if(
        candidates, [](const ReservationCandidate& candidate) { return candidate.allocated; }));
    const auto capacity = static_cast<std::size_t>(part.getQuantity()) + reservedCount;
    const auto winnerCount = std::min(capacity, candidates.size());

    ReservationContext context{
        part, workshop.partRequests, partId, workshop.actionLog, workshop.actor, *this
    };
    releaseExcessReservations(candidates, winnerCount, context);
    allocateWinningReservations(candidates, winnerCount, requestingOrderId, context);
    removeResolvedRequests(workshop.partRequests, candidates, winnerCount, partId);
}

PartRequestResult Workshop::requestPartForOrder(int orderId, int partId) {
    Order& order = orders.findById(orderId);
    Part& part = parts.findById(partId);
    checkOrderAccess(actor, order, { Role::Admin }, "деталь запрашивает мастер своего заказа");
    requireEditable(order);
    if (!order.getWatch() || !part.isCompatibleWith(*order.getWatch()))
        throw InvalidInputException("Деталь не указана как совместимая с этой моделью часов");

    if (std::ranges::find(order.getUsedParts(), &part) != order.getUsedParts().end())
        return { true, orderId, 0 };

    if (std::ranges::any_of(partRequests, [orderId, partId](const PartRequest& request) {
        return request.orderId == orderId && request.partId == partId;
    })) {
        return { false, 0, static_cast<int>(std::ranges::count_if(partRequests,
            [partId](const PartRequest& request) { return request.partId == partId; })) };
    }

    partRequests.emplace_back(PartRequest{ orderId, partId });
    appendLog(actionLog, actor, "Запрос детали для заказа",
        std::format("{}: заказ №{}, дедлайн {}", part.getName(), orderId, order.plannedDate()));
    partReservationManager.reconcilePartRequests(partId, orderId);

    const bool allocated = std::ranges::find(order.getUsedParts(), &part) != order.getUsedParts().end();
    const int winnerId = allocated ? orderId : [this, &part] {
        for (const Order& candidate : orders)
            if (std::ranges::find(candidate.getUsedParts(), &part) != candidate.getUsedParts().end())
                return candidate.getId();
        return 0;
    }();
    const auto waiting = static_cast<int>(std::ranges::count_if(partRequests,
        [partId](const PartRequest& request) { return request.partId == partId; }));
    if (!allocated && order.getMaster()) {
        const auto winner = orders.findIf([winnerId](const Order& candidate) {
            return winnerId != 0 && candidate.getId() == winnerId;
        });
        const bool anotherMasterOwnsThePart = winner != orders.end() && winner->getMaster() &&
            winner->getMaster()->getId() != order.getMaster()->getId();
        const std::string reason = anotherMasterOwnsThePart
            ? std::format("Сейчас деталь закреплена за заказом №{} другого мастера.", winnerId)
            : "Свободного экземпляра детали сейчас нет.";
        partReservationManager.addMasterNotification(order.getMaster()->getId(), std::format(
            "Запрос детали «{}» для заказа №{} ожидает. {} Приоритет определяется ближайшим дедлайном.",
            part.getName(), orderId, reason));
    }
    return { allocated, winnerId, waiting };
}

void Workshop::addUsedPart(int orderId, int partId) {
    const PartRequestResult result = requestPartForOrder(orderId, partId);
    if (!result.allocatedToCurrentOrder)
        throw OutOfStockException("Деталь поставлена в очередь ожидания; приоритет определяется ближайшим дедлайном");
}

void Workshop::removeUsedPart(int orderId, int partId) {
    Order& order = orders.findById(orderId);
    Part& part = parts.findById(partId);
    checkOrderAccess(actor, order, { Role::Admin }, "деталь из заказа убирает мастер своего заказа");
    requireEditable(order);
    order.removeUsedPart(&part);
    part.addStock(1);
    appendLog(actionLog, actor, "Деталь убрана из заказа",
        std::format("{}: {}, количество 1, остаток {}", orderLabel(order), part.getName(), part.getQuantity()));
    partReservationManager.reconcilePartRequests(partId);
}

bool Workshop::isStatusAllowed(Role who, OrderStatus current, OrderStatus next) {
    using enum OrderStatus;
    using enum Role;

    if (who == Admin) return true;
    if (who == Guest) return false;
    if (current == Issued) return false;
    if (who == Master)
        return next == Diagnostics || next == InProgress || next == Ready;
    return next == Issued && current == Ready;
}

void Workshop::changeStatus(int orderId, OrderStatus next) {
    using enum OrderStatus;
    Order& order = orders.findById(orderId);
    const OrderStatus prev = order.getStatus();
    if (next == prev) return;

    if (actor.role == Role::Master &&
        (!order.getMaster() || order.getMaster()->getId() != actor.masterId))
        throw AccessDeniedException("статус заказа меняет мастер, который его взял");
    if (!isStatusAllowed(actor.role, prev, next)) {
        if (prev == Issued)
            throw AccessDeniedException("выданный заказ может изменить только администратор");
        if (next == Issued && actor.role == Role::Reception)
            throw InvalidInputException("Выдать можно только готовый заказ");
        if (next == Issued)
            throw AccessDeniedException("выдачу заказа клиенту оформляет ресепшен");
        throw AccessDeniedException(
            std::format("эта роль не может установить статус «{}»", statusToString(next)));
    }
    if (next == Issued && prev != Ready && actor.role != Role::Admin)
        throw InvalidInputException("Выдать можно только готовый заказ");
    if (next >= InProgress && !order.getMaster())
        throw InvalidInputException("Мастер не назначен (нужен для статусов «В работе», «Готов», «Выдан»)");

    order.setStatus(next);
    if (next >= Ready) {
        std::erase_if(partRequests, [orderId](const PartRequest& request) { return request.orderId == orderId; });
    }
    if (next == Issued) order.setIssueDate(dates::today());
    else if (prev == Issued) order.setIssueDate("");
    appendLog(actionLog, actor, "Смена статуса",
        std::format("{}: {} → {}", orderLabel(order), statusToString(prev), statusToString(next)));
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
