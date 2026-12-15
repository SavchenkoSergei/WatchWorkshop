#include "ServiceCatalog.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <charconv>
#include <string_view>
#include <iomanip>
#include <istream>
#include <ostream>
#include <stdexcept>
#include <sstream>
#include <utility>

#include "Watch.h"

#include "ChronographRepairService.h"
#include "Exceptions.h"
#include "MechanicalRepairService.h"
#include "QuartzRepairService.h"

namespace {
    std::vector<ServiceTemplate>& serviceTemplates() {
        static std::vector<ServiceTemplate> templates;
        return templates;
    }

    bool validServiceTemplate(const ServiceTemplate& item) {
        if (item.name.empty() || item.name.size() > 80 || item.basePrice < 0 || !std::isfinite(item.basePrice))
            return false;
        if (std::ranges::find(Watch::mechanismTypes(), item.mechanism) == Watch::mechanismTypes().end())
            return false;
        if (item.extra == ServiceExtra::Disassembly && item.mechanism != "механический") return false;
        if (item.extra == ServiceExtra::Complications && item.mechanism != "хронограф") return false;
        return true;
    }
}

const std::vector<ServiceTemplate>& ServiceCatalog::all() {
    return serviceTemplates();
}

void ServiceCatalog::setAllTemplates(std::vector<ServiceTemplate> templates) {
    serviceTemplates() = std::move(templates);
}

std::vector<const ServiceTemplate*> ServiceCatalog::forMechanism(std::string_view mechanismType) {
    std::vector<const ServiceTemplate*> result;
    for (const ServiceTemplate& item : all())
        if (item.mechanism == mechanismType) result.push_back(&item);
    return result;
}

void ServiceCatalog::writeAll(std::ostream& out) {
    const auto& templates = all();
    out << "SERVICES_V2 " << templates.size() << '\n';
    for (const ServiceTemplate& item : templates) {
        out << std::quoted(item.name) << ' ' << std::quoted(item.mechanism) << ' '
            << std::setprecision(10) << item.basePrice << ' ' << std::to_underlying(item.extra) << ' '
            << (item.standard ? 1 : 0) << '\n';
    }
}

bool ServiceCatalog::readAll(std::istream& in) {
    std::string header;
    if (!(in >> header)) throw FileCorruptedException("service catalog");

    const bool version2 = header == "SERVICES_V2";
    std::size_t count = 0;
    if (version2) {
        if (!(in >> count)) throw FileCorruptedException("service catalog");
    } else {
        const auto [ptr, error] = std::from_chars(header.data(), header.data() + header.size(), count);
        if (error != std::errc{} || ptr != header.data() + header.size())
            throw FileCorruptedException("service catalog");
    }
    if (count > 10000) throw FileCorruptedException("service catalog");

    std::vector<ServiceTemplate> loaded;
    loaded.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        ServiceTemplate item;
        int extra = 0;
        int standard = 0;
        if (!(in >> std::quoted(item.name) >> std::quoted(item.mechanism) >> item.basePrice >> extra))
            throw FileCorruptedException("service catalog");
        if (version2 && (!(in >> standard) || (standard != 0 && standard != 1)))
            throw FileCorruptedException("service catalog");
        if (extra < 0 || extra > 2) throw FileCorruptedException("service catalog");
        item.extra = static_cast<ServiceExtra>(extra);
        item.standard = standard == 1;
        if (!validServiceTemplate(item)) throw FileCorruptedException("service catalog");
        loaded.push_back(std::move(item));
    }
    setAllTemplates(std::move(loaded));
    return !version2;
}

namespace {
    std::string lowerAscii(std::string s) {
        for (char& c : s)
            if (static_cast<unsigned char>(c) < 0x80) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
    bool containsAny(std::string_view text, const std::vector<std::string>& words) {
        return std::ranges::any_of(words, [text](const std::string& w) {
            return text.contains(w);
            });
    }
}

BrandInfo ServiceCatalog::brandInfo(std::string_view brand) {
    static const std::vector<std::string> premium = { "rolex", "omega", "patek", "audemars", "cartier",
        "breitling", "iwc", "panerai", "hublot", "jaeger", "tag heuer", "longines" };
    static const std::vector<std::string> middle = { "tissot", "seiko", "citizen", "orient", "hamilton",
        "rado", "fossil", "certina", "mido", "bulova" };
    std::string b = lowerAscii(std::string(brand));
    if (containsAny(b, premium)) return { "премиум", 1.75 };
    if (containsAny(b, middle)) return { "средняя", 1.25 };
    return { "обычная", 1.0 };
}

std::shared_ptr<Service> ServiceCatalog::create(const ServiceTemplate& t, int complexity,
    int extraValue, double brandFactor) {
    double base = std::round(t.basePrice * brandFactor * 100.0) / 100.0;
    std::string name = t.name;
    int level = 0;
    int functions = 0;
    switch (t.extra) {
        using enum ServiceExtra;
    case None: break;
    case Disassembly: level = extraValue; break;
    case Complications: functions = extraValue; break;
    }

    if (t.mechanism == "кварцевый") return std::make_shared<QuartzRepairService>(name, base, complexity);
    if (t.mechanism == "механический") return std::make_shared<MechanicalRepairService>(name, base, complexity, level);
    return std::make_shared<ChronographRepairService>(name, base, complexity, functions);
}
