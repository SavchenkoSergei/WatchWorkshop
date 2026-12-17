#include "PartTableModel.h"

#include <QStringList>

PartTableModel::PartTableModel(PartRepo& repo, Workshop& workshop, QObject* parent)
    : RepositoryTableModel(repo,
        { "ID", "Наименование", "Категория", "Оригинал для", "Совместимость", "Остаток", "Цена, BYN", "Резерв / очередь" }, parent),
      workshop_(workshop) {}

namespace {

QString partQueueForecast(const PartQueueEntry& entry) {
    if (entry.waitingForOtherParts)
        return QStringLiteral("после резервирования остальных деталей");
    if (entry.masterName == "Не назначен")
        return QStringLiteral("после назначения мастера");
    if (entry.plannedDate.empty()) return QStringLiteral("не рассчитан");
    return QString::fromStdString(entry.plannedDate);
}

QString partQueueTooltip(const Part& part, const Workshop& workshop) {
    const auto queue = workshop.partReservations().getPartQueue(part.getId());
    if (queue.empty()) return QString("Нет активных резервов и ожидающих запросов");

    QStringList details;
    for (const PartQueueEntry& entry : queue) {
        const QString forecast = partQueueForecast(entry);
        const QString forecastLabel = entry.allocated
            ? QStringLiteral("прогноз")
            : QStringLiteral("ориентир после поступления детали");
        details << QString("%1 · заказ №%2 · %3 · %4: %5 · %6")
            .arg(entry.allocated ? "Закреплена" : "Ожидает")
            .arg(entry.orderId)
            .arg(QString::fromStdString(entry.masterName))
            .arg(forecastLabel)
            .arg(forecast)
            .arg(QString::fromStdString(entry.status));
    }
    return details.join("\n");
}

QString partQueueSummary(const Part& part, const Workshop& workshop) {
    const auto queue = workshop.partReservations().getPartQueue(part.getId());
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

QVariant partDisplayValue(const Part& part, const Workshop& workshop, int column) {
    switch (column) {
    case 0: return part.getId();
    case 1: return QString::fromStdString(part.getName());
    case 2: return QString::fromStdString(part.getCategory());
    case 3: {
        const auto description = part.originalFitmentDescription();
        return description.empty() ? QString("—") : QString::fromStdString(description);
    }
    case 4: {
        const auto description = part.fitmentDescription();
        return description.empty() ? QString("Не задано · не участвует в подборе")
            : QString::fromStdString(description);
    }
    case 5: return part.getQuantity();
    case 6: return QString::number(part.getPrice(), 'f', 2);
    case 7: return partQueueSummary(part, workshop);
    default: return {};
    }
}

} // namespace

QVariant PartTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) return {};

    const Part& part = itemAt(static_cast<std::size_t>(index.row()));
    if (role == Qt::ToolTipRole && index.column() == 7)
        return partQueueTooltip(part, workshop_);

    if (role != Qt::DisplayRole && role != Qt::ToolTipRole) return {};
    return partDisplayValue(part, workshop_, index.column());
}
