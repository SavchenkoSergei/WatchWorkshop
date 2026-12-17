#pragma once
#include <iosfwd>
#include <memory>
#include <string>

class Service {
public:
    Service(std::string name, double baseCost, int complexity, double estimatedLaborHours = 1.0,
        int minimumTechnologyDays = 0);
    virtual ~Service() = default;

    virtual double calculateCost() const = 0;
    double getEstimatedLaborHours() const { return estimatedLaborHours_; }
    // Optional minimum lead time configured in the catalog; it is not the labor forecast.
    int minimumTechnologyDays() const { return minimumTechnologyDays_; }
    virtual void write(std::ostream& os) const = 0;
    // Version 1: legacy service records; version 2: labor estimate; version 3: + technology minimum.
    static std::shared_ptr<Service> read(std::istream& is, int serializationVersion = 1);

    const std::string& getName() const { return name_; }
    double getBaseCost() const { return baseCost_; }
    int getComplexity() const { return complexity_; }

protected:
    static constexpr double kComplexityRate = 0.2;

    double baseWithComplexity() const { return baseCost_ * (1.0 + kComplexityRate * complexity_); }
    void writeCommon(std::ostream& os, const char* typeTag) const;

private:
    std::string name_;
    double baseCost_;
    int complexity_;
    double estimatedLaborHours_;
    int minimumTechnologyDays_ = 0;
};
