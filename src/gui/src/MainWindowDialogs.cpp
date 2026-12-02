#include "MainWindowDialogs.h"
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

MainWindowDialogs::MainWindowDialogs(MainWindow& mainWindow)
    : mainWindow(mainWindow) {}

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

QString MainWindowDialogs::detailsHtml(int tabIndex, int id) const {
    const auto tab = static_cast<MainWindow::Tab>(tabIndex);
    if (tab == MainWindow::WatchesTab) {
        const Watch& w = mainWindow.workshop->watches.findById(id);
        QString html = "<h3>Часы: " + QString::fromStdString(w.getBrand() + " " + w.getModel()).toHtmlEscaped() + "</h3><p>";
        if (mainWindow.session.role != Role::Guest && w.getClient())
            html += "<b>Владелец:</b> " +
            QString::fromStdString(w.getClient()->getLastName() + " " + w.getClient()->getFirstName()).toHtmlEscaped() +
            "<br>";
        html += "<b>Серийный номер:</b> " + QString::fromStdString(w.getSerialNumber()).toHtmlEscaped() +
            "<br><b>Тип механизма:</b> " + QString::fromStdString(w.getMechanismType()).toHtmlEscaped() +
            "</p><p><b>Неисправность:</b><br>" +
            QString::fromStdString(w.getDefectDescription()).toHtmlEscaped().replace("\n", "<br>") + "</p>";
        return html;
    }

    const Order& o = mainWindow.workshop->orders.findById(id);
    auto esc = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    QString html = "<h3>Заказ №" + QString::number(o.getId()) + "</h3><p>";
    if (mainWindow.session.role != Role::Guest && o.getClient())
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

void MainWindowDialogs::showDetails(int tabIndex) {
    const auto tab = static_cast<MainWindow::Tab>(tabIndex);
    runGuarded(&mainWindow, [this, tab] {
        const int id = mainWindow.selectedId(tab);
        const QString title = tab == MainWindow::OrdersTab ? "Заказ №" + QString::number(id) : QString("Часы");
        DetailsDialog dlg(title, detailsHtml(static_cast<int>(tab), id), &mainWindow);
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

    runGuarded(this, [this, tab] { dialogController.addRecordForTab(static_cast<int>(tab)); });
}

void MainWindowDialogs::addRecordForTab(int tabIndex) {
    const auto tab = static_cast<MainWindow::Tab>(tabIndex);
    MainWindow& window = mainWindow;
    if (tab == MainWindow::ClientsTab) {
        ClientDialog dlg(&window);
        if (dlg.exec() != QDialog::Accepted) return;
        window.workshop->addClient(dlg.getClient());
        window.refreshTab(MainWindow::ClientsTab);
    }
    else if (tab == MainWindow::MastersTab) {
        MasterDialog dlg(&window);
        if (dlg.exec() != QDialog::Accepted) return;
        window.workshop->addMaster(dlg.getMaster());
        window.refreshTab(MainWindow::MastersTab);
    }
    else if (tab == MainWindow::PartsTab) {
        PartDialog dlg(&window);
        if (dlg.exec() != QDialog::Accepted) return;
        const bool merged = window.workshop->addPart(dlg.getPart());
        window.refreshTab(MainWindow::PartsTab);
        if (merged) {
            QMessageBox::information(&window, "Приём детали",
                "Такая деталь уже была на складе: количество пополнено на привезённое.");
        }
    }
}

void MainWindow::onEdit() {
    const Tab tab = currentTab();
    if (!allowed((tab == MastersTab || tab == PartsTab) ? AdminOnly : FrontDesk)) return;
    runGuarded(this, [this, tab] { dialogController.editRecordForTab(static_cast<int>(tab)); });
}

void MainWindowDialogs::editRecordForTab(int tabIndex) {
    const auto tab = static_cast<MainWindow::Tab>(tabIndex);
    MainWindow& window = mainWindow;
    switch (tab) {
    case MainWindow::ClientsTab: {
        const int id = window.selectedId(MainWindow::ClientsTab);
        ClientDialog dlg(&window, &window.workshop->clients.findById(id));
        if (dlg.exec() != QDialog::Accepted) return;
        window.workshop->updateClient(id, dlg.getClient());
        break;
    }
    case MainWindow::WatchesTab: {
        const int id = window.selectedId(MainWindow::WatchesTab);
        WatchDialog dlg(window.choicesFor(MainWindow::ClientsTab), &window, &window.workshop->watches.findById(id));
        if (dlg.exec() != QDialog::Accepted) return;
        window.workshop->updateWatch(id, dlg.getWatch());
        break;
    }
    case MainWindow::MastersTab: {
        const int id = window.selectedId(MainWindow::MastersTab);
        MasterDialog dlg(&window, &window.workshop->masters.findById(id));
        if (dlg.exec() != QDialog::Accepted) return;
        window.workshop->updateMaster(id, dlg.getMaster());
        break;
    }
    case MainWindow::PartsTab: {
        const int id = window.selectedId(MainWindow::PartsTab);
        PartDialog dlg(&window, &window.workshop->parts.findById(id));
        if (dlg.exec() != QDialog::Accepted) return;
        window.workshop->updatePart(id, dlg.getPart());
        break;
    }
    case MainWindow::OrdersTab:
        QMessageBox::information(&window, "Редактирование",
            "Заказ не редактируется: используйте правую кнопку мыши по заказу.");
        return;
    case MainWindow::LogTab:
        return;
    }
    window.refreshAll();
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

void MainWindowDialogs::addServiceToOrder(int orderId) {
    const Order& order = mainWindow.workshop->orders.findById(orderId);
    const Watch* w = order.getWatch();
    if (!w) throw InvalidInputException("у заказа нет часов");

    Choices watches{ { w->getId(), QString::fromStdString(w->getBrand() + " " + w->getModel()),
                       w->getClientId(), QString::fromStdString(w->getMechanismType()),
                       QString::fromStdString(w->getBrand()) } };
    OrderDialog dlg({}, watches, {}, true, &mainWindow);
    if (dlg.exec() != QDialog::Accepted) return;

    mainWindow.workshop->addService(orderId, dlg.getService());
    mainWindow.refreshTab(MainWindow::OrdersTab);
}

void MainWindowDialogs::removeServiceFromOrder(int orderId) {
    Choices services;
    const auto& list = mainWindow.workshop->orders.findById(orderId).getServices();
    for (std::size_t i = 0; i < list.size(); ++i) {
        services.push_back({ static_cast<int>(i), QString::fromStdString(list[i]->getName()), 0, "", "" });
    }

    int index = 0;
    if (!mainWindow.pick("Удалить услугу из заказа", services, index)) return;

    mainWindow.workshop->removeService(orderId, static_cast<std::size_t>(index));
    mainWindow.refreshTab(MainWindow::OrdersTab);
}

void MainWindowDialogs::addPartToOrder(int orderId) {
    int partId = 0;
    if (!mainWindow.pick("Деталь для заказа", mainWindow.choicesFor(MainWindow::PartsTab), partId)) return;

    mainWindow.applyOrderAction(2, orderId, partId);
}

void MainWindowDialogs::removePartFromOrder(int orderId) {
    Choices used;
    for (const Part* p : mainWindow.workshop->orders.findById(orderId).getUsedParts()) {
        const bool alreadyAdded = std::ranges::any_of(used, [p](const Choice& c) { return c.id == p->getId(); });
        if (!alreadyAdded) {
            used.push_back({ p->getId(), QString::fromStdString(p->getName()), 0, "", "" });
        }
    }

    int partId = 0;
    if (!mainWindow.pick("Убрать деталь из заказа", used, partId)) return;

    mainWindow.workshop->removeUsedPart(orderId, partId);
    mainWindow.refreshTab(MainWindow::OrdersTab);
    mainWindow.refreshTab(MainWindow::PartsTab);
}

void MainWindow::onOrderItem(int kind, bool remove) {
    runGuarded(this, [this, kind, remove] {
        const int orderId = selectedId(OrdersTab);
        if (kind == 0) {
            remove ? dialogController.removeServiceFromOrder(orderId) : dialogController.addServiceToOrder(orderId);
        }
        else {
            remove ? dialogController.removePartFromOrder(orderId) : dialogController.addPartToOrder(orderId);
        }
        });
}

void MainWindowDialogs::createAccountDialog() {
    bool ok = false;
    const QString login = QInputDialog::getText(&mainWindow, "Новая учётная запись",
        "Логин (латинские буквы, цифры, _):", QLineEdit::Normal, "", &ok);
    if (!ok) return;

    const QString password = QInputDialog::getText(&mainWindow, "Новая учётная запись",
        "Пароль (не короче 4 символов):", QLineEdit::Password, "", &ok);
    if (!ok) return;

    const QStringList roles{ "Мастер", "Ресепшен", "Администратор" };
    const QString chosen = QInputDialog::getItem(&mainWindow, "Новая учётная запись", "Роль:", roles, 0, false, &ok);
    if (!ok) return;

    const Role newRole = parseRoleChoice(chosen);
    int newMasterId = 0;
    if (newRole == Role::Master && !mainWindow.pick("Мастер для учётной записи", mainWindow.choicesFor(MainWindow::MastersTab), newMasterId)) {
        return;
    }

    mainWindow.workshop->addAccount(login.toStdString(), password.toStdString(), newRole, newMasterId);
    QMessageBox::information(&mainWindow, "Учётная запись", "Учётная запись создана.");
}

void MainWindowDialogs::removeAccountDialog() {
    int id = 0;
    if (!mainWindow.pick("Удалить учётную запись", mainWindow.choicesFor(MainWindow::LogTab), id)) return;
    if (id == mainWindow.session.accountId) throw InvalidInputException("нельзя удалить собственную учётную запись");

    mainWindow.workshop->removeAccount(id);
}

void MainWindowDialogs::changePasswordDialog() {
    bool ok = false;
    const QString password = QInputDialog::getText(&mainWindow, "Смена пароля",
        "Новый пароль (не короче 4 символов):", QLineEdit::Password, "", &ok);
    if (!ok) return;

    mainWindow.workshop->changePassword(mainWindow.session.accountId, password.toStdString());
    QMessageBox::information(&mainWindow, "Смена пароля", "Пароль изменён.");
}

void MainWindowDialogs::onAccountAction(int mode) {
    runGuarded(&mainWindow, [this, mode] {
        if (mode == 0) createAccountDialog();
        else if (mode == 1) removeAccountDialog();
        else changePasswordDialog();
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