#include "PartTableModel.h"

#include <QStringList>

PartTableModel::PartTableModel(PartRepo& repo, Workshop& workshop, QObject* parent)
    : RepositoryTableModel(repo,
        { "ID", "Наименование", "Категория", "Оригинал для", "Совместимость", "Остаток", "Цена, BYN", "Резерв / очередь" }, parent),
      workshop_(workshop) {}

QVariant PartTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) return {};
    const Part& p = itemAt(static_cast<std::size_t>(index.row()));
    if (role == Qt::ToolTipRole && index.column() == 7) {
        const auto queue = workshop_.getPartQueue(p.getId());
        if (queue.empty()) return QString("Нет активных резервов и ожидающих запросов");
        QStringList details;
        for (const PartQueueEntry& entry : queue) {
            details << QString("%1 · заказ №%2 · %3 · дедлайн %4 · %5")
                .arg(entry.allocated ? "Закреплена" : "Ожидает")
                .arg(entry.orderId)
                .arg(QString::fromStdString(entry.masterName))
                .arg(QString::fromStdString(entry.plannedDate))
                .arg(QString::fromStdString(entry.status));
        }
        return details.join("\n");
    }
    if (role == Qt::ToolTipRole) role = Qt::DisplayRole;
    if (role != Qt::DisplayRole) return {};
    switch (index.column()) {
        case 0: return p.getId();
        case 1: return QString::fromStdString(p.getName());
        case 2: return QString::fromStdString(p.getCategory());
        case 3:
            return p.originalFitmentDescription().empty() ? QString("—")
                : QString::fromStdString(p.originalFitmentDescription());
        case 4:
            return p.fitmentDescription().empty() ? QString("Не задано · не участвует в подборе")
                : QString::fromStdString(p.fitmentDescription());
        case 5: return p.getQuantity();
        case 6: return QString::number(p.getPrice(), 'f', 2);
        case 7: {
            const auto queue = workshop_.getPartQueue(p.getId());
            QStringList reserved;
            QStringList waiting;
            for (const PartQueueEntry& entry : queue) {
                (entry.allocated ? reserved : waiting) << QString::number(entry.orderId);
            }
            QString summary;
            if (!reserved.isEmpty()) summary = "Резерв: №" + reserved.join(", №");
            if (!waiting.isEmpty()) {
                if (!summary.isEmpty()) summary += " · ";
                summary += QString("Ожидают %1: №%2").arg(waiting.size()).arg(waiting.join(", №"));
            }
            return summary.isEmpty() ? QString("—") : summary;
        }
        default: return {};
    }
}
