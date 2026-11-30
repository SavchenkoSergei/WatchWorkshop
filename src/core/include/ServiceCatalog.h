#pragma once
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "Service.h"

enum class ServiceExtra { None, Disassembly, Complications };

struct ServiceTemplate {
    std::string name;
    std::string mechanism;
    double basePrice;
    ServiceExtra extra;
};

struct BrandInfo {
    std::string title;
    double factor;
};

class ServiceCatalog {
public:
    static const std::vector<ServiceTemplate>& all();
    static std::vector<const ServiceTemplate*> forMechanism(std::string_view mechanismType);
    static BrandInfo brandInfo(std::string_view brand);

    static std::shared_ptr<Service> create(const ServiceTemplate& t, int complexity, int extraValue,
        double brandFactor);
};
