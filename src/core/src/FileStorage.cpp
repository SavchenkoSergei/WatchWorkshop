#include "FileStorage.h"

#include <filesystem>
#include <array>
#include <fstream>
#include <optional>
#include <iomanip>
#include <utility>

#include "Exceptions.h"
#include "Workshop.h"
#include "ServiceCatalog.h"

namespace fs = std::filesystem;

namespace {
    std::optional<fs::path> findBackupPath(const fs::path& currentPath) {
        fs::path appendedBackup(currentPath);
        appendedBackup += ".bak";
        fs::path replacedExtensionBackup(currentPath);
        replacedExtensionBackup.replace_extension(".bak");

        const std::array<fs::path, 2> backups{ appendedBackup, replacedExtensionBackup };
        for (const fs::path& backupPath : backups) {
            std::error_code ec;
            const bool exists = fs::exists(backupPath, ec);
            if (ec)
                throw FileCorruptedException(backupPath.string() + ": " + ec.message());
            if (exists) return backupPath;
        }
        return std::nullopt;
    }
}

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

void FileStorage::restoreBackups() const {
    std::error_code ec;
    fs::create_directories(dataDir, ec);
    if (ec) throw FileCorruptedException(dataDir + ": " + ec.message());

    const std::array<std::string, 11> files{
        clientsFile, watchesFile, mastersFile, ordersFile, partsFile, accountsFile,
        logFile, partRequestsFile, notificationsFile, servicesFile, defaultServicesFile
    };

    for (const std::string& file : files) {
        const fs::path currentPath(path(file));
        ec.clear();
        if (fs::exists(currentPath, ec)) continue;
        if (ec) throw FileCorruptedException(currentPath.string() + ": " + ec.message());

        const std::optional<fs::path> backupPath = findBackupPath(currentPath);
        if (!backupPath) continue;

        ec.clear();
        fs::copy_file(*backupPath, currentPath, fs::copy_options::none, ec);
        if (ec)
            throw FileCorruptedException("не удалось восстановить " + file + " из " +
                backupPath->filename().string() + ": " + ec.message());
    }
}

void FileStorage::saveAll(const Workshop& w) const {
    std::error_code ec;
    fs::create_directories(dataDir, ec);
    if (ec) throw FileCorruptedException(dataDir + ": " + ec.message());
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

void FileStorage::clearWorkshop(Workshop& workshop) const {
    workshop.clients.clear();
    workshop.watches.clear();
    workshop.masters.clear();
    workshop.parts.clear();
    workshop.orders.clear();
    workshop.accounts.clear();
    workshop.actionLog.clear();
    workshop.partRequests.clear();
    workshop.notifications.clear();
}

void FileStorage::loadServiceCatalog() const {
    std::ifstream input(path(servicesFile));
    if (!input) {
        ServiceCatalog::setAllTemplates({});
        return;
    }

    if (const bool legacyFormat = ServiceCatalog::readAll(input); !legacyFormat) return;

    input.close();
    const std::vector<ServiceTemplate> legacyAdditional = ServiceCatalog::all();
    std::ifstream defaults(path(defaultServicesFile));
    if (!defaults) {
        ServiceCatalog::setAllTemplates(legacyAdditional);
        return;
    }

    ServiceCatalog::readAll(defaults);
    std::vector<ServiceTemplate> merged = ServiceCatalog::all();
    for (const ServiceTemplate& item : legacyAdditional)
        merged.emplace_back(item);
    ServiceCatalog::setAllTemplates(std::move(merged));

    std::ofstream migrated(path(servicesFile), std::ios::trunc);
    if (!migrated) throw FileCorruptedException(servicesFile);
    ServiceCatalog::writeAll(migrated);
    if (!migrated) throw FileCorruptedException(servicesFile);
}

void FileStorage::loadPartRequests(Workshop& workshop) const {
    std::ifstream input(path(partRequestsFile));
    if (!input) return;

    std::size_t count = 0;
    if (!(input >> count) || count > 100000)
        throw FileCorruptedException(partRequestsFile);

    for (std::size_t index = 0; index < count; ++index) {
        PartRequest request;
        if (!(input >> request.orderId >> request.partId))
            throw FileCorruptedException(partRequestsFile);

        const bool orderExists = workshop.orders.findIf([orderId = request.orderId](const Order& order) {
            return order.getId() == orderId;
        }) != workshop.orders.end();
        const bool partExists = workshop.parts.findIf([partId = request.partId](const Part& part) {
            return part.getId() == partId;
        }) != workshop.parts.end();
        if (orderExists && partExists) workshop.partRequests.emplace_back(request);
    }
}

void FileStorage::loadNotifications(Workshop& workshop) const {
    std::ifstream input(path(notificationsFile));
    if (!input) return;

    std::size_t count = 0;
    if (!(input >> count) || count > 100000)
        throw FileCorruptedException(notificationsFile);

    for (std::size_t index = 0; index < count; ++index) {
        MasterNotification notification;
        if (!(input >> notification.masterId >> std::quoted(notification.message)))
            throw FileCorruptedException(notificationsFile);
        workshop.notifications.emplace_back(std::move(notification));
    }
}

void FileStorage::loadAll(Workshop& w) const {
    clearWorkshop(w);
    restoreBackups();

    for (const std::string& requiredFile : { partsFile, servicesFile }) {
        std::error_code ec;
        if (!fs::exists(path(requiredFile), ec) || ec)
            throw FileCorruptedException(requiredFile + " (нет файла данных или резервной копии .bak)");
    }

    std::string current;
    try {
        current = clientsFile;
        load(w.clients, clientsFile);
        current = mastersFile;
        load(w.masters, mastersFile);
        current = partsFile;
        load(w.parts, partsFile);
        current = accountsFile;
        load(w.accounts, accountsFile);
        current = logFile;
        load(w.actionLog, logFile);
        current = servicesFile;
        loadServiceCatalog();
        current = watchesFile;
        load(w.watches, watchesFile);
        for (Watch& watch : w.watches) watch.resolveLinks(w);
        current = ordersFile;
        load(w.orders, ordersFile);
        for (Order& order : w.orders) order.resolveLinks(w);
        current = partRequestsFile;
        loadPartRequests(w);
        current = notificationsFile;
        loadNotifications(w);
    } catch (const WorkshopException&) {
        clearWorkshop(w);
        ServiceCatalog::setAllTemplates({});
        throw FileCorruptedException(current);
    }
}
