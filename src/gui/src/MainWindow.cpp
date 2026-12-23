#include "MainWindow.h"

#include <algorithm>
#include <array>
#include <map>
#include <vector>
#include <functional>
#include <exception>
#include <memory>
#include <string_view>
#include <utility>

#include <QAction>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QCalendarWidget>
#include <QColor>
#include <QFont>
#include <QHash>
#include <QDate>
#include <QDir>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLocale>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStringList>
#include <QStatusBar>
#include <QTableView>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextCharFormat>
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

class MonthOnlyCalendar final : public QCalendarWidget {
public:
    struct DayStyle {
        QColor background;
        QColor foreground;
        QString tooltip;
        bool emphasized = false;
    };

    using QCalendarWidget::QCalendarWidget;

    void setDayStyles(QHash<QDate, DayStyle> styles, bool darkTheme) {
        dayStyles_ = std::move(styles);
        baseColor_ = darkTheme ? QColor("#262c36") : QColor("#ffffff");
        textColor_ = darkTheme ? QColor("#e3e8ee") : QColor("#2c3e50");
        gridColor_ = darkTheme ? QColor("#3a4452") : QColor("#cfd6de");
        selectionColor_ = darkTheme ? QColor("#78a9e8") : QColor("#287fca");
        update();
    }

protected:
    void paintCell(QPainter* painter, const QRect& rect, QDate date) const override {
        painter->save();
        painter->fillRect(rect, baseColor_);

        if (date.year() != yearShown() || date.month() != monthShown()) {
            if (isGridVisible()) {
                painter->setPen(gridColor_);
                painter->drawRect(rect.adjusted(0, 0, -1, -1));
            }
            painter->restore();
            return;
        }

        const auto styleIt = dayStyles_.constFind(date);
        const DayStyle style = styleIt == dayStyles_.cend() ? DayStyle{} : styleIt.value();
        const QColor cellBackground = style.background.isValid() ? style.background : baseColor_;
        const QColor cellForeground = style.foreground.isValid() ? style.foreground : textColor_;
        painter->fillRect(rect.adjusted(1, 1, -1, -1), cellBackground);

        if (isGridVisible()) {
            painter->setPen(palette().color(QPalette::Mid));
            painter->drawRect(rect.adjusted(0, 0, -1, -1));
        }

        if (date == selectedDate()) {
            QPen selectionPen(selectionColor_);
            selectionPen.setWidth(2);
            painter->setPen(selectionPen);
            painter->drawRect(rect.adjusted(2, 2, -3, -3));
        }

        QFont cellFont = font();
        cellFont.setBold(style.emphasized || date == QDate::currentDate());
        painter->setFont(cellFont);
        painter->setPen(cellForeground);
        painter->drawText(rect.adjusted(2, 1, -2, -1), Qt::AlignCenter, QString::number(date.day()));
        painter->restore();
    }

private:
    QHash<QDate, DayStyle> dayStyles_;
    QColor baseColor_ = QColor("#ffffff");
    QColor textColor_ = QColor("#2c3e50");
    QColor gridColor_ = QColor("#cfd6de");
    QColor selectionColor_ = QColor("#287fca");
};

namespace {

    constexpr std::array<int, 7> kNavOrder{ 3, 0, 1, 2, 4, 6, 5 };
    constexpr std::array<std::string_view, 7> kPageTitles{
        "Клиенты", "Часы", "Мастера", "Заказы", "Детали на складе", "Журнал действий",
        "Календарь загрузки" };
    constexpr std::array<std::string_view, 7> kNavTitles{
        "Клиенты", "Часы", "Мастера", "Заказы", "Детали", "Журнал", "Календарь загрузки" };
    constexpr std::array<std::string_view, 7> kAddTitles{
        "+ Клиент", "+ Часы", "+ Мастер", "+ Заказ", "+ Деталь", "", "" };
    constexpr int kMaxColumnWidth = 340;
    constexpr double kMasterDailyCapacityHours = 8.0;

    struct CalendarOrderSegment {
        const Order* order = nullptr;
        double hours = 0.0;
        double remainingHours = 0.0;
    };

