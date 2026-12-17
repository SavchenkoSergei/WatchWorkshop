#pragma once
#include "RepositoryTableModel.h"
#include "Workshop.h"

class OrderTableModel : public RepositoryTableModel<Order, std::vector<Order>> {
public:
    explicit OrderTableModel(OrderRepo& repo, const Workshop& workshop, QObject* parent = nullptr);
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant displayText(const Order& o, const std::string& plannedDate,
        int column, bool finished, int left) const;
    void refresh();
    static QBrush deadlineBrush(int left);

private:
    std::string plannedDateFor(const Order& order) const;
    const Workshop& workshop_;
    WorkloadSchedule workload_;
    std::string scheduleDate_;
};
