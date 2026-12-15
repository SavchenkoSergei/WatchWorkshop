#include "OrderTableModel.h"

#include <QBrush>
#include <QColor>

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

OrderTableModel::OrderTableModel(OrderRepo& repo, QObject* parent)
    : RepositoryTableModel(repo, { "ID", "Клиент", "Часы", "Мастер", "Услуги", "Статус", "Принят",
                                  "Плановая дата", "Оценка работы, ч", "Осталось", "Выдан", "Стоимость, BYN" }, parent) {
}

QBrush OrderTableModel::deadlineBrush(int left) {
    if (left < 0) return QBrush(QColor("#c0392b"));
    if (left <= 1) return QBrush(QColor("#d68910"));
    return {};
}

QVariant OrderTableModel::displayText(const Order& o, int column, bool finished, int left) const {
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
    case 7: return QString::fromStdString(o.plannedDate());
    case 8: return QString::number(o.estimatedLaborHours(), 'f', 2);
    case 9:
        if (finished) return QString("—");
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
    int left = o.daysLeft(dates::today());
    int column = index.column();

    if (role == Qt::ToolTipRole) role = Qt::DisplayRole;
    if (role == Qt::UserRole && column == 5) return statusColor(o.getStatus());
    if (role == Qt::UserRole + 1 && column == 9) return finished ? 100000 : left;
    if (role == Qt::ForegroundRole && column == 9 && !finished && left <= 1)
        return deadlineBrush(left);
    if (role != Qt::DisplayRole) return {};

    return displayText(o, column, finished, left);
}