    struct MasterDayLoad {
        double hours = 0.0;
        std::vector<CalendarOrderSegment> segments;
    };

    struct CalendarSchedule {
        std::map<int, std::map<QDate, MasterDayLoad>> byMaster;
        std::map<int, QDate> projectedCompletion;
        std::map<int, std::vector<int>> waitingForPartsByMaster;
        int waitingOrderCount = 0;
    };

    struct CalendarDaySummary {
        int orderCount = 0;
        int masterCount = 0;
        double totalHours = 0.0;
        bool lateProjection = false;
    };

    CalendarSchedule makeCalendarSchedule(const WorkloadSchedule& workload, const OrderRepo& orders) {
        CalendarSchedule schedule;
        for (const auto& [masterId, days] : workload.byMaster) {
            for (const auto& [dateText, plannedDay] : days) {
                const QDate date = QDate::fromString(QString::fromStdString(dateText), Qt::ISODate);
                if (!date.isValid()) continue;
                MasterDayLoad& dayLoad = schedule.byMaster[masterId][date];
                dayLoad.hours = plannedDay.hours;
                dayLoad.segments.reserve(plannedDay.segments.size());
                for (const PlannedWorkSegment& segment : plannedDay.segments) {
                    const Order& order = orders.findById(segment.orderId);
                    dayLoad.segments.emplace_back(&order, segment.hours, segment.remainingHours);
                }
            }
        }
        for (const auto& [orderId, dateText] : workload.projectedCompletion) {
            const QDate date = QDate::fromString(QString::fromStdString(dateText), Qt::ISODate);
            if (date.isValid()) schedule.projectedCompletion.emplace(orderId, date);
        }
        return schedule;
    }

    QDate planCompletionDate(const CalendarSchedule& schedule) {
        QDate result;
        for (const auto& [orderId, completionDate] : schedule.projectedCompletion) {
            static_cast<void>(orderId);
            if (!result.isValid() || completionDate > result) result = completionDate;
        }
        return result;
    }

    bool hasLateProjection(const CalendarOrderSegment& segment, const CalendarSchedule& schedule) {
        const auto completion = schedule.projectedCompletion.find(segment.order->getId());
        if (segment.order->minimumTechnologyDays() == 0) return false;
        const QDate due = QDate::fromString(QString::fromStdString(segment.order->minimumTechnologyDate()), Qt::ISODate);
        return completion != schedule.projectedCompletion.end() && due.isValid() && completion->second > due;
    }

    CalendarDaySummary summarizeCalendarDay(const CalendarSchedule& schedule, const QDate& date) {
        CalendarDaySummary summary;
        for (const auto& [masterId, masterDays] : schedule.byMaster) {
            static_cast<void>(masterId);
            const auto dayIt = masterDays.find(date);
            if (dayIt == masterDays.end()) continue;
            ++summary.masterCount;
            summary.totalHours += dayIt->second.hours;
            summary.orderCount += static_cast<int>(dayIt->second.segments.size());
            for (const CalendarOrderSegment& segment : dayIt->second.segments)
                summary.lateProjection = summary.lateProjection || hasLateProjection(segment, schedule);
        }
        return summary;
    }

    MonthOnlyCalendar::DayStyle baseCalendarDayStyle(const QDate& date, bool darkTheme) {
        const std::string isoDate = date.toString(Qt::ISODate).toStdString();
        const QString holidayName = QString::fromStdString(dates::holidayName(isoDate));
        const QString nonWorkingName = QString::fromStdString(dates::nonWorkingDayName(isoDate));
        const QString transferName = QString::fromStdString(dates::workingDayTransferName(isoDate));

        MonthOnlyCalendar::DayStyle style;
        if (!holidayName.isEmpty()) {
            style.background = darkTheme ? QColor("#55343d") : QColor("#ffe5e8");
            style.foreground = darkTheme ? QColor("#ffabb5") : QColor("#a3293a");
            style.emphasized = true;
            style.tooltip = holidayName;
        } else if (!dates::isWorkingDay(isoDate)) {
            style.background = darkTheme ? QColor("#292f39") : QColor("#e9edf2");
            style.foreground = darkTheme ? QColor("#aab2bd") : QColor("#687384");
            style.tooltip = nonWorkingName.isEmpty() ? QStringLiteral("Выходной день") : nonWorkingName;
        } else if (!transferName.isEmpty()) {
            style.background = darkTheme ? QColor("#244d38") : QColor("#e0f2e6");
            style.foreground = darkTheme ? QColor("#9bd5ad") : QColor("#287744");
            style.emphasized = true;
            style.tooltip = transferName;
        }
        return style;
    }

