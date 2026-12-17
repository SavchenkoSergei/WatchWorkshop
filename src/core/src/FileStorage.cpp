#include "FileStorage.h"

#include <filesystem>
#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <optional>
#include <iomanip>
#include <system_error>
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

// Шаблон позволяет вызывать лямбды напрямую без std::function и type erasure.
// Поток намеренно неконстантный: operator<< изменяет его состояние и флаги.
template <typename Writer>
void FileStorage::writeFile(const std::string& file, Writer&& writer) const {
    fs::path temporaryPath(path(file));
    temporaryPath += ".tmp";

    // Сначала полностью формируем новый файл, не затрагивая текущий.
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

    // Резервная копия создаётся только после успешной записи нового содержимого.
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
    if (!ec) return; // На POSIX rename атомарно заменяет существующий файл.

    // На платформах, где rename не заменяет существующий файл, используем
    // резервную копию для безопасного отката, если финальное переименование не удастся.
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
            out << request.orderId << ' ' << request.partId << ' ' << request.allocated << ' ' << request.consumed << '\n';
    });

    writeFile(notificationsFile, [&w](auto& out) {
        out << w.notifications.size() << '\n';
        for (const MasterNotification& notification : w.notifications)
            out << notification.masterId << ' ' << std::quoted(notification.message) << '\n';
    });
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

    // При миграции старого формата также сохраняем прежний файл как .bak.
    writeFile(servicesFile, [](auto& migrated) {
        ServiceCatalog::writeAll(migrated);
    });
}

void FileStorage::loadPartRequests(Workshop& workshop) const {
    std::ifstream input(path(partRequestsFile));
    if (input) {
        std::string firstToken;
        if (!(input >> firstToken)) throw FileCorruptedException(partRequestsFile);
        const bool version3 = firstToken == "PART_REQUESTS_V3";
        const bool version2 = firstToken == "PART_REQUESTS_V2" || version3;
        std::size_t count = 0;
        if (version2) {
            if (!(input >> count)) throw FileCorruptedException(partRequestsFile);
        } else {
            const auto [end, error] = std::from_chars(firstToken.data(),
                firstToken.data() + firstToken.size(), count);
            if (error != std::errc{} || end != firstToken.data() + firstToken.size())
                throw FileCorruptedException(partRequestsFile);
        }
        if (count > 100000) throw FileCorruptedException(partRequestsFile);

        for (std::size_t index = 0; index < count; ++index) {
            PartRequest request;
            if (!(input >> request.orderId >> request.partId))
                throw FileCorruptedException(partRequestsFile);
            if (version2 && !(input >> request.allocated))
                throw FileCorruptedException(partRequestsFile);
            if (version3 && !(input >> request.consumed))
                throw FileCorruptedException(partRequestsFile);

            const auto orderIt = workshop.orders.findIf([orderId = request.orderId](const Order& order) {
                return order.getId() == orderId;
            });
            const bool partExists = workshop.parts.findIf([partId = request.partId](const Part& part) {
                return part.getId() == partId;
            }) != workshop.parts.end();
            if (orderIt != workshop.orders.end() && partExists) {
                // V2 did not store whether an individual component had been installed.
                // Do not infer this from InProgress: a started repair may still contain
                // unused reservations. The master can now confirm installation explicitly.
                if (version2 && !version3)
                    request.consumed = request.allocated && orderIt->getStatus() >= OrderStatus::Ready;
                workshop.partRequests.emplace_back(request);
            }
        }
    }

    // Older versions stored only waiting requests, and the very first versions
    // had no part_requests.txt at all. Reconstruct allocated reservations from
    // each order's persisted part list. A started repair does not prove that
    // every reserved component has already been installed.
    for (const Order& order : workshop.orders) {
        for (const Part* part : order.getUsedParts()) {
            const auto existing = std::ranges::find_if(workshop.partRequests,
                [&order, part](const PartRequest& request) {
                    return request.orderId == order.getId() && request.partId == part->getId();
                });
            if (existing != workshop.partRequests.end()) {
                // In legacy files an allocated component may not have had its own
                // reservation record. The presence in usedParts is authoritative.
                existing->allocated = true;
                if (order.getStatus() >= OrderStatus::Ready) existing->consumed = true;
            } else if (order.getStatus() < OrderStatus::Ready) {
                workshop.partRequests.push_back({ order.getId(), part->getId(), true,
                    order.getStatus() >= OrderStatus::Ready });
            }
        }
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
