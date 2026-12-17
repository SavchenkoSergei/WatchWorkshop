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
    // For a waiting request this is a conditional projection assuming the
    // requested part arrives now; it is not shown as the customer's due date.
    std::string plannedDate;
    std::string status;
    bool allocated = false;
    bool waitingForOtherParts = false;
};

// Coordinates reservations and the waiting queue for competing part requests.
class PartReservationManager {
public:
    explicit PartReservationManager(Workshop& workshop) : workshop_(workshop) {}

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
