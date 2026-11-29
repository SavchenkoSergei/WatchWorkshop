#include "Master.h"

#include <utility>

Master::Master(int id, std::string lastName, std::string firstName, std::string specialization,
    std::string phone)
    : id(id), lastName(std::move(lastName)), firstName(std::move(firstName)),
    specialization(std::move(specialization)), phone(std::move(phone)) {
}

bool Master::operator==(const Master& other) const { return id == other.id; }

std::strong_ordering Master::operator<=>(const Master& other) const {
    if (auto c = lastName <=> other.lastName; c != 0) return c;
    if (auto c = firstName <=> other.firstName; c != 0) return c;
    return id <=> other.id;
}
