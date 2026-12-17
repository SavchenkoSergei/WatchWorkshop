#pragma once
#include <initializer_list>
#include <list>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Account.h"
#include "AccountManager.h"
#include "PartReservationManager.h"
#include "Client.h"
#include "FileStorage.h"
#include "LogEntry.h"
#include "Master.h"
#include "Order.h"
#include "Part.h"
#include "Repository.h"
#include "Watch.h"

using ClientRepo = Repository<Client, std::list<Client>>;
using WatchRepo = Repository<Watch, std::list<Watch>>;
using MasterRepo = Repository<Master, std::list<Master>>;
using PartRepo = Repository<Part, std::list<Part>>;
using OrderRepo = Repository<Order, std::vector<Order>>;
using AccountRepo = Repository<Account, std::list<Account>>;
using LogRepo = Repository<LogEntry, std::vector<LogEntry>>;

struct PartRequest {
    int orderId = 0;
    int partId = 0;
    bool allocated = false; // false: waiting; true: reserved and removed from free stock.
    bool consumed = false;  // true: installed; consumed parts are not returned on cancellation.
};

enum class PartRemovalDisposition {
    ReturnToStock,
    WriteOff
};

struct MasterNotification {
    int masterId = 0;
    std::string message;
};

struct PartRequestResult {
    bool allocatedToCurrentOrder = false;
    int allocatedOrderId = 0;
    int waitingRequests = 0;
    bool orderStillWaitingForParts = false;
};

struct PartQueueEntry {
    int orderId = 0;
    std::string masterName;
    // For a waiting request this is a conditional projection assuming the
    // requested part arrives now; it is not shown as the customer's due date.
    std::string plannedDate;
    std::string status;
    bool allocated = false;
    bool waitingForOtherParts = false;
};

// A single order segment assigned to a master's working day.
struct PlannedWorkSegment {
    int orderId = 0;
    double hours = 0.0;
    double remainingHours = 0.0;
};

struct PlannedWorkDay {
    double hours = 0.0;
    std::vector<PlannedWorkSegment> segments;
};

// Shared projection used by the order table, part queue and master calendar.
// Keys are master IDs and ISO-8601 working dates (yyyy-MM-dd).
struct WorkloadSchedule {
    std::map<int, std::map<std::string, PlannedWorkDay>> byMaster;
    std::map<int, std::string> projectedCompletion;
};

class Workshop {
public:
    struct Actor {
        std::string login = "система";
        Role role = Role::Admin;
        int masterId = 0;
    };

    explicit Workshop(std::string dataDir = "data");

    void setActor(const std::string& login, Role role, int masterId);
    const Actor& getActor() const { return actor; }

    void addClient(const Client& client);
    void addMaster(const Master& master);
    void acceptWatch(const Watch& watch);
    void updateClient(int id, const Client& client);
    void updateWatch(int id, const Watch& watch);
    void updateMaster(int id, const Master& master);

    bool addPart(const Part& part);
    void updatePart(int id, const Part& part);
    void adjustPartStock(int partId, int delta);

    void removeClient(int id);
    void removeWatch(int id);
    void removeMaster(int id);
    void removePart(int id);
    void removeOrder(int id);

    int createOrder(int clientId, int watchId, int masterId, std::shared_ptr<Service> service);
    int activeOrderId(int watchId) const;
    void assignMaster(int orderId, int masterId);

    // Recalculates each master's queue with an 8-hour working-day capacity.
    // Orders with unresolved part requests are paused and excluded from this schedule.
    WorkloadSchedule workloadSchedule(const std::string& today) const;
    // Returns a live forecast for an assigned active order, or the service-only
    // target date when the order has no assigned master or is already finished.
    std::string projectedPlannedDate(int orderId, const std::string& today) const;
    bool isWaitingForParts(int orderId) const;
    std::vector<std::string> waitingPartNamesForOrder(int orderId) const;
    // Previews a new order in the selected master's current queue without saving it.
    // minimumTechnologyDays is an optional catalog constraint, not derived from complexity.
    std::string previewPlannedDate(int masterId, const std::string& acceptDate,
        double laborHours, int minimumTechnologyDays, const std::string& today) const;
    void takeOrder(int orderId);
    void addService(int orderId, std::shared_ptr<Service> service);
    void removeService(int orderId, std::size_t serviceIndex);
    void addUsedPart(int orderId, int partId);
    PartRequestResult requestPartForOrder(int orderId, int partId);
    std::vector<PartQueueEntry> getPartQueue(int partId) const;
    std::vector<std::string> takeNotifications(int masterId);
    void removeUsedPart(int orderId, int partId, PartRemovalDisposition disposition);
    void markPartConsumed(int orderId, int partId);

    void changeStatus(int orderId, OrderStatus newStatus);
    static bool isStatusAllowed(Role actor, OrderStatus current, OrderStatus next);

    AccountManager& accountManager() { return accountManager_; }

    const std::string& getDataDir() const { return storage.getDataDir(); }
    void saveAll() const { storage.saveAll(*this); }
    void loadAll() { storage.loadAll(*this); }

private:
    ClientRepo clients;
    WatchRepo watches;
    MasterRepo masters;
    OrderRepo orders;
    PartRepo parts;
    AccountRepo accounts;
    LogRepo actionLog;
    std::vector<PartRequest> partRequests;
    std::vector<MasterNotification> notifications;

    FileStorage storage;
    Actor actor;
    PartReservationManager partReservationManager;
    AccountManager accountManager_;

    friend class FileStorage;
    friend class Order;
    friend class Watch;
    friend class MainWindow;
    friend class WorkshopTests;
    friend class DialogController;
    friend class MainWindowDialogs;
    friend class PartReservationManager;
    friend class AccountManager;
};