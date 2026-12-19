#pragma once

#include "WorkshopException.h"

#include <string>

class FileCorruptedException : public WorkshopException {
public:
    explicit FileCorruptedException(const std::string& fileName)
        : WorkshopException("Файл повреждён или недоступен: " + fileName), fileName(fileName) {
    }

    const std::string& getFileName() const { return fileName; }

private:
    std::string fileName;
};
