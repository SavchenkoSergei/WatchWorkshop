#pragma once
#include <string>

#include "Repository.h"

class Workshop;
class LogEntry;

class FileStorage {
public:
    explicit FileStorage(std::string dataDir = "data");

    const std::string& getDataDir() const { return dataDir; }

    void saveAll(const Workshop& w) const;

    void loadAll(Workshop& w) const;
    void appendPendingLogEntry(const LogEntry& entry) const noexcept;

private:
    template <typename T, typename C>
    void save(const Repository<T, C>& repo, const std::string& file) const;

    template <typename T, typename C>
    void load(Repository<T, C>& repo, const std::string& file) const;

    template <typename Writer>
    void writeFile(const std::string& file, Writer&& writer) const;
    void backupFile(const std::string& file) const;
    void commitFile(const std::string& file) const;

    std::string path(const std::string& file) const;
    void restoreBackups() const;
    void clearWorkshop(Workshop& workshop) const;
    void loadServiceCatalog() const;
    void loadPartRequests(Workshop& workshop) const;
    void loadNotifications(Workshop& workshop) const;
    void loadPendingLogEntries(Workshop& workshop) const;

    std::string dataDir;
    std::string clientsFile = "clients.txt";
    std::string watchesFile = "watches.txt";
    std::string mastersFile = "masters.txt";
    std::string ordersFile  = "orders.txt";
    std::string partsFile   = "parts.txt";
    std::string accountsFile = "accounts.txt";
    std::string logFile = "log.txt";
    std::string partRequestsFile = "part_requests.txt";
    std::string notificationsFile = "notifications.txt";
    std::string servicesFile = "services.txt";
    std::string defaultServicesFile = "services_defaults.txt";
    std::string pendingLogFile = "audit_pending.log";
};
