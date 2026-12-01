#include "MainWindow.h"

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <ranges>
#include <string_view>
#include <utility>

#include <QAction>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTableView>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include "ClientDialog.h"
#include "ClientTableModel.h"
#include "Dates.h"
#include "LogTableModel.h"
#include "DetailsDialog.h"
#include "MasterDialog.h"
#include "MasterTableModel.h"
#include "OrderDialog.h"
#include "OrderTableModel.h"
#include "PartDialog.h"
#include "PartTableModel.h"
#include "SortProxy.h"
#include "StatusDelegate.h"
#include "Style.h"
#include "WatchDialog.h"
#include "WatchTableModel.h"
#include "Workshop.h"

namespace {

    constexpr std::array<int, 6> kNavOrder{ 3, 0, 1, 2, 4, 5 };
    constexpr std::array<std::string_view, 6> kPageTitles{
        "Клиенты", "Часы", "Мастера", "Заказы", "Детали на складе", "Журнал действий" };
    constexpr std::array<std::string_view, 6> kNavTitles{
        "Клиенты", "Часы", "Мастера", "Заказы", "Детали", "Журнал" };
    constexpr std::array<std::string_view, 6> kAddTitles{
        "+ Клиент", "+ Часы", "+ Мастер", "+ Заказ", "+ Деталь", "" };
    constexpr int kMaxColumnWidth = 340;

    QString toQString(std::string_view sv) {
        return QString::fromUtf8(sv.data(), static_cast<qsizetype>(sv.size()));
    }

    bool loadDarkThemeSetting() {
        return QSettings("WatchWorkshop", "WatchWorkshop").value("darkTheme", false).toBool();
    }

    Role parseRoleChoice(const QString& chosen) {
        using enum Role;
        if (chosen == "Мастер") return Master;
        if (chosen == "Ресепшен") return Reception;
        return Admin;
    }

}  // namespace

template <typename F>
void MainWindow::guarded(F&& action) {
    try {
        action();
    }
    catch (const WorkshopException& e) {
        showError(e);
    }
}

MainWindow::MainWindow(Workshop* workshop, Role role, int accountId, const QString& userName,
    int masterId, QWidget* parent)
    : QMainWindow(parent), workshop(workshop),
    session{ role, accountId, userName, masterId, false, loadDarkThemeSetting(), false, {}, {} } {
    setWindowTitle("Часовая мастерская — " + session.userName + " (" +
        QString::fromStdString(roleToString(session.role)) + ")");
    resize(1250, 700);

    models.client = new ClientTableModel(workshop->clients, this);
    models.watch = new WatchTableModel(workshop->watches, this);
    models.master = new MasterTableModel(workshop->masters, this);
    models.order = new OrderTableModel(workshop->orders, this);
    models.part = new PartTableModel(workshop->parts, this);
    models.log = new LogTableModel(workshop->actionLog, this);

    buildUi();
    createMenus();
    createShortcuts();
    for (int i = 0; i < 6; ++i) fitColumns(static_cast<Tab>(i));

    if (allowed(Staff)) {
        const QString path = QString::fromStdString(workshop->getDataDir());
        statusBar()->showMessage("Данные сохраняются в папку: " + QDir::toNativeSeparators(path));
    }

    session.lastDate = QString::fromStdString(dates::today());
    ui.timer = new QTimer(this);
    connect(ui.timer, &QTimer::timeout, this, [this] {
        const QString today = QString::fromStdString(dates::today());
        if (today != session.lastDate) {
            session.lastDate = today;
            refreshTab(OrdersTab);
        }
        });
    ui.timer->start(60 * 1000);
}