    QColor scheduledDayBackground(bool lateProjection, bool darkTheme) {
        if (lateProjection && darkTheme) return QColor("#843d38");
        if (lateProjection) return QColor("#c94d43");
        if (darkTheme) return QColor("#176b9b");
        return QColor("#1686c4");
    }

    void applyScheduledDayStyle(MonthOnlyCalendar::DayStyle& style,
        const CalendarDaySummary& summary, bool darkTheme) {
        if (summary.orderCount == 0) return;
        style.background = scheduledDayBackground(summary.lateProjection, darkTheme);
        style.foreground = QColor("#ffffff");
        style.emphasized = true;
        style.tooltip = QString("Запланировано: %1 ч суммарно · занято мастеров: %2 · заказов: %3%4")
            .arg(summary.totalHours, 0, 'f', 1).arg(summary.masterCount).arg(summary.orderCount)
            .arg(summary.lateProjection
                ? QStringLiteral(" · есть перенос за плановый дедлайн") : QString{});
    }

    MonthOnlyCalendar::DayStyle calendarDayStyle(const CalendarSchedule& schedule,
        const QDate& date, bool darkTheme) {
        const CalendarDaySummary summary = summarizeCalendarDay(schedule, date);
        MonthOnlyCalendar::DayStyle style = baseCalendarDayStyle(date, darkTheme);
        applyScheduledDayStyle(style, summary, darkTheme);
        return style;
    }

    QHash<QDate, MonthOnlyCalendar::DayStyle> buildCalendarDayStyles(
        const CalendarSchedule& schedule, const QDate& firstDay, const QDate& lastDay, bool darkTheme) {
        QHash<QDate, MonthOnlyCalendar::DayStyle> styles;
        for (QDate date = firstDay; date <= lastDay; date = date.addDays(1))
            styles.insert(date, calendarDayStyle(schedule, date, darkTheme));
        return styles;
    }

    const MasterDayLoad* findMasterDayLoad(const CalendarSchedule& schedule, int masterId, const QDate& date) {
        const auto masterIt = schedule.byMaster.find(masterId);
        if (masterIt == schedule.byMaster.end()) return nullptr;
        const auto dayIt = masterIt->second.find(date);
        return dayIt == masterIt->second.end() ? nullptr : &dayIt->second;
    }

    QString formatCalendarOrderLine(const CalendarOrderSegment& segment, const CalendarSchedule&) {
        const Order& order = *segment.order;
        const QString watch = order.getWatch()
            ? QString::fromStdString(order.getWatch()->getBrand() + " " + order.getWatch()->getModel())
            : QStringLiteral("часы не указаны");
        return QString("№%1 · %2 · %3 ч")
            .arg(order.getId())
            .arg(watch)
            .arg(segment.hours, 0, 'f', 1);
    }

    QString selectedDayFallback(const QDate& selectedDate) {
        const std::string isoDate = selectedDate.toString(Qt::ISODate).toStdString();
        if (const QString holiday = QString::fromStdString(dates::nonWorkingDayName(isoDate));
            !holiday.isEmpty()) {
            return QStringLiteral("Нерабочий день: ") + holiday;
        }
        if (!dates::isWorkingDay(isoDate)) return QStringLiteral("Выходной день");
        if (const std::string transfer = dates::workingDayTransferName(isoDate); !transfer.empty())
            return QString::fromStdString(transfer);
        return QStringLiteral("Свободен");
    }

