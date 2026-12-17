#include "ServiceCatalog.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <charconv>
#include <format>
#include <string_view>
#include <iomanip>
#include <istream>
#include <limits>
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

    struct LegacyLaborDefault {
        std::string_view mechanism;
        std::string_view name;
        double hours;
    };

    double legacyLaborHours(std::string_view mechanism, std::string_view name) {
        static constexpr std::array defaults{
            LegacyLaborDefault{ "кварцевый", "Диагностика", 0.50 },
            LegacyLaborDefault{ "кварцевый", "Замена элемента питания", 0.25 },
            LegacyLaborDefault{ "кварцевый", "Замена ремешка или браслета", 0.25 },
            LegacyLaborDefault{ "кварцевый", "Замена стекла", 1.25 },
            LegacyLaborDefault{ "кварцевый", "Проверка и восстановление водозащиты", 1.00 },
            LegacyLaborDefault{ "кварцевый", "Замена кварцевого механизма", 1.50 },
            LegacyLaborDefault{ "механический", "Диагностика", 0.75 },
            LegacyLaborDefault{ "механический", "Чистка и смазка механизма", 4.00 },
            LegacyLaborDefault{ "механический", "Регулировка хода", 1.00 },
            LegacyLaborDefault{ "механический", "Замена заводной головки и штока", 1.50 },
            LegacyLaborDefault{ "механический", "Замена заводной пружины", 2.50 },
            LegacyLaborDefault{ "механический", "Замена стекла", 1.50 },
            LegacyLaborDefault{ "механический", "Реставрация механизма", 8.00 },
            LegacyLaborDefault{ "хронограф", "Диагностика", 1.00 },
            LegacyLaborDefault{ "хронограф", "Чистка и смазка хронографа", 6.00 },
            LegacyLaborDefault{ "хронограф", "Настройка хронографа", 2.00 },
            LegacyLaborDefault{ "хронограф", "Замена толкателей и кнопок", 1.50 },
            LegacyLaborDefault{ "хронограф", "Ремонт календаря и фазы луны", 3.00 },
            LegacyLaborDefault{ "хронограф", "Замена стекла", 2.00 }
        };
        const auto match = std::ranges::find_if(defaults, [mechanism, name](const LegacyLaborDefault& item) {
            return item.mechanism == mechanism && item.name == name;
        });
        return match == defaults.end() ? 1.00 : match->hours;
    }

    struct CatalogFormat {
        std::size_t count = 0;
        int requiredVersion = 0; // 0 = infer from each row, 2/3 = explicit header.
    };

    struct ParsedServiceTemplate {
        ServiceTemplate item;
        int version = 1;
    };

    struct OptionalServiceFields {
        int standard = 0;
        bool hasStandard = false;
        bool hasLaborHours = false;
        bool hasMinimumTechnologyDays = false;
    };

    void readOptionalServiceFields(
        std::istringstream& row, ServiceTemplate& item, OptionalServiceFields& fields) {
        row >> std::ws;
        if (row.eof()) return;

        if (!(row >> fields.standard) || (fields.standard != 0 && fields.standard != 1))
            throw FileCorruptedException("service catalog");
        fields.hasStandard = true;

        row >> std::ws;
        if (row.eof()) return;

        if (!(row >> item.estimatedLaborHours))
            throw FileCorruptedException("service catalog");
        fields.hasLaborHours = true;

        row >> std::ws;
        if (row.eof()) return;

        if (!(row >> item.minimumTechnologyDays))
            throw FileCorruptedException("service catalog");
        fields.hasMinimumTechnologyDays = true;

        row >> std::ws;
        if (!row.eof()) throw FileCorruptedException("service catalog");
    }

    bool validServiceTemplate(const ServiceTemplate& item) {
        if (item.name.empty() || item.name.size() > 80 || item.basePrice < 0 || !std::isfinite(item.basePrice) ||
            !std::isfinite(item.estimatedLaborHours) || item.estimatedLaborHours < 0.25 || item.estimatedLaborHours > 80.0 ||
            item.minimumTechnologyDays < 0 || item.minimumTechnologyDays > 365)
            return false;
        if (std::ranges::find(Watch::mechanismTypes(), item.mechanism) == Watch::mechanismTypes().end())
            return false;
        if (item.extra == ServiceExtra::Disassembly && item.mechanism != "механический") return false;
        if (item.extra == ServiceExtra::Complications && item.mechanism != "хронограф") return false;
        return true;
    }

    CatalogFormat readCatalogFormat(std::istream& in) {
        std::string header;
        if (!(in >> header)) throw FileCorruptedException("service catalog");

        CatalogFormat format;
        if (header == "SERVICES_V2") {
            format.requiredVersion = 2;
        } else if (header == "SERVICES_V3") {
            format.requiredVersion = 3;
        } else if (header == "SERVICES_V4") {
            format.requiredVersion = 4;
        } else {
            const auto [ptr, error] = std::from_chars(header.data(), header.data() + header.size(), format.count);
            if (error != std::errc{} || ptr != header.data() + header.size())
                throw FileCorruptedException("service catalog");
        }

        if (format.requiredVersion != 0 && !(in >> format.count))
            throw FileCorruptedException("service catalog");
        if (format.count > 10000) throw FileCorruptedException("service catalog");
        in.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        return format;
    }

    ParsedServiceTemplate readServiceTemplate(std::istream& in, const CatalogFormat& format) {
        std::string line;
        while (std::getline(in, line)) {
            if (line.find_first_not_of(" \t\r") != std::string::npos) break;
        }
        if (!in && line.empty()) throw FileCorruptedException("service catalog");

        std::istringstream row(line);
        ParsedServiceTemplate parsed;
        ServiceTemplate& item = parsed.item;
        int extra = 0;
        if (!(row >> std::quoted(item.name) >> std::quoted(item.mechanism) >> item.basePrice >> extra))
            throw FileCorruptedException("service catalog");

        OptionalServiceFields optionalFields;
        readOptionalServiceFields(row, item, optionalFields);

        parsed.version = 1;
        if (optionalFields.hasStandard) parsed.version = 2;
        if (optionalFields.hasLaborHours) parsed.version = 3;
        if (optionalFields.hasMinimumTechnologyDays) parsed.version = 4;
        if (format.requiredVersion != 0 && parsed.version != format.requiredVersion)
            throw FileCorruptedException("service catalog");

        if (!optionalFields.hasLaborHours)
            item.estimatedLaborHours = legacyLaborHours(item.mechanism, item.name);
        if (extra < 0 || extra > 2) throw FileCorruptedException("service catalog");
        item.extra = static_cast<ServiceExtra>(extra);
        item.standard = optionalFields.hasStandard && optionalFields.standard == 1;
        if (!validServiceTemplate(item)) throw FileCorruptedException("service catalog");
        return parsed;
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
    out << "SERVICES_V4\n" << templates.size() << '\n';
    for (const ServiceTemplate& item : templates) {
        out << std::quoted(item.name) << ' ' << std::quoted(item.mechanism) << ' '
            << std::format("{:.10g}", item.basePrice) << ' ' << std::to_underlying(item.extra) << ' '
            << (item.standard ? 1 : 0) << ' ' << std::format("{:.10g}", item.estimatedLaborHours) << ' '
            << item.minimumTechnologyDays << '\n';
    }
}

