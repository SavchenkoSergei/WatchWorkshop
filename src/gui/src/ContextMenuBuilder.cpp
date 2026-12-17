#include "ContextMenuBuilder.h"

#include <utility>

#include <QAction>
#include <QList>

#include "Workshop.h"

ContextMenuBuilder::ContextMenuBuilder(MainWindow* win, QMenu* menu)
    : win(win), menu(menu) {
}

void ContextMenuBuilder::add(const QString& title, int who, const std::function<void()>& action) const {
    if (!win->allowed(who)) return;
    const auto* a = menu->addAction(title);
    QObject::connect(a, &QAction::triggered, win, [action] { action(); });
}

void ContextMenuBuilder::separator() const {
    if (!menu->isEmpty() && !menu->actions().last()->isSeparator()) {
        menu->addSeparator();
    }
}

void ContextMenuBuilder::addChoiceSubmenu(const QString& title, const QString& emptyText,
    const Choices& choices, const std::function<void(int)>& onSelect) const {
    QMenu* sub = menu->addMenu(title);
    if (choices.isEmpty()) {
        sub->addAction(emptyText)->setEnabled(false);
        return;
    }
    for (const Choice& c : choices) {
        const auto* action = sub->addAction(c.title);
        const int choiceId = c.id;
        QObject::connect(action, &QAction::triggered, win, [onSelect, choiceId] {
            onSelect(choiceId);
            });
    }
}

void ContextMenuBuilder::buildForTab(MainWindow::Tab tab, bool hasRow, int id, int column) {
    using enum MainWindow::Tab;
    switch (tab) {
    case ClientsTab: buildClientsMenu(hasRow, id); break;
    case WatchesTab: buildWatchesMenu(hasRow, id); break;
    case MastersTab: buildMastersMenu(hasRow, id); break;
    case PartsTab:   buildPartsMenu(hasRow, id); break;
    case OrdersTab:  buildOrdersMenu(hasRow, id, column); break;
    case LogTab:
    case CalendarTab:
        break;
    }
}

void ContextMenuBuilder::buildClientsMenu(bool hasRow, int id) const {
    add("Добавить клиента", MainWindow::FrontDesk, [this] { win->onAddCurrent(); });
    if (!hasRow) return;

    add("Принять часы этого клиента…", MainWindow::FrontDesk, [this, id] { win->addWatchFor(id); });
    add("Редактировать", MainWindow::FrontDesk, [this] { win->onEdit(); });
    separator();
    add("Удалить", MainWindow::AdminOnly, [this] { win->onDelete(); });
}

void ContextMenuBuilder::buildWatchesMenu(bool hasRow, int id) const {
    add("Принять часы", MainWindow::FrontDesk, [this] { win->addWatchFor(0); });
    if (!hasRow) return;

    const int owner = win->watchOwnerId(id);
    add("Подробнее (неисправность)", MainWindow::Staff, [this] { win->dialogController.showDetails(static_cast<int>(MainWindow::WatchesTab)); });
    add("Создать заказ на эти часы…", MainWindow::FrontDesk, [this, owner, id] { win->createOrderFor(owner, id); });
    add("Редактировать", MainWindow::FrontDesk, [this] { win->onEdit(); });
    separator();
    add("Удалить", MainWindow::AdminOnly, [this] { win->onDelete(); });
}

void ContextMenuBuilder::buildMastersMenu(bool hasRow, int id) const {
    add("Добавить мастера", MainWindow::AdminOnly, [this] { win->onAddCurrent(); });
    if (!hasRow) return;

    if (win->allowed(MainWindow::FrontDesk)) {
        addChoiceSubmenu("Назначить на заказ", "Свободных заказов нет", win->choicesFor(MainWindow::OrdersTab),
            [this, id](int orderId) { win->applyOrderAction(1, orderId, id); });
    }
    add("Редактировать", MainWindow::AdminOnly, [this] { win->onEdit(); });
    separator();
    add("Удалить", MainWindow::AdminOnly, [this] { win->onDelete(); });
}

void ContextMenuBuilder::buildPartsMenu(bool hasRow, int) const {
    add("Добавить деталь", MainWindow::FrontDesk, [this] { win->onAddCurrent(); });
    if (!hasRow) return;

    add("Принять партию (пополнить остаток)…", MainWindow::FrontDesk, [this] { win->onPartStock(false); });
    add("Списать…", MainWindow::WorkshopStaff, [this] { win->onPartStock(true); });
    if (win->allowed(MainWindow::WorkshopStaff)) {
        addChoiceSubmenu("Добавить в заказ", "Свободных заказов нет",
            win->choicesFor(MainWindow::OrdersTab, win->session.role == Role::Master),
            [this](int orderId) { win->dialogController.addPartToOrder(orderId); });
    }
    separator();
    add("Редактировать", MainWindow::AdminOnly, [this] { win->onEdit(); });
    add("Удалить", MainWindow::AdminOnly, [this] { win->onDelete(); });
}

