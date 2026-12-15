#include "MainWindowDialogs.h"
#include "MainWindow.h"

#include <algorithm>
#include <functional>
#include <ranges>
#include <utility>

#include <QDesktopServices>
#include <QDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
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
#include "LogTableModel.h"
#include "OrderDialog.h"
#include "PartDialog.h"
#include "Style.h"
#include "ServiceCatalog.h"
#include "Watch.h"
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


class ServiceCatalogDialog final : public QDialog {
public:
    explicit ServiceCatalogDialog(QWidget* parent = nullptr)
        : QDialog(parent), templates_(ServiceCatalog::all()) {
        setWindowTitle("Каталог типов услуг");
        setMinimumSize(780, 500);
        auto* root = new QVBoxLayout(this);
        auto* hint = new QLabel(
            "Все типы услуг загружаются из data/services.txt. "
            "Стандартные услуги помечены в файле как стандартные; дополнительные можно добавлять и удалять. "
            "После сохранения весь каталог записывается обратно в services.txt.", this);
        hint->setWordWrap(true);
        root->addWidget(hint);

        table_ = new QTableWidget(this);
        table_->setColumnCount(5);
        table_->setHorizontalHeaderLabels({ "Источник", "Название", "Механизм", "Базовая цена", "Доп. параметры" });
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        table_->setSelectionMode(QAbstractItemView::SingleSelection);
        table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        for (int column = 2; column < 5; ++column)
            table_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
        root->addWidget(table_, 1);

        auto* form = new QFormLayout();
        name_ = new QLineEdit(this);
        mechanism_ = new QComboBox(this);
        for (const std::string& mechanism : Watch::mechanismTypes())
            mechanism_->addItem(QString::fromStdString(mechanism), QString::fromStdString(mechanism));
        price_ = new QDoubleSpinBox(this);
        price_->setRange(0, 1000000);
        price_->setDecimals(2);
        extra_ = new QComboBox(this);
        updateExtraOptions(mechanism_->currentData().toString());
        connect(mechanism_, &QComboBox::currentTextChanged, this,
            [this](const QString& mechanism) { updateExtraOptions(mechanism); });
        form->addRow("Название услуги:", name_);
        form->addRow("Тип механизма:", mechanism_);
        form->addRow("Базовая цена, BYN:", price_);
        form->addRow("Дополнительные параметры:", extra_);
        root->addLayout(form);

        auto* row = new QHBoxLayout();
        auto* add = new QPushButton("Добавить услугу", this);
        auto* remove = new QPushButton("Удалить выбранную дополнительную", this);
        row->addWidget(add);
        row->addWidget(remove);
        row->addStretch();
        root->addLayout(row);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        root->addWidget(buttons);
        connect(add, &QPushButton::clicked, this, [this] { addTemplate(); });
        connect(remove, &QPushButton::clicked, this, [this] { removeTemplate(); });
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        refreshTable();
    }

    const std::vector<ServiceTemplate>& templates() const { return templates_; }

private:
    void updateExtraOptions(const QString& mechanism) {
        extra_->clear();
        extra_->addItem("Без дополнительных параметров", static_cast<int>(ServiceExtra::None));
        if (mechanism == "механический")
            extra_->addItem("Уровень разборки", static_cast<int>(ServiceExtra::Disassembly));
        else if (mechanism == "хронограф")
            extra_->addItem("Количество дополнительных функций", static_cast<int>(ServiceExtra::Complications));
    }

