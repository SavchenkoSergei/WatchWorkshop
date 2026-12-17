#pragma once
#include <charconv>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "Client.h"
#include "Master.h"
#include "OrderStatus.h"
#include "Part.h"
#include "Service.h"
#include "Watch.h"

class Workshop;

struct OrderLinks {
    int clientId = 0;
    int watchId = 0;
    int masterId = 0;
    std::vector<int> partIds;
};

class Order {
public:
    Order() = default;
    Order(int id, Client* client, Watch* watch, Master* master,
        std::shared_ptr<Service> service, std::string acceptDate);

    int getId() const { return id; }
    Client* getClient() const { return client; }
    Watch* getWatch() const { return watch; }
    Master* getMaster() const { return master; }
    const std::vector<std::shared_ptr<Service>>& getServices() const { return services; }
    OrderStatus getStatus() const { return status; }
    const std::string& getAcceptDate() const { return acceptDate; }
    const std::string& getIssueDate() const { return issueDate; }
    std::span<const Part* const> getUsedParts() const { return usedParts; }
    std::span<Part* const> getUsedParts() { return usedParts; }


    void setStatus(OrderStatus newStatus) {
        status = newStatus;
        if (newStatus >= OrderStatus::InProgress) workStarted = true;
    }
    bool hasStartedWork() const { return workStarted; }
    void markWorkStarted() { workStarted = true; }
    void setIssueDate(std::string date) { issueDate = std::move(date); }
    void assignMaster(Master* m) { master = m; }
    void addService(std::shared_ptr<Service> service);
    void removeService(std::size_t index);
    void addUsedPart(Part* part) { usedParts.push_back(part); }
    void removeUsedPart(Part* part);

    int maxComplexity() const;
    bool isComplex() const { return maxComplexity() >= complexThreshold; }
    static constexpr int complexThreshold = 4;

    double totalCost() const;
    double estimatedLaborHours() const;
    int minimumTechnologyDays() const;
    // Lower-bound date from explicitly configured technological waiting only;
    // the actual forecast is calculated by Workshop from the assigned master's queue.
    std::string minimumTechnologyDate() const;

    void resolveLinks(Workshop& w);

    bool operator==(const Order& other) const { return id == other.id; }

    friend std::ostream& operator<<(std::ostream& os, const Order& o) {
        os << "ORDER_V4 " << o.id << ' ' << (o.client ? o.client->getId() : o.links.clientId) << ' '
            << (o.watch ? o.watch->getId() : o.links.watchId) << ' '
            << (o.master ? o.master->getId() : 0) << ' ' << std::quoted(o.acceptDate) << ' '
            << std::quoted(o.issueDate) << ' ' << std::to_underlying(o.status) << ' '
            << o.workStarted << ' ' << o.services.size() << ' ';
        for (const auto& s : o.services) s->write(os);
        os << o.usedParts.size();
        for (const Part* p : o.usedParts) os << ' ' << p->getId();
        return os << '\n';
    }

    friend std::istream& operator>>(std::istream& is, Order& o) {
        std::string firstToken;
        if (!(is >> firstToken)) return is;
        const int serializationVersion = firstToken == "ORDER_V4" ? 4 :
            (firstToken == "ORDER_V3" ? 3 : (firstToken == "ORDER_V2" ? 2 : 1));
        if (serializationVersion >= 2) {
            if (!(is >> o.id)) return is;
        } else {
            const auto [end, error] = std::from_chars(firstToken.data(),
                firstToken.data() + firstToken.size(), o.id);
            if (error != std::errc{} || end != firstToken.data() + firstToken.size()) {
                is.setstate(std::ios::failbit);
                return is;
            }
        }
        int st = 0;
        std::size_t n = 0;
        if (!(is >> o.links.clientId >> o.links.watchId >> o.links.masterId
            >> std::quoted(o.acceptDate) >> std::quoted(o.issueDate) >> st)) return is;
        if (serializationVersion >= 4) {
            if (!(is >> o.workStarted >> n)) return is;
        } else {
            o.workStarted = st >= std::to_underlying(OrderStatus::InProgress);
            if (!(is >> n)) return is;
        }
        if (st < 0 || st > std::to_underlying(OrderStatus::Issued)) {
            is.setstate(std::ios::failbit);
            return is;
        }
        if (n > 1000) {
            is.setstate(std::ios::failbit);
            return is;
        }
        o.status = static_cast<OrderStatus>(st);
        if (o.status >= OrderStatus::InProgress) o.workStarted = true;
        o.services.clear();
        for (std::size_t i = 0; i < n; ++i) {
            auto s = Service::read(is, serializationVersion);
            if (!s) {
                is.setstate(std::ios::failbit);
                return is;
            }
            o.services.push_back(std::move(s));
        }
        if (!(is >> n)) return is;
        if (n > 100000) {
            is.setstate(std::ios::failbit);
            return is;
        }
        o.links.partIds.assign(n, 0);
        for (int& id : o.links.partIds) is >> id;
        return is;
    }

private:
    int id = 0;
    Client* client = nullptr;
    Watch* watch = nullptr;
    Master* master = nullptr;
    std::vector<std::shared_ptr<Service>> services;
    OrderStatus status = OrderStatus::Accepted;
    // Monotonic fact: once work has started, later administrative status changes
    // must not make the order's reservations available for redistribution.
    bool workStarted = false;
    std::string acceptDate;
    std::string issueDate;
    OrderLinks links;
    std::vector<Part*> usedParts;
};
