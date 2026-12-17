#pragma once

#include <iosfwd>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Service.h"

enum class ServiceExtra { None, Disassembly, Complications };

struct ServiceTemplate {
    std::string name;
    std::string mechanism;
    double basePrice = 0;
    ServiceExtra extra = ServiceExtra::None;
    bool standard = false;
    double estimatedLaborHours = 1.0;
    int minimumTechnologyDays = 0; // 0 = no mandatory technological waiting period
};

struct BrandInfo {
    std::string title;
    double factor;
};

class ServiceCatalog {
public:
    // Every service definition, including standard ones, is loaded from services.txt.
    static const std::vector<ServiceTemplate>& all();
    static void setAllTemplates(std::vector<ServiceTemplate> templates);
    static std::vector<const ServiceTemplate*> forMechanism(std::string_view mechanismType);
    static BrandInfo brandInfo(std::string_view brand);
    // Estimates actual master labor time from the catalog baseline and order parameters.
    // Complexity adds 20% per level above 1; each extra unit above the first adds 15 minutes.
    static double estimateLaborHours(const ServiceTemplate& t, int complexity, int extraValue);
    static std::shared_ptr<Service> create(const ServiceTemplate& t, int complexity, int extraValue,
        double brandFactor);
    static void writeAll(std::ostream& out);
    // Returns true when an old custom-only services.txt format was read.
    static bool readAll(std::istream& in);
};