    void refreshTable() {
        table_->setRowCount(static_cast<int>(templates_.size()));
        const auto fillRow = [this](int row, const ServiceTemplate& item, const QString& source) {
            table_->setItem(row, 0, new QTableWidgetItem(source));
            table_->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(item.name)));
            table_->setItem(row, 2, new QTableWidgetItem(QString::fromStdString(item.mechanism)));
            table_->setItem(row, 3, new QTableWidgetItem(QString::number(item.basePrice, 'f', 2)));
            QString extra = "Нет";
            if (item.extra == ServiceExtra::Disassembly) extra = "Разборка";
            else if (item.extra == ServiceExtra::Complications) extra = "Доп. функции";
            table_->setItem(row, 4, new QTableWidgetItem(extra));
        };
        for (int row = 0; row < static_cast<int>(templates_.size()); ++row) {
            const ServiceTemplate& item = templates_[static_cast<std::size_t>(row)];
            fillRow(row, item, item.standard ? "Стандартная" : "Дополнительная");
        }
    }

    void addTemplate() {
        const QString name = name_->text().trimmed();
        const QString mechanism = mechanism_->currentData().toString();
        if (name.isEmpty() || name.size() > 80 || mechanism.isEmpty()) {
            QMessageBox::warning(this, "Проверка", "Укажите название услуги (до 80 символов) и тип механизма.");
            return;
        }
        const auto duplicate = [&name, &mechanism](const ServiceTemplate& item) {
            return item.mechanism == mechanism.toStdString() &&
                QString::fromStdString(item.name).compare(name, Qt::CaseInsensitive) == 0;
        };
        if (std::ranges::any_of(templates_, duplicate)) {
            QMessageBox::warning(this, "Проверка", "Услуга с таким названием уже есть для этого механизма.");
            return;
        }
        templates_.push_back({ name.toStdString(), mechanism.toStdString(), price_->value(),
            static_cast<ServiceExtra>(extra_->currentData().toInt()), false });
        name_->clear();
        price_->setValue(0);
        refreshTable();
    }

    void removeTemplate() {
        const int row = table_->currentRow();
        if (row < 0 || row >= static_cast<int>(templates_.size())) return;
        if (templates_[static_cast<std::size_t>(row)].standard) {
            QMessageBox::information(this, "Каталог услуг", "Стандартные услуги нельзя удалить.");
            return;
        }
        templates_.erase(templates_.begin() + row);
        refreshTable();
    }

    std::vector<ServiceTemplate> templates_;
    QTableWidget* table_ = nullptr;
    QLineEdit* name_ = nullptr;
    QComboBox* mechanism_ = nullptr;
    QDoubleSpinBox* price_ = nullptr;
    QComboBox* extra_ = nullptr;
};
}

MainWindowDialogs::MainWindowDialogs(MainWindow& mainWindow)
    : mainWindow(mainWindow) {}

bool MainWindowDialogs::ownsOrder(int orderId) const {
    if (mainWindow.session.role != Role::Master) return false;
    const Master* master = mainWindow.workshop->orders.findById(orderId).getMaster();
    return master && master->getId() == mainWindow.session.masterId;
}

void MainWindowDialogs::updateLogPagination() {
    if (!mainWindow.ui.logPreviousButton || !mainWindow.ui.logNextButton || !mainWindow.ui.logPageLabel) return;
    const int pageCount = mainWindow.models.log->pageCount();
    mainWindow.ui.logPageLabel->setText(QString("Страница %1 из %2 · записей: %3")
        .arg(mainWindow.models.log->page() + 1).arg(pageCount).arg(mainWindow.models.log->totalEntries()));
    mainWindow.ui.logPreviousButton->setEnabled(mainWindow.models.log->page() > 0);
    mainWindow.ui.logNextButton->setEnabled(mainWindow.models.log->page() + 1 < pageCount);
}

void MainWindowDialogs::manageServiceCatalog() {
    runGuarded(&mainWindow, [this] {
        ServiceCatalogDialog dialog(&mainWindow);
        if (dialog.exec() != QDialog::Accepted) return;
        ServiceCatalog::setAllTemplates(dialog.templates());
        mainWindow.workshop->saveAll();
        QMessageBox::information(&mainWindow, "Каталог услуг", "Пользовательские типы услуг сохранены.");
    });
}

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

