#include "QuartzRepairService.h"

#include <iostream>

QuartzRepairService::QuartzRepairService(std::string name, double baseCost, int complexity,
    double estimatedLaborHours, int minimumTechnologyDays)
    : Service(std::move(name), baseCost, complexity, estimatedLaborHours, minimumTechnologyDays) {}

double QuartzRepairService::calculateCost() const { return baseWithComplexity(); }

void QuartzRepairService::write(std::ostream& os) const {
    writeCommon(os, "quartz");
    os << 0 << ' ' << getEstimatedLaborHours() << ' ' << minimumTechnologyDays() << ' ';
}
