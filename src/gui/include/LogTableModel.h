#pragma once

#include <vector>

#include "RepositoryTableModel.h"
#include "Workshop.h"

class LogTableModel : public RepositoryTableModel<LogEntry, std::vector<LogEntry>> {
public:
    explicit LogTableModel(LogRepo& repo, QObject* parent = nullptr);
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    void setPage(int page);
    void toggleSort(int column);
    void refresh();
    int page() const { return page_; }
    int pageCount() const;
    int totalEntries() const;
    static constexpr int pageSize() { return 50; }

private:
    void rebuildOrder();
    bool lessEntry(const LogEntry& left, const LogEntry& right) const;

    std::vector<std::size_t> orderedRows_;
    int page_ = 0;
    int sortColumn_ = 0;
    Qt::SortOrder sortOrder_ = Qt::DescendingOrder;
};
