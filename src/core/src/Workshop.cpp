#include "Workshop.h"

#include <algorithm>
#include <format>
#include <ranges>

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

    void checkOrderAccess(const Workshop::Actor& actor, const Order& order,
                          std::initializer_list<Role> roles, std::string_view action) {
        if (actor.role == Role::Master) {
            if (!order.getMaster() || order.getMaster()->getId() != actor.masterId)
                throw AccessDeniedException(
                    std::format("{}: это может сделать только мастер, взявший заказ", action));
            return;
        }
        checkRoles(actor.role, roles, action);
    }

    void appendLog(LogRepo& actionLog, const Workshop::Actor& actor,
                   std::string_view action, const std::string& details) {
        actionLog.add(LogEntry(actionLog.nextId(), dates::now(), actor.login, actor.role,
                               std::string(action), details));
    }

}  // namespace

Workshop::Workshop(std::string dataDir) : storage(std::move(dataDir)) {}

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
    Master m(masters.nextId(), master.getLastName(), master.getFirstName(), master.getSpecialization(),
        validation::formatPhone(master.getPhone()));
    const int id = m.getId();
    masters.add(std::move(m));
    appendLog(actionLog, actor, "Мастер добавлен",
        std::format("{} (id {})", personName(master.getLastName(), master.getFirstName()), id));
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
    appendLog(actionLog, actor, "Часы приняты",
        std::format("{} {} ({}), владелец: {}, id {}", watch.getBrand(), watch.getModel(), serial,
            personName(owner.getLastName(), owner.getFirstName()), id));
}

void Workshop::updateClient(int id, const Client& client) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "клиентов изменяет ресепшен");
    checkClient(client);
    Client c(id, client.getLastName(), client.getFirstName(),
        validation::formatPhone(client.getPhone()), client.getEmail());
    clients.update(id, c);
    appendLog(actionLog, actor, "Клиент изменён",
        std::format("{} (id {})", personName(client.getLastName(), client.getFirstName()), id));
}

void Workshop::updateWatch(int id, const Watch& watch) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "часы изменяет ресепшен");
    checkWatchFields(watch);
    Client& owner = clients.findById(watch.getClientId());
    const std::string& serial = watch.getSerialNumber();
    if (watches.findIf([id, &serial](const Watch& w) { return w.getId() != id && w.getSerialNumber() == serial; })
        != watches.end())
        throw InvalidInputException("Серийный номер (такие часы уже приняты)");
    Watch w = watch;
    w.setId(id);
    w.setClient(&owner);
    watches.update(id, w);
    appendLog(actionLog, actor, "Часы изменены",
        std::format("{} {} ({}), id {}", watch.getBrand(), watch.getModel(), serial, id));
}

void Workshop::updateMaster(int id, const Master& master) {
    checkRoles(actor.role, { Role::Admin }, "мастеров изменяет администратор");
    checkMaster(master);
    Master m(id, master.getLastName(), master.getFirstName(), master.getSpecialization(),
        validation::formatPhone(master.getPhone()));
    masters.update(id, m);
    appendLog(actionLog, actor, "Мастер изменён",
        std::format("{} (id {})", personName(master.getLastName(), master.getFirstName()), id));
}

bool Workshop::addPart(const Part& part) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "детали на склад принимает ресепшен");
    checkPart(part);
    const std::string name = validation::foldCase(part.getName());
    const std::string category = validation::foldCase(part.getCategory());
    if (auto same = parts.findIf([&name, &category](const Part& p) {
        return validation::foldCase(p.getName()) == name && validation::foldCase(p.getCategory()) == category;
        });
        same != parts.end()) {
        if (part.getQuantity() <= 0) throw InvalidInputException("Количество (укажите, сколько привезли)");
        same->addStock(part.getQuantity());
        appendLog(actionLog, actor, "Деталь: приём партии (уже была на складе)",
            std::format("{}, количество +{}, остаток {}", same->getName(), part.getQuantity(),
                same->getQuantity()));
        return true;
    }
    Part p = part;
    p.setId(parts.nextId());
    parts.add(std::move(p));
    appendLog(actionLog, actor, "Деталь добавлена",
        std::format("{}, количество {}", part.getName(), part.getQuantity()));
    return false;
}