    QString masterOrderDetails(const MasterDayLoad* dayLoad, int masterId,
        const QDate& selectedDate, const CalendarSchedule& schedule) {
        QStringList lines;
        if (dayLoad) {
            for (const CalendarOrderSegment& segment : dayLoad->segments)
                lines << formatCalendarOrderLine(segment, schedule);
        }
        if (const auto waitingIt = schedule.waitingForPartsByMaster.find(masterId);
            waitingIt != schedule.waitingForPartsByMaster.end() && !waitingIt->second.empty()) {
            QStringList orderIds;
            for (const int orderId : waitingIt->second) orderIds << QString::number(orderId);
            lines << QStringLiteral("Приостановлены из-за деталей: №") + orderIds.join(QStringLiteral(", №"));
        }
        return lines.isEmpty() ? selectedDayFallback(selectedDate) : lines.join("\n");
    }

    void populateMasterWorkloadTable(QTableWidget& table, const MasterRepo& masters,
        const CalendarSchedule& schedule, const QDate& selectedDate) {
        table.setRowCount(static_cast<int>(masters.size()));
        int row = 0;
        for (const Master& master : masters) {
            const MasterDayLoad* dayLoad = findMasterDayLoad(schedule, master.getId(), selectedDate);
            const int count = dayLoad ? static_cast<int>(dayLoad->segments.size()) : 0;
            const QString name = QString::fromStdString(master.getLastName() + " " + master.getFirstName());
            auto nameItem = std::make_unique<QTableWidgetItem>(name);
            auto hoursItem = std::make_unique<QTableWidgetItem>(dayLoad
                ? QString("%1 / %2 ч").arg(dayLoad->hours, 0, 'f', 1).arg(kMasterDailyCapacityHours, 0, 'f', 0)
                : QString("0 / %1 ч").arg(kMasterDailyCapacityHours, 0, 'f', 0));
            hoursItem->setTextAlignment(Qt::AlignCenter);
            auto countItem = std::make_unique<QTableWidgetItem>(QString::number(count));
            countItem->setTextAlignment(Qt::AlignCenter);
            const QString details = masterOrderDetails(dayLoad, master.getId(), selectedDate, schedule);
            auto ordersItem = std::make_unique<QTableWidgetItem>(details);
            ordersItem->setToolTip(details);
            ordersItem->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            table.setItem(row, 0, nameItem.release());
            table.setItem(row, 1, hoursItem.release());
            table.setItem(row, 2, countItem.release());
            table.setItem(row, 3, ordersItem.release());
            ++row;
        }
    }

    QString toQString(std::string_view sv) {
        return QString::fromUtf8(sv.data(), static_cast<qsizetype>(sv.size()));
    }

    bool loadDarkThemeSetting() {
        return QSettings("WatchWorkshop", "WatchWorkshop").value("darkTheme", false).toBool();
    }