void MainWindow::buildUi() {
    auto central = std::make_unique<QWidget>(this);
    auto root = std::make_unique<QHBoxLayout>();
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto sidebar = std::make_unique<QFrame>(central.get());
    sidebar->setObjectName("sidebar");
    sidebar->setFixedWidth(210);
    auto sideLayout = std::make_unique<QVBoxLayout>();
    sideLayout->setContentsMargins(0, 0, 0, 0);
    sideLayout->setSpacing(0);
    auto appTitle = std::make_unique<QLabel>("Часовая\nмастерская", sidebar.get());
    appTitle->setObjectName("appTitle");
    sideLayout->addWidget(appTitle.release());

    auto group = std::make_unique<QButtonGroup>(this);
    group->setExclusive(true);
    for (int i = 0; i < 6; ++i) {
        const auto tab = static_cast<Tab>(kNavOrder[i]);
        auto* button = new QPushButton(toQString(kNavTitles[tab]), sidebar.get());
        button->setObjectName("nav");
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setVisible(pageVisible(tab));
        group->addButton(button);
        sideLayout->addWidget(button);
        ui.navButtons[tab] = button;
        connect(button, &QPushButton::clicked, this, [this, tab] { setPage(tab); });
    }
    group.release();
    sideLayout->addStretch();
    auto userLabel = std::make_unique<QLabel>(
        session.userName + "\n" + QString::fromStdString(roleToString(session.role)), sidebar.get());
    userLabel->setObjectName("userLabel");
    sideLayout->addWidget(userLabel.release());
    sidebar->setLayout(sideLayout.release());

    auto content = std::make_unique<QWidget>(central.get());
    auto contentLayout = std::make_unique<QVBoxLayout>();
    contentLayout->setContentsMargins(22, 18, 22, 14);
    contentLayout->setSpacing(12);

    auto header = std::make_unique<QHBoxLayout>();
    ui.titleLabel = new QLabel(content.get());
    ui.titleLabel->setObjectName("pageTitle");
    header->addWidget(ui.titleLabel);
    header->addStretch();
    ui.searchEdit = new QLineEdit(content.get());
    ui.searchEdit->setPlaceholderText("Поиск (Ctrl+F)");
    ui.searchEdit->setClearButtonEnabled(true);
    ui.searchEdit->setFixedWidth(260);
    header->addWidget(ui.searchEdit);
    ui.takeButton = new QPushButton("Взять заказ", content.get());
    ui.takeButton->setObjectName("takeButton");
    ui.takeButton->setCursor(Qt::PointingHandCursor);
    header->addWidget(ui.takeButton);
    ui.addButton = new QPushButton(content.get());
    ui.addButton->setObjectName("addButton");
    ui.addButton->setCursor(Qt::PointingHandCursor);
    header->addWidget(ui.addButton);
    contentLayout->addLayout(header.release());

    ui.cardsBar = new QWidget(content.get());
    auto cardsLayout = std::make_unique<QHBoxLayout>();
    cardsLayout->setContentsMargins(0, 0, 0, 0);
    cardsLayout->setSpacing(12);
    cardsLayout->addWidget(makeCard("dark", "Всего заказов", ui.cardValues[0]), 1);
    cardsLayout->addWidget(makeCard("green", "В работе", ui.cardValues[1]), 1);
    cardsLayout->addWidget(makeCard("red", "Просрочено", ui.cardValues[2]), 1);
    cardsLayout->addWidget(makeCard("orange", "Готовы к выдаче", ui.cardValues[3]), 1);
    ui.cardsBar->setLayout(cardsLayout.release());
    contentLayout->addWidget(ui.cardsBar);

    ui.pages = new QStackedWidget(content.get());
    contentLayout->addWidget(ui.pages, 1);
    ui.tables[ClientsTab] = addTable(models.client, ClientsTab);
    ui.tables[WatchesTab] = addTable(models.watch, WatchesTab);
    ui.tables[MastersTab] = addTable(models.master, MastersTab);
    ui.tables[OrdersTab] = addTable(models.order, OrdersTab);
    ui.tables[PartsTab] = addTable(models.part, PartsTab);
    ui.tables[LogTab] = addTable(models.log, LogTab);
    ui.proxies[LogTab]->toggleColumn(0);
    content->setLayout(contentLayout.release());

    root->addWidget(sidebar.release());
    root->addWidget(content.release(), 1);
    central->setLayout(root.release());
    setCentralWidget(central.release());

    connect(ui.searchEdit, &QLineEdit::textChanged, this,
        [this](const QString& text) { ui.proxies[currentTab()]->setFilterFixedString(text); });
    connect(ui.addButton, &QPushButton::clicked, this, &MainWindow::onAddCurrent);
    connect(ui.takeButton, &QPushButton::clicked, this, &MainWindow::onTakeOrder);

    ui.navButtons[OrdersTab]->setChecked(true);
    setPage(OrdersTab);
    updateSummary();
}

QWidget* MainWindow::makeCard(const QString& tone, const QString& caption, QLabel*& valueLabel) {
    auto card = std::make_unique<QFrame>();
    card->setObjectName("card");
    card->setProperty("tone", tone);
    auto layout = std::make_unique<QVBoxLayout>();
    layout->setContentsMargins(16, 10, 16, 10);
    layout->setSpacing(0);
    valueLabel = new QLabel("0", card.get());
    valueLabel->setObjectName("cardValue");
    auto captionLabel = std::make_unique<QLabel>(caption, card.get());
    captionLabel->setObjectName("cardCaption");
    layout->addWidget(valueLabel);
    layout->addWidget(captionLabel.release());
    card->setLayout(layout.release());
    return card.release();
}

