#pragma once
#include <compare>
#include <iomanip>
#include <iostream>
#include <print>
#include <string>

class Part {
public:
    Part() = default;
    Part(int id, std::string name, std::string category, int quantity, double price);

    int getId() const { return id; }
    void setId(int newId) { id = newId; }
    const std::string& getName() const { return name; }
    const std::string& getCategory() const { return category; }
    int getQuantity() const { return quantity; }
    double getPrice() const { return price; }

    void addStock(int qty);
    void writeOff(int qty);

    bool operator==(const Part& other) const;
    std::strong_ordering operator<=>(const Part& other) const;
    friend std::ostream& operator<<(std::ostream& os, const Part& p) {
        std::println(os, "{} {:?} {:?} {} {:.10g}", p.id, p.name, p.category, p.quantity, p.price);
        return os;
    }

    friend std::istream& operator>>(std::istream& is, Part& p) {
        return is >> p.id >> std::quoted(p.name) >> std::quoted(p.category) >> p.quantity >> p.price;
    }

private:
    int id = 0;
    std::string name;
    std::string category;
    int quantity = 0;
    double price = 0;
};
