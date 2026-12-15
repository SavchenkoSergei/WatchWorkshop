#pragma once
#include "RepositoryTableModel.h"
#include "Workshop.h"

class PartTableModel : public RepositoryTableModel<Part, std::list<Part>> {
public:
    PartTableModel(PartRepo& repo, Workshop& workshop, QObject* parent = nullptr);
    QVariant data(const QModelIndex& index, int role) const override;

private:
    Workshop& workshop_;
};