bool ServiceCatalog::readAll(std::istream& in) {
    const CatalogFormat format = readCatalogFormat(in);
    std::vector<ServiceTemplate> loaded;
    loaded.reserve(format.count);
    int detectedVersion = format.requiredVersion;
    for (std::size_t index = 0; index < format.count; ++index) {
        ParsedServiceTemplate parsed = readServiceTemplate(in, format);
        if (detectedVersion == 0) detectedVersion = parsed.version;
        else if (parsed.version != detectedVersion) throw FileCorruptedException("service catalog");
        loaded.push_back(std::move(parsed.item));
    }
    setAllTemplates(std::move(loaded));
    // Legacy catalogs did not contain the standard flag or labor-hour estimate.
    // Empty unversioned catalogs are treated as legacy so the defaults can be restored.
    return format.requiredVersion == 0 && (detectedVersion == 0 || detectedVersion == 1);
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

double ServiceCatalog::estimateLaborHours(const ServiceTemplate& t, int complexity, int extraValue) {
    if (complexity < 1 || complexity > 5)
        throw InvalidInputException("complexity");
    if (!std::isfinite(t.estimatedLaborHours) || t.estimatedLaborHours < 0.25 || t.estimatedLaborHours > 80.0)
        throw InvalidInputException("estimatedLaborHours");

    switch (t.extra) {
        using enum ServiceExtra;
    case None:
        if (extraValue != 0) throw InvalidInputException("extraValue");
        break;
    case Disassembly:
        if (extraValue < 1 || extraValue > 3) throw InvalidInputException("disassemblyLevel");
        break;
    case Complications:
        if (extraValue < 1 || extraValue > 10) throw InvalidInputException("complicationCount");
        break;
    }

    // The catalog value is the baseline estimate for complexity level 1 and
    // the first optional unit (where the service type has an additional parameter).
    constexpr double complexityIncreasePerLevel = 0.20;
    constexpr double extraUnitHours = 0.25; // 15 minutes
    const int additionalUnits = t.extra == ServiceExtra::None ? 0 : std::max(0, extraValue - 1);
    const double rawHours = t.estimatedLaborHours *
        (1.0 + complexityIncreasePerLevel * static_cast<double>(complexity - 1)) +
        extraUnitHours * static_cast<double>(additionalUnits);

    // Keep hundredth-hour precision: the service catalog may contain estimates
    // that are not multiples of 15 minutes (for example, 0.75 * 1.20 = 0.90).
    const double roundedHours = std::round(rawHours * 100.0) / 100.0;
    if (!std::isfinite(roundedHours) || roundedHours < 0.25 || roundedHours > 80.0)
        throw InvalidInputException("Расчётная трудоёмкость должна быть от 0,25 до 80 часов");
    return roundedHours;
}

std::shared_ptr<Service> ServiceCatalog::create(const ServiceTemplate& t, int complexity,
    int extraValue, double brandFactor) {
    const double base = std::round(t.basePrice * brandFactor * 100.0) / 100.0;
    const std::string name = t.name;
    int level = 0;
    int functions = 0;
    const double laborHours = estimateLaborHours(t, complexity, extraValue);
    switch (t.extra) {
        using enum ServiceExtra;
    case None: break;
    case Disassembly: level = extraValue; break;
    case Complications: functions = extraValue; break;
    }

    if (t.mechanism == "кварцевый")
        return std::make_shared<QuartzRepairService>(name, base, complexity, laborHours, t.minimumTechnologyDays);
    if (t.mechanism == "механический")
        return std::make_shared<MechanicalRepairService>(name, base, complexity, level, laborHours, t.minimumTechnologyDays);
    return std::make_shared<ChronographRepairService>(name, base, complexity, functions, laborHours,
        t.minimumTechnologyDays);
}
