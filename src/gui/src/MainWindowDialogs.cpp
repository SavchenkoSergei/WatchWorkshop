#include "MainWindow.h"

#include <algorithm>
#include <functional>
#include <ranges>
#include <utility>

#include <QDesktopServices>
#include <QDir>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QSettings>
#include <QTableView>
#include <QUrl>

#include "ClientDialog.h"
#include "DetailsDialog.h"
#include "MasterDialog.h"
#include "OrderDialog.h"
#include "PartDialog.h"
#include "Style.h"
#include "WatchDialog.h"
#include "Workshop.h"

namespace {

    Role parseRoleChoice(const QString& chosen) {
        using enum Role;
        if (chosen == "Мастер") return Master;
        if (chosen == "Ресепшен") return Reception;
        return Admin;
    }

    template <typename F>
    void runGuarded(QWidget* parent, F&& action) {
        try {
            action();
        }
        catch (const WorkshopException& e) {
            QMessageBox::warning(parent, "Ошибка", QString::fromUtf8(e.what()));
        }
    }

}  // namespace

int MainWindow::watchOwnerId(int watchId) const {
    return workshop->watches.findById(watchId).getClientId();
}

const Order* MainWindow::orderForMenu(int orderId) const {
    return &workshop->orders.findById(orderId);
}

int MainWindow::selectedId(Tab tab) const {
    const QModelIndex index = ui.tables[tab]->currentIndex();
    if (!index.isValid()) throw InvalidInputException("не выбрана строка в таблице");
    return index.sibling(index.row(), 0).data().toInt();
}

bool MainWindow::pick(const QString& title, const Choices& choices, int& id) {
    if (choices.isEmpty()) throw InvalidInputException("список для выбора пуст");
    QStringList titles;
    for (const Choice& c : choices) titles << c.title;
    bool ok = false;
    const QString selected = QInputDialog::getItem(this, title, "Выберите:", titles, 0, false, &ok);
    if (!ok) return false;
    id = choices[static_cast<int>(titles.indexOf(selected))].id;
    return true;
}

Choices MainWindow::watchChoices(bool onlyWithoutActiveOrder) const {
    Choices r;
    for (const Watch& w : workshop->watches) {
        if (onlyWithoutActiveOrder && workshop->activeOrderId(w.getId()) != 0) continue;
        r.push_back({ w.getId(),
                     QString::fromStdString(w.getBrand() + " " + w.getModel() + " (" + w.getSerialNumber() + ")"),
                     w.getClientId(), QString::fromStdString(w.getMechanismType()),
                     QString::fromStdString(w.getBrand()) });
    }
    return r;
}

Choices MainWindow::orderChoices(bool onlyOwnOrders) const {
    Choices r;
    for (const Order& o : workshop->orders) {
        if (o.getStatus() >= OrderStatus::Ready) continue;
        if (onlyOwnOrders && (!o.getMaster() || o.getMaster()->getId() != session.masterId)) continue;

        const QString watch = o.getWatch()
            ? QString::fromStdString(o.getWatch()->getBrand() + " " + o.getWatch()->getModel())
            : QString("—");
        const QString client = o.getClient()
            ? QString::fromStdString(o.getClient()->getLastName())
            : QString("—");
        r.push_back({ o.getId(), "№" + QString::number(o.getId()) + ": " + watch + ", " + client, 0, "", "" });
    }
    return r;
}

Choices MainWindow::choicesFor(Tab tab, bool filterFlag) const {
    Choices r;
    switch (tab) {
    case ClientsTab:
        for (const Client& c : workshop->clients)
            r.push_back({ c.getId(), QString::fromStdString(c.getLastName() + " " + c.getFirstName()), 0, "", "" });
        break;
    case WatchesTab:
        return watchChoices(filterFlag);
    case MastersTab:
        for (const Master& m : workshop->masters)
            r.push_back({ m.getId(), QString::fromStdString(m.getLastName() + " " + m.getFirstName()), 0, "", "" });
        break;
    case PartsTab:
        for (const Part& p : workshop->parts)
            r.push_back({ p.getId(),
                         QString::fromStdString(p.getName()) + " (остаток " + QString::number(p.getQuantity()) + ")",
                         0, "", "" });
        break;
    case OrdersTab:
        return orderChoices(filterFlag);
    case LogTab:
        for (const Account& a : workshop->accounts)
            r.push_back({ a.getId(),
                         QString::fromStdString(a.getLogin()) + " (" + QString::fromStdString(roleToString(a.getRole())) + ")",
                         0, "", "" });
        break;
    }
    return r;
}

