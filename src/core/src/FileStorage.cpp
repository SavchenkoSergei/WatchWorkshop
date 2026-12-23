#include "FileStorage.h"

#include <filesystem>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <exception>
#include <fstream>
#include <sstream>
#include <optional>
#include <iomanip>
#include <system_error>
#include <string_view>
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

void FileStorage::appendPendingLogEntry(const LogEntry& entry) const noexcept {
    try {
        std::error_code ec;
        fs::create_directories(dataDir, ec);
        if (ec) {
            std::fprintf(stderr, "Failed to create audit log directory: %s\n", ec.message().c_str());
            return;
        }

        std::ofstream output(path(pendingLogFile), std::ios::out | std::ios::app);
        if (!output) {
            std::fprintf(stderr, "Failed to open pending audit log: %s\n", pendingLogFile.c_str());
            return;
        }

        const LogEntry pending(0, entry.getTime(), entry.getLogin(), entry.getRole(),
            entry.getAction(), entry.getDetails());
        output << pending;
        output.flush();
        if (!output) {
            std::fprintf(stderr, "Failed to write pending audit log: %s\n", pendingLogFile.c_str());
        }
    }
    catch (const std::exception& error) {
        std::fprintf(stderr, "Failed to append pending audit log: %s\n", error.what());
    }
    catch (...) {
        std::fputs("Failed to append pending audit log: unknown error\n", stderr);
    }
}

std::string FileStorage::path(const std::string& file) const {
    return (fs::path(dataDir) / file).string();
}

template <typename Writer>
void FileStorage::writeFile(const std::string& file, Writer&& writer) const {
    fs::path temporaryPath(path(file));
    temporaryPath += ".tmp";

    try {
        std::ofstream out(temporaryPath, std::ios::out | std::ios::trunc);
        if (!out) throw FileCorruptedException(file + " (не удалось открыть временный файл)");

        std::forward<Writer>(writer)(out);
        out.flush();
        if (!out) throw FileCorruptedException(file + " (ошибка записи временного файла)");

        out.close();
        if (!out) throw FileCorruptedException(file + " (ошибка закрытия временного файла)");
    } catch (...) {
        std::error_code cleanupError;
        fs::remove(temporaryPath, cleanupError);
        throw;
    }

    try {
        backupFile(file);
        commitFile(file);
    } catch (...) {
        std::error_code cleanupError;
        fs::remove(temporaryPath, cleanupError);
        throw;
    }
}

void FileStorage::backupFile(const std::string& file) const {
    const fs::path currentPath(path(file));
    std::error_code ec;
    const bool currentExists = fs::exists(currentPath, ec);
    if (ec)
        throw FileCorruptedException(currentPath.string() + ": " + ec.message());
    if (!currentExists) return;

    fs::path backupPath(currentPath);
    backupPath += ".bak";

    ec.clear();
    fs::copy_file(currentPath, backupPath, fs::copy_options::overwrite_existing, ec);
    if (ec)
        throw FileCorruptedException("не удалось создать резервную копию " +
            backupPath.filename().string() + ": " + ec.message());
}

void FileStorage::commitFile(const std::string& file) const {
    fs::path currentPath(path(file));
    fs::path temporaryPath(currentPath);
    temporaryPath += ".tmp";

    std::error_code ec;
    fs::rename(temporaryPath, currentPath, ec);
    if (!ec) return;

    std::error_code existsError;
    const bool currentExists = fs::exists(currentPath, existsError);
    if (existsError) {
        throw FileCorruptedException(currentPath.string() + ": " + existsError.message());
    }
    if (!currentExists) {
        throw FileCorruptedException(file + " (не удалось установить новый файл: " +
            ec.message() + ")");
    }

    ec.clear();
    fs::remove(currentPath, ec);
    if (ec)
        throw FileCorruptedException(file + " (не удалось заменить старый файл: " +
            ec.message() + ")");

    ec.clear();
    fs::rename(temporaryPath, currentPath, ec);
    if (!ec) return;

    const std::string commitError = ec.message();
    fs::path backupPath(currentPath);
    backupPath += ".bak";

    std::error_code restoreError;
    const bool backupExists = fs::exists(backupPath, restoreError);
    bool restored = false;
    if (!restoreError && backupExists) {
        fs::copy_file(backupPath, currentPath, fs::copy_options::overwrite_existing, restoreError);
        restored = !restoreError;
    }

    std::error_code cleanupError;
    fs::remove(temporaryPath, cleanupError);

    if (restoreError) {
        throw FileCorruptedException(file + " (ошибка замены: " + commitError +
            "; не удалось восстановить исходный файл из .bak: " + restoreError.message() + ")");
    }
    if (!restored) {
        throw FileCorruptedException(file + " (не удалось установить новый файл: " +
            commitError + "; резервная копия для отката не найдена)");
    }
    throw FileCorruptedException(file + " (не удалось установить новый файл: " +
        commitError + "; исходный файл восстановлен из .bak)");
}