Choices MainWindow::choicesFor(Tab tab, bool filterFlag) const {
    Choices r;
    switch (tab) {
    case ClientsTab:
        for (const Client& c : workshop->clients)
            r.push_back({ c.getId(), QString::fromStdString(c.getLastName() + " " + c.getFirstName()), 0, "", "" });
        break;
    case WatchesTab:
        for (const Watch& watch : workshop->watches) {
            if (filterFlag && workshop->activeOrderId(watch.getId()) != 0) continue;
            r.push_back({ watch.getId(),
                QString::fromStdString(watch.getBrand() + " " + watch.getModel() + " (" + watch.getSerialNumber() + ")"),
                watch.getClientId(), QString::fromStdString(watch.getMechanismType()),
                QString::fromStdString(watch.getBrand()) });
        }
        break;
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
        for (const Order& order : workshop->orders) {
            if (order.getStatus() >= OrderStatus::Ready) continue;
            if (filterFlag && (!order.getMaster() || order.getMaster()->getId() != session.masterId)) continue;
            const QString watchName = order.getWatch()
                ? QString::fromStdString(order.getWatch()->getBrand() + " " + order.getWatch()->getModel())
                : QString("—");
            const QString clientName = order.getClient()
                ? QString::fromStdString(order.getClient()->getLastName()) : QString("—");
            r.push_back({ order.getId(), "№" + QString::number(order.getId()) + ": " + watchName + ", " + clientName,
                0, "", "" });
        }
        break;
    case LogTab:
        for (const Account& a : workshop->accounts)
            r.push_back({ a.getId(),
                         QString::fromStdString(a.getLogin()) + " (" + QString::fromStdString(roleToString(a.getRole())) + ")",
                         0, "", "" });
        break;
    case CalendarTab:
        break;
    }
    return r;
}

QString MainWindowDialogs::detailsHtml(int tabIndex, int id) const {
    if (const auto tab = static_cast<MainWindow::Tab>(tabIndex); tab == MainWindow::WatchesTab) {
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

        html += "<p><b>Детали по истории ремонтов:</b></p>";
        bool hasInstalledParts = false;
        for (const Order& order : mainWindow.workshop->orders) {
            if (!order.getWatch() || order.getWatch()->getId() != id) continue;
            for (const Part* part : order.getUsedParts()) {
                if (!hasInstalledParts) html += "<ul>";
                hasInstalledParts = true;
                const QString type = part->isOriginalFor(w) ? "ОРИГИНАЛ" : "АНАЛОГ";
                html += "<li>" + QString::fromStdString(part->getName()).toHtmlEscaped() +
                    " — <b>" + type + "</b>, заказ №" + QString::number(order.getId()) + "</li>";
            }
        }
        html += hasInstalledParts ? "</ul>" : "<p>Записей об установленных деталях пока нет.</p>";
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
            html += "<li>" + esc(p->getName()) + " — " +
                (o.getWatch() && p->isOriginalFor(*o.getWatch())
                    ? QString("оригинал") : QString("аналог")) + ", " +
                QString::number(p->getPrice(), 'f', 2) + " BYN</li>";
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
            const PartRequestResult result = workshop->requestPartForOrder(orderId, value);
            const Part& part = workshop->parts.findById(value);
            if (result.allocatedToCurrentOrder) {
                QMessageBox::information(this, "Деталь зарезервирована",
                    "Деталь «" + QString::fromStdString(part.getName()) +
                    "» назначена заказу №" + QString::number(orderId) + ".");
            }
            else {
                const QString reason = result.allocatedOrderId != 0
                    ? "Сейчас деталь закреплена за заказом №" + QString::number(result.allocatedOrderId) + ".\n"
                    : "Свободного остатка сейчас нет.\n";
                const QString waitingInfo = result.waitingRequests > 0
                    ? QString("Заказов в очереди ожидания: %1.\n").arg(result.waitingRequests)
                    : QString();
                QMessageBox::information(this, "Запрос поставлен в очередь",
                    "Деталь «" + QString::fromStdString(part.getName()) + "» поставлена в очередь.\n" +
                    reason + waitingInfo + "Приоритет определяется ближайшим плановым дедлайном.");
            }
            refreshTab(OrdersTab);
            refreshTab(PartsTab);
        }
        });
}

void MainWindow::onAddCurrent() {
    const Tab tab = currentTab();
    if (tab >= LogTab) return;
    int perm = FrontDesk;
    if (tab == MastersTab) perm = AdminOnly;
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
        window.refreshTab(MainWindow::OrdersTab);
        if (merged) {
            QMessageBox::information(&window, "Приём детали",
                "Такая деталь уже была на складе: количество пополнено на привезённое.");
        }
    }
}

void MainWindow::onEdit() {
    const Tab tab = currentTab();
    if (tab >= LogTab) return;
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
    case MainWindow::CalendarTab:
        return;
    }
    window.refreshAll();
}

