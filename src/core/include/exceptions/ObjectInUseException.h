#pragma once

#include "WorkshopException.h"

#include <string>

class ObjectInUseException : public WorkshopException {
public:
    explicit ObjectInUseException(const std::string& reason)
        : WorkshopException("Нельзя удалить: " + reason), reason(reason) {
    }

    const std::string& getReason() const { return reason; }

private:
    std::string reason;
};