void Workshop::updatePart(int id, const Part& part) {
    checkRoles(actor.role, { Role::Admin }, "детали изменяет администратор");
    checkPart(part);
    Part p = part;
    p.setId(id);
    parts.update(id, p);
    appendLog(actionLog, actor, "Деталь изменена",
        std::format("{} (id {}), остаток {}", part.getName(), id, part.getQuantity()));
}

void Workshop::adjustPartStock(int partId, int delta) {
    if (delta > 0) {
        checkRoles(actor.role, { Role::Reception, Role::Admin }, "партии принимает ресепшен");
        Part& part = parts.findById(partId);
        part.addStock(delta);
        appendLog(actionLog, actor, "Деталь: приём партии",
            std::format("{}, количество +{}, остаток {}", part.getName(), delta, part.getQuantity()));
    }
    else if (delta < 0) {
        checkRoles(actor.role, { Role::Master, Role::Admin }, "детали списывает мастер");
        Part& part = parts.findById(partId);
        const int qty = -delta;
        part.writeOff(qty);
        appendLog(actionLog, actor, "Деталь списана",
            std::format("{}, количество {}, остаток {}", part.getName(), qty, part.getQuantity()));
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
    const Part* ptr = &part;
    const std::string name = part.getName();
    if (orders.findIf([ptr](const Order& o) {
        const auto& used = o.getUsedParts();
        return std::ranges::find(used, ptr) != used.end();
        }) != orders.end())
        throw ObjectInUseException("деталь используется в заказе");
    const int left = part.getQuantity();
    parts.removeById(id);
    appendLog(actionLog, actor, "Деталь удалена",
        std::format("{}, остаток на момент удаления {}", name, left));
}

void Workshop::removeOrder(int id) {
    using enum OrderStatus;
    checkRoles(actor.role, { Role::Admin }, "удаляет администратор");
    Order& order = orders.findById(id);
    const std::string label = orderLabel(order);
    int returned = 0;
    if (order.getStatus() < Ready) {
        for (Part* p : order.getUsedParts()) {
            p->addStock(1);
            ++returned;
        }
    }
    orders.removeById(id);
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
            watch.getModel(), personName(client.getLastName(), client.getFirstName()),
            serviceName));
    return id;
}

void Workshop::assignMaster(int orderId, int masterId) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "мастера назначает ресепшен");
    Order& order = orders.findById(orderId);
    requireEditable(order);
    Master& master = masters.findById(masterId);
    order.assignMaster(&master);
    appendLog(actionLog, actor, "Мастер назначен",
        std::format("{}: {}", orderLabel(order),
            personName(master.getLastName(), master.getFirstName())));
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
    appendLog(actionLog, actor, "Заказ взят мастером",
        std::format("{}: {}", orderLabel(order),
            personName(master.getLastName(), master.getFirstName())));
}

void Workshop::addService(int orderId, std::shared_ptr<Service> service) {
    Order& order = orders.findById(orderId);
    checkOrderAccess(actor, order, { Role::Reception, Role::Admin },
                     "услуги добавляет мастер своего заказа или ресепшен");
    requireEditable(order);
    const std::string name = service ? service->getName() : "";
    order.addService(std::move(service));
    appendLog(actionLog, actor, "Услуга добавлена в заказ",
        std::format("{}: {}", orderLabel(order), name));
}

void Workshop::removeService(int orderId, std::size_t serviceIndex) {
    checkRoles(actor.role, { Role::Reception, Role::Admin }, "услуги удаляет ресепшен");
    Order& order = orders.findById(orderId);
    requireEditable(order);
    const std::string name = serviceIndex < order.getServices().size()
        ? order.getServices()[serviceIndex]->getName() : "";
    order.removeService(serviceIndex);
    appendLog(actionLog, actor, "Услуга удалена из заказа",
        std::format("{}: {}", orderLabel(order), name));
}

