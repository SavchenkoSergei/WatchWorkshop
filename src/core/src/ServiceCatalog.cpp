#include "ServiceCatalog.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string_view>

#include "ChronographRepairService.h"
#include "Exceptions.h"
#include "MechanicalRepairService.h"
#include "QuartzRepairService.h"

const std::vector<ServiceTemplate>& ServiceCatalog::all() {
    using enum ServiceExtra;
    static const std::vector<ServiceTemplate> list = {
        {"Диагностика", "кварцевый", 10, None},
        {"Замена элемента питания", "кварцевый", 8, None},
        {"Замена стекла", "кварцевый", 25, None},
        {"Замена ремешка или браслета", "кварцевый", 12, None},
        {"Проверка и восстановление водозащиты", "кварцевый", 30, None},
        {"Замена кварцевого механизма", "кварцевый", 45, None},

        {"Диагностика", "механический", 15, None},
        {"Чистка и смазка механизма", "механический", 60, Disassembly},
        {"Регулировка хода", "механический", 40, None},
        {"Замена заводной головки и штока", "механический", 35, None},
        {"Замена заводной пружины", "механический", 55, Disassembly},
        {"Замена стекла", "механический", 30, None},
        {"Реставрация механизма", "механический", 120, Disassembly},

        {"Диагностика", "хронограф", 20, None},
        {"Чистка и смазка хронографа", "хронограф", 100, Complications},
        {"Настройка хронографа", "хронограф", 70, Complications},
        {"Замена толкателей и кнопок", "хронограф", 50, None},
        {"Ремонт календаря и фазы луны", "хронограф", 80, Complications},
        {"Замена стекла", "хронограф", 35, None},
    };
    return list;
}

std::vector<const ServiceTemplate*> ServiceCatalog::forMechanism(std::string_view mechanismType) {
    std::vector<const ServiceTemplate*> result;
    for (const ServiceTemplate& t : all())
        if (t.mechanism == mechanismType) result.push_back(&t);
    return result;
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
