#pragma once

#include <string>

#include "Account.h"

class Workshop;

// Owns account operations so Workshop remains focused on workshop workflows.
class AccountManager {
public:
    explicit AccountManager(Workshop& workshop) : workshop_(workshop) {}

    Account login(const std::string& login, const std::string& password) const;
    void addAccount(const std::string& login, const std::string& password, Role role, int masterId);
    void removeAccount(int id);
    void changePassword(int accountId, const std::string& newPassword);
    void ensureDefaultAccount();

private:
    Workshop& workshop_;
};
