#pragma once
#include <array>
#include <functional>
#include <QKeySequence>
#include <QList>
#include <QMainWindow>
#include <QMenu>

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

class MainWindow : public QMainWindow {
public:
    MainWindow(Workshop* workshop, Role role, int accountId, const QString& userName, int masterId,
        QWidget* parent = nullptr);
    bool wantsRelogin() const { return session.relogin; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    struct ContextMenuHelper {
        MainWindow* win;
        QMenu* menu;

        void add(const QString& title, int who, const std::function<void()>& action) const {
            if (!win->allowed(who)) return;
            const auto* a = menu->addAction(title);
            QObject::connect(a, &QAction::triggered, win, [action] { action(); });
        }

        void separator() const {
            if (!menu->isEmpty() && !menu->actions().last()->isSeparator()) {
                menu->addSeparator();
            }
        }

        void addChoiceSubmenu(const QString& title, const QString& emptyText,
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
    };

    struct OrderMenuContext {
        const ContextMenuHelper& m;
        const Order* order;
        int id;
        bool hasRow;
        bool owns;
        bool statusDone = false;
        bool masterDone = false;
        bool serviceDone = false;
        bool partDone = false;
    };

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

    void buildClientsMenu(const ContextMenuHelper& m, bool hasRow, int id);
    void buildWatchesMenu(const ContextMenuHelper& m, bool hasRow, int id);
    void buildMastersMenu(const ContextMenuHelper& m, bool hasRow, int id);
    void buildPartsMenu(const ContextMenuHelper& m, bool hasRow, int id);
    void buildOrdersMenu(const ContextMenuHelper& m, bool hasRow, int id, int column);

    void addOrderTakeAction(const OrderMenuContext& ctx) const;
    void addOrderStatusMenu(OrderMenuContext& ctx);
    void addOrderMasterMenu(OrderMenuContext& ctx);
    void addOrderServiceMenu(OrderMenuContext& ctx);
    void addOrderPartMenu(OrderMenuContext& ctx);

    void onAddClient();
    void onAddWatch();
    void onAddMaster();
    void onAddPart();
    void onAddCurrent();
    void onEdit();
    void editEntity(Tab tab);
    void onDelete();
    void onCreateOrder();
    void onTakeOrder();
    void onAssignMaster();
    void onAddService();
    void onRemoveService();
    void onAddUsedPart();
    void onRemoveUsedPart();
    void onChangeStatus();
    void onRestockPart();
    void onWriteOffPart();
    void onCreateAccount();
    void onRemoveAccount();
    void onChangePassword();
    void onSwitchUser();
    void onToggleTheme();
    void onOpenDataFolder() const;
    void showError(const WorkshopException& e);

    void addWatchFor(int clientId);
    void createOrderFor(int clientId, int watchId);
    void applyStatus(int orderId, OrderStatus status);
    void applyMaster(int orderId, int masterId);
    void applyUsedPart(int orderId, int partId);
    void showContextMenu(Tab tab, const QPoint& pos);
    void showDetails(Tab tab);
    QString orderDetails(int orderId) const;
    QString watchDetails(int watchId) const;

    void buildUi();
    void createMenus();
    void createShortcuts();
    void setPage(Tab tab);
    void updateAddButton();
    void updateSummary();
    bool pageVisible(Tab tab) const;
    int addPermission(Tab tab) const;
    QWidget* makeCard(const QString& tone, const QString& caption, QLabel*& valueLabel);
    QTableView* addTable(QAbstractItemModel* model, Tab tab);
    void fitColumns(Tab tab);

    bool allowed(int who) const;
    bool ownsOrder(int orderId) const;
    QMenu* newMenu(const QString& title);
    void addMenuAction(QMenu* menu, const QString& title, const std::function<void()>& actionSlot,
        int who, const QKeySequence& shortcut = QKeySequence()) const;
    void attach(QMenu* menu) const;
    int selectedId(Tab tab) const;
    Tab currentTab() const;
    bool pick(const QString& title, const Choices& choices, int& id);
    Choices clientChoices() const;
    Choices watchChoices(bool freeOnly = false) const;
    Choices masterChoices() const;
    Choices partChoices() const;
    Choices orderChoices(bool ownOnly = false) const;
    Choices accountChoices() const;
    void refreshTab(Tab tab);
    void refreshAll();

    template <typename F>
    void guarded(F&& action);

    Workshop* workshop;
    SessionData session;
    UiData ui;
    ModelData models;
};