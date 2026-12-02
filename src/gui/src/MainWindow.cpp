#include "MainWindow.h"

#include <array>
#include <functional>
#include <memory>
#include <string_view>

#include <QAction>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QDir>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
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
#include <QVBoxLayout>

#include "ClientTableModel.h"
#include "ContextMenuBuilder.h"
#include "Dates.h"
#include "LogTableModel.h"
#include "MasterTableModel.h"
#include "OrderTableModel.h"
#include "PartTableModel.h"
#include "SortProxy.h"
#include "StatusDelegate.h"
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

MainWindow::MainWindow(Workshop* workshop, Role role, int accountId, const QString& userName,
    int masterId, QWidget* parent)
    : QMainWindow(parent), workshop(workshop),
    session{ role, accountId, userName, masterId, false, loadDarkThemeSetting(), false, {}, {} },
    dialogController(*this) {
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
    using enum Role;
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
        const bool visible = (tab == LogTab)
            ? (session.role == Admin)
            : (session.role == Reception || session.role == Admin ||
                tab == OrdersTab || tab == WatchesTab || tab == PartsTab);
        auto* button = new QPushButton(toQString(kNavTitles[tab]), sidebar.get());
        button->setObjectName("nav");
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setVisible(visible);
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
        if (tab == OrdersTab || tab == WatchesTab) dialogController.showDetails(static_cast<int>(tab));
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
    int perm = FrontDesk;
    if (tab == LogTab) perm = 0;
    else if (tab == MastersTab) perm = AdminOnly;
    ui.addButton->setText(toQString(kAddTitles[tab]));
    ui.addButton->setVisible(allowed(perm));
    ui.takeButton->setVisible(tab == OrdersTab && session.role == Role::Master);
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

void MainWindow::createMenus() {
    auto addAction = [this](QMenu* menu, const QString& title, const std::function<void()>& slot,
        int who, const QKeySequence& shortcut = QKeySequence()) {
            if (!allowed(who)) return;
            QAction* action = menu->addAction(title);
            if (!shortcut.isEmpty()) action->setShortcut(shortcut);
            connect(action, &QAction::triggered, this, [slot] { slot(); });
        };

    auto file = std::make_unique<QMenu>("Файл", this);
    if (allowed(Staff)) {
        QAction* save = file->addAction("Сохранить");
        save->setShortcut(QKeySequence::Save);
        connect(save, &QAction::triggered, this, [this] {
            runGuarded(this, [this] {
                workshop->saveAll();
                statusBar()->showMessage("Данные сохранены", 3000);
                });
            });
    }
    addAction(file.get(), "Открыть папку с данными", [this] { onSessionAction(2); }, Staff);
    addAction(file.get(), "Сменить пароль…", [this] { dialogController.onAccountAction(2); }, Staff);
    file->addSeparator();
    addAction(file.get(), "Сменить тему (светлая / тёмная)", [this] { onSessionAction(1); }, Everyone,
        QKeySequence("Ctrl+D"));
    addAction(file.get(), "Сменить пользователя", [this] { onSessionAction(0); }, Everyone, QKeySequence("Ctrl+L"));
    QAction* quit = file->addAction("Выход");
    quit->setShortcut(QKeySequence("Ctrl+Q"));
    connect(quit, &QAction::triggered, this, &QWidget::close);
    if (!file->isEmpty()) menuBar()->addMenu(file.release());

    auto staff = std::make_unique<QMenu>("Сотрудники", this);
    addAction(staff.get(), "Создать учётную запись…", [this] { dialogController.onAccountAction(0); }, AdminOnly);
    addAction(staff.get(), "Удалить учётную запись…", [this] { dialogController.onAccountAction(1); }, AdminOnly);
    if (!staff->isEmpty()) menuBar()->addMenu(staff.release());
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
        runGuarded(this, [this] { workshop->saveAll(); });
    event->accept();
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
    ContextMenuBuilder builder(this, menu.get());
    builder.buildForTab(tab, hasRow, id, column);

    if (!menu->isEmpty()) {
        menu->exec(view->viewport()->mapToGlobal(pos));
    }
}