    template <typename F>
    void runGuarded(QWidget* parent, Workshop* workshop, F&& action) {
        try {
            action();
        }
        catch (const AccessDeniedException& e) {
            if (workshop) {
                const auto& actor = workshop->getActor();
                workshop->recordAuditEvent(actor.login, actor.role,
                    "Запрещённое действие", e.what());
            }
            QMessageBox::warning(parent, "Ошибка", QString::fromUtf8(e.what()));
        }
        catch (const FileCorruptedException& e) {
            if (workshop) {
                const auto& actor = workshop->getActor();
                workshop->recordAuditEvent(actor.login, actor.role,
                    "Ошибка сохранения", e.what());
            }
            QMessageBox::warning(parent, "Ошибка", QString::fromUtf8(e.what()));
        }
        catch (const WorkshopException& e) {
            QMessageBox::warning(parent, "Ошибка", QString::fromUtf8(e.what()));
        }
    }

}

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
    models.order = new OrderTableModel(workshop->orders, *workshop, this);
    models.part = new PartTableModel(workshop->parts, *workshop, this);
    models.log = new LogTableModel(workshop->actionLog, this);

    buildUi();
    createMenus();
    createShortcuts();
    for (int i = 0; i < 6; ++i) fitColumns(static_cast<Tab>(i));

    if (allowed(Staff)) {
        const QString path = QString::fromStdString(workshop->persistence().getDataDir());
        statusBar()->showMessage("Данные сохраняются в папку: " + QDir::toNativeSeparators(path));
    }

    session.lastDate = QString::fromStdString(dates::today());
    ui.timer = new QTimer(this);
    connect(ui.timer, &QTimer::timeout, this, [this] {
        const QString today = QString::fromStdString(dates::today());
        if (today != session.lastDate) {
            session.lastDate = today;
            refreshTab(OrdersTab);
            refreshMasterCalendar();
        }
        });
    ui.timer->start(60 * 1000);

    if (session.role == Role::Master && session.masterId != 0) {
        const auto notifications = workshop->partReservations().takeNotifications(session.masterId);
        if (!notifications.empty()) {
            QString message;
            for (const std::string& notification : notifications)
                message += QString::fromStdString(notification) + "\n\n";
            QMessageBox::information(this, "Уведомления по деталям", message.trimmed());
        }
    }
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
    for (int i = 0; i < 7; ++i) {
        const auto tab = static_cast<Tab>(kNavOrder[i]);
        const bool visible = (tab == LogTab && session.role == Admin) ||
            (tab == CalendarTab && session.role != Guest) ||
            (tab != LogTab && tab != CalendarTab &&
                (session.role == Reception || session.role == Admin ||
                    tab == OrdersTab || tab == WatchesTab || tab == PartsTab));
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
    ui.pages->addWidget(buildMasterCalendar(ui.pages));
    content->setLayout(contentLayout.release());

    root->addWidget(sidebar.release());
    root->addWidget(content.release(), 1);
    central->setLayout(root.release());
    setCentralWidget(central.release());

    connect(ui.searchEdit, &QLineEdit::textChanged, this,
        [this](const QString& text) {
            if (currentTab() < CalendarTab) ui.proxies[currentTab()]->setFilterFixedString(text);
        });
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
        [this, tab](int column) {
            if (tab == LogTab) {
                models.log->toggleSort(column);
                dialogController.updateLogPagination();
            } else {
                ui.proxies[tab]->toggleColumn(column);
            }
        });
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
    if (tab == LogTab) {
        auto page = std::make_unique<QWidget>(ui.pages);
        auto pageLayout = std::make_unique<QVBoxLayout>();
        pageLayout->setContentsMargins(0, 0, 0, 0);
        pageLayout->addWidget(view.get(), 1);

        auto pagination = std::make_unique<QHBoxLayout>();
        ui.logPreviousButton = new QPushButton("‹ Назад", page.get());
        ui.logPageLabel = new QLabel(page.get());
        ui.logPageLabel->setAlignment(Qt::AlignCenter);
        ui.logNextButton = new QPushButton("Вперёд ›", page.get());
        pagination->addStretch();
        pagination->addWidget(ui.logPreviousButton);
        pagination->addWidget(ui.logPageLabel);
        pagination->addWidget(ui.logNextButton);
        pagination->addStretch();
        pageLayout->addLayout(pagination.release());
        page->setLayout(pageLayout.release());
        ui.pages->addWidget(page.release());

        connect(ui.logPreviousButton, &QPushButton::clicked, this, [this] {
            models.log->setPage(models.log->page() - 1);
            dialogController.updateLogPagination();
        });
        connect(ui.logNextButton, &QPushButton::clicked, this, [this] {
            models.log->setPage(models.log->page() + 1);
            dialogController.updateLogPagination();
        });
        dialogController.updateLogPagination();
    }
    else {
        ui.pages->addWidget(view.get());
    }
    return view.release();
}

