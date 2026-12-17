#pragma once
#include <charconv>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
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

    friend std::istream& operator>>(std::istream& is, Order& order) {
        std::string firstToken;
        if (!(is >> firstToken)) return is;
        return order.readFrom(is, firstToken, serializationVersion(firstToken));
    }

private:
    static int serializationVersion(std::string_view token) {
        if (token == "ORDER_V4") return 4;
        if (token == "ORDER_V3") return 3;
        if (token == "ORDER_V2") return 2;
        return 1;
    }

    bool readId(std::istream& is, std::string_view firstToken, int version) {
        if (version >= 2) return static_cast<bool>(is >> id);
        const auto [end, error] = std::from_chars(firstToken.data(),
            firstToken.data() + firstToken.size(), id);
        if (error == std::errc{} && end == firstToken.data() + firstToken.size()) return true;
        is.setstate(std::ios::failbit);
        return false;
    }

    bool readHeader(std::istream& is, int version, int& statusValue, std::size_t& serviceCount) {
        if (!(is >> links.clientId >> links.watchId >> links.masterId
            >> std::quoted(acceptDate) >> std::quoted(issueDate) >> statusValue)) return false;
        if (version >= 4) return static_cast<bool>(is >> workStarted >> serviceCount);
        workStarted = statusValue >= std::to_underlying(OrderStatus::InProgress);
        return static_cast<bool>(is >> serviceCount);
    }

    bool readServices(std::istream& is, std::size_t serviceCount, int version) {
        services.clear();
        for (std::size_t index = 0; index < serviceCount; ++index) {
            auto service = Service::read(is, version);
            if (!service) {
                is.setstate(std::ios::failbit);
                return false;
            }
            services.push_back(std::move(service));
        }
        return true;
    }

    bool readPartIds(std::istream& is) {
        std::size_t partCount = 0;
        if (!(is >> partCount)) return false;
        if (partCount > 100000) {
            is.setstate(std::ios::failbit);
            return false;
        }
        links.partIds.assign(partCount, 0);
        for (int& partId : links.partIds) {
            if (!(is >> partId)) return false;
        }
        return true;
    }

    std::istream& readFrom(std::istream& is, const std::string& firstToken, int version) {
        if (!readId(is, firstToken, version)) return is;
        int statusValue = 0;
        std::size_t serviceCount = 0;
        if (!readHeader(is, version, statusValue, serviceCount)) return is;
        if (statusValue < 0 || statusValue > std::to_underlying(OrderStatus::Issued) ||
            serviceCount > 1000) {
            is.setstate(std::ios::failbit);
            return is;
        }
        status = static_cast<OrderStatus>(statusValue);
        if (status >= OrderStatus::InProgress) workStarted = true;
        if (!readServices(is, serviceCount, version)) return is;
        readPartIds(is);
        return is;
    }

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