template <typename T, typename C>
void FileStorage::save(const Repository<T, C>& repo, const std::string& file) const {
    writeFile(file, [&repo](auto& out) {
        out << repo.size() << '\n';
        for (const T& item : repo) out << item;
    });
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
    writeFile(servicesFile, [](auto& out) {
        ServiceCatalog::writeAll(out);
    });

    writeFile(partRequestsFile, [&w](auto& out) {
        out << "PART_REQUESTS_V3 " << w.partRequests.size() << '\n';
        for (const PartRequest& request : w.partRequests)
            out << request.orderId << ' ' << request.partId << ' ' << static_cast<int>(request.allocated)
                << ' ' << static_cast<int>(request.consumed) << '\n';
    });

    writeFile(notificationsFile, [&w](auto& out) {
        out << w.notifications.size() << '\n';
        for (const MasterNotification& notification : w.notifications)
            out << notification.masterId << ' ' << std::quoted(notification.message) << '\n';
    });

    std::error_code pendingError;
    fs::remove(path(pendingLogFile), pendingError);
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

    writeFile(servicesFile, [](auto& migrated) {
        ServiceCatalog::writeAll(migrated);
    });
}

namespace {

int partRequestVersion(std::string_view token) {
    if (token == "PART_REQUESTS_V3") return 3;
    if (token == "PART_REQUESTS_V2") return 2;
    return 1;
}

std::size_t readPartRequestCount(std::istream& input, std::string_view token, int version) {
    std::size_t count = 0;
    if (version >= 2) {
        if (!(input >> count)) throw FileCorruptedException("part_requests.txt");
    } else {
        const auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), count);
        if (error != std::errc{} || end != token.data() + token.size())
            throw FileCorruptedException("part_requests.txt");
    }
    if (count > 100000) throw FileCorruptedException("part_requests.txt");
    return count;
}

bool partRequestReferencesExist(const PartRequest& request,
    const OrderRepo& orders, const PartRepo& parts) {
    if (const auto order = orders.findIf([orderId = request.orderId](const Order& item) {
        return item.getId() == orderId;
    }); order == orders.end()) return false;
    return parts.findIf([partId = request.partId](const Part& item) {
        return item.getId() == partId;
    }) != parts.end();
}

PartRequest readPartRequest(std::istream& input, int version) {
    PartRequest request;
    if (!(input >> request.orderId >> request.partId))
        throw FileCorruptedException("part_requests.txt");
    if (version >= 2 && !(input >> request.allocated))
        throw FileCorruptedException("part_requests.txt");
    if (version >= 3 && !(input >> request.consumed))
        throw FileCorruptedException("part_requests.txt");
    return request;
}

void readPartRequestRecords(std::istream& input, std::vector<PartRequest>& requests,
    const OrderRepo& orders, const PartRepo& parts) {
    std::string token;
    if (!(input >> token)) throw FileCorruptedException("part_requests.txt");
    const int version = partRequestVersion(token);
    const std::size_t count = readPartRequestCount(input, token, version);
    for (std::size_t index = 0; index < count; ++index) {
        PartRequest request = readPartRequest(input, version);
        if (!partRequestReferencesExist(request, orders, parts)) continue;
        if (version == 2) {
            const auto& order = orders.findById(request.orderId);
            request.consumed = request.allocated && order.getStatus() >= OrderStatus::Ready;
        }
        requests.emplace_back(request);
    }
}

void restorePartRequestsFromOrders(const OrderRepo& orders, std::vector<PartRequest>& requests) {
    for (const Order& order : orders) {
        for (const Part* part : order.getUsedParts()) {
            if (const auto existing = std::ranges::find_if(requests, [&order, part](const PartRequest& request) {
                return request.orderId == order.getId() && request.partId == part->getId();
            }); existing != requests.end()) {

                existing->allocated = true;
                existing->consumed = existing->consumed || order.getStatus() >= OrderStatus::Ready;
                continue;
            }
            if (order.getStatus() < OrderStatus::Ready) {
                requests.emplace_back(PartRequest{ order.getId(), part->getId(), true, false });
            }
        }
    }
}

}

void FileStorage::loadPartRequests(Workshop& workshop) const {
    if (std::ifstream input(path(partRequestsFile)); input) {
        readPartRequestRecords(input, workshop.partRequests, workshop.orders, workshop.parts);
    }

    restorePartRequestsFromOrders(workshop.orders, workshop.partRequests);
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

void FileStorage::loadPendingLogEntries(Workshop& workshop) const {
    std::ifstream input(path(pendingLogFile));
    if (!input) return;

    std::string line;
    while (std::getline(input, line)) {
        std::istringstream record(line);
        LogEntry pending;
        if (!(record >> pending)) continue;

        if (const bool alreadySaved = std::ranges::any_of(workshop.actionLog,
            [&pending](const LogEntry& existing) {
                return existing.getTime() == pending.getTime() &&
                    existing.getLogin() == pending.getLogin() &&
                    existing.getRole() == pending.getRole() &&
                    existing.getAction() == pending.getAction() &&
                    existing.getDetails() == pending.getDetails();
            }); alreadySaved) {
            continue;
        }

        workshop.actionLog.add(LogEntry(workshop.actionLog.nextId(), pending.getTime(),
            pending.getLogin(), pending.getRole(), pending.getAction(), pending.getDetails()));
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
        loadPendingLogEntries(w);
    } catch (const WorkshopException&) {
        clearWorkshop(w);
        ServiceCatalog::setAllTemplates({});
        throw FileCorruptedException(current);
    }
}