void MainWindow::onDelete() {
    if (currentTab() >= LogTab || !allowed(AdminOnly)) return;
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
        case LogTab:
        case CalendarTab:
            break;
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
        if (session.role == Role::Master && !dialogController.ownsOrder(orderId))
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
        workshop->adjustPartStock(partId, writeOff ? -qty : qty);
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
    runGuarded(&mainWindow, [this, orderId] {
        const Order& order = mainWindow.workshop->orders.findById(orderId);
        const Watch* watch = order.getWatch();
        if (!watch) throw InvalidInputException("У заказа нет часов");

        Choices availableOriginals;
        Choices availableAlternatives;
        Choices waitingOriginals;
        Choices waitingAlternatives;
        for (const Part& part : mainWindow.workshop->parts) {
            if (!part.isCompatibleWith(*watch)) continue;
            const bool original = part.isOriginalFor(*watch);
            const QString label = QString::fromStdString(part.getName()) +
                (original ? " · ОРИГИНАЛ" : " · АНАЛОГ") +
                " (остаток " + QString::number(part.getQuantity()) + ")";
            Choice choice{ part.getId(), label, 0, "", "" };
            if (part.getQuantity() > 0) {
                (original ? availableOriginals : availableAlternatives).push_back(choice);
            } else {
                (original ? waitingOriginals : waitingAlternatives).push_back(choice);
            }
        }

        Choices selectable;
        QString prompt;
        int partId = 0;
        if (!availableOriginals.isEmpty()) {
            selectable = availableOriginals;
            prompt = "Найдены оригинальные детали. Аналоги не предлагаются, пока оригинал есть в наличии.";
        } else if (!availableAlternatives.isEmpty()) {
            selectable = availableAlternatives;
            prompt = "Оригинальных деталей нет в наличии. Предлагаются совместимые аналоги.";
        } else {
            selectable = waitingOriginals;
            selectable += waitingAlternatives;
            if (selectable.isEmpty())
                throw InvalidInputException("Для этой модели нет зарегистрированных совместимых деталей");
            const auto answer = QMessageBox::question(&mainWindow, "Детали отсутствуют",
                "Оригинальных и аналоговых деталей в наличии нет. Поставить заказ в очередь ожидания? "
                "Приоритет будет определён по ближайшему плановому дедлайну.",
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
            if (answer != QMessageBox::Yes) return;
            prompt = "Выберите деталь для постановки в очередь ожидания.";
        }

        if (!mainWindow.pick("Подбор детали · " + prompt, selectable, partId)) return;

        const Part& selectedPart = mainWindow.workshop->parts.findById(partId);
        if (!selectedPart.isOriginalFor(*watch)) {
            QMessageBox::information(&mainWindow, "Совместимый аналог",
                "Выбрана деталь «" + QString::fromStdString(selectedPart.getName()) +
                "». Для этих часов она будет записана в паспорт как аналог.");
        }
        mainWindow.applyOrderAction(2, orderId, partId);
    });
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

    mainWindow.workshop->accountManager().addAccount(login.toStdString(), password.toStdString(), newRole, newMasterId);
    QMessageBox::information(&mainWindow, "Учётная запись", "Учётная запись создана.");
}

void MainWindowDialogs::removeAccountDialog() {
    int id = 0;
    if (!mainWindow.pick("Удалить учётную запись", mainWindow.choicesFor(MainWindow::LogTab), id)) return;
    if (id == mainWindow.session.accountId) throw InvalidInputException("нельзя удалить собственную учётную запись");

    mainWindow.workshop->accountManager().removeAccount(id);
}

void MainWindowDialogs::changePasswordDialog() {
    bool ok = false;
    const QString password = QInputDialog::getText(&mainWindow, "Смена пароля",
        "Новый пароль (не короче 4 символов):", QLineEdit::Password, "", &ok);
    if (!ok) return;

    mainWindow.workshop->accountManager().changePassword(mainWindow.session.accountId, password.toStdString());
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
        refreshMasterCalendar();
        QSettings("WatchWorkshop", "WatchWorkshop").setValue("darkTheme", session.darkTheme);
    }
    else {
        const QString path = QString::fromStdString(workshop->getDataDir());
        QDir().mkpath(path);
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
}