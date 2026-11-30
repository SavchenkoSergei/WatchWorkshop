#pragma once

#include <chrono>
#include <cstdio>
#include <format>
#include <optional>
#include <string>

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
            std::chrono::weekday wd{ cur };
            if (wd != std::chrono::Saturday && wd != std::chrono::Sunday) --n;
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
