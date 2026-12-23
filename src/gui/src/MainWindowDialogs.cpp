#include "MainWindowDialogs.h"
#include "MainWindow.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <ranges>
#include <utility>

#include <QDesktopServices>
#include <QDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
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
#include <QSignalBlocker>
#include <QStringList>
#include <QTableView>
#include <QUrl>

#include "ClientDialog.h"
#include "DetailsDialog.h"
#include "Dates.h"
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

class ServiceCatalogDialog final : public QDialog {
public:
    explicit ServiceCatalogDialog(QWidget* parent = nullptr)
        : QDialog(parent) {
        setWindowTitle("Каталог типов услуг");
        setMinimumSize(780, 500);
        auto* root = new QVBoxLayout(this);
        auto* hint = new QLabel(
            "Все типы услуг загружаются из data/services.txt. "
            "Для каждой услуги задаются базовые трудозатраты при сложности 1 и необязательный минимальный технологический срок. "
            "Трудозатраты автоматически корректируются по сложности и дополнительным параметрам. "
            "Технологический срок по умолчанию равен 0 и задаётся только при реальной необходимости выдержки или ожидания. "
            "Базовые значения можно менять двойным щелчком. Стандартные услуги нельзя удалить, дополнительные можно добавлять и удалять.", this);
        hint->setWordWrap(true);
        root->addWidget(hint);

        table_ = new QTableWidget(this);
        table_->setColumnCount(7);
        table_->setHorizontalHeaderLabels({ "Источник", "Название", "Механизм", "Базовая цена",
            "Доп. параметры", "Базовая работа (сложность 1), ч", "Техн. минимум, раб. дн." });
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        table_->setSelectionMode(QAbstractItemView::SingleSelection);
        table_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
        connect(table_, &QTableWidget::cellChanged, this,
            [this](int row, int column) { handleCellChanged(row, column); });
        table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        for (int column = 2; column < 7; ++column)
            table_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
        root->addWidget(table_, 1);

        auto form = std::make_unique<QFormLayout>();
        name_ = new QLineEdit(this);
        mechanism_ = new QComboBox(this);
        for (const std::string& mechanism : Watch::mechanismTypes())
            mechanism_->addItem(QString::fromStdString(mechanism), QString::fromStdString(mechanism));
        price_ = new QDoubleSpinBox(this);
        price_->setRange(0, 1000000);
        price_->setDecimals(2);
        laborHours_ = new QDoubleSpinBox(this);
        laborHours_->setRange(0.25, 80.0);
        laborHours_->setDecimals(2);
        laborHours_->setSingleStep(0.25);
        laborHours_->setSuffix(" ч");
        technologyDays_ = new QSpinBox(this);
        technologyDays_->setRange(0, 365);
        technologyDays_->setSuffix(" раб. дн.");
        technologyDays_->setToolTip("0 — дополнительного обязательного технологического срока нет.");
        extra_ = new QComboBox(this);
        updateExtraOptions(mechanism_->currentData().toString());
        connect(mechanism_, &QComboBox::currentTextChanged, this,
            [this](const QString& mechanism) { updateExtraOptions(mechanism); });
        form->addRow("Название услуги:", name_);
        form->addRow("Тип механизма:", mechanism_);
        form->addRow("Базовая цена, BYN:", price_);
        form->addRow("Базовая оценка трудозатрат (сложность 1):", laborHours_);
        form->addRow("Минимальный технологический срок (0 — нет):", technologyDays_);
        form->addRow("Дополнительные параметры:", extra_);
        root->addLayout(form.release());

        auto row = std::make_unique<QHBoxLayout>();
        auto* add = new QPushButton("Добавить услугу", this);
        auto* remove = new QPushButton("Удалить выбранную дополнительную", this);
        row->addWidget(add);
        row->addWidget(remove);
        row->addStretch();
        root->addLayout(row.release());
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
    void handleCellChanged(int row, int column) {
        if (row < 0 || row >= static_cast<int>(templates_.size())) return;
        if (column == 5) {
            bool valid = false;
            const double hours = table_->item(row, column)->text().toDouble(&valid);
            if (!valid || !std::isfinite(hours) || hours < 0.25 || hours > 80.0) {
                QMessageBox::warning(this, "Проверка", "Трудозатраты должны быть от 0,25 до 80 часов.");
                refreshTable();
                return;
            }
            templates_[static_cast<std::size_t>(row)].estimatedLaborHours = hours;
            return;
        }
        if (column != 6) return;
        bool valid = false;
        const int days = table_->item(row, column)->text().toInt(&valid);
        if (!valid || days < 0 || days > 365) {
            QMessageBox::warning(this, "Проверка", "Технологический срок должен быть от 0 до 365 рабочих дней.");
            refreshTable();
            return;
        }
        templates_[static_cast<std::size_t>(row)].minimumTechnologyDays = days;
    }

    void updateExtraOptions(const QString& mechanism) {
        using enum ServiceExtra;
        extra_->clear();
        extra_->addItem("Без дополнительных параметров", std::to_underlying(None));
        if (mechanism == "механический")
            extra_->addItem("Уровень разборки", std::to_underlying(Disassembly));
        else if (mechanism == "хронограф")
            extra_->addItem("Количество дополнительных функций", std::to_underlying(Complications));
    }

    void refreshTable() {
        const QSignalBlocker signalBlocker(table_);
        table_->setRowCount(static_cast<int>(templates_.size()));
        const auto setReadOnlyItem = [this](int row, int column, const QString& text) {
            auto item = std::make_unique<QTableWidgetItem>(text);
            item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            table_->setItem(row, column, item.release());
        };
        const auto fillRow = [this, &setReadOnlyItem](int row, const ServiceTemplate& item, const QString& source) {
            setReadOnlyItem(row, 0, source);
            setReadOnlyItem(row, 1, QString::fromStdString(item.name));
            setReadOnlyItem(row, 2, QString::fromStdString(item.mechanism));
            setReadOnlyItem(row, 3, QString::number(item.basePrice, 'f', 2));
            using enum ServiceExtra;
            QString extra = "Нет";
            if (item.extra == Disassembly) extra = "Разборка";
            else if (item.extra == Complications) extra = "Доп. функции";
            setReadOnlyItem(row, 4, extra);
            auto hoursItem = std::make_unique<QTableWidgetItem>(
                QString::number(item.estimatedLaborHours, 'f', 2));
            table_->setItem(row, 5, hoursItem.release());
            auto technologyDaysItem = std::make_unique<QTableWidgetItem>(
                QString::number(item.minimumTechnologyDays));
            table_->setItem(row, 6, technologyDaysItem.release());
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
        if (const bool duplicate = std::ranges::any_of(templates_, [&name, &mechanism](const ServiceTemplate& item) {
            return item.mechanism == mechanism.toStdString() &&
                QString::fromStdString(item.name).compare(name, Qt::CaseInsensitive) == 0;
        }); duplicate) {
            QMessageBox::warning(this, "Проверка", "Услуга с таким названием уже есть для этого механизма.");
            return;
        }
        templates_.emplace_back(name.toStdString(), mechanism.toStdString(), price_->value(),
            static_cast<ServiceExtra>(extra_->currentData().toInt()), false, laborHours_->value(),
            technologyDays_->value());
        name_->clear();
        price_->setValue(0);
        laborHours_->setValue(1.0);
        technologyDays_->setValue(0);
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

    std::vector<ServiceTemplate> templates_ = ServiceCatalog::all();
    QTableWidget* table_ = nullptr;
    QLineEdit* name_ = nullptr;
    QComboBox* mechanism_ = nullptr;
    QDoubleSpinBox* price_ = nullptr;
    QDoubleSpinBox* laborHours_ = nullptr;
    QSpinBox* technologyDays_ = nullptr;
    QComboBox* extra_ = nullptr;
};

Choices makeClientChoices(const ClientRepo& clients) {
    Choices result;
    for (const Client& client : clients)
        result.push_back(Choice{ client.getId(),
            QString::fromStdString(client.getLastName() + " " + client.getFirstName()), 0, "", "" });
    return result;
}

Choices makeWatchChoices(const WatchRepo& watches, const Workshop& workshop, bool excludeActive) {
    Choices result;
    for (const Watch& watch : watches) {
        if (excludeActive && workshop.activeOrderId(watch.getId()) != 0) continue;
        result.push_back(Choice{ watch.getId(),
            QString::fromStdString(watch.getBrand() + " " + watch.getModel() + " (" + watch.getSerialNumber() + ")"),
            watch.getClientId(), QString::fromStdString(watch.getMechanismType()),
            QString::fromStdString(watch.getBrand()) });
    }
    return result;
}

Choices makeMasterChoices(const MasterRepo& masters) {
    Choices result;
    for (const Master& master : masters)
        result.push_back(Choice{ master.getId(),
            QString::fromStdString(master.getLastName() + " " + master.getFirstName()), 0, "", "" });
    return result;
}

Choices makePartChoices(const PartRepo& parts) {
    Choices result;
    for (const Part& part : parts)
        result.push_back(Choice{ part.getId(),
            QString::fromStdString(part.getName()) + " (остаток " + QString::number(part.getQuantity()) + ")",
            0, "", "" });
    return result;
}

Choices makeOrderChoices(const OrderRepo& orders, int masterId, bool filterByMaster) {
    Choices result;
    for (const Order& order : orders) {
        if (order.getStatus() >= OrderStatus::Ready) continue;
        if (filterByMaster && (!order.getMaster() || order.getMaster()->getId() != masterId)) continue;
        const QString watchName = order.getWatch()
            ? QString::fromStdString(order.getWatch()->getBrand() + " " + order.getWatch()->getModel())
            : QStringLiteral("—");
        const QString clientName = order.getClient()
            ? QString::fromStdString(order.getClient()->getLastName()) : QStringLiteral("—");
        result.push_back(Choice{ order.getId(),
            "№" + QString::number(order.getId()) + ": " + watchName + ", " + clientName, 0, "", "" });
    }
    return result;
}

Choices makeAccountChoices(const AccountRepo& accounts) {
    Choices result;
    for (const Account& account : accounts)
        result.push_back(Choice{ account.getId(),
            QString::fromStdString(account.getLogin()) + " (" +
                QString::fromStdString(roleToString(account.getRole())) + ")", 0, "", "" });
    return result;
}

QString watchDetailsHtml(const Watch& watch, const OrderRepo& orders,
    const std::vector<PartRequest>& partRequests, bool showOwner) {
    QString html = "<h3>Часы: " +
        QString::fromStdString(watch.getBrand() + " " + watch.getModel()).toHtmlEscaped() + "</h3><p>";
    if (showOwner && watch.getClient()) {
        html += "<b>Владелец:</b> " +
            QString::fromStdString(watch.getClient()->getLastName() + " " + watch.getClient()->getFirstName())
                .toHtmlEscaped() + "<br>";
    }
    html += "<b>Серийный номер:</b> " + QString::fromStdString(watch.getSerialNumber()).toHtmlEscaped() +
        "<br><b>Тип механизма:</b> " + QString::fromStdString(watch.getMechanismType()).toHtmlEscaped() +
        "</p><p><b>Неисправность:</b><br>" +
        QString::fromStdString(watch.getDefectDescription()).toHtmlEscaped().replace("\n", "<br>") + "</p>";

    html += "<p><b>Детали по истории ремонтов:</b></p>";
    bool hasInstalledParts = false;
    for (const Order& order : orders) {
        if (!order.getWatch() || order.getWatch()->getId() != watch.getId()) continue;
        for (const Part* part : order.getUsedParts()) {
            const auto reservation = std::ranges::find_if(partRequests, [&order, part](const PartRequest& request) {
                return request.orderId == order.getId() && request.partId == part->getId();
            });
            if (const bool installed = order.getStatus() >= OrderStatus::Ready ||
                (reservation != partRequests.end() && reservation->consumed); !installed) continue;
            if (!hasInstalledParts) html += "<ul>";
            hasInstalledParts = true;
            const QString type = part->isOriginalFor(watch) ? "ОРИГИНАЛ" : "АНАЛОГ";
            html += "<li>" + QString::fromStdString(part->getName()).toHtmlEscaped() +
                " — <b>" + type + "</b>, заказ №" + QString::number(order.getId()) + "</li>";
        }
    }
    html += hasInstalledParts ? "</ul>" : "<p>Записей об установленных деталях пока нет.</p>";
    return html;
}

QString escapeHtml(const std::string& value) {
    return QString::fromStdString(value).toHtmlEscaped();
}

QString orderForecastText(const Order& order, const std::string& projectedDate,
    const std::vector<std::string>& waitingPartNames) {
    if (order.getStatus() == OrderStatus::Ready) return QStringLiteral("заказ уже готов");
    if (order.getStatus() == OrderStatus::Issued) return QStringLiteral("заказ выдан");
    if (!waitingPartNames.empty())
        return QStringLiteral("приостановлен до поступления или резервирования всех требуемых деталей");
    if (!projectedDate.empty()) return escapeHtml(projectedDate);
    if (order.getMaster()) return QStringLiteral("не удалось рассчитать");
    return QStringLiteral("не рассчитан — сначала необходимо назначить мастера");
}

QString orderMasterText(const Order& order) {
    if (!order.getMaster()) return QStringLiteral("не назначен");
    return escapeHtml(order.getMaster()->getLastName() + " " + order.getMaster()->getFirstName());
}

void appendOrderClientAndWatch(QString& html, const Order& order, bool showClient) {
    if (showClient && order.getClient()) {
        html += "<b>Клиент:</b> " + escapeHtml(order.getClient()->getLastName() + " " +
            order.getClient()->getFirstName()) + "<br>";
    }
    if (order.getWatch()) {
        const Watch& watch = *order.getWatch();
        html += "<b>Часы:</b> " + escapeHtml(watch.getBrand() + " " + watch.getModel() + " (" +
            watch.getSerialNumber() + ", " + watch.getMechanismType() + ")") + "<br>";
    }
}

void appendWaitingParts(QString& html, const std::vector<std::string>& waitingPartNames) {
    if (waitingPartNames.empty()) return;
    html += "<p><b>Ожидаемые комплектующие:</b><ul>";
    for (const std::string& name : waitingPartNames) html += "<li>" + escapeHtml(name) + "</li>";
    html += "</ul>Дата завершения будет рассчитана заново после резервирования всех деталей.</p>";
}

void appendOrderServices(QString& html, const Order& order) {
    html += "<p><b>Услуги:</b></p><ul>";
    for (const auto& service : order.getServices()) {
        const QString technology = service->minimumTechnologyDays() > 0
            ? QString("техн. минимум %1 раб. дн.").arg(service->minimumTechnologyDays())
            : QStringLiteral("без обязательного техн. ожидания");
        html += "<li>" + escapeHtml(service->getName()) + " — " +
            QString::number(service->calculateCost(), 'f', 2) + " BYN · срок " + technology +
            " · трудозатраты " + QString::number(service->getEstimatedLaborHours(), 'f', 2) + " ч</li>";
    }
    html += "</ul><p><b>Суммарные трудозатраты:</b> " +
        QString::number(order.estimatedLaborHours(), 'f', 2) + " ч</p>";
}

bool isPartInstalled(const Order& order, const Part& part, const std::vector<PartRequest>& partRequests) {
    if (order.getStatus() >= OrderStatus::Ready) return true;
    const auto reservation = std::ranges::find_if(partRequests, [&order, &part](const PartRequest& request) {
        return request.orderId == order.getId() && request.partId == part.getId();
    });
    return reservation != partRequests.end() && reservation->consumed;
}

void appendOrderParts(QString& html, const Order& order, const std::vector<PartRequest>& partRequests) {
    html += "<p><b>Детали:</b></p>";
    if (order.getUsedParts().empty()) {
        html += "<p>нет</p>";
        return;
    }
    html += "<ul>";
    for (const Part* part : order.getUsedParts()) {
        const QString state = isPartInstalled(order, *part, partRequests)
            ? QStringLiteral("установлена") : QStringLiteral("зарезервирована");
        const QString type = order.getWatch() && part->isOriginalFor(*order.getWatch())
            ? QStringLiteral("оригинал") : QStringLiteral("аналог");
        html += "<li>" + escapeHtml(part->getName()) + " — " + type + ", " + state + ", " +
            QString::number(part->getPrice(), 'f', 2) + " BYN</li>";
    }
    html += "</ul>";
}

QString orderDetailsHtml(const Order& order, bool showClient, const std::string& projectedDate,
    const std::vector<std::string>& waitingPartNames, const std::vector<PartRequest>& partRequests) {
    QString html = "<h3>Заказ №" + QString::number(order.getId()) + "</h3><p>";
    appendOrderClientAndWatch(html, order, showClient);
    const QString forecast = orderForecastText(order, projectedDate, waitingPartNames);
    const QString issueDate = order.getIssueDate().empty() ? QStringLiteral("—") : escapeHtml(order.getIssueDate());
    html += "<b>Статус:</b> " + escapeHtml(statusToString(order.getStatus())) +
        "<br><b>Мастер:</b> " + orderMasterText(order) +
        "<br><b>Принят:</b> " + escapeHtml(order.getAcceptDate()) +
        "<br><b>Прогноз готовности:</b> " + forecast + "<br><b>Выдан:</b> " + issueDate + "</p>";
    appendWaitingParts(html, waitingPartNames);
    if (order.getWatch()) {
        html += "<p><b>Неисправность:</b><br>" +
            escapeHtml(order.getWatch()->getDefectDescription()).replace("\n", "<br>") + "</p>";
    }
    appendOrderServices(html, order);
    appendOrderParts(html, order, partRequests);
    html += "<p><b>Итого:</b> " + QString::number(order.totalCost(), 'f', 2) + " BYN</p>";
    return html;
}

struct PartChoiceGroups {
    Choices availableOriginals;
    Choices availableAlternatives;
    Choices waitingOriginals;
    Choices waitingAlternatives;
};

Choices buildPartCategoryChoices(const PartRepo& parts, const Watch& watch) {
    QStringList names;
    for (const Part& part : parts) {
        if (!part.isCompatibleWith(watch)) continue;
        const QString category = QString::fromStdString(part.getCategory()).trimmed();
        if (!category.isEmpty() && !names.contains(category, Qt::CaseInsensitive))
            names.push_back(category);
    }

    names.sort(Qt::CaseInsensitive);
    Choices choices;
    int categoryId = 0;
    for (const QString& name : names) {
        choices.push_back(Choice{ categoryId, name, 0, "", "" });
        ++categoryId;
    }
    return choices;
}

PartChoiceGroups buildPartChoiceGroups(
    const PartRepo& parts, const Watch& watch, const QString& category) {
    PartChoiceGroups groups;
    for (const Part& part : parts) {
        if (!part.isCompatibleWith(watch) ||
            QString::fromStdString(part.getCategory()).compare(category, Qt::CaseInsensitive) != 0)
            continue;

        const bool original = part.isOriginalFor(watch);
        const QString label = QString::fromStdString(part.getName()) +
            (original ? " · ОРИГИНАЛ" : " · АНАЛОГ") +
            " (остаток " + QString::number(part.getQuantity()) + ")";
        const Choice choice{ part.getId(), label, 0, "", "" };
        if (part.getQuantity() > 0) {
            (original ? groups.availableOriginals : groups.availableAlternatives).push_back(choice);
        } else {
            (original ? groups.waitingOriginals : groups.waitingAlternatives).push_back(choice);
        }
    }
    return groups;
}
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
    runGuarded(&mainWindow, mainWindow.workshop, [this] {
        ServiceCatalogDialog dialog(&mainWindow);
        if (dialog.exec() != QDialog::Accepted) return;
        ServiceCatalog::setAllTemplates(dialog.templates());
        mainWindow.workshop->persistence().saveAll(*mainWindow.workshop);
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
    switch (tab) {
    case ClientsTab: return makeClientChoices(workshop->clients);
    case WatchesTab: return makeWatchChoices(workshop->watches, *workshop, filterFlag);
    case MastersTab: return makeMasterChoices(workshop->masters);
    case PartsTab: return makePartChoices(workshop->parts);
    case OrdersTab: return makeOrderChoices(workshop->orders, session.masterId, filterFlag);
    case LogTab: return makeAccountChoices(workshop->accounts);
    case CalendarTab: return {};
    }
    return {};
}

QString MainWindowDialogs::detailsHtml(int tabIndex, int id) const {
    if (const auto tab = static_cast<MainWindow::Tab>(tabIndex);
        tab == MainWindow::WatchesTab) {
        const Watch& watch = mainWindow.workshop->watches.findById(id);
        return watchDetailsHtml(watch, mainWindow.workshop->orders,
            mainWindow.workshop->partRequests, mainWindow.session.role != Role::Guest);
    }
    const Order& order = mainWindow.workshop->orders.findById(id);
    return orderDetailsHtml(order, mainWindow.session.role != Role::Guest,
        mainWindow.workshop->projectedPlannedDate(id, dates::today()),
        mainWindow.workshop->waitingPartNamesForOrder(id), mainWindow.workshop->partRequests);
}

void MainWindowDialogs::showDetails(int tabIndex) {
    const auto tab = static_cast<MainWindow::Tab>(tabIndex);
    runGuarded(&mainWindow, mainWindow.workshop, [this, tab] {
        const int id = mainWindow.selectedId(tab);
        const QString title = tab == MainWindow::OrdersTab ? "Заказ №" + QString::number(id) : QString("Часы");
        DetailsDialog dlg(title, detailsHtml(static_cast<int>(tab), id), &mainWindow);
        dlg.exec();
        });
}

void MainWindow::addWatchFor(int clientId) {
    runGuarded(this, workshop, [this, clientId] {
        WatchDialog dlg(choicesFor(ClientsTab), this, nullptr, clientId);
        if (dlg.exec() != QDialog::Accepted) return;
        workshop->acceptWatch(dlg.getWatch());
        refreshTab(WatchesTab);
        });
}

void MainWindow::createOrderFor(int clientId, int watchId) {
    runGuarded(this, workshop, [this, clientId, watchId] {
        if (watchId != 0)
            if (const int active = workshop->activeOrderId(watchId)) {
                QMessageBox::information(this, "Новый заказ",
                    "На эти часы уже оформлен заказ №" + QString::number(active) + ", он ещё не выдан.");
                return;
            }
        OrderDialog dlg(choicesFor(ClientsTab), choicesFor(WatchesTab, true), choicesFor(MastersTab),
            false, this, OrderDialogContext{ clientId, watchId, workshop });
        if (dlg.exec() != QDialog::Accepted) return;
        workshop->createOrder(dlg.getClientId(), dlg.getWatchId(), dlg.getMasterId(), dlg.getService());
        refreshTab(OrdersTab);
        });
}

void MainWindow::applyOrderAction(int mode, int orderId, int value) {
    runGuarded(this, workshop, [this, mode, orderId, value] {
        dialogController.applyOrderActionImpl(mode, orderId, value);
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

    runGuarded(this, workshop, [this, tab] { dialogController.addRecordForTab(static_cast<int>(tab)); });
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
    runGuarded(this, workshop, [this, tab] { dialogController.editRecordForTab(static_cast<int>(tab)); });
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
    runGuarded(this, workshop, [this] {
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
    runGuarded(this, workshop, [this] {
        const int orderId = selectedId(OrdersTab);
        workshop->takeOrder(orderId);
        refreshTab(OrdersTab);
        });
}

void MainWindow::onChangeStatus() {
    if (!allowed(Staff)) return;
    runGuarded(this, workshop, [this] {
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
    runGuarded(this, workshop, [this, writeOff] {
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
        services.push_back(Choice{ static_cast<int>(i), QString::fromStdString(list[i]->getName()), 0, "", "" });
    }

    int index = 0;
    if (!mainWindow.pick("Удалить услугу из заказа", services, index)) return;

    mainWindow.workshop->removeService(orderId, static_cast<std::size_t>(index));
    mainWindow.refreshTab(MainWindow::OrdersTab);
}

void MainWindowDialogs::applyOrderActionImpl(int mode, int orderId, int value) {
    if (mode == 0) {
        mainWindow.workshop->changeStatus(orderId, static_cast<OrderStatus>(value));
        mainWindow.refreshTab(MainWindow::OrdersTab);
        return;
    }
    if (mode == 1) {
        mainWindow.workshop->assignMaster(orderId, value);
        mainWindow.refreshTab(MainWindow::OrdersTab);
        return;
    }

    const PartRequestResult result = mainWindow.workshop->partReservations().requestPartForOrder(orderId, value);
    const Part& part = mainWindow.workshop->parts.findById(value);
    if (result.allocatedToCurrentOrder) {
        const QString extraWait = result.orderStillWaitingForParts
            ? QStringLiteral("\nЗаказ пока остаётся приостановленным: ожидаются другие комплектующие. "
                "Прогноз готовности будет пересчитан после их резервирования.")
            : QString{};
        QMessageBox::information(&mainWindow, "Деталь зарезервирована",
            "Деталь «" + QString::fromStdString(part.getName()) +
            "» назначена заказу №" + QString::number(orderId) + "." + extraWait);
    } else {
        const QString reason = result.allocatedOrderId != 0
            ? "Сейчас деталь закреплена за заказом №" + QString::number(result.allocatedOrderId) + ".\n"
            : "Свободного остатка сейчас нет.\n";
        const QString waitingInfo = result.waitingRequests > 0
            ? QString("Заказов в очереди ожидания: %1.\n").arg(result.waitingRequests)
            : QString();
        QMessageBox::information(&mainWindow, "Запрос поставлен в очередь",
            "Деталь «" + QString::fromStdString(part.getName()) + "» поставлена в очередь.\n" +
            reason + waitingInfo + "Очередь деталей упорядочивается по предварительному прогнозу заказа при условии поступления этой детали. До резервирования всех требуемых комплектующих заказ остаётся приостановленным.");
    }
    mainWindow.refreshTab(MainWindow::OrdersTab);
    mainWindow.refreshTab(MainWindow::PartsTab);
}

void MainWindowDialogs::addPartToOrder(int orderId) {
    runGuarded(&mainWindow, mainWindow.workshop, [this, orderId] { addPartToOrderImpl(orderId); });
}

void MainWindowDialogs::addPartToOrderImpl(int orderId) {
    const Order& order = mainWindow.workshop->orders.findById(orderId);
    const Watch* watch = order.getWatch();
    if (!watch) throw InvalidInputException("У заказа нет часов");

    const Choices categories = buildPartCategoryChoices(mainWindow.workshop->parts, *watch);
    if (categories.isEmpty())
        throw InvalidInputException("Для этой модели нет зарегистрированных совместимых деталей");

    int categoryIndex = 0;
    if (!mainWindow.pick("Подбор детали — выберите категорию", categories, categoryIndex)) return;
    const QString category = categories[categoryIndex].title;
    const PartChoiceGroups groups = buildPartChoiceGroups(mainWindow.workshop->parts, *watch, category);

    Choices selectable;
    QString selectionTitle = "Подбор детали — " + category;
    if (!groups.availableOriginals.isEmpty()) {
        selectable = groups.availableOriginals;
    } else {
        selectable = groups.availableAlternatives;
        selectable += groups.waitingOriginals;
        selectable += groups.waitingAlternatives;
        if (selectable.isEmpty()) {
            QMessageBox::information(&mainWindow, "Нет совместимых деталей",
                QString("В категории «%1» нет деталей, совместимых с этой моделью часов.")
                    .arg(category));
            return;
        }

        if (groups.availableAlternatives.isEmpty()) {
            if (const auto answer = QMessageBox::question(&mainWindow, "Детали отсутствуют",
                "В категории «" + category + "» нет деталей в наличии. "
                "Поставить выбранную деталь в очередь ожидания?",
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes); answer != QMessageBox::Yes) return;
        } else {
            selectionTitle += " (оригинала нет в наличии)";
        }
    }

    int partId = 0;
    if (!mainWindow.pick(selectionTitle, selectable, partId)) return;
    if (const Part& selectedPart = mainWindow.workshop->parts.findById(partId);
        !selectedPart.isOriginalFor(*watch)) {
        QMessageBox::information(&mainWindow, "Совместимый аналог",
            "Выбрана деталь «" + QString::fromStdString(selectedPart.getName()) +
            "». Для этих часов она будет записана в паспорт как аналог.");
    }
    mainWindow.applyOrderAction(2, orderId, partId);
}

void MainWindowDialogs::removePartFromOrder(int orderId) {
    Choices removable;
    const auto& requests = mainWindow.workshop->partRequests;
    for (const PartRequest& request : requests) {
        if (request.orderId != orderId || request.consumed) continue;
        const Part& part = mainWindow.workshop->parts.findById(request.partId);
        const QString state = request.allocated
            ? QStringLiteral(" (зарезервирована)")
            : QStringLiteral(" (ожидает поступления)");
        const bool alreadyAdded = std::ranges::any_of(removable, [&request](const Choice& c) {
            return c.id == request.partId;
        });
        if (!alreadyAdded) {
            removable.push_back(Choice{ request.partId,
                QString::fromStdString(part.getName()) + state, 0, "", "" });
        }
    }

    if (removable.isEmpty()) {
        QMessageBox::information(&mainWindow, "Убрать деталь из заказа",
            "Нет деталей, которые можно убрать. Установленные или израсходованные детали остаются в паспорте заказа.");
        return;
    }

    int partId = 0;
    if (!mainWindow.pick("Убрать деталь из заказа", removable, partId)) return;

    const auto request = std::ranges::find_if(requests, [orderId, partId](const PartRequest& item) {
        return item.orderId == orderId && item.partId == partId;
    });
    if (request == requests.end()) return;

    PartRemovalDisposition disposition = PartRemovalDisposition::ReturnToStock;
    if (!request->allocated) {
        if (QMessageBox::question(&mainWindow, "Отменить ожидание детали?",
            "Деталь ещё не зарезервирована и не изымалась со склада.\n"
            "Отменить запрос? Остаток склада не изменится.") != QMessageBox::Yes) return;
    } else {
        const QString partName = QString::fromStdString(mainWindow.workshop->parts.findById(partId).getName());
        const QString prompt = QStringLiteral("Деталь: «") + partName +
            QStringLiteral("»\n\n"
                "Вернуть на склад — если деталь не использовалась и пригодна для повторного применения.\n"
                "Списать — если деталь повреждена или стала непригодной. В паспорт ремонта она не попадёт.\n\n"
                "Если деталь уже установлена, сначала отметьте её как установленную — удалять её из паспорта нельзя.");
        QMessageBox decision(QMessageBox::Question, "Что сделать с деталью?",
            prompt,
            QMessageBox::NoButton, &mainWindow);
        QPushButton* returnButton = decision.addButton("Вернуть на склад", QMessageBox::AcceptRole);
        const QPushButton* writeOffButton = decision.addButton("Списать", QMessageBox::DestructiveRole);
        decision.addButton(QMessageBox::Cancel);
        decision.setDefaultButton(returnButton);
        decision.exec();

        if (decision.clickedButton() == returnButton) {
            disposition = PartRemovalDisposition::ReturnToStock;
        }
        else if (decision.clickedButton() == writeOffButton) {
            disposition = PartRemovalDisposition::WriteOff;
        }
        else {
            return;
        }
    }

    mainWindow.workshop->partReservations().removeUsedPart(orderId, partId, disposition);
    mainWindow.refreshTab(MainWindow::OrdersTab);
    mainWindow.refreshTab(MainWindow::PartsTab);
}

void MainWindowDialogs::markPartConsumed(int orderId) {
    runGuarded(&mainWindow, mainWindow.workshop, [this, orderId] { markPartConsumedImpl(orderId); });
}

void MainWindowDialogs::markPartConsumedImpl(int orderId) {
    const Order& order = mainWindow.workshop->orders.findById(orderId);
    Choices available;
    for (const Part* part : order.getUsedParts()) {
        const auto request = std::ranges::find_if(mainWindow.workshop->partRequests,
            [orderId, part](const PartRequest& item) {
                return item.orderId == orderId && item.partId == part->getId() && item.allocated && !item.consumed;
            });
        if (request != mainWindow.workshop->partRequests.end())
            available.emplace_back(Choice{ part->getId(), QString::fromStdString(part->getName()), 0, "", "" });
    }
    if (available.empty()) {
        QMessageBox::information(&mainWindow, "Установка детали",
            "Нет зарезервированных деталей, которые ещё не отмечены установленными.");
        return;
    }
    int partId = 0;
    if (!mainWindow.pick("Отметить установленную деталь", available, partId)) return;
    mainWindow.workshop->partReservations().markPartConsumed(order.getId(), partId);
    mainWindow.refreshTab(MainWindow::OrdersTab);
    mainWindow.refreshTab(MainWindow::PartsTab);
}

void MainWindow::onOrderItem(int kind, bool remove) {
    runGuarded(this, workshop, [this, kind, remove] {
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
    runGuarded(&mainWindow, mainWindow.workshop, [this, mode] {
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
        const QString path = QString::fromStdString(workshop->persistence().getDataDir());
        QDir().mkpath(path);
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
}
