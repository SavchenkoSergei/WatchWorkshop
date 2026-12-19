#pragma once

#include "WorkshopException.h"

#include <string>

class AccessDeniedException : public WorkshopException {
public:
    explicit AccessDeniedException(const std::string& action)
        : WorkshopException("Недостаточно прав: " + action), action(action) {
    }

    const std::string& getAction() const { return action; }

private:
    std::string action;
};
