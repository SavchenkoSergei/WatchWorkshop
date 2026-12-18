#pragma once

#include <string>
#include <vector>

class Workshop;

enum class PartRemovalDisposition {
    ReturnToStock,
    WriteOff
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

    std::string plannedDate;
    std::string status;
    bool allocated = false;
    bool waitingForOtherParts = false;
};

class PartReservation {
public:
    explicit PartReservation(Workshop& workshop) : workshop_(workshop) {}

    bool reconcilePartRequests(int partId, int requestingOrderId = 0);
    void reconcileAllPartRequests();
    void addMasterNotification(int masterId, std::string message);
    PartRequestResult requestPartForOrder(int orderId, int partId);
    std::vector<PartQueueEntry> getPartQueue(int partId) const;
    std::vector<std::string> takeNotifications(int masterId);
    void removeUsedPart(int orderId, int partId, PartRemovalDisposition disposition);
    void markPartConsumed(int orderId, int partId);

private:
    Workshop& workshop_;
};
