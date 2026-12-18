#pragma once

#include <stdexcept>

class WorkshopException : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