QString MainWindow::detailsHtml(Tab tab, int id) const {
    if (tab == WatchesTab) {
        const Watch& w = workshop->watches.findById(id);
        QString html = "<h3>Часы: " + QString::fromStdString(w.getBrand() + " " + w.getModel()).toHtmlEscaped() + "</h3><p>";
        if (session.role != Role::Guest && w.getClient())
            html += "<b>Владелец:</b> " +
            QString::fromStdString(w.getClient()->getLastName() + " " + w.getClient()->getFirstName()).toHtmlEscaped() +
            "<br>";
        html += "<b>Серийный номер:</b> " + QString::fromStdString(w.getSerialNumber()).toHtmlEscaped() +
            "<br><b>Тип механизма:</b> " + QString::fromStdString(w.getMechanismType()).toHtmlEscaped() +
            "</p><p><b>Неисправность:</b><br>" +
            QString::fromStdString(w.getDefectDescription()).toHtmlEscaped().replace("\n", "<br>") + "</p>";
        return html;
    }

    const Order& o = workshop->orders.findById(id);
    auto esc = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    QString html = "<h3>Заказ №" + QString::number(o.getId()) + "</h3><p>";
    if (session.role != Role::Guest && o.getClient())
        html += "<b>Клиент:</b> " + esc(o.getClient()->getLastName() + " " + o.getClient()->getFirstName()) + "<br>";
    if (o.getWatch())
        html += "<b>Часы:</b> " + esc(o.getWatch()->getBrand() + " " + o.getWatch()->getModel() + " (" +
            o.getWatch()->getSerialNumber() + ", " + o.getWatch()->getMechanismType() + ")") +
        "<br>";
    html += "<b>Статус:</b> " + esc(statusToString(o.getStatus())) + "<br><b>Мастер:</b> " +
        (o.getMaster() ? esc(o.getMaster()->getLastName() + " " + o.getMaster()->getFirstName()) : QString("не назначен")) +
        "<br><b>Принят:</b> " + esc(o.getAcceptDate()) + "<br><b>Плановая дата:</b> " + esc(o.plannedDate()) +
        "<br><b>Выдан:</b> " + (o.getIssueDate().empty() ? QString("—") : esc(o.getIssueDate())) + "</p>";
    if (o.getWatch())
        html += "<p><b>Неисправность:</b><br>" + esc(o.getWatch()->getDefectDescription()).replace("\n", "<br>") + "</p>";
    html += "<p><b>Услуги:</b></p><ul>";
    for (const auto& s : o.getServices())
        html += "<li>" + esc(s->getName()) + " — " + QString::number(s->calculateCost(), 'f', 2) + " BYN</li>";
    html += "</ul><p><b>Детали:</b></p>";
    if (o.getUsedParts().empty()) html += "<p>нет</p>";
    else {
        html += "<ul>";
        for (const Part* p : o.getUsedParts())
            html += "<li>" + esc(p->getName()) + " — " + QString::number(p->getPrice(), 'f', 2) + " BYN</li>";
        html += "</ul>";
    }
    html += "<p><b>Итого:</b> " + QString::number(o.totalCost(), 'f', 2) + " BYN</p>";
    return html;
}

void MainWindow::showDetails(Tab tab) {
    runGuarded(this, [this, tab] {
        const int id = selectedId(tab);
        const QString title = tab == OrdersTab ? "Заказ №" + QString::number(id) : QString("Часы");
        DetailsDialog dlg(title, detailsHtml(tab, id), this);
        dlg.exec();
        });
}

