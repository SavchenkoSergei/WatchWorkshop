#pragma once
#include <algorithm>
#include <cctype>
#include <format>
#include <string>
#include <string_view>

namespace validation {
    inline std::string trim(std::string_view s) {
        std::size_t b = 0;
        std::size_t e = s.size();
        while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
        while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
        return std::string(s.substr(b, e - b));
    }

    inline bool isValidName(std::string_view s) {
        if (s.empty() || s.size() > 80) return false;
        bool hasLetter = false;
        for (unsigned char c : s) {
            if (c >= 0x80 || std::isalpha(c)) { hasLetter = true; continue; }
            if (c == ' ' || c == '-' || c == '\'') continue;
            return false;
        }
        return hasLetter;
    }

    inline bool isValidPhone(std::string_view s) {
        int digits = 0;
        for (std::size_t i = 0; i < s.size(); ++i) {
            auto c = static_cast<unsigned char>(s[i]);
            if (std::isdigit(c)) {
                ++digits;
            }
            else if (!((c == '+' && i == 0) || c == ' ' || c == '-' || c == '(' || c == ')')) {
                return false;
            }
        }
        return digits >= 7 && digits <= 15;
    }

    inline std::string formatPhone(std::string_view s) {
        std::string d;
        for (unsigned char c : s)
            if (std::isdigit(c)) d += static_cast<char>(c);

        std::string_view dv = d;
        auto belarus = [](std::string_view n) {
            return std::format("+375 {} {} {}", n.substr(0, 2), n.substr(2, 3), n.substr(5, 4));
            };

        if (dv.size() == 12 && dv.starts_with("375")) return belarus(dv.substr(3));
        if (dv.size() == 11 && dv.starts_with("80"))  return belarus(dv.substr(2));
        if (dv.size() == 9)                           return belarus(dv);
        if (dv.size() == 11 && dv[0] == '7')
            return std::format("+7 {} {} {}", dv.substr(1, 3), dv.substr(4, 3), dv.substr(7, 4));
        return trim(s);
    }

    inline bool isValidEmail(std::string_view s) {
        if (s.empty()) return true;
        std::size_t at = s.find('@');
        if (at == std::string_view::npos || at == 0 || s.substr(at + 1).contains('@')) return false;
        for (unsigned char c : s)
            if (std::isspace(c)) return false;
        std::size_t dot = s.find('.', at + 1);
        return dot != std::string_view::npos && dot > at + 1 && dot + 1 < s.size();
    }

    inline bool isValidSerial(std::string_view s) {
        if (s.empty() || s.size() > 40) return false;
        bool hasAlnum = false;
        for (unsigned char c : s) {
            if (c < 0x80 && std::isalnum(c)) { hasAlnum = true; continue; }
            if (c == '-' || c == '_' || c == '/' || c == '.') continue;
            return false;
        }
        return hasAlnum;
    }

    inline bool isValidText(std::string_view s) {
        std::string t = trim(s);
        return !t.empty() && s.size() <= 80;
    }

    inline bool isValidLogin(std::string_view s) {
        if (s.size() < 3 || s.size() > 30) return false;
        return std::ranges::all_of(s, [](unsigned char c) {
            return c < 0x80 && (std::isalnum(c) || c == '_');
            });
    }

    inline std::string foldCase(std::string_view s) {
        std::string t = trim(s);
        std::string out;
        bool space = false;
        std::size_t i = 0;
        while (i < t.size()) {
            auto c = static_cast<unsigned char>(t[i]);
            if (std::isspace(c)) {
                if (!space) out += ' ';
                space = true;
                ++i;
                continue;
            }
            space = false;
            if (c == 0xD0 && i + 1 < t.size()) {
                auto n = static_cast<unsigned char>(t[i + 1]);
                if (n >= 0x90 && n <= 0x9F) { out += static_cast<char>(0xD0); out += static_cast<char>(n + 0x20); i += 2; continue; }
                if (n >= 0xA0 && n <= 0xAF) { out += static_cast<char>(0xD1); out += static_cast<char>(n - 0x20); i += 2; continue; }
                if (n == 0x81) { out += static_cast<char>(0xD1); out += static_cast<char>(0x91); i += 2; continue; }
            }
            out += static_cast<char>(c < 0x80 ? std::tolower(c) : c);
            ++i;
        }
        return out;
    }
}
