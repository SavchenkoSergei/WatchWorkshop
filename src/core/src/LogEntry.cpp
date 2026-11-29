#include "LogEntry.h"

#include <utility>

LogEntry::LogEntry(int id, std::string time, std::string login, Role role, std::string action,
    std::string details)
    : id(id), time(std::move(time)), login(std::move(login)), role(role),
    action(std::move(action)), details(std::move(details)) {
}