void Workshop::addUsedPart(int orderId, int partId) {
    Order& order = orders.findById(orderId);
    Part& part = parts.findById(partId);
    checkOrderAccess(actor, order, { Role::Admin }, "детали в заказ добавляет мастер своего заказа");
    requireEditable(order);
    part.writeOff(1);
    order.addUsedPart(&part);
    appendLog(actionLog, actor, "Деталь добавлена в заказ",
        std::format("{}: {}, количество 1, остаток {}", orderLabel(order), part.getName(),
            part.getQuantity()));
}

void Workshop::removeUsedPart(int orderId, int partId) {
    Order& order = orders.findById(orderId);
    Part& part = parts.findById(partId);
    checkOrderAccess(actor, order, { Role::Admin }, "детали из заказа убирает мастер своего заказа");
    requireEditable(order);
    order.removeUsedPart(&part);
    part.addStock(1);
    appendLog(actionLog, actor, "Деталь убрана из заказа",
        std::format("{}: {}, количество 1, остаток {}", orderLabel(order), part.getName(),
            part.getQuantity()));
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
    if (next == Issued) order.setIssueDate(dates::today());
    else if (prev == Issued) order.setIssueDate("");
    appendLog(actionLog, actor, "Смена статуса",
        std::format("{}: {} → {}", orderLabel(order), statusToString(prev), statusToString(next)));
}

Account Workshop::login(const std::string& login, const std::string& password) const {
    const auto it = accounts.findIf([&login](const Account& a) { return a.getLogin() == login; });
    if (it == accounts.end() || !it->checkPassword(password))
        throw InvalidInputException("неверный логин или пароль");
    return *it;
}

void Workshop::addAccount(const std::string& login, const std::string& password, Role role, int masterId) {
    checkRoles(actor.role, { Role::Admin }, "учётные записи создаёт администратор");
    if (!validation::isValidLogin(login)) throw InvalidInputException("Логин (3-30 латинских букв, цифр или _)");
    if (password.size() < 4) throw InvalidInputException("Пароль (не короче 4 символов)");
    if (role == Role::Guest) throw InvalidInputException("Роль");
    if (accounts.findIf([&login](const Account& a) { return a.getLogin() == login; }) != accounts.end())
        throw InvalidInputException("Логин (уже занят)");
    if (role == Role::Master) {
        masters.findById(masterId);
        if (accounts.findIf([masterId](const Account& a) { return a.getMasterId() == masterId; })
            != accounts.end())
            throw InvalidInputException("Мастер (у него уже есть учётная запись)");
    }
    else {
        masterId = 0;
    }
    accounts.add(Account(accounts.nextId(), login, Account::hashPassword(login, password), role, masterId));
    appendLog(actionLog, actor, "Учётная запись создана",
        std::format("{}, роль: {}", login, roleToString(role)));
}

void Workshop::removeAccount(int id) {
    checkRoles(actor.role, { Role::Admin }, "учётные записи удаляет администратор");
    const Account& acc = accounts.findById(id);
    const std::string login = acc.getLogin();
    if (acc.getRole() == Role::Admin) {
        const auto admins = std::ranges::count_if(accounts, [](const Account& a) {
            return a.getRole() == Role::Admin;
            });
        if (admins <= 1) throw ObjectInUseException("это последний администратор");
    }
    accounts.removeById(id);
    appendLog(actionLog, actor, "Учётная запись удалена", login);
}

void Workshop::changePassword(int accountId, const std::string& newPassword) {
    Account& acc = accounts.findById(accountId);
    if (actor.role != Role::Admin && actor.login != acc.getLogin())
        throw AccessDeniedException("пароль можно сменить только свой");
    if (newPassword.size() < 4) throw InvalidInputException("Пароль (не короче 4 символов)");
    acc.setPasswordHash(Account::hashPassword(acc.getLogin(), newPassword));
    appendLog(actionLog, actor, "Пароль изменён", acc.getLogin());
}

void Workshop::ensureDefaultAccount() {
    if (accounts.size() == 0)
        accounts.add(Account(1, "admin", Account::hashPassword("admin", "admin"), Role::Admin, 0));
}