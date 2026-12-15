#pragma once

#include <compare>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

class Watch;

struct PartFitment {
    std::string brand;
    std::string model;

    bool operator==(const PartFitment&) const = default;
};

class Part {
public:
    Part() = default;
    Part(int id, std::string name, std::string category, int quantity, double price,
         std::vector<PartFitment> originalFor, std::vector<PartFitment> compatibleWith);

    // Compatibility constructor for the previous OEM-brand based model.
    Part(int id, std::string name, std::string category, int quantity, double price,
         std::string oemBrand, std::vector<PartFitment> fitments);

    // Legacy constructor retained for reading and migrating the original parts.txt format.
    Part(int id, std::string name, std::string category, int quantity, double price,
         std::string compatibleBrand, std::string compatibleModel, bool original);

    int getId() const { return id; }
    void setId(int newId) { id = newId; }
    const std::string& getName() const { return name; }
    const std::string& getCategory() const { return category; }
    int getQuantity() const { return quantity; }
    double getPrice() const { return price; }
    const std::vector<PartFitment>& getOriginalFor() const { return originalFor; }
    const std::vector<PartFitment>& getFitments() const { return fitments; }

    bool isCompatibleWith(const Watch& watch) const;
    bool isOriginalFor(const Watch& watch) const;
    bool hasSameFitmentDefinition(const Part& other) const;
    std::string fitmentDescription() const;
    std::string originalFitmentDescription() const;

    void addStock(int qty);
    void writeOff(int qty);

    bool operator==(const Part& other) const;
    std::strong_ordering operator<=>(const Part& other) const;

    friend std::ostream& operator<<(std::ostream& os, const Part& part) {
        os << part.id << ' ' << std::quoted(part.name) << ' ' << std::quoted(part.category)
           << ' ' << part.quantity << ' ' << std::setprecision(10) << part.price
           << " FITMENTS_V3 " << part.originalFor.size();
        for (const PartFitment& fitment : part.originalFor)
            os << ' ' << std::quoted(fitment.brand) << ' ' << std::quoted(fitment.model);
        os << ' ' << part.fitments.size();
        for (const PartFitment& fitment : part.fitments)
            os << ' ' << std::quoted(fitment.brand) << ' ' << std::quoted(fitment.model);
        return os << '\n';
    }

    friend std::istream& operator>>(std::istream& is, Part& part) {
        if (!(is >> part.id >> std::quoted(part.name) >> std::quoted(part.category)
              >> part.quantity >> part.price)) return is;

        part.originalFor.clear();
        part.fitments.clear();
        if (is.eof()) return is;

        std::string extension;
        if (!std::getline(is, extension)) return is;
        std::istringstream extra(extension);
        std::string marker;
        if (!(extra >> marker)) return is;

        const auto readFitments = [&extra, &is](std::vector<PartFitment>& destination) {
            std::size_t count = 0;
            if (!(extra >> count) || count > 1000) {
                is.setstate(std::ios::failbit);
                return false;
            }
            destination.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                PartFitment fitment;
                if (!(extra >> std::quoted(fitment.brand) >> std::quoted(fitment.model))) {
                    is.setstate(std::ios::failbit);
                    return false;
                }
                destination.push_back(std::move(fitment));
            }
            return true;
        };

        if (marker == "FITMENTS_V3") {
            if (!readFitments(part.originalFor)) return is;
            if (!readFitments(part.fitments)) return is;
            return is;
        }

        if (marker == "FITMENTS_V2") {
            std::string oemBrand;
            if (!(extra >> std::quoted(oemBrand)) || !readFitments(part.fitments)) return is;
            if (!oemBrand.empty()) {
                for (const PartFitment& fitment : part.fitments)
                    if (fitment.brand == oemBrand) part.originalFor.push_back(fitment);
            }
            return is;
        }

        // Original legacy format: compatible brand, compatible model, original flag.
        extra.clear();
        extra.str(extension);
        std::string legacyBrand;
        std::string legacyModel;
        bool legacyOriginal = false;
        if (!(extra >> std::quoted(legacyBrand) >> std::quoted(legacyModel) >> legacyOriginal)) {
            is.setstate(std::ios::failbit);
            return is;
        }
        if (!legacyBrand.empty() || !legacyModel.empty()) {
            const PartFitment fitment{ legacyBrand, legacyModel };
            part.fitments.push_back(fitment);
            if (legacyOriginal) part.originalFor.push_back(fitment);
        }
        return is;
    }

private:
    int id = 0;
    std::string name;
    std::string category;
    int quantity = 0;
    double price = 0;
    // These are pairs of watch brand + model, so OEM status is per exact watch fitment.
    std::vector<PartFitment> originalFor;
    std::vector<PartFitment> fitments;
};