void MainWindow::addWatchFor(int clientId) {
    runGuarded(this, [this, clientId] {
        WatchDialog dlg(choicesFor(ClientsTab), this, nullptr, clientId);
        if (dlg.exec() != QDialog::Accepted) return;
        workshop->acceptWatch(dlg.getWatch());
        refreshTab(WatchesTab);
        });
}

void MainWindow::createOrderFor(int clientId, int watchId) {
    runGuarded(this, [this, clientId, watchId] {
        if (watchId != 0)
            if (const int active = workshop->activeOrderId(watchId)) {
                QMessageBox::information(this, "Новый заказ",
                    "На эти часы уже оформлен заказ №" + QString::number(active) + ", он ещё не выдан.");
                return;
            }
        OrderDialog dlg(choicesFor(ClientsTab), choicesFor(WatchesTab, true), choicesFor(MastersTab),
            false, this, clientId, watchId);
        if (dlg.exec() != QDialog::Accepted) return;
        workshop->createOrder(dlg.getClientId(), dlg.getWatchId(), dlg.getMasterId(), dlg.getService());
        refreshTab(OrdersTab);
        });
}

void MainWindow::applyOrderAction(int mode, int orderId, int value) {
    runGuarded(this, [this, mode, orderId, value] {
        if (mode == 0) {
            workshop->changeStatus(orderId, static_cast<OrderStatus>(value));
            refreshTab(OrdersTab);
        }
        else if (mode == 1) {
            workshop->assignMaster(orderId, value);
            refreshTab(OrdersTab);
        }
        else {
            workshop->addUsedPart(orderId, value);
            refreshTab(OrdersTab);
            refreshTab(PartsTab);
        }
        });
}

void MainWindow::onAddCurrent() {
    const Tab tab = currentTab();
    int perm = FrontDesk;
    if (tab == LogTab) perm = 0;
    else if (tab == MastersTab) perm = AdminOnly;
    if (!allowed(perm)) return;

    if (tab == WatchesTab) { addWatchFor(0); return; }
    if (tab == OrdersTab) { createOrderFor(0, 0); return; }

    runGuarded(this, [this, tab] {
        if (tab == ClientsTab) {
            ClientDialog dlg(this);
            if (dlg.exec() != QDialog::Accepted) return;
            workshop->addClient(dlg.getClient());
            refreshTab(ClientsTab);
        }
        else if (tab == MastersTab) {
            MasterDialog dlg(this);
            if (dlg.exec() != QDialog::Accepted) return;
            workshop->addMaster(dlg.getMaster());
            refreshTab(MastersTab);
        }
        else if (tab == PartsTab) {
            PartDialog dlg(this);
            if (dlg.exec() != QDialog::Accepted) return;
            const bool merged = workshop->addPart(dlg.getPart());
            refreshTab(PartsTab);
            if (merged)
                QMessageBox::information(this, "Приём детали",
                    "Такая деталь уже была на складе: количество пополнено на привезённое.");
        }
        });
}

void MainWindow::onEdit() {
    const Tab tab = currentTab();
    if (!allowed((tab == MastersTab || tab == PartsTab) ? AdminOnly : FrontDesk)) return;
    runGuarded(this, [this, tab] {
        switch (tab) {
        case ClientsTab: {
            const int id = selectedId(ClientsTab);
            ClientDialog dlg(this, &workshop->clients.findById(id));
            if (dlg.exec() != QDialog::Accepted) return;
            workshop->updateClient(id, dlg.getClient());
            break;
        }
        case WatchesTab: {
            const int id = selectedId(WatchesTab);
            WatchDialog dlg(choicesFor(ClientsTab), this, &workshop->watches.findById(id));
            if (dlg.exec() != QDialog::Accepted) return;
            workshop->updateWatch(id, dlg.getWatch());
            break;
        }
        case MastersTab: {
            const int id = selectedId(MastersTab);
            MasterDialog dlg(this, &workshop->masters.findById(id));
            if (dlg.exec() != QDialog::Accepted) return;
            workshop->updateMaster(id, dlg.getMaster());
            break;
        }
        case PartsTab: {
            const int id = selectedId(PartsTab);
            PartDialog dlg(this, &workshop->parts.findById(id));
            if (dlg.exec() != QDialog::Accepted) return;
            workshop->updatePart(id, dlg.getPart());
            break;
        }
        case OrdersTab:
            QMessageBox::information(this, "Редактирование",
                "Заказ не редактируется: используйте правую кнопку мыши по заказу.");
            return;
        case LogTab:
            return;
        }
        refreshAll();
        });
}

