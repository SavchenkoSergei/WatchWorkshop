#pragma once

#include <string>

class Workshop;

// Coordinates reservations and the waiting queue for competing part requests.
class PartReservationManager {
public:
    explicit PartReservationManager(Workshop& workshop) : workshop_(workshop) {}

    void reconcilePartRequests(int partId, int requestingOrderId = 0);
    void reconcilePartsForOrder(int orderId);
    void addMasterNotification(int masterId, std::string message);

private:
    Workshop& workshop_;
};
