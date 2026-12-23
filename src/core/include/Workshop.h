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
#include "PartReservation.h"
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
    bool allocated = false;
    bool consumed = false;
};

struct MasterNotification {
    int masterId = 0;
    std::string message;
};

struct PlannedWorkSegment {
    int orderId = 0;
    double hours = 0.0;
    double remainingHours = 0.0;
};

struct PlannedWorkDay {
    double hours = 0.0;
    std::vector<PlannedWorkSegment> segments;
};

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
    void recordAuditEvent(const std::string& login, Role role,
        const std::string& action, const std::string& details);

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

    WorkloadSchedule workloadSchedule(const std::string& today) const;

    std::string projectedPlannedDate(int orderId, const std::string& today) const;
    bool isWaitingForParts(int orderId) const;
    std::vector<std::string> waitingPartNamesForOrder(int orderId) const;

    std::string previewPlannedDate(int masterId, const std::string& acceptDate,
        double laborHours, int minimumTechnologyDays, const std::string& today) const;
    void takeOrder(int orderId);
    void addService(int orderId, std::shared_ptr<Service> service);
    void removeService(int orderId, std::size_t serviceIndex);

    void changeStatus(int orderId, OrderStatus newStatus);
    static bool isStatusAllowed(Role actor, OrderStatus current, OrderStatus next);

    AccountManager& accountManager() { return accountManager_; }
    PartReservation& partReservations() { return partReservation; }
    const PartReservation& partReservations() const { return partReservation; }
    FileStorage& persistence() { return storage; }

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
    PartReservation partReservation;
    AccountManager accountManager_;

    friend class FileStorage;
    friend class Order;
    friend class Watch;
    friend class MainWindow;
    friend class WorkshopTests;
    friend class DialogController;
    friend class MainWindowDialogs;
    friend class PartReservation;
    friend class AccountManager;
};
