#include "Service.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <iomanip>
#include <iostream>
#include <utility>

#include "ChronographRepairService.h"
#include "Exceptions.h"
#include "MechanicalRepairService.h"
#include "QuartzRepairService.h"

Service::Service(std::string name, double baseCost, int complexity, double estimatedLaborHours,
    int minimumTechnologyDays)
    : name_(std::move(name)), baseCost_(baseCost), complexity_(complexity),
      estimatedLaborHours_(estimatedLaborHours), minimumTechnologyDays_(minimumTechnologyDays) {

    if (name_.empty()) throw InvalidInputException("name");
    if (baseCost_ < 0) throw InvalidInputException("baseCost");
    if (complexity < 1 || complexity > 5) throw InvalidInputException("complexity");
    if (!std::isfinite(estimatedLaborHours_) || estimatedLaborHours_ < 0.25 || estimatedLaborHours_ > 80.0)
        throw InvalidInputException("estimatedLaborHours");
    if (minimumTechnologyDays_ < 0 || minimumTechnologyDays_ > 365)
        throw InvalidInputException("minimumTechnologyDays");
}

void Service::writeCommon(std::ostream& os, const char* typeTag) const {
    os << typeTag << ' ' << std::quoted(name_) << ' '
        << std::format("{:.10g}", baseCost_) << ' ' << complexity_ << ' ';
}

std::shared_ptr<Service> Service::read(std::istream& is, int serializationVersion) {
    std::string tag;
    std::string name;
    double base = 0;
    double extra = 0;
    double laborHours = 0.0;
    int minimumTechnologyDays = 0;
    int cx = 0;
    if (!(is >> tag >> std::quoted(name) >> base >> cx >> extra)) return nullptr;
    if (serializationVersion >= 2) {
        if (!(is >> laborHours)) return nullptr;
    } else {
        const int additionalUnits = tag == "quartz" ? 0 : static_cast<int>(extra);
        laborHours = static_cast<double>(cx + additionalUnits) * 1.25;
        laborHours = std::max(0.25, laborHours);
    }
    if (serializationVersion >= 3 && !(is >> minimumTechnologyDays)) return nullptr;
    try {
        if (tag == "quartz")      return std::make_shared<QuartzRepairService>(name, base, cx, laborHours, minimumTechnologyDays);
        if (tag == "mechanical")  return std::make_shared<MechanicalRepairService>(name, base, cx, static_cast<int>(extra), laborHours, minimumTechnologyDays);
        if (tag == "chronograph") return std::make_shared<ChronographRepairService>(name, base, cx, static_cast<int>(extra), laborHours, minimumTechnologyDays);
    }
    catch (const InvalidInputException&) {
        return nullptr;
    }
    return nullptr;
}