void MainWindow::onDelete() {
    if (!allowed(AdminOnly)) return;
    runGuarded(this, [this] {
        const Tab tab = currentTab();
        const int id = selectedId(tab);
        if (QMessageBox::question(this, "Удаление", "Удалить выбранную запись?") != QMessageBox::Yes)
            return;
        switch (tab) {
        case ClientsTab: workshop->removeClient(id); break;
        case WatchesTab: workshop->removeWatch(id); break;
        case MastersTab: workshop->removeMaster(id); break;
        case OrdersTab:  workshop->removeOrder(id); break;
        case PartsTab:   workshop->removePart(id); break;
        case LogTab:     break;
        }
        refreshAll();
        });
}

void MainWindow::onTakeOrder() {
    runGuarded(this, [this] {
        const int orderId = selectedId(OrdersTab);
        workshop->takeOrder(orderId);
        refreshTab(OrdersTab);
        });
}

void MainWindow::onChangeStatus() {
    if (!allowed(Staff)) return;
    runGuarded(this, [this] {
        const int orderId = selectedId(OrdersTab);
        if (session.role == Role::Master && !ownsOrder(orderId))
            throw AccessDeniedException("статус заказа меняет мастер, который его взял");
        const OrderStatus current = workshop->orders.findById(orderId).getStatus();
        QStringList names;
        QList<OrderStatus> statuses;
        for (int s = 0; s <= std::to_underlying(OrderStatus::Issued); ++s) {
            const auto status = static_cast<OrderStatus>(s);
            if (status == current || !Workshop::isStatusAllowed(session.role, current, status)) continue;
            names << QString::fromStdString(statusToString(status));
            statuses.push_back(status);
        }
        if (names.isEmpty())
            throw AccessDeniedException("для вашей роли у этого заказа нет доступных статусов");
        bool ok = false;
        const QString chosen = QInputDialog::getItem(this, "Смена статуса", "Новый статус:", names, 0, false, &ok);
        if (!ok) return;
        applyOrderAction(0, orderId, std::to_underlying(statuses[static_cast<int>(names.indexOf(chosen))]));
        });
}

void MainWindow::onPartStock(bool writeOff) {
    runGuarded(this, [this, writeOff] {
        const int partId = selectedId(PartsTab);
        bool ok = false;
        const int qty = QInputDialog::getInt(this,
            writeOff ? "Списание" : "Приём партии", "Количество:", 1, 1, 100000, 1, &ok);
        if (!ok) return;
        if (writeOff) workshop->writeOffPart(partId, qty);
        else workshop->restockPart(partId, qty);
        refreshTab(PartsTab);
        });
}

void MainWindow::addServiceToOrder(int orderId) {
    const Order& order = workshop->orders.findById(orderId);
    const Watch* w = order.getWatch();
    if (!w) throw InvalidInputException("у заказа нет часов");

    Choices watches{ { w->getId(), QString::fromStdString(w->getBrand() + " " + w->getModel()),
                       w->getClientId(), QString::fromStdString(w->getMechanismType()),
                       QString::fromStdString(w->getBrand()) } };
    OrderDialog dlg({}, watches, {}, true, this);
    if (dlg.exec() != QDialog::Accepted) return;

    workshop->addService(orderId, dlg.getService());
    refreshTab(OrdersTab);
}

