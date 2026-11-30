#pragma once
#include <iomanip>
#include <iostream>
#include <string>
#include <utility>

#include "Account.h"

class LogEntry {
public:
    LogEntry() = default;
    LogEntry(int id, std::string time, std::string login, Role role, std::string action,
        std::string details);

    int getId() const { return id; }
    const std::string& getTime() const { return time; }
    const std::string& getLogin() const { return login; }
    Role getRole() const { return role; }
    const std::string& getAction() const { return action; }
    const std::string& getDetails() const { return details; }

    bool operator==(const LogEntry& other) const { return id == other.id; }
    friend std::ostream& operator<<(std::ostream& os, const LogEntry& e) {
        return os << e.id << ' ' << std::quoted(e.time) << ' ' << std::quoted(e.login) << ' '
            << std::to_underlying(e.role) << ' ' << std::quoted(e.action) << ' '
            << std::quoted(e.details) << '\n';
    }

    friend std::istream& operator>>(std::istream& is, LogEntry& e) {
        int r = 0;
        is >> e.id >> std::quoted(e.time) >> std::quoted(e.login) >> r >> std::quoted(e.action)
            >> std::quoted(e.details);
        if (r < 0 || r > 3) is.setstate(std::ios::failbit);
        e.role = static_cast<Role>(r);
        return is;
    }

private:
    int id = 0;
    std::string time;
    std::string login;
    Role role = Role::Admin;
    std::string action;
    std::string details;
};
