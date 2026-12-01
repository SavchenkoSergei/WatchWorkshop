#pragma once
#include <array>
#include <functional>
#include <QKeySequence>
#include <QList>
#include <QMainWindow>
#include <QMenu>
#include <QStackedWidget>

#include "Account.h"
#include "DialogTypes.h"
#include "Exceptions.h"
#include "OrderStatus.h"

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
class LogTableModel;
class SortProxy;
class Workshop;
class Order;
class ContextMenuBuilder;

class MainWindow : public QMainWindow {
public:
    MainWindow(Workshop* workshop, Role role, int accountId, const QString& userName, int masterId,
        QWidget* parent = nullptr);
    bool wantsRelogin() const { return session.relogin; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    friend class ContextMenuBuilder;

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
        std::array<QPushButton*, 6> navButtons{};
        QTimer* timer = nullptr;
        std::array<SortProxy*, 6> proxies{};
        std::array<QTableView*, 6> tables{};
    };

    struct ModelData {
        ClientTableModel* client = nullptr;
        WatchTableModel* watch = nullptr;
        OrderTableModel* order = nullptr;
        PartTableModel* part = nullptr;
        MasterTableModel* master = nullptr;
        LogTableModel* log = nullptr;
    };

    enum Tab { ClientsTab = 0, WatchesTab, MastersTab, OrdersTab, PartsTab, LogTab };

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

    bool allowed(int who) const;
    bool ownsOrder(int orderId) const;
    int selectedId(Tab tab) const;
    Tab currentTab() const { return static_cast<Tab>(ui.pages->currentIndex()); }
    bool pick(const QString& title, const Choices& choices, int& id);
    Choices choicesFor(Tab tab, bool filterFlag = false) const;

    void refreshTab(Tab tab);
    void refreshAll();
    void showDetails(Tab tab);
    QString detailsHtml(Tab tab, int id) const;
    void showContextMenu(Tab tab, const QPoint& pos);

    void createAccountDialog();
    void removeAccountDialog();
    void changePasswordDialog();
    int watchOwnerId(int watchId) const;
    const Order* orderForMenu(int orderId) const;
    void addWatchFor(int clientId);
    void createOrderFor(int clientId, int watchId);
    void applyOrderAction(int mode, int orderId, int value);

    void editRecordForTab(Tab tab);
    void addRecordForTab(Tab tab);
    void onAddCurrent();
    void onEdit();
    void onDelete();
    void onTakeOrder();
    void onChangeStatus();
    void onPartStock(bool writeOff);
    void onOrderItem(int kind, bool remove);
    void onAccountAction(int mode);
    void onSessionAction(int mode);
    void addServiceToOrder(int orderId);
    void removeServiceFromOrder(int orderId);
    void addPartToOrder(int orderId);
    void removePartFromOrder(int orderId);
    Choices watchChoices(bool onlyWithoutActiveOrder) const;
    Choices orderChoices(bool onlyOwnOrders) const;

    Workshop* workshop;
    SessionData session;
    UiData ui;
    ModelData models;
};