QTableView* MainWindow::addTable(QAbstractItemModel* model, Tab tab) {
    auto* proxy = new SortProxy(this);
    proxy->setSource(model);
    ui.proxies[tab] = proxy;

    auto view = std::make_unique<QTableView>(ui.pages);
    view->setModel(proxy);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setAlternatingRowColors(true);
    view->setShowGrid(false);
    view->setWordWrap(false);
    view->verticalHeader()->hide();
    view->verticalHeader()->setDefaultSectionSize(40);

    auto* header = view->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->setMinimumSectionSize(60);
    header->setStretchLastSection(true);
    header->setSectionsClickable(true);
    connect(header, &QHeaderView::sectionClicked, this,
        [this, tab](int column) { ui.proxies[tab]->toggleColumn(column); });
    connect(header, &QHeaderView::sectionResized, this, [this, tab] {
        if (!session.autoResizing) session.userSized[tab] = true;
        });

    view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(view.get(), &QWidget::customContextMenuRequested, this,
        [this, tab](const QPoint& pos) { showContextMenu(tab, pos); });
    connect(view.get(), &QTableView::doubleClicked, this, [this, tab](const QModelIndex&) {
        if (tab == OrdersTab || tab == WatchesTab) showDetails(tab);
        });
    if (tab == OrdersTab) {
        auto delegate = std::make_unique<StatusDelegate>(view.get());
        view->setItemDelegateForColumn(5, delegate.release());
    }
    ui.pages->addWidget(view.get());
    return view.release();
}

void MainWindow::fitColumns(Tab tab) {
    if (session.userSized[tab]) return;
    session.autoResizing = true;
    QTableView* view = ui.tables[tab];
    view->resizeColumnsToContents();
    for (int c = 0; c < view->model()->columnCount(); ++c)
        if (view->columnWidth(c) > kMaxColumnWidth) view->setColumnWidth(c, kMaxColumnWidth);
    session.autoResizing = false;
}

void MainWindow::setPage(Tab tab) {
    ui.pages->setCurrentIndex(tab);
    for (SortProxy* proxy : ui.proxies) proxy->setFilterFixedString("");
    ui.searchEdit->clear();
    ui.titleLabel->setText(toQString(kPageTitles[tab]));
    ui.cardsBar->setVisible(tab == OrdersTab);
    updateAddButton();
}

void MainWindow::updateAddButton() {
    const Tab tab = currentTab();
    ui.addButton->setText(toQString(kAddTitles[tab]));
    ui.addButton->setVisible(allowed(addPermission(tab)));
    ui.takeButton->setVisible(tab == OrdersTab && session.role == Role::Master);
}

int MainWindow::addPermission(Tab tab) const {
    if (tab == LogTab) return 0;
    return tab == MastersTab ? AdminOnly : FrontDesk;
}

bool MainWindow::pageVisible(Tab tab) const {
    using enum Role;
    if (tab == LogTab) return session.role == Admin;
    if (session.role == Reception || session.role == Admin) return true;
    return tab == OrdersTab || tab == WatchesTab || tab == PartsTab;
}

void MainWindow::updateSummary() {
    using enum OrderStatus;
    int total = 0;
    int working = 0;
    int overdue = 0;
    int ready = 0;
    const std::string today = dates::today();
    for (const Order& o : workshop->orders) {
        ++total;
        if (o.getStatus() == Diagnostics || o.getStatus() == InProgress) ++working;
        if (o.getStatus() == Ready) ++ready;
        if (o.getStatus() < Ready && o.daysLeft(today) < 0) ++overdue;
    }
    ui.cardValues[0]->setText(QString::number(total));
    ui.cardValues[1]->setText(QString::number(working));
    ui.cardValues[2]->setText(QString::number(overdue));
    ui.cardValues[3]->setText(QString::number(ready));
}

MainWindow::Tab MainWindow::currentTab() const { return static_cast<Tab>(ui.pages->currentIndex()); }

bool MainWindow::allowed(int who) const {
    using enum Role;
    int bit = 0;
    switch (session.role) {
    case Guest:     bit = ForGuest; break;
    case Master:    bit = ForMaster; break;
    case Reception: bit = ForReception; break;
    case Admin:     bit = ForAdmin; break;
    }
    return (who & bit) != 0;
}

bool MainWindow::ownsOrder(int orderId) const {
    if (session.role != Role::Master) return false;
    const Master* m = workshop->orders.findById(orderId).getMaster();
    return m && m->getId() == session.masterId;
}

QMenu* MainWindow::newMenu(const QString& title) { return new QMenu(title, this); }

void MainWindow::attach(QMenu* rawMenu) const {
    std::unique_ptr<QMenu> menu(rawMenu);
    if (!menu || menu->isEmpty()) return;
    menuBar()->addMenu(menu.release());
}

void MainWindow::addMenuAction(QMenu* menu, const QString& title, const std::function<void()>& actionSlot,
    int who, const QKeySequence& shortcut) const {
    if (!allowed(who)) return;
    QAction* action = menu->addAction(title);
    if (!shortcut.isEmpty()) action->setShortcut(shortcut);
    connect(action, &QAction::triggered, this, [actionSlot] { actionSlot(); });
}

