#pragma once
#include <functional>
#include <QMenu>
#include <QString>

#include "DialogTypes.h"
#include "MainWindow.h"

class ContextMenuBuilder {
public:
    ContextMenuBuilder(MainWindow* win, QMenu* menu);

    void buildForTab(MainWindow::Tab tab, bool hasRow, int id, int column);

private:
    struct OrderMenuContext {
        const Order* order;
        int id;
        bool hasRow;
        bool owns;
        bool statusDone = false;
        bool masterDone = false;
        bool serviceDone = false;
        bool partDone = false;
    };

    void add(const QString& title, int who, const std::function<void()>& action) const;
    void separator() const;
    void addChoiceSubmenu(const QString& title, const QString& emptyText,
        const Choices& choices, const std::function<void(int)>& onSelect) const;

    void buildClientsMenu(bool hasRow, int id) const;
    void buildWatchesMenu(bool hasRow, int id) const;
    void buildMastersMenu(bool hasRow, int id) const;
    void buildPartsMenu(bool hasRow, int id) const;
    void buildOrdersMenu(bool hasRow, int id, int column);

    void addOrderTakeAction(const OrderMenuContext& ctx) const;
    void addOrderStatusMenu(OrderMenuContext& ctx) const;
    void addOrderMasterMenu(OrderMenuContext& ctx) const;
    void addOrderServiceMenu(OrderMenuContext& ctx) const;
    void addOrderPartMenu(OrderMenuContext& ctx) const;

    MainWindow* win;
    QMenu* menu;
};