void MainWindow::removeServiceFromOrder(int orderId) {
    Choices services;
    const auto& list = workshop->orders.findById(orderId).getServices();
    for (std::size_t i = 0; i < list.size(); ++i) {
        services.push_back({ static_cast<int>(i), QString::fromStdString(list[i]->getName()), 0, "", "" });
    }

    int index = 0;
    if (!pick("Удалить услугу из заказа", services, index)) return;

    workshop->removeService(orderId, static_cast<std::size_t>(index));
    refreshTab(OrdersTab);
}

void MainWindow::addPartToOrder(int orderId) {
    int partId = 0;
    if (!pick("Деталь для заказа", choicesFor(PartsTab), partId)) return;

    applyOrderAction(2, orderId, partId);
}

void MainWindow::removePartFromOrder(int orderId) {
    Choices used;
    for (const Part* p : workshop->orders.findById(orderId).getUsedParts()) {
        const bool alreadyAdded = std::ranges::any_of(used, [p](const Choice& c) { return c.id == p->getId(); });
        if (!alreadyAdded) {
            used.push_back({ p->getId(), QString::fromStdString(p->getName()), 0, "", "" });
        }
    }

    int partId = 0;
    if (!pick("Убрать деталь из заказа", used, partId)) return;

    workshop->removeUsedPart(orderId, partId);
    refreshTab(OrdersTab);
    refreshTab(PartsTab);
}

void MainWindow::onOrderItem(int kind, bool remove) {
    runGuarded(this, [this, kind, remove] {
        const int orderId = selectedId(OrdersTab);
        if (kind == 0) {
            remove ? removeServiceFromOrder(orderId) : addServiceToOrder(orderId);
        }
        else {
            remove ? removePartFromOrder(orderId) : addPartToOrder(orderId);
        }
        });
}

void MainWindow::onAccountAction(int mode) {
    using enum Role;
    runGuarded(this, [this, mode] {
        bool ok = false;
        if (mode == 0) {
            const QString login = QInputDialog::getText(this, "Новая учётная запись",
                "Логин (латинские буквы, цифры, _):", QLineEdit::Normal, "", &ok);
            if (!ok) return;
            const QString password = QInputDialog::getText(this, "Новая учётная запись",
                "Пароль (не короче 4 символов):", QLineEdit::Password, "", &ok);
            if (!ok) return;
            const QStringList roles{ "Мастер", "Ресепшен", "Администратор" };
            const QString chosen = QInputDialog::getItem(this, "Новая учётная запись", "Роль:", roles, 0, false, &ok);
            if (!ok) return;
            const Role newRole = parseRoleChoice(chosen);
            int newMasterId = 0;
            if (newRole == Master && !pick("Мастер для учётной записи", choicesFor(MastersTab), newMasterId))
                return;
            workshop->addAccount(login.toStdString(), password.toStdString(), newRole, newMasterId);
            QMessageBox::information(this, "Учётная запись", "Учётная запись создана.");
            return;
        }
        if (mode == 1) {
            int id = 0;
            if (!pick("Удалить учётную запись", choicesFor(LogTab), id)) return;
            if (id == session.accountId) throw InvalidInputException("нельзя удалить собственную учётную запись");
            workshop->removeAccount(id);
            return;
        }
        const QString password = QInputDialog::getText(this, "Смена пароля",
            "Новый пароль (не короче 4 символов):", QLineEdit::Password, "", &ok);
        if (!ok) return;
        workshop->changePassword(session.accountId, password.toStdString());
        QMessageBox::information(this, "Смена пароля", "Пароль изменён.");
        });
}

void MainWindow::onSessionAction(int mode) {
    if (mode == 0) {
        session.relogin = true;
        close();
    }
    else if (mode == 1) {
        session.darkTheme = !session.darkTheme;
        applyTheme(session.darkTheme);
        QSettings("WatchWorkshop", "WatchWorkshop").setValue("darkTheme", session.darkTheme);
    }
    else {
        const QString path = QString::fromStdString(workshop->getDataDir());
        QDir().mkpath(path);
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
}