void MainWindow::createMenus() {
    QMenu* file = newMenu("Файл");
    if (allowed(Staff)) {
        QAction* save = file->addAction("Сохранить");
        save->setShortcut(QKeySequence::Save);
        connect(save, &QAction::triggered, this, [this] {
            guarded([this] {
                workshop->saveAll();
                statusBar()->showMessage("Данные сохранены", 3000);
                });
            });
    }
    addMenuAction(file, "Открыть папку с данными", [this] { onOpenDataFolder(); }, Staff);
    addMenuAction(file, "Сменить пароль…", [this] { onChangePassword(); }, Staff);
    file->addSeparator();
    addMenuAction(file, "Сменить тему (светлая / тёмная)", [this] { onToggleTheme(); }, Everyone,
        QKeySequence("Ctrl+D"));
    addMenuAction(file, "Сменить пользователя", [this] { onSwitchUser(); }, Everyone, QKeySequence("Ctrl+L"));
    QAction* quit = file->addAction("Выход");
    quit->setShortcut(QKeySequence("Ctrl+Q"));
    connect(quit, &QAction::triggered, this, &QWidget::close);
    attach(file);

    QMenu* staff = newMenu("Сотрудники");
    addMenuAction(staff, "Создать учётную запись…", [this] { onCreateAccount(); }, AdminOnly);
    addMenuAction(staff, "Удалить учётную запись…", [this] { onRemoveAccount(); }, AdminOnly);
    attach(staff);
}

