#include "LogTableModel.h"

#include <algorithm>
#include <numeric>

LogTableModel::LogTableModel(LogRepo& repo, QObject* parent)
    : RepositoryTableModel(repo, { "№", "Время", "Пользователь", "Роль", "Действие", "Подробности" }, parent) {
    rebuildOrder();
}

int LogTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) return 0;
    const int first = page_ * pageSize();
    return std::max(0, std::min(pageSize(), totalEntries() - first));
}

int LogTableModel::totalEntries() const {
    return static_cast<int>(repository().size());
}

int LogTableModel::pageCount() const {
    return std::max(1, (totalEntries() + pageSize() - 1) / pageSize());
}

void LogTableModel::setPage(int page) {
    const int next = std::clamp(page, 0, pageCount() - 1);
    if (next == page_) return;
    beginResetModel();
    page_ = next;
    endResetModel();
}

void LogTableModel::toggleSort(int column) {
    if (column < 0 || column >= 6) return;
    if (column == sortColumn_) {
        sortOrder_ = sortOrder_ == Qt::AscendingOrder ? Qt::DescendingOrder : Qt::AscendingOrder;
    } else {
        sortColumn_ = column;
        sortOrder_ = column == 0 ? Qt::AscendingOrder : Qt::DescendingOrder;
    }
    beginResetModel();
    page_ = 0;
    rebuildOrder();
    endResetModel();
}

bool LogTableModel::lessEntry(const LogEntry& left, const LogEntry& right) const {
    switch (sortColumn_) {
    case 0: return left.getId() < right.getId();
    case 1: return left.getTime() < right.getTime();
    case 2: return left.getLogin() < right.getLogin();
    case 3: return std::to_underlying(left.getRole()) < std::to_underlying(right.getRole());
    case 4: return left.getAction() < right.getAction();
    case 5: return left.getDetails() < right.getDetails();
    default: return left.getId() < right.getId();
    }
}

void LogTableModel::rebuildOrder() {
    const auto& entries = repository().getAll();
    orderedRows_.resize(entries.size());
    std::iota(orderedRows_.begin(), orderedRows_.end(), std::size_t{ 0 });
    const bool ascending = sortOrder_ == Qt::AscendingOrder;
    std::ranges::stable_sort(orderedRows_, [this, &entries, ascending](std::size_t left, std::size_t right) {
        const bool less = lessEntry(entries[left], entries[right]);
        const bool greater = lessEntry(entries[right], entries[left]);
        if (!less && !greater) return left < right;
        return ascending ? less : greater;
    });
}

void LogTableModel::refresh() {
    beginResetModel();
    rebuildOrder();
    page_ = std::clamp(page_, 0, pageCount() - 1);
    endResetModel();
}

QVariant LogTableModel::data(const QModelIndex& index, int role) const {
    const int firstVisibleRow = page_ * pageSize();
    if (const int visibleRows = std::max(0, std::min(pageSize(), totalEntries() - firstVisibleRow));
        !index.isValid() || index.row() < 0 || index.row() >= visibleRows) {
        return {};
    }
    if (role == Qt::ToolTipRole) role = Qt::DisplayRole;
    if (role != Qt::DisplayRole) return {};

    const auto orderedIndex = static_cast<std::size_t>(page_ * pageSize() + index.row());
    const LogEntry& entry = itemAt(orderedRows_.at(orderedIndex));
    switch (index.column()) {
    case 0: return entry.getId();
    case 1: return QString::fromStdString(entry.getTime());
    case 2: return QString::fromStdString(entry.getLogin());
    case 3: return QString::fromStdString(roleToString(entry.getRole()));
    case 4: return QString::fromStdString(entry.getAction());
    case 5: return QString::fromStdString(entry.getDetails());
    default: return {};
    }
}

QVariant LogTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    QVariant value = RepositoryTableModel::headerData(section, orientation, role);
    if (orientation == Qt::Horizontal && role == Qt::DisplayRole && section == sortColumn_) {
        value = value.toString() + (sortOrder_ == Qt::AscendingOrder ? "  ▲" : "  ▼");
    }
    return value;
}
