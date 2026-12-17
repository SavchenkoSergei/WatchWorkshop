#include "OrderTableModel.h"

#include <QBrush>
#include <QColor>
#include <QStringList>
#include <limits>

#include "Dates.h"

namespace {

    QColor statusColor(OrderStatus s) {
        switch (s) {
            using enum OrderStatus;
        case Accepted:    return QColor("#3498db");   // синий
        case Diagnostics: return QColor("#f39c12");   // оранжевый
        case InProgress:  return QColor("#27ae60");   // зелёный
        case Ready:       return QColor("#16a085");   // бирюзовый
        case Issued:      return QColor("#7f8c8d");   // серый
        }
        return QColor("#7f8c8d");
    }

    QString personName(const Client* c) {
        return c ? QString::fromStdString(c->getLastName() + " " + c->getFirstName()) : QString("—");
    }

}

OrderTableModel::OrderTableModel(OrderRepo& repo, const Workshop& workshop, QObject* parent)
    : RepositoryTableModel(repo, { "ID", "Клиент", "Часы", "Мастер", "Услуги", "Статус", "Принят",
                                  "Плановая дата", "Оценка работы, ч", "Осталось", "Выдан", "Стоимость, BYN" }, parent),
      workshop_(workshop) {
    refresh();
}

void OrderTableModel::refresh() {
    scheduleDate_ = dates::today();
    workload_ = workshop_.workloadSchedule(scheduleDate_);
    RepositoryTableModel::refresh();
}

std::string OrderTableModel::plannedDateFor(const Order& order) const {
    if (order.getStatus() >= OrderStatus::Ready) return {}; // Completed; no future forecast.
    if (!order.getMaster()) return {}; // No workload forecast before a master is assigned.
    const auto it = workload_.projectedCompletion.find(order.getId());
    return it != workload_.projectedCompletion.end() ? it->second : std::string{};
}

QBrush OrderTableModel::deadlineBrush(int left) {
    if (left < 0) return QBrush(QColor("#c0392b"));
    if (left <= 1) return QBrush(QColor("#d68910"));
    return {};
}

QVariant OrderTableModel::displayText(const Order& o, const std::string& plannedDate,
    int column, bool finished, int left) const {
    switch (column) {
    case 0: return o.getId();
    case 1: return personName(o.getClient());
    case 2: return o.getWatch()
        ? QString::fromStdString(o.getWatch()->getBrand() + " " + o.getWatch()->getModel())
        : QString("—");
    case 3: return o.getMaster()
        ? QString::fromStdString(o.getMaster()->getLastName() + " " + o.getMaster()->getFirstName())
        : QString("не назначен");
    case 4: {
        QStringList names;
        for (const auto& s : o.getServices()) names << QString::fromStdString(s->getName());
        return names.join(", ");
    }
    case 5: return QString::fromStdString(statusToString(o.getStatus()));
    case 6: return QString::fromStdString(o.getAcceptDate());
    case 7:
        if (!plannedDate.empty()) return QString::fromStdString(plannedDate);
        return finished ? QStringLiteral("—") : QStringLiteral("не рассчитана");
    case 8: return QString::number(o.estimatedLaborHours(), 'f', 2);
    case 9:
        if (finished || plannedDate.empty()) return QString("—");
        if (left < 0) return QString("просрочен на %1 дн.").arg(-left);
        if (left == 0) return QString("сегодня");
        return QString("%1 дн.").arg(left);
    case 10: return o.getIssueDate().empty() ? QString("—") : QString::fromStdString(o.getIssueDate());
    case 11: return QString::number(o.totalCost(), 'f', 2);
    default: return {};
    }
}

QVariant OrderTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) return {};

    const Order& o = itemAt(static_cast<std::size_t>(index.row()));
    bool finished = o.getStatus() >= OrderStatus::Ready;
    const std::string today = dates::today();
    const std::string plannedDate = plannedDateFor(o);
    int left = plannedDate.empty() ? std::numeric_limits<int>::max() : dates::daysBetween(today, plannedDate);
    int column = index.column();

    const bool waitingForParts = workshop_.isWaitingForParts(o.getId());
    if (role == Qt::ToolTipRole) {
        if (waitingForParts && (column == 7 || column == 9)) {
            const auto partNames = workshop_.waitingPartNamesForOrder(o.getId());
            QStringList names;
            for (const std::string& name : partNames) names << QString::fromStdString(name);
            return QStringLiteral("Работа приостановлена до поступления или резервирования деталей: %1. "
                "Прогноз готовности будет пересчитан после получения всех комплектующих.")
                .arg(names.join(QStringLiteral(", ")));
        }
        role = Qt::DisplayRole;
    }
    if (role == Qt::UserRole && column == 5) return statusColor(o.getStatus());
    if (role == Qt::UserRole + 1 && column == 9) return finished ? 100000 : left;
    if (role == Qt::ForegroundRole && column == 9 && !finished && !plannedDate.empty() && left <= 1)
        return deadlineBrush(left);
    if (role != Qt::DisplayRole) return {};
    if (waitingForParts && column == 7) return QStringLiteral("Ожидает деталь");
    if (waitingForParts && column == 9) return QStringLiteral("приостановлен");

    return displayText(o, plannedDate, column, finished, left);
}
