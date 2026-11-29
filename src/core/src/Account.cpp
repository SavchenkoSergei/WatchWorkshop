#include "Account.h"

#include <cstdint>
#include <format>
#include <utility>

Account::Account(int id, std::string login, std::string passwordHash, Role role, int masterId)
    : id(id), login(std::move(login)), passwordHash(std::move(passwordHash)),
    role(role), masterId(masterId) {
}

std::string Account::hashPassword(const std::string& login, const std::string& password) {
    std::uint64_t h = 1469598103934665603ULL;
    const std::string data = "ww1:" + login + ":" + password;
    for (int round = 0; round < 1000; ++round)
        for (unsigned char c : data) {
            h ^= c;
            h *= 1099511628211ULL;
        }
    return std::format("{:016x}", h);
}

bool Account::checkPassword(const std::string& password) const {
    return passwordHash == hashPassword(login, password);
}
