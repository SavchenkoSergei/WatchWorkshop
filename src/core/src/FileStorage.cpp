#include "FileStorage.h"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <utility>

#include "Exceptions.h"
#include "Workshop.h"
#include "ServiceCatalog.h"

namespace fs = std::filesystem;

FileStorage::FileStorage(std::string dataDir) : dataDir(std::move(dataDir)) {}

std::string FileStorage::path(const std::string& file) const {
    return (fs::path(dataDir) / file).string();
}

template <typename T, typename C>
void FileStorage::save(const Repository<T, C>& repo, const std::string& file) const {
    std::ofstream out(path(file));
    if (!out) throw FileCorruptedException(file);
    out << repo.size() << '\n';
    for (const T& item : repo) out << item;
    if (!out) throw FileCorruptedException(file);
}

template <typename T, typename C>
void FileStorage::load(Repository<T, C>& repo, const std::string& file) const {
    std::ifstream in(path(file));
    if (!in) return;                         
    std::size_t n = 0;
    if (!(in >> n)) throw FileCorruptedException(file);
    for (std::size_t i = 0; i < n; ++i) {
        T item{};
        if (!(in >> item)) throw FileCorruptedException(file);
        repo.add(std::move(item));
    }
}

void FileStorage::quarantine() const {
    std::error_code ec;
    for (const std::string& file : {clientsFile, watchesFile, mastersFile, ordersFile, partsFile,
        accountsFile, logFile, partRequestsFile, notificationsFile, servicesFile, defaultServicesFile})
        if (fs::exists(path(file), ec)) fs::rename(path(file), path(file) + ".bak", ec);
}

void FileStorage::saveAll(const Workshop& w) const {
    std::error_code ec;
    fs::create_directories(dataDir, ec);
    save(w.clients, clientsFile);
    save(w.watches, watchesFile);
    save(w.masters, mastersFile);
    save(w.parts, partsFile);
    save(w.orders, ordersFile);
    save(w.accounts, accountsFile);
    save(w.actionLog, logFile);
    {
        std::ofstream out(path(servicesFile));
        if (!out) throw FileCorruptedException(servicesFile);
        ServiceCatalog::writeAll(out);
        if (!out) throw FileCorruptedException(servicesFile);
    }

    {
        std::ofstream out(path(partRequestsFile));
        if (!out) throw FileCorruptedException(partRequestsFile);
        out << w.partRequests.size() << '\n';
        for (const PartRequest& request : w.partRequests)
            out << request.orderId << ' ' << request.partId << '\n';
        if (!out) throw FileCorruptedException(partRequestsFile);
    }
    {
        std::ofstream out(path(notificationsFile));
        if (!out) throw FileCorruptedException(notificationsFile);
        out << w.notifications.size() << '\n';
        for (const MasterNotification& notification : w.notifications)
            out << notification.masterId << ' ' << std::quoted(notification.message) << '\n';
        if (!out) throw FileCorruptedException(notificationsFile);
    }
}

void FileStorage::loadAll(Workshop& w) const {
    w.clients.clear();
    w.watches.clear();
    w.masters.clear();
    w.parts.clear();
    w.orders.clear();
    w.accounts.clear();
    w.actionLog.clear();
    w.partRequests.clear();
    w.notifications.clear();

    std::string current;
    try {
        current = clientsFile;  load(w.clients, clientsFile);
        current = mastersFile;  load(w.masters, mastersFile);
        current = partsFile;    load(w.parts, partsFile);
        current = accountsFile; load(w.accounts, accountsFile);
        current = logFile;      load(w.actionLog, logFile);
        current = servicesFile;
        {
            std::ifstream in(path(servicesFile));
            if (in) {
                const bool legacyFormat = ServiceCatalog::readAll(in);
                if (legacyFormat) {
                    in.close();
                    // Migrate the previous custom-only file while restoring the standard
                    // entries from the ordinary data/services_defaults.txt migration file.
                    const std::vector<ServiceTemplate> legacyAdditional = ServiceCatalog::all();
                    std::ifstream defaults(path(defaultServicesFile));
                    if (defaults) {
                        ServiceCatalog::readAll(defaults);
                        std::vector<ServiceTemplate> merged = ServiceCatalog::all();
                        for (const ServiceTemplate& item : legacyAdditional)
                            merged.push_back(item);
                        ServiceCatalog::setAllTemplates(std::move(merged));
                        std::ofstream migrated(path(servicesFile), std::ios::trunc);
                        if (!migrated) throw FileCorruptedException(servicesFile);
                        ServiceCatalog::writeAll(migrated);
                        if (!migrated) throw FileCorruptedException(servicesFile);
                        migrated.close();
                    } else {
                        ServiceCatalog::setAllTemplates(legacyAdditional);
                    }
                }
            } else {
                ServiceCatalog::setAllTemplates({});
            }
        }
        current = watchesFile;  load(w.watches, watchesFile);
        for (Watch& x : w.watches) x.resolveLinks(w);
        current = ordersFile;   load(w.orders, ordersFile);
        for (Order& o : w.orders) o.resolveLinks(w);

        current = partRequestsFile;
        {
            std::ifstream in(path(partRequestsFile));
            if (in) {
                std::size_t count = 0;
                if (!(in >> count) || count > 100000)
                    throw FileCorruptedException(partRequestsFile);
                for (std::size_t i = 0; i < count; ++i) {
                    PartRequest request;
                    if (!(in >> request.orderId >> request.partId))
                        throw FileCorruptedException(partRequestsFile);
                    // Ignore stale references rather than making an otherwise usable database unreadable.
                    if (w.orders.findIf([&request](const Order& order) { return order.getId() == request.orderId; }) != w.orders.end() &&
                        w.parts.findIf([&request](const Part& part) { return part.getId() == request.partId; }) != w.parts.end())
                        w.partRequests.push_back(request);
                }
            }
        }
        current = notificationsFile;
        {
            std::ifstream in(path(notificationsFile));
            if (in) {
                std::size_t count = 0;
                if (!(in >> count) || count > 100000)
                    throw FileCorruptedException(notificationsFile);
                for (std::size_t i = 0; i < count; ++i) {
                    MasterNotification notification;
                    if (!(in >> notification.masterId >> std::quoted(notification.message)))
                        throw FileCorruptedException(notificationsFile);
                    w.notifications.push_back(std::move(notification));
                }
            }
        }
    } catch (const WorkshopException&) {
        quarantine();
        w.clients.clear();
        w.watches.clear();
        w.masters.clear();
        w.parts.clear();
        w.orders.clear();
        w.accounts.clear();
        w.actionLog.clear();
        w.partRequests.clear();
        w.notifications.clear();
        ServiceCatalog::setAllTemplates({});
        throw FileCorruptedException(current);
    }
}