void MainWindow::createShortcuts() {
    auto bind = [this](const QKeySequence& keys, const std::function<void()>& action) {
        auto a = std::make_unique<QAction>(this);
        a->setShortcut(keys);
        connect(a.get(), &QAction::triggered, this, [action] { action(); });
        QWidget::addAction(a.release());
        };
    bind(QKeySequence::New, [this] { onAddCurrent(); });
    bind(QKeySequence(Qt::Key_F2), [this] { onEdit(); });
    bind(QKeySequence::Delete, [this] { onDelete(); });
    bind(QKeySequence("Ctrl+T"), [this] { if (currentTab() == OrdersTab) onChangeStatus(); });
    bind(QKeySequence::Find, [this] {
        ui.searchEdit->setFocus();
        ui.searchEdit->selectAll();
        });
    bind(QKeySequence(Qt::Key_F5), [this] { refreshAll(); });
    for (int i = 0; i < 6; ++i) {
        const auto tab = static_cast<Tab>(kNavOrder[i]);
        bind(QKeySequence(QString("Ctrl+%1").arg(i + 1)), [this, tab] {
            if (!ui.navButtons[tab]->isVisible()) return;
            ui.navButtons[tab]->setChecked(true);
            setPage(tab);
            });
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (session.role != Role::Guest)
        guarded([this] { workshop->saveAll(); });
    event->accept();
}

void MainWindow::showError(const WorkshopException& e) {
    QMessageBox::warning(this, "Ошибка", QString::fromUtf8(e.what()));
}

void MainWindow::refreshTab(Tab tab) {
    switch (tab) {
    case ClientsTab: models.client->refresh(); break;
    case WatchesTab: models.watch->refresh(); break;
    case MastersTab: models.master->refresh(); break;
    case OrdersTab:  models.order->refresh(); updateSummary(); break;
    case PartsTab:   models.part->refresh(); break;
    case LogTab:     models.log->refresh(); break;
    }
    fitColumns(tab);
}

void MainWindow::refreshAll() {
    for (int i = 0; i < 6; ++i) refreshTab(static_cast<Tab>(i));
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

Choices MainWindow::clientChoices() const {
    Choices r;
    for (const Client& c : workshop->clients)
        r.push_back({ c.getId(), QString::fromStdString(c.getLastName() + " " + c.getFirstName()), 0, "", "" });
    return r;
}

Choices MainWindow::watchChoices(bool freeOnly) const {
    Choices r;
    for (const Watch& w : workshop->watches) {
        if (freeOnly && workshop->activeOrderId(w.getId()) != 0) continue;
        r.push_back({ w.getId(),
                     QString::fromStdString(w.getBrand() + " " + w.getModel() + " (" + w.getSerialNumber() + ")"),
                     w.getClientId(), QString::fromStdString(w.getMechanismType()),
                     QString::fromStdString(w.getBrand()) });
    }
    return r;
}

Choices MainWindow::masterChoices() const {
    Choices r;
    for (const Master& m : workshop->masters)
        r.push_back({ m.getId(), QString::fromStdString(m.getLastName() + " " + m.getFirstName()), 0, "", "" });
    return r;
}

Choices MainWindow::partChoices() const {
    Choices r;
    for (const Part& p : workshop->parts)
        r.push_back({ p.getId(),
                     QString::fromStdString(p.getName()) + " (остаток " + QString::number(p.getQuantity()) + ")",
                     0, "", "" });
    return r;
}

Choices MainWindow::orderChoices(bool ownOnly) const {
    Choices r;
    for (const Order& o : workshop->orders) {
        if (o.getStatus() >= OrderStatus::Ready) continue;
        if (ownOnly && (!o.getMaster() || o.getMaster()->getId() != session.masterId)) continue;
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

Choices MainWindow::accountChoices() const {
    Choices r;
    for (const Account& a : workshop->accounts)
        r.push_back({ a.getId(),
                     QString::fromStdString(a.getLogin()) + " (" + QString::fromStdString(roleToString(a.getRole())) + ")",
                     0, "", "" });
    return r;
}

QString MainWindow::watchDetails(int watchId) const {
    const Watch& w = workshop->watches.findById(watchId);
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

QString MainWindow::orderDetails(int orderId) const {
    const Order& o = workshop->orders.findById(orderId);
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
    guarded([this, tab] {
        const int id = selectedId(tab);
        const QString title = tab == OrdersTab ? "Заказ №" + QString::number(id) : QString("Часы");
        DetailsDialog dlg(title, tab == OrdersTab ? orderDetails(id) : watchDetails(id), this);
        dlg.exec();
        });
}

void MainWindow::addWatchFor(int clientId) {
    guarded([this, clientId] {
        WatchDialog dlg(clientChoices(), this, nullptr, clientId);
        if (dlg.exec() != QDialog::Accepted) return;
        workshop->acceptWatch(dlg.getWatch());
        refreshTab(WatchesTab);
        });
}

void MainWindow::createOrderFor(int clientId, int watchId) {
    guarded([this, clientId, watchId] {
        if (watchId != 0)
            if (const int active = workshop->activeOrderId(watchId)) {
                QMessageBox::information(this, "Новый заказ",
                    "На эти часы уже оформлен заказ №" + QString::number(active) + ", он ещё не выдан.");
                return;
            }
        OrderDialog dlg(clientChoices(), watchChoices(true), masterChoices(), false, this, clientId, watchId);
        if (dlg.exec() != QDialog::Accepted) return;
        workshop->createOrder(dlg.getClientId(), dlg.getWatchId(), dlg.getMasterId(), dlg.getService());
        refreshTab(OrdersTab);
        });
}

void MainWindow::applyStatus(int orderId, OrderStatus status) {
    guarded([this, orderId, status] {
        workshop->changeStatus(orderId, status);
        refreshTab(OrdersTab);
        });
}

void MainWindow::applyMaster(int orderId, int newMasterId) {
    guarded([this, orderId, newMasterId] {
        workshop->assignMaster(orderId, newMasterId);
        refreshTab(OrdersTab);
        });
}

void MainWindow::applyUsedPart(int orderId, int partId) {
    guarded([this, orderId, partId] {
        workshop->addUsedPart(orderId, partId);
        refreshTab(OrdersTab);
        refreshTab(PartsTab);
        });
}

void MainWindow::showContextMenu(Tab tab, const QPoint& pos) {
    if (session.role == Role::Guest) return;

    QTableView* view = ui.tables[tab];
    const QModelIndex idx = view->indexAt(pos);
    const bool hasRow = idx.isValid();

    if (hasRow) {
        view->selectRow(idx.row());
        view->setCurrentIndex(idx);
    }

    const int id = hasRow ? idx.sibling(idx.row(), 0).data().toInt() : 0;
    const int column = hasRow ? idx.column() : -1;

    auto menu = std::make_unique<QMenu>(this);
    ContextMenuHelper helper{ this, menu.get() };

    switch (tab) {
    case ClientsTab: buildClientsMenu(helper, hasRow, id); break;
    case WatchesTab: buildWatchesMenu(helper, hasRow, id); break;
    case MastersTab: buildMastersMenu(helper, hasRow, id); break;
    case PartsTab:   buildPartsMenu(helper, hasRow, id); break;
    case OrdersTab:  buildOrdersMenu(helper, hasRow, id, column); break;
    case LogTab:     break;
    }

    if (!menu->isEmpty()) {
        menu->exec(view->viewport()->mapToGlobal(pos));
    }
}

void MainWindow::buildClientsMenu(const ContextMenuHelper& m, bool hasRow, int id) {
    m.add("Добавить клиента", FrontDesk, [this] { onAddClient(); });
    if (!hasRow) return;

    m.add("Принять часы этого клиента…", FrontDesk, [this, id] { addWatchFor(id); });
    m.add("Редактировать", FrontDesk, [this] { onEdit(); });
    m.separator();
    m.add("Удалить", AdminOnly, [this] { onDelete(); });
}

void MainWindow::buildWatchesMenu(const ContextMenuHelper& m, bool hasRow, int id) {
    m.add("Принять часы", FrontDesk, [this] { onAddWatch(); });
    if (!hasRow) return;

    const int owner = workshop->watches.findById(id).getClientId();
    m.add("Подробнее (неисправность)", Staff, [this] { showDetails(WatchesTab); });
    m.add("Создать заказ на эти часы…", FrontDesk, [this, owner, id] { createOrderFor(owner, id); });
    m.add("Редактировать", FrontDesk, [this] { onEdit(); });
    m.separator();
    m.add("Удалить", AdminOnly, [this] { onDelete(); });
}

void MainWindow::buildMastersMenu(const ContextMenuHelper& m, bool hasRow, int id) {
    m.add("Добавить мастера", AdminOnly, [this] { onAddMaster(); });
    if (!hasRow) return;

    if (allowed(FrontDesk)) {
        m.addChoiceSubmenu("Назначить на заказ", "Свободных заказов нет", orderChoices(),
            [this, id](int orderId) { applyMaster(orderId, id); });
    }
    m.add("Редактировать", AdminOnly, [this] { onEdit(); });
    m.separator();
    m.add("Удалить", AdminOnly, [this] { onDelete(); });
}

void MainWindow::buildPartsMenu(const ContextMenuHelper& m, bool hasRow, int id) {
    m.add("Добавить деталь", FrontDesk, [this] { onAddPart(); });
    if (!hasRow) return;

    m.add("Принять партию (пополнить остаток)…", FrontDesk, [this] { onRestockPart(); });
    m.add("Списать…", WorkshopStaff, [this] { onWriteOffPart(); });
    if (allowed(WorkshopStaff)) {
        m.addChoiceSubmenu("Добавить в заказ", "Свободных заказов нет",
            orderChoices(session.role == Role::Master),
            [this, id](int orderId) { applyUsedPart(orderId, id); });
    }
    m.separator();
    m.add("Редактировать", AdminOnly, [this] { onEdit(); });
    m.add("Удалить", AdminOnly, [this] { onDelete(); });
}

void MainWindow::buildOrdersMenu(const ContextMenuHelper& m, bool hasRow, int id, int column) {
    using enum OrderStatus;
    const Order* order = hasRow ? &workshop->orders.findById(id) : nullptr;
    const bool finished = order && order->getStatus() >= Ready;
    const bool issued = order && order->getStatus() == Issued;

    OrderMenuContext ctx{ m, order, id, hasRow, hasRow && ownsOrder(id) };

    if (hasRow) {
        m.add("Подробнее (неисправность, услуги)", Staff, [this] { showDetails(OrdersTab); });
        m.separator();

        if (!finished) {
            addOrderTakeAction(ctx);
            if (column == 5) addOrderStatusMenu(ctx);
            else if (column == 3) addOrderMasterMenu(ctx);
            else if (column == 4) addOrderServiceMenu(ctx);
            m.separator();
            addOrderStatusMenu(ctx);
            addOrderMasterMenu(ctx);
            addOrderServiceMenu(ctx);
            addOrderPartMenu(ctx);
        }
        else if (!issued || session.role == Role::Admin) {
            addOrderStatusMenu(ctx);
        }
        m.separator();
    }

    m.add("Создать заказ…", FrontDesk, [this] { onCreateOrder(); });
    if (hasRow && !finished) {
        m.add("Удалить заказ", AdminOnly, [this] { onDelete(); });
    }
}

void MainWindow::addOrderTakeAction(const OrderMenuContext& ctx) const {
    if (session.role != Role::Master || ctx.order->getMaster()) return;

    QAction* take = ctx.m.menu->addAction(ctx.order->isComplex()
        ? "Взять заказ (сложный: назначает ресепшен)" : "Взять заказ");
    take->setEnabled(!ctx.order->isComplex());
    connect(take, &QAction::triggered, this, [this] {
        const_cast<MainWindow*>(this)->onTakeOrder();
        });
    ctx.m.separator();
}

void MainWindow::addOrderStatusMenu(OrderMenuContext& ctx) {
    if (ctx.statusDone || !ctx.hasRow || !allowed(Staff)) return;

    const OrderStatus current = ctx.order->getStatus();
    QList<OrderStatus> options;
    for (int s = 0; s <= std::to_underlying(OrderStatus::Issued); ++s) {
        const auto status = static_cast<OrderStatus>(s);
        if (status != current && Workshop::isStatusAllowed(session.role, current, status) &&
            (session.role != Role::Master || ctx.owns)) {
            options.push_back(status);
        }
    }
    if (options.isEmpty()) return;

    ctx.statusDone = true;
    QMenu* sub = ctx.m.menu->addMenu("Сменить статус");
    QAction* now = sub->addAction("Сейчас: " + QString::fromStdString(statusToString(current)));
    now->setEnabled(false);
    sub->addSeparator();

    const int id = ctx.id;
    for (const auto status : options) {
        const auto* action = sub->addAction(QString::fromStdString(statusToString(status)));
        connect(action, &QAction::triggered, this, [this, id, status] { applyStatus(id, status); });
    }
}

void MainWindow::addOrderMasterMenu(OrderMenuContext& ctx) {
    if (ctx.masterDone || !ctx.hasRow || !allowed(FrontDesk)) return;

    ctx.masterDone = true;
    QMenu* sub = ctx.m.menu->addMenu("Назначить мастера");
    const Master* current = ctx.order->getMaster();
    const Choices masters = masterChoices();

    if (masters.isEmpty()) {
        sub->addAction("Мастеров нет")->setEnabled(false);
    }

    const int id = ctx.id;
    for (const Choice& m : masters) {
        QAction* action = sub->addAction(m.title);
        action->setCheckable(true);
        action->setChecked(current && current->getId() == m.id);
        const int newMasterId = m.id;
        connect(action, &QAction::triggered, this, [this, id, newMasterId] { applyMaster(id, newMasterId); });
    }
}

void MainWindow::addOrderServiceMenu(OrderMenuContext& ctx) {
    if (ctx.serviceDone || !ctx.hasRow) return;

    ctx.serviceDone = true;
    if (session.role != Role::Master || ctx.owns) {
        ctx.m.add("Добавить услугу…", Staff, [this] { onAddService(); });
    }
    ctx.m.add("Удалить услугу…", FrontDesk, [this] { onRemoveService(); });
}

void MainWindow::addOrderPartMenu(OrderMenuContext& ctx) {
    if (ctx.partDone || !ctx.hasRow || !allowed(WorkshopStaff)) return;
    if (session.role == Role::Master && !ctx.owns) return;

    ctx.partDone = true;
    const int id = ctx.id;
    ctx.m.addChoiceSubmenu("Добавить деталь в заказ", "Деталей нет", partChoices(),
        [this, id](int partId) { applyUsedPart(id, partId); });
    ctx.m.add("Убрать деталь из заказа…", WorkshopStaff, [this] { onRemoveUsedPart(); });
}

void MainWindow::onAddClient() {
    guarded([this] {
        ClientDialog dlg(this);
        if (dlg.exec() != QDialog::Accepted) return;
        workshop->addClient(dlg.getClient());
        refreshTab(ClientsTab);
        });
}

void MainWindow::onAddWatch() { addWatchFor(0); }

void MainWindow::onAddMaster() {
    guarded([this] {
        MasterDialog dlg(this);
        if (dlg.exec() != QDialog::Accepted) return;
        workshop->addMaster(dlg.getMaster());
        refreshTab(MastersTab);
        });
}

void MainWindow::onAddPart() {
    guarded([this] {
        PartDialog dlg(this);
        if (dlg.exec() != QDialog::Accepted) return;
        const bool merged = workshop->addPart(dlg.getPart());
        refreshTab(PartsTab);
        if (merged)
            QMessageBox::information(this, "Приём детали",
                "Такая деталь уже была на складе: количество пополнено на привезённое.");
        });
}

void MainWindow::onAddCurrent() {
    const Tab tab = currentTab();
    if (!allowed(addPermission(tab))) return;
    switch (tab) {
    case ClientsTab: onAddClient(); break;
    case WatchesTab: onAddWatch(); break;
    case MastersTab: onAddMaster(); break;
    case OrdersTab:  onCreateOrder(); break;
    case PartsTab:   onAddPart(); break;
    case LogTab:     break;
    }
}

void MainWindow::editEntity(Tab tab) {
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
        WatchDialog dlg(clientChoices(), this, &workshop->watches.findById(id));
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
}

void MainWindow::onEdit() {
    const Tab tab = currentTab();
    if (!allowed((tab == MastersTab || tab == PartsTab) ? AdminOnly : FrontDesk)) return;
    guarded([this, tab] { editEntity(tab); });
}

void MainWindow::onDelete() {
    if (!allowed(AdminOnly)) return;
    guarded([this] {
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

void MainWindow::onCreateOrder() { createOrderFor(0, 0); }

void MainWindow::onTakeOrder() {
    guarded([this] {
        const int orderId = selectedId(OrdersTab);
        workshop->takeOrder(orderId);
        refreshTab(OrdersTab);
        });
}

void MainWindow::onAssignMaster() {
    guarded([this] {
        const int orderId = selectedId(OrdersTab);
        int newMasterId = 0;
        if (!pick("Назначение мастера", masterChoices(), newMasterId)) return;
        applyMaster(orderId, newMasterId);
        });
}

void MainWindow::onAddService() {
    guarded([this] {
        const int orderId = selectedId(OrdersTab);
        const Order& order = workshop->orders.findById(orderId);
        if (!order.getWatch()) throw InvalidInputException("у заказа нет часов");
        const Watch* w = order.getWatch();
        Choices watches;
        watches.push_back({ w->getId(), QString::fromStdString(w->getBrand() + " " + w->getModel()),
                           w->getClientId(), QString::fromStdString(w->getMechanismType()),
                           QString::fromStdString(w->getBrand()) });
        OrderDialog dlg({}, watches, {}, true, this);
        if (dlg.exec() != QDialog::Accepted) return;
        workshop->addService(orderId, dlg.getService());
        refreshTab(OrdersTab);
        });
}

void MainWindow::onRemoveService() {
    guarded([this] {
        const int orderId = selectedId(OrdersTab);
        Choices services;
        const auto& list = workshop->orders.findById(orderId).getServices();
        for (std::size_t i = 0; i < list.size(); ++i)
            services.push_back({ static_cast<int>(i), QString::fromStdString(list[i]->getName()), 0, "", "" });
        int index = 0;
        if (!pick("Удалить услугу из заказа", services, index)) return;
        workshop->removeService(orderId, static_cast<std::size_t>(index));
        refreshTab(OrdersTab);
        });
}

void MainWindow::onAddUsedPart() {
    guarded([this] {
        const int orderId = selectedId(OrdersTab);
        int partId = 0;
        if (!pick("Деталь для заказа", partChoices(), partId)) return;
        applyUsedPart(orderId, partId);
        });
}

void MainWindow::onRemoveUsedPart() {
    guarded([this] {
        const int orderId = selectedId(OrdersTab);
        Choices used;
        for (const Part* p : workshop->orders.findById(orderId).getUsedParts()) {
            const bool known = std::ranges::any_of(used,
                [p](const Choice& c) { return c.id == p->getId(); });
            if (!known) used.push_back({ p->getId(), QString::fromStdString(p->getName()), 0, "", "" });
        }
        int partId = 0;
        if (!pick("Убрать деталь из заказа", used, partId)) return;
        workshop->removeUsedPart(orderId, partId);
        refreshTab(OrdersTab);
        refreshTab(PartsTab);
        });
}

void MainWindow::onChangeStatus() {
    if (!allowed(Staff)) return;
    guarded([this] {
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
        applyStatus(orderId, statuses[static_cast<int>(names.indexOf(chosen))]);
        });
}

void MainWindow::onRestockPart() {
    guarded([this] {
        const int partId = selectedId(PartsTab);
        bool ok = false;
        const int qty = QInputDialog::getInt(this, "Приём партии", "Количество:", 1, 1, 100000, 1, &ok);
        if (!ok) return;
        workshop->restockPart(partId, qty);
        refreshTab(PartsTab);
        });
}

void MainWindow::onWriteOffPart() {
    guarded([this] {
        const int partId = selectedId(PartsTab);
        bool ok = false;
        const int qty = QInputDialog::getInt(this, "Списание", "Количество:", 1, 1, 100000, 1, &ok);
        if (!ok) return;
        workshop->writeOffPart(partId, qty);
        refreshTab(PartsTab);
        });
}

void MainWindow::onCreateAccount() {
    using enum Role;
    guarded([this] {
        bool ok = false;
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
        if (newRole == Master && !pick("Мастер для учётной записи", masterChoices(), newMasterId))
            return;
        workshop->addAccount(login.toStdString(), password.toStdString(), newRole, newMasterId);
        QMessageBox::information(this, "Учётная запись", "Учётная запись создана.");
        });
}

void MainWindow::onRemoveAccount() {
    guarded([this] {
        int id = 0;
        if (!pick("Удалить учётную запись", accountChoices(), id)) return;
        if (id == session.accountId) throw InvalidInputException("нельзя удалить собственную учётную запись");
        workshop->removeAccount(id);
        });
}

void MainWindow::onChangePassword() {
    guarded([this] {
        bool ok = false;
        const QString password = QInputDialog::getText(this, "Смена пароля",
            "Новый пароль (не короче 4 символов):", QLineEdit::Password, "", &ok);
        if (!ok) return;
        workshop->changePassword(session.accountId, password.toStdString());
        QMessageBox::information(this, "Смена пароля", "Пароль изменён.");
        });
}

void MainWindow::onSwitchUser() {
    session.relogin = true;
    close();
}

void MainWindow::onToggleTheme() {
    session.darkTheme = !session.darkTheme;
    applyTheme(session.darkTheme);
    QSettings("WatchWorkshop", "WatchWorkshop").setValue("darkTheme", session.darkTheme);
}

void MainWindow::onOpenDataFolder() const {
    const QString path = QString::fromStdString(workshop->getDataDir());
    QDir().mkpath(path);
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}