void MainWindow::fitColumns(Tab tab) {
    if (tab >= CalendarTab || session.userSized[tab]) return;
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
    ui.searchEdit->setVisible(tab != CalendarTab);
    ui.titleLabel->setText(toQString(kPageTitles[tab]));
    ui.cardsBar->setVisible(tab == OrdersTab);

    int perm = FrontDesk;
    if (tab == LogTab || tab == CalendarTab) perm = 0;
    else if (tab == MastersTab) perm = AdminOnly;
    ui.addButton->setText(toQString(kAddTitles[tab]));
    ui.addButton->setVisible(tab < CalendarTab && allowed(perm));
    ui.takeButton->setVisible(tab == OrdersTab && session.role == Role::Master);
    if (tab == CalendarTab) refreshMasterCalendar();
    if (tab == LogTab) {
        models.log->refresh();
        dialogController.updateLogPagination();
    }
}

void MainWindow::updateSummary() {
    using enum OrderStatus;
    int total = 0;
    int working = 0;
    int overdue = 0;
    int ready = 0;
    const std::string today = dates::today();
    const WorkloadSchedule schedule = workshop->workloadSchedule(today);
    for (const Order& o : workshop->orders) {
        ++total;
        if (o.getStatus() == Diagnostics || o.getStatus() == InProgress) ++working;
        if (o.getStatus() == Ready) ++ready;
        if (o.getStatus() < Ready && o.getMaster()) {
            const auto planned = schedule.projectedCompletion.find(o.getId());
            if (planned != schedule.projectedCompletion.end() &&
                dates::daysBetween(today, planned->second) < 0) ++overdue;
        }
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
            runGuarded(this, workshop, [this] {
                workshop->persistence().saveAll(*workshop);
                statusBar()->showMessage("Данные сохранены", 3000);
                });
            });
    }
    addAction(file.get(), "Открыть папку с данными", [this] { onSessionAction(2); }, Staff);
    addAction(file.get(), "Сменить пароль…", [this] { dialogController.onAccountAction(2); }, Staff);
    file->addSeparator();
    addAction(file.get(), "Сменить тему (светлая / тёмная)", [this] { onSessionAction(1); }, Everyone, QKeySequence("Ctrl+D"));
    addAction(file.get(), "Сменить пользователя", [this] { onSessionAction(0); }, Everyone, QKeySequence("Ctrl+L"));
    QAction* quit = file->addAction("Выход");
    quit->setShortcut(QKeySequence("Ctrl+Q"));
    connect(quit, &QAction::triggered, this, &QWidget::close);
    if (!file->isEmpty()) menuBar()->addMenu(file.release());

    auto staff = std::make_unique<QMenu>("Сотрудники", this);
    addAction(staff.get(), "Создать учётную запись…", [this] { dialogController.onAccountAction(0); }, AdminOnly);
    addAction(staff.get(), "Удалить учётную запись…", [this] { dialogController.onAccountAction(1); }, AdminOnly);
    if (!staff->isEmpty()) menuBar()->addMenu(staff.release());

    auto dictionaries = std::make_unique<QMenu>("Справочники", this);
    addAction(dictionaries.get(), "Каталог услуг…", [this] { dialogController.manageServiceCatalog(); }, AdminOnly);
    if (!dictionaries->isEmpty()) menuBar()->addMenu(dictionaries.release());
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
    for (int i = 0; i < 7; ++i) {
        const auto tab = static_cast<Tab>(kNavOrder[i]);
        bind(QKeySequence(QString("Ctrl+%1").arg(i + 1)), [this, tab] {
            if (!ui.navButtons[tab]->isVisible()) return;
            ui.navButtons[tab]->setChecked(true);
            setPage(tab);
            });
    }
}

