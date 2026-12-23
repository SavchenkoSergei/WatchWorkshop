#pragma once
#include <array>
#include <QKeySequence>
#include <QList>
#include <QMainWindow>
#include <QMenu>
#include <QStackedWidget>

#include "Account.h"
#include "DialogTypes.h"
#include "Exceptions.h"
#include "OrderStatus.h"
#include "MainWindowDialogs.h"

class QAbstractItemModel;
class ClientTableModel;
class WatchTableModel;
class MasterTableModel;
class OrderTableModel;
class PartTableModel;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTableView;
class QTimer;
class QCalendarWidget;
class MonthOnlyCalendar;
class QTableWidget;
class LogTableModel;
class SortProxy;
class Workshop;
class Order;
class ContextMenuBuilder;

namespace gui_detail {

void showGuardedException(QWidget* parent, Workshop* workshop,
    const WorkshopException& error, const char* auditAction);

template <typename F>
void runGuarded(QWidget* parent, Workshop* workshop, F&& action) {
    try {
        action();
    }
    catch (const AccessDeniedException& e) {
        showGuardedException(parent, workshop, e, "Запрещённое действие");
    }
    catch (const FileCorruptedException& e) {
        showGuardedException(parent, workshop, e, "Ошибка сохранения");
    }
    catch (const WorkshopException& e) {
        showGuardedException(parent, workshop, e, nullptr);
    }
}

} // namespace gui_detail

class MainWindow : public QMainWindow {
public:
    MainWindow(Workshop* workshop, Role role, int accountId, const QString& userName, int masterId,
        QWidget* parent = nullptr);
    bool wantsRelogin() const { return session.relogin; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    friend class ContextMenuBuilder;
    friend class MainWindowDialogs;

    struct SessionData {
        Role role;
        int accountId;
        QString userName;
        int masterId;
        bool relogin = false;
        bool darkTheme = false;
        bool autoResizing = false;
        std::array<bool, 6> userSized{ false, false, false, false, false, false };
        QString lastDate;
    };

    struct UiData {
        QStackedWidget* pages = nullptr;
        QLabel* titleLabel = nullptr;
        QLineEdit* searchEdit = nullptr;
        QPushButton* addButton = nullptr;
        QPushButton* takeButton = nullptr;
        QWidget* cardsBar = nullptr;
        std::array<QLabel*, 4> cardValues{};
        std::array<QPushButton*, 7> navButtons{};
        QTimer* timer = nullptr;
        std::array<SortProxy*, 6> proxies{};
        std::array<QTableView*, 6> tables{};
        QPushButton* logPreviousButton = nullptr;
        QPushButton* logNextButton = nullptr;
        QLabel* logPageLabel = nullptr;
        MonthOnlyCalendar* masterCalendar = nullptr;
        QTableWidget* masterWorkloadTable = nullptr;
        QLabel* masterCalendarCaption = nullptr;
    };

    struct ModelData {
        ClientTableModel* client = nullptr;
        WatchTableModel* watch = nullptr;
        OrderTableModel* order = nullptr;
        PartTableModel* part = nullptr;
        MasterTableModel* master = nullptr;
        LogTableModel* log = nullptr;
    };

    enum Tab { ClientsTab = 0, WatchesTab, MastersTab, OrdersTab, PartsTab, LogTab, CalendarTab };

    enum Who { ForGuest = 1, ForMaster = 2, ForReception = 4, ForAdmin = 8 };
    static constexpr int Everyone = ForGuest | ForMaster | ForReception | ForAdmin;
    static constexpr int Staff = ForMaster | ForReception | ForAdmin;
    static constexpr int FrontDesk = ForReception | ForAdmin;
    static constexpr int WorkshopStaff = ForMaster | ForAdmin;
    static constexpr int AdminOnly = ForAdmin;

    void buildUi();
    void createMenus();
    void createShortcuts();
    void setPage(Tab tab);
    void updateSummary();
    QWidget* makeCard(const QString& tone, const QString& caption, QLabel*& valueLabel);
    QTableView* addTable(QAbstractItemModel* model, Tab tab);
    void fitColumns(Tab tab);
    QWidget* buildMasterCalendar(QWidget* parent);
    void refreshMasterCalendar();

    bool allowed(int who) const;
    int selectedId(Tab tab) const;
    Tab currentTab() const { return static_cast<Tab>(ui.pages->currentIndex()); }
    bool pick(const QString& title, const Choices& choices, int& id);
    Choices choicesFor(Tab tab, bool filterFlag = false) const;

    void refreshTab(Tab tab);
    void refreshAll();
    void showContextMenu(Tab tab, const QPoint& pos);

    int watchOwnerId(int watchId) const;
    const Order* orderForMenu(int orderId) const;
    void addWatchFor(int clientId);
    void createOrderFor(int clientId, int watchId);
    void applyOrderAction(int mode, int orderId, int value);

    void onAddCurrent();
    void onEdit();
    void onDelete();
    void onTakeOrder();
    void onChangeStatus();
    void onPartStock(bool writeOff);
    void onOrderItem(int kind, bool remove);
    void onSessionAction(int mode);

    Workshop* workshop;
    SessionData session;
    UiData ui;
    ModelData models;
    MainWindowDialogs dialogController;
};