void ContextMenuBuilder::buildOrdersMenu(bool hasRow, int id, int column) {
    using enum OrderStatus;
    const Order* order = hasRow ? win->orderForMenu(id) : nullptr;
    const bool finished = order && order->getStatus() >= Ready;
    const bool issued = order && order->getStatus() == Issued;

    OrderMenuContext ctx{ order, id, hasRow, hasRow && win->dialogController.ownsOrder(id) };

    if (hasRow) {
        add("Подробнее (неисправность, услуги)", MainWindow::Staff, [this] { win->dialogController.showDetails(static_cast<int>(MainWindow::OrdersTab)); });
        separator();

        if (!finished) {
            addOrderTakeAction(ctx);
            if (column == 5) addOrderStatusMenu(ctx);
            else if (column == 3) addOrderMasterMenu(ctx);
            else if (column == 4) addOrderServiceMenu(ctx);
            separator();
            addOrderStatusMenu(ctx);
            addOrderMasterMenu(ctx);
            addOrderServiceMenu(ctx);
            addOrderPartMenu(ctx);
        }
        else if (!issued || win->session.role == Role::Admin) {
            addOrderStatusMenu(ctx);
        }
        separator();
    }

    add("Создать заказ…", MainWindow::FrontDesk, [this] { win->createOrderFor(0, 0); });
    if (hasRow && !finished) {
        add("Удалить заказ", MainWindow::AdminOnly, [this] { win->onDelete(); });
    }
}

void ContextMenuBuilder::addOrderTakeAction(const OrderMenuContext& ctx) const {
    if (win->session.role != Role::Master || ctx.order->getMaster()) return;

    QAction* take = menu->addAction(ctx.order->isComplex()
        ? "Взять заказ (сложный: назначает ресепшен)" : "Взять заказ");
    take->setEnabled(!ctx.order->isComplex());
    QObject::connect(take, &QAction::triggered, win, [this] { win->onTakeOrder(); });
    separator();
}

void ContextMenuBuilder::addOrderStatusMenu(OrderMenuContext& ctx) const {
    if (ctx.statusDone || !ctx.hasRow || !win->allowed(MainWindow::Staff)) return;

    const OrderStatus current = ctx.order->getStatus();
    QList<OrderStatus> options;
    for (int s = 0; s <= std::to_underlying(OrderStatus::Issued); ++s) {
        const auto status = static_cast<OrderStatus>(s);
        if (status != current && Workshop::isStatusAllowed(win->session.role, current, status) &&
            (win->session.role != Role::Master || ctx.owns)) {
            options.push_back(status);
        }
    }
    if (options.isEmpty()) return;

    ctx.statusDone = true;
    QMenu* sub = menu->addMenu("Сменить статус");
    QAction* now = sub->addAction("Сейчас: " + QString::fromStdString(statusToString(current)));
    now->setEnabled(false);
    sub->addSeparator();

    const int id = ctx.id;
    for (const auto status : options) {
        const auto* action = sub->addAction(QString::fromStdString(statusToString(status)));
        QObject::connect(action, &QAction::triggered, win, [this, id, status] {
            win->applyOrderAction(0, id, std::to_underlying(status));
            });
    }
}

void ContextMenuBuilder::addOrderMasterMenu(OrderMenuContext& ctx) const {
    if (ctx.masterDone || !ctx.hasRow || !win->allowed(MainWindow::FrontDesk)) return;

    ctx.masterDone = true;
    QMenu* sub = menu->addMenu("Назначить мастера");
    const Master* current = ctx.order->getMaster();
    const Choices masters = win->choicesFor(MainWindow::MastersTab);

    if (masters.isEmpty()) {
        sub->addAction("Мастеров нет")->setEnabled(false);
    }

    const int id = ctx.id;
    for (const Choice& m : masters) {
        QAction* action = sub->addAction(m.title);
        action->setCheckable(true);
        action->setChecked(current && current->getId() == m.id);
        const int newMasterId = m.id;
        QObject::connect(action, &QAction::triggered, win, [this, id, newMasterId] {
            win->applyOrderAction(1, id, newMasterId);
            });
    }
}

void ContextMenuBuilder::addOrderServiceMenu(OrderMenuContext& ctx) const {
    if (ctx.serviceDone || !ctx.hasRow) return;

    ctx.serviceDone = true;
    if (win->session.role != Role::Master || ctx.owns) {
        add("Добавить услугу…", MainWindow::Staff, [this] { win->onOrderItem(0, false); });
    }
    add("Удалить услугу…", MainWindow::FrontDesk, [this] { win->onOrderItem(0, true); });
}

void ContextMenuBuilder::addOrderPartMenu(OrderMenuContext& ctx) const {
    if (ctx.partDone || !ctx.hasRow || !win->allowed(MainWindow::WorkshopStaff)) return;
    if (win->session.role == Role::Master && !ctx.owns) return;

    ctx.partDone = true;
    const int id = ctx.id;
    add("Запросить деталь…", MainWindow::WorkshopStaff,
        [this, id] { win->dialogController.addPartToOrder(id); });
    if (ctx.order->hasStartedWork()) {
        add("Отметить установленную деталь…", MainWindow::WorkshopStaff,
            [this, id] { win->dialogController.markPartConsumed(id); });
    } else {
        add("Убрать деталь из заказа…", MainWindow::WorkshopStaff,
            [this] { win->onOrderItem(1, true); });
    }
}