QWidget* MainWindow::buildMasterCalendar(QWidget* parent) {
    auto page = std::make_unique<QWidget>(parent);
    auto root = std::make_unique<QHBoxLayout>();

    ui.masterCalendar = new MonthOnlyCalendar(page.get());
    ui.masterCalendar->setGridVisible(true);
    ui.masterCalendar->setFirstDayOfWeek(Qt::Monday);
    ui.masterCalendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
    ui.masterCalendar->setNavigationBarVisible(true);
    ui.masterCalendar->setMinimumWidth(360);
    ui.masterCalendar->setLocale(QLocale(QLocale::Russian));
    root->addWidget(ui.masterCalendar, 1);

    auto* rightPanel = new QWidget(page.get());
    auto rightLayout = std::make_unique<QVBoxLayout>();
    ui.masterCalendarCaption = new QLabel(rightPanel);
    ui.masterCalendarCaption->setObjectName("pageTitle");
    ui.masterCalendarCaption->setWordWrap(true);
    rightLayout->addWidget(ui.masterCalendarCaption);

    ui.masterWorkloadTable = new QTableWidget(rightPanel);
    ui.masterWorkloadTable->setColumnCount(4);
    ui.masterWorkloadTable->setHorizontalHeaderLabels({ "Мастер", "Часы", "Заказов за день", "Заказы" });
    ui.masterWorkloadTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui.masterWorkloadTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui.masterWorkloadTable->setSelectionMode(QAbstractItemView::SingleSelection);
    ui.masterWorkloadTable->setAlternatingRowColors(true);
    ui.masterWorkloadTable->setWordWrap(true);
    ui.masterWorkloadTable->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    ui.masterWorkloadTable->verticalHeader()->hide();
    ui.masterWorkloadTable->verticalHeader()->setMinimumSectionSize(40);
    ui.masterWorkloadTable->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    ui.masterWorkloadTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    ui.masterWorkloadTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    ui.masterWorkloadTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    ui.masterWorkloadTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    rightLayout->addWidget(ui.masterWorkloadTable, 1);

    rightPanel->setLayout(rightLayout.release());
    root->addWidget(rightPanel, 2);
    page->setLayout(root.release());

    connect(ui.masterCalendar, &QCalendarWidget::selectionChanged,
        this, &MainWindow::refreshMasterCalendar);
    connect(ui.masterCalendar, &QCalendarWidget::currentPageChanged,
        this, [this](int year, int month) {
            const QDate selected = ui.masterCalendar->selectedDate();
            if (selected.year() != year || selected.month() != month)
                ui.masterCalendar->setSelectedDate(QDate(year, month, 1));
            else
                refreshMasterCalendar();
        });
    return page.release();
}

