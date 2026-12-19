#pragma once

#include "WorkshopException.h"

#include <format>

class ObjectNotFoundException : public WorkshopException {
public:
    explicit ObjectNotFoundException(int objectId)
        : WorkshopException(std::format("Объект не найден, id = {}", objectId)),
          objectId(objectId) {
    }

    int getObjectId() const { return objectId; }

private:
    int objectId;
};
