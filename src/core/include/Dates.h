#pragma once

#include <chrono>
#include <charconv>
#include <cstdio>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace dates {

    using Day = std::chrono::sys_days;

    inline std::string format(Day d) {
        const std::chrono::year_month_day ymd{ d };
        return std::format("{:04d}-{:02d}-{:02d}",
            static_cast<int>(ymd.year()),
            static_cast<unsigned>(ymd.month()),
            static_cast<unsigned>(ymd.day()));
    }

    inline std::optional<Day> parse(std::string_view s) {
        if (s.size() != 10 || s[4] != '-' || s[7] != '-') return std::nullopt;

        int y = 0;
        unsigned m = 0;
        unsigned d = 0;

        auto [p1, ec1] = std::from_chars(s.data(), s.data() + 4, y);
        auto [p2, ec2] = std::from_chars(s.data() + 5, s.data() + 7, m);
        auto [p3, ec3] = std::from_chars(s.data() + 8, s.data() + 10, d);

        if (ec1 != std::errc{} || p1 != s.data() + 4 ||
            ec2 != std::errc{} || p2 != s.data() + 7 ||
            ec3 != std::errc{} || p3 != s.data() + 10) {
            return std::nullopt;
        }

        std::chrono::year_month_day ymd{ std::chrono::year{y}, std::chrono::month{m}, std::chrono::day{d} };
        if (!ymd.ok()) return std::nullopt;
        return Day{ ymd };
    }

    // Belarusian public non-working holidays. Radunitsa is calculated from
    // Orthodox Easter, so the calendar remains correct in future years.
    inline Day orthodoxEaster(int year) {
        const int a = year % 4;
        const int b = year % 7;
        const int c = year % 19;
        const int d = (19 * c + 15) % 30;
        const int e = (2 * a + 4 * b - d + 34) % 7;
        const unsigned month = static_cast<unsigned>((d + e + 114) / 31);
        const unsigned day = static_cast<unsigned>((d + e + 114) % 31 + 1);
        const Day julianDate{ std::chrono::year{year} / std::chrono::month{month} / std::chrono::day{day} };
        const int gregorianOffset = year / 100 - year / 400 - 2;
        return julianDate + std::chrono::days{ gregorianOffset };
    }

    inline bool yearMonthDayIs(Day date, int year, unsigned month, unsigned day) {
        const std::chrono::year_month_day ymd{ date };
        return static_cast<int>(ymd.year()) == year &&
            static_cast<unsigned>(ymd.month()) == month &&
            static_cast<unsigned>(ymd.day()) == day;
    }

    inline std::string holidayName(Day date) {
        const std::chrono::year_month_day ymd{ date };
        const unsigned month = static_cast<unsigned>(ymd.month());
        const unsigned day = static_cast<unsigned>(ymd.day());
        if (month == 1 && day == 1) return "Новый год";
        if (month == 1 && day == 2) return "Новый год";
        if (month == 1 && day == 7) return "Православное Рождество";
        if (month == 3 && day == 8) return "День женщин";
        if (month == 5 && day == 1) return "Праздник труда";
        if (month == 5 && day == 9) return "День Победы";
        if (month == 7 && day == 3) return "День Независимости Беларуси";
        if (month == 11 && day == 7) return "День Октябрьской революции";
        if (month == 12 && day == 25) return "Католическое Рождество";
        const int year = static_cast<int>(ymd.year());
        if (date == orthodoxEaster(year) + std::chrono::days{ 9 }) return "Радуница";
        return {};
    }

    inline std::string nonWorkingDayName(Day date) {
        if (yearMonthDayIs(date, 2026, 4, 20)) return "Выходной по переносу рабочего дня";
        if (yearMonthDayIs(date, 2027, 5, 10)) return "Выходной по переносу рабочего дня";
        return holidayName(date);
    }

    inline std::string workingDayTransferName(Day date) {
        if (yearMonthDayIs(date, 2026, 4, 25) || yearMonthDayIs(date, 2027, 5, 8))
            return "Рабочая суббота (перенос рабочего дня)";
        return {};
    }

    inline bool isPublicHoliday(Day date) {
        return !holidayName(date).empty();
    }

    inline bool isPublicHoliday(const std::string& date) {
        const auto parsed = parse(date);
        return parsed && isPublicHoliday(*parsed);
    }

    inline bool isNonWorkingDay(Day date) {
        // Official Belarusian five-day-week transfers:
        // 2026: 20 April is off, 25 April is working (Resolution No. 397).
        // 2027: 10 May is off, 8 May is working (Resolution No. 499).
        if (yearMonthDayIs(date, 2026, 4, 25) || yearMonthDayIs(date, 2027, 5, 8)) return false;
        if (yearMonthDayIs(date, 2026, 4, 20) || yearMonthDayIs(date, 2027, 5, 10)) return true;
        const std::chrono::weekday weekday{ date };
        return weekday == std::chrono::Saturday || weekday == std::chrono::Sunday || isPublicHoliday(date);
    }

    inline bool isWorkingDay(const std::string& date) {
        const auto parsed = parse(date);
        return parsed && !isNonWorkingDay(*parsed);
    }

    inline std::string holidayName(const std::string& date) {
        const auto parsed = parse(date);
        return parsed ? holidayName(*parsed) : std::string{};
    }

    inline std::string nonWorkingDayName(const std::string& date) {
        const auto parsed = parse(date);
        return parsed ? nonWorkingDayName(*parsed) : std::string{};
    }

    inline std::string workingDayTransferName(const std::string& date) {
        const auto parsed = parse(date);
        return parsed ? workingDayTransferName(*parsed) : std::string{};
    }

    inline std::string today() {
        const auto now = std::chrono::system_clock::now();
        const auto local = std::chrono::zoned_time{ std::chrono::current_zone(), now }.get_local_time();
        const auto localDays = std::chrono::floor<std::chrono::days>(local);
        return format(Day{ localDays.time_since_epoch() });
    }

    inline std::string now() {
        const auto current = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
        const auto local = std::chrono::zoned_time{ std::chrono::current_zone(), current }.get_local_time();
        const auto localDays = std::chrono::floor<std::chrono::days>(local);
        const std::chrono::hh_mm_ss hms{ local - localDays };
        return std::format("{} {:02d}:{:02d}:{:02d}",
            format(Day{ localDays.time_since_epoch() }),
            hms.hours().count(),
            hms.minutes().count(),
            hms.seconds().count());
    }

    inline std::string addWorkdays(const std::string& date, int n) {
        auto start = parse(date);
        if (!start) return date;
        Day cur = *start;
        while (n > 0) {
            cur += std::chrono::days{ 1 };
            if (!isNonWorkingDay(cur)) --n;
        }
        return format(cur);
    }

    inline int daysBetween(const std::string& from, const std::string& to) {
        auto a = parse(from);
        auto b = parse(to);
        if (!a || !b) return 0;
        return static_cast<int>((*b - *a).count());
    }

}
