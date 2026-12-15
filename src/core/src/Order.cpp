#include "Order.h"

#include <algorithm>
#include <utility>

#include "Client.h"
#include "Dates.h"
#include "Exceptions.h"
#include "Master.h"
#include "Part.h"
#include "Watch.h"
#include "Workshop.h"

Order::Order(int id, Client* client, Watch* watch, Master* master, std::shared_ptr<Service> service, std::string acceptDate)
    : id(id), client(client), watch(watch), master(master), acceptDate(std::move(acceptDate)) {
    addService(std::move(service));
}

void Order::addService(std::shared_ptr<Service> service) {
    if (!service) throw InvalidInputException("service");
    services.push_back(std::move(service));
}

void Order::removeService(std::size_t index) {
    if (index >= services.size()) throw ObjectNotFoundException(static_cast<int>(index));
    if (services.size() == 1) throw InvalidInputException("Нельзя удалить единственную услугу заказа");
    services.erase(services.begin() + static_cast<std::ptrdiff_t>(index));
}

void Order::removeUsedPart(Part* part) {
    auto it = std::ranges::find(usedParts, part);
    if (it == usedParts.end()) throw ObjectNotFoundException(part ? part->getId() : 0);
    usedParts.erase(it);
}

int Order::maxComplexity() const {
    int result = 0;
    for (const auto& s : services) result = std::max(result, s->getComplexity());
    return result;
}

double Order::totalCost() const {
    double sum = 0;
    for (const auto& s : services) sum += s->calculateCost();
    for (const Part* p : usedParts) sum += p->getPrice();
    return sum;
}

double Order::estimatedLaborHours() const {
    double total = 0.0;
    for (const auto& service : services) total += service->getEstimatedLaborHours();
    return total;
}

int Order::deadlineDays() const {
    int days = 0;
    for (const auto& s : services) days += s->calculateDuration();
    return days;
}

std::string Order::plannedDate() const { return dates::addWorkdays(acceptDate, deadlineDays()); }

int Order::daysLeft(const std::string& today) const {
    return dates::daysBetween(today, plannedDate());
}

void Order::resolveLinks(Workshop& w) {
    client = &w.clients.findById(links.clientId);
    watch = &w.watches.findById(links.watchId);
    master = links.masterId != 0 ? &w.masters.findById(links.masterId) : nullptr;
    usedParts.clear();
    for (int partId : links.partIds) usedParts.push_back(&w.parts.findById(partId));
}