void MainWindow::refreshMasterCalendar() {
    if (!ui.masterCalendar || !ui.masterWorkloadTable || !ui.masterCalendarCaption) return;

    const QDate today = QDate::fromString(QString::fromStdString(dates::today()), Qt::ISODate);
    const QDate selectedDate = ui.masterCalendar->selectedDate();
    const QString selectedIso = selectedDate.toString(Qt::ISODate);
    const QString holiday = QString::fromStdString(dates::nonWorkingDayName(selectedIso.toStdString()));
    const std::string todayText = today.toString(Qt::ISODate).toStdString();
    CalendarSchedule schedule = makeCalendarSchedule(workshop->workloadSchedule(todayText), workshop->orders);
    for (const Order& order : workshop->orders) {
        if (!order.getMaster() || order.getStatus() >= OrderStatus::Ready ||
            !workshop->isWaitingForParts(order.getId())) continue;
        schedule.waitingForPartsByMaster[order.getMaster()->getId()].emplace_back(order.getId());
        ++schedule.waitingOrderCount;
    }
    const QDate completionDate = planCompletionDate(schedule);
    QString completionLabel;
    if (completionDate.isValid()) {
        completionLabel = QLocale(QLocale::Russian).toString(completionDate, "d MMMM yyyy");
    } else if (schedule.waitingOrderCount > 0) {
        completionLabel = QStringLiteral("нет заказов, доступных для планирования");
    } else {
        completionLabel = QStringLiteral("нет активных заказов с назначенным мастером");
    }
    const QString selectedDateLabel =
        QLocale(QLocale::Russian).toString(selectedDate, "d MMMM yyyy");
    const QString dayNote = holiday.isEmpty() ? QString{} : " · " + holiday;
    const QString completionNote = completionDate.isValid()
        ? "\nВсе запланированные заказы будут готовы: " + completionLabel
        : "\n" + completionLabel;
    const QString waitingNote = schedule.waitingOrderCount > 0
        ? QString("\nОжидают поступления или резервирования деталей: %1 заказ(ов). Прогноз будет пересчитан после выделения комплектующих.")
            .arg(schedule.waitingOrderCount)
        : QString{};
    ui.masterCalendarCaption->setText(selectedDateLabel + dayNote + completionNote + waitingNote);

    const QDate firstDay(ui.masterCalendar->yearShown(), ui.masterCalendar->monthShown(), 1);
    const QDate lastDay = firstDay.addMonths(1).addDays(-1);
    ui.masterCalendar->setDayStyles(
        buildCalendarDayStyles(schedule, firstDay, lastDay, session.darkTheme), session.darkTheme);
    populateMasterWorkloadTable(*ui.masterWorkloadTable, workshop->masters, schedule, selectedDate);
}
void MainWindow::closeEvent(QCloseEvent* event) {
    if (session.role == Role::Guest) {
        event->accept();
        return;
    }

    QMessageBox prompt(this);
    prompt.setIcon(QMessageBox::Question);
    prompt.setWindowTitle("Сохранение изменений");
    prompt.setText("Сохранить изменения перед выходом?");
    prompt.setStandardButtons(QMessageBox::NoButton);
    QPushButton* saveButton = prompt.addButton("Сохранить", QMessageBox::AcceptRole);
    const QPushButton* discardButton = prompt.addButton("Не сохранять", QMessageBox::DestructiveRole);
    QPushButton* cancelButton = prompt.addButton("Отмена", QMessageBox::RejectRole);
    prompt.setDefaultButton(saveButton);
    prompt.setEscapeButton(cancelButton);
    prompt.exec();

    if (prompt.clickedButton() == saveButton) {
        try {
            workshop->persistence().saveAll(*workshop);
            event->accept();
        } catch (const FileCorruptedException& error) {
            const auto& actor = workshop->getActor();
            workshop->recordAuditEvent(actor.login, actor.role,
                "Ошибка сохранения", error.what());
            QMessageBox::critical(this, "Ошибка сохранения",
                QString("Не удалось сохранить данные. Приложение останется открытым.\n\n%1")
                    .arg(QString::fromUtf8(error.what())));
            session.relogin = false;
            event->ignore();
        }
        return;
    }

    if (prompt.clickedButton() == discardButton) {
        if (session.relogin) {
            try {
                workshop->persistence().loadAll(*workshop);
            } catch (const FileCorruptedException& error) {
                const auto& actor = workshop->getActor();
                workshop->recordAuditEvent(actor.login, actor.role,
                    "Ошибка загрузки", error.what());
                QMessageBox::critical(this, "Ошибка отмены изменений",
                    QString("Не удалось повторно загрузить сохранённые данные.\n\n%1")
                        .arg(QString::fromUtf8(error.what())));
                session.relogin = false;
                event->ignore();
                return;
            }
        }
        event->accept();
        return;
    }

    session.relogin = false;
    event->ignore();
}

void MainWindow::refreshTab(Tab tab) {
    if (tab == CalendarTab) {
        refreshMasterCalendar();
        return;
    }
    switch (tab) {
    case ClientsTab: models.client->refresh(); break;
    case WatchesTab: models.watch->refresh(); break;
    case MastersTab: models.master->refresh(); models.part->refresh(); break;
    case OrdersTab:  models.order->refresh(); models.part->refresh(); updateSummary(); break;
    case PartsTab:
        models.part->refresh();
        models.order->refresh();
        updateSummary();
        break;
    case LogTab:     models.log->refresh(); dialogController.updateLogPagination(); break;
    case CalendarTab: break;
    }
    fitColumns(tab);
    if (tab != LogTab) {
        models.log->refresh();
        dialogController.updateLogPagination();
    }
    if (tab == OrdersTab || tab == MastersTab || tab == PartsTab) refreshMasterCalendar();
}

void MainWindow::refreshAll() {
    for (int i = 0; i < 6; ++i) refreshTab(static_cast<Tab>(i));
    refreshMasterCalendar();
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
