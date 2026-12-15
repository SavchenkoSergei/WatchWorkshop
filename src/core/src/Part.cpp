#include "Part.h"

#include <ranges>
#include <utility>

#include "Exceptions.h"
#include "Validation.h"
#include "Watch.h"

namespace {
    bool matches(const PartFitment& fitment, const Watch& watch) {
        const bool brandMatches = fitment.brand.empty() ||
            validation::foldCase(fitment.brand) == validation::foldCase(watch.getBrand());
        const bool modelMatches = fitment.model.empty() ||
            validation::foldCase(fitment.model) == validation::foldCase(watch.getModel());
        return brandMatches && modelMatches;
    }

    std::string describeFitments(const std::vector<PartFitment>& fitments) {
        std::string result;
        for (const PartFitment& fitment : fitments) {
            if (!result.empty()) result += "; ";
            result += fitment.brand.empty() ? "любая марка" : fitment.brand;
            if (!fitment.model.empty()) result += " " + fitment.model;
            else result += " (любая модель)";
        }
        return result;
    }
}

Part::Part(int id, std::string name, std::string category, int quantity, double price,
           std::vector<PartFitment> originalFor, std::vector<PartFitment> compatibleWith)
    : id(id), name(std::move(name)), category(std::move(category)), quantity(quantity), price(price),
      originalFor(std::move(originalFor)), fitments(std::move(compatibleWith)) {
}

Part::Part(int id, std::string name, std::string category, int quantity, double price,
           std::string oemBrand, std::vector<PartFitment> fitments)
    : id(id), name(std::move(name)), category(std::move(category)), quantity(quantity), price(price),
      fitments(std::move(fitments)) {
    if (!oemBrand.empty()) {
        for (const PartFitment& fitment : this->fitments)
            if (validation::foldCase(fitment.brand) == validation::foldCase(oemBrand))
                originalFor.push_back(fitment);
    }
}

Part::Part(int id, std::string name, std::string category, int quantity, double price,
           std::string compatibleBrand, std::string compatibleModel, bool original)
    : id(id), name(std::move(name)), category(std::move(category)), quantity(quantity), price(price) {
    if (!compatibleBrand.empty() || !compatibleModel.empty()) {
        const PartFitment fitment{ std::move(compatibleBrand), std::move(compatibleModel) };
        fitments.push_back(fitment);
        if (original) originalFor.push_back(fitment);
    }
}

bool Part::isCompatibleWith(const Watch& watch) const {
    return std::ranges::any_of(fitments, [&watch](const PartFitment& fitment) {
        return matches(fitment, watch);
    }) || isOriginalFor(watch);
}

bool Part::isOriginalFor(const Watch& watch) const {
    return std::ranges::any_of(originalFor, [&watch](const PartFitment& fitment) {
        return matches(fitment, watch);
    });
}

bool Part::hasSameFitmentDefinition(const Part& other) const {
    return originalFor == other.originalFor && fitments == other.fitments;
}

std::string Part::fitmentDescription() const {
    std::vector<PartFitment> allCompatible = fitments;
    for (const PartFitment& original : originalFor)
        if (std::ranges::find(allCompatible, original) == allCompatible.end())
            allCompatible.push_back(original);
    return describeFitments(allCompatible);
}

std::string Part::originalFitmentDescription() const {
    return describeFitments(originalFor);
}

void Part::addStock(int qty) {
    if (qty <= 0) throw InvalidInputException("qty");
    quantity += qty;
}

void Part::writeOff(int qty) {
    if (qty <= 0) throw InvalidInputException("qty");
    if (qty > quantity) throw OutOfStockException(name);
    quantity -= qty;
}

bool Part::operator==(const Part& other) const { return id == other.id; }

std::strong_ordering Part::operator<=>(const Part& other) const {
    if (auto comparison = name <=> other.name; comparison != 0) return comparison;
    return category <=> other.category;
}
