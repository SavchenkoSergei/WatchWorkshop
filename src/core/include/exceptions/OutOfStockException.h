#pragma once

#include "WorkshopException.h"

#include <string>

class OutOfStockException : public WorkshopException {
public:
    explicit OutOfStockException(const std::string& partName)
        : WorkshopException("Недостаточно на складе: " + partName), partName(partName) {
    }

    const std::string& getPartName() const { return partName; }

private:
    std::string partName;
};
