#pragma once

#include <compare>
#include <format>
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

namespace part_serialization {
    inline bool readFitments(std::istream& extra, std::istream& input,
        std::vector<PartFitment>& destination) {
        std::size_t count = 0;
        if (!(extra >> count) || count > 1000) {
            input.setstate(std::ios::failbit);
            return false;
        }
        destination.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            PartFitment fitment;
            if (!(extra >> std::quoted(fitment.brand) >> std::quoted(fitment.model))) {
                input.setstate(std::ios::failbit);
                return false;
            }
            destination.emplace_back(std::move(fitment));
        }
        return true;
    }

    inline bool readVersion2(std::istream& extra, std::istream& input,
        std::vector<PartFitment>& originalFor, std::vector<PartFitment>& fitments) {
        std::string oemBrand;
        if (!(extra >> std::quoted(oemBrand)) || !readFitments(extra, input, fitments)) return false;
        if (!oemBrand.empty()) {
            for (const PartFitment& fitment : fitments)
                if (fitment.brand == oemBrand) originalFor.emplace_back(fitment);
        }
        return true;
    }

    inline bool readLegacy(std::istream& extra, std::istream& input,
        std::vector<PartFitment>& originalFor, std::vector<PartFitment>& fitments) {
        std::string legacyBrand;
        std::string legacyModel;
        bool legacyOriginal = false;
        if (!(extra >> std::quoted(legacyBrand) >> std::quoted(legacyModel) >> legacyOriginal)) {
            input.setstate(std::ios::failbit);
            return false;
        }
        if (legacyBrand.empty() && legacyModel.empty()) return true;
        PartFitment fitment{ std::move(legacyBrand), std::move(legacyModel) };
        fitments.emplace_back(fitment);
        if (legacyOriginal) originalFor.emplace_back(std::move(fitment));
        return true;
    }

    inline bool readExtension(std::istream& input, std::vector<PartFitment>& originalFor,
        std::vector<PartFitment>& fitments) {
        std::string extension;
        if (!std::getline(input, extension)) return false;
        std::istringstream extra(extension);
        std::string marker;
        if (!(extra >> marker)) return true;
        if (marker == "FITMENTS_V3") {
            return readFitments(extra, input, originalFor) && readFitments(extra, input, fitments);
        }
        if (marker == "FITMENTS_V2")
            return readVersion2(extra, input, originalFor, fitments);
        extra.clear();
        extra.str(extension);
        return readLegacy(extra, input, originalFor, fitments);
    }
}

class Part {
public:
    Part() = default;
    Part(int id, std::string name, std::string category, int quantity, double price,
         std::vector<PartFitment> originalFor, std::vector<PartFitment> compatibleWith);

    // Compatibility constructor for the previous OEM-brand based model.
    Part(int id, std::string name, std::string category, int quantity, double price,
         const std::string& oemBrand, std::vector<PartFitment> fitments);

    // Legacy constructor retained for reading and migrating the original parts.txt format.
    Part(int id, std::string name, std::string category, int quantity, double price,
         PartFitment compatibleFitment, bool original);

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
           << ' ' << part.quantity << ' ' << std::format("{:.10g}", part.price)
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
        if (!part_serialization::readExtension(is, part.originalFor, part.fitments))
            is.setstate(std::ios::failbit);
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
