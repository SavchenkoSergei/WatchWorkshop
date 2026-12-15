#include "ServiceCatalog.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <charconv>
#include <format>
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

    double legacyLaborHours(const std::string& mechanism, const std::string& name) {
        if (mechanism == "кварцевый") {
            if (name == "Диагностика") return 0.50;
            if (name == "Замена элемента питания" || name == "Замена ремешка или браслета") return 0.25;
            if (name == "Замена стекла") return 1.25;
            if (name == "Проверка и восстановление водозащиты") return 1.00;
            if (name == "Замена кварцевого механизма") return 1.50;
        } else if (mechanism == "механический") {
            if (name == "Диагностика") return 0.75;
            if (name == "Чистка и смазка механизма") return 4.00;
            if (name == "Регулировка хода") return 1.00;
            if (name == "Замена заводной головки и штока") return 1.50;
            if (name == "Замена заводной пружины") return 2.50;
            if (name == "Замена стекла") return 1.50;
            if (name == "Реставрация механизма") return 8.00;
        } else if (mechanism == "хронограф") {
            if (name == "Диагностика") return 1.00;
            if (name == "Чистка и смазка хронографа") return 6.00;
            if (name == "Настройка хронографа") return 2.00;
            if (name == "Замена толкателей и кнопок") return 1.50;
            if (name == "Ремонт календаря и фазы луны") return 3.00;
            if (name == "Замена стекла") return 2.00;
        }
        return 1.00;
    }

    bool validServiceTemplate(const ServiceTemplate& item) {
        if (item.name.empty() || item.name.size() > 80 || item.basePrice < 0 || !std::isfinite(item.basePrice) ||
            !std::isfinite(item.estimatedLaborHours) || item.estimatedLaborHours < 0.25 || item.estimatedLaborHours > 80.0)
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
    out << "SERVICES_V3 " << templates.size() << '\n';
    for (const ServiceTemplate& item : templates) {
        out << std::quoted(item.name) << ' ' << std::quoted(item.mechanism) << ' '
            << std::format("{:.10g}", item.basePrice) << ' ' << std::to_underlying(item.extra) << ' '
            << (item.standard ? 1 : 0) << ' ' << std::format("{:.10g}", item.estimatedLaborHours) << '\n';
    }
}

bool ServiceCatalog::readAll(std::istream& in) {
    std::string header;
    if (!(in >> header)) throw FileCorruptedException("service catalog");

    const bool version3 = header == "SERVICES_V3";
    const bool version2 = header == "SERVICES_V2" || version3;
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
        if (version3 && !(in >> item.estimatedLaborHours))
            throw FileCorruptedException("service catalog");
        if (!version3) item.estimatedLaborHours = legacyLaborHours(item.mechanism, item.name);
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
    int extraValue, double brandFactor, double estimatedLaborHours) {
    double base = std::round(t.basePrice * brandFactor * 100.0) / 100.0;
    std::string name = t.name;
    int level = 0;
    int functions = 0;
    const double laborHours = estimatedLaborHours > 0.0 ? estimatedLaborHours : t.estimatedLaborHours;
    switch (t.extra) {
        using enum ServiceExtra;
    case None: break;
    case Disassembly: level = extraValue; break;
    case Complications: functions = extraValue; break;
    }

    if (t.mechanism == "кварцевый") return std::make_shared<QuartzRepairService>(name, base, complexity, laborHours);
    if (t.mechanism == "механический") return std::make_shared<MechanicalRepairService>(name, base, complexity, level, laborHours);
    return std::make_shared<ChronographRepairService>(name, base, complexity, functions, laborHours);
}
