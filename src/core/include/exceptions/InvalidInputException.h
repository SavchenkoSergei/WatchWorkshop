#pragma once

#include "WorkshopException.h"

#include <string>

class InvalidInputException : public WorkshopException {
public:
    explicit InvalidInputException(const std::string& fieldName)
        : WorkshopException("Некорректное значение: " + fieldName), fieldName(fieldName) {
    }

    const std::string& getFieldName() const { return fieldName; }

private:
    std::string fieldName;
};
