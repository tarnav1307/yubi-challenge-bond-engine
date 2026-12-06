// Calendar dates as 32-bit day numbers (days since 1970-01-01).
// Civil-date algorithms by Howard Hinnant (public domain), exact for the proleptic Gregorian calendar.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace bond {

struct Ymd { int y, m, d; };

inline constexpr bool is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

inline constexpr int days_in_month(int y, int m) {
    constexpr int dm[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return (m == 2 && is_leap(y)) ? 29 : dm[m - 1];
}

class Date {
public:
    constexpr Date() = default;
    static constexpr Date from_serial(int32_t s) { Date d; d.s_ = s; return d; }

    static Date from_ymd(int y, int m, int d) {
        if (m < 1 || m > 12 || d < 1 || d > days_in_month(y, m))
            throw std::invalid_argument("invalid date " + std::to_string(y) + "-" +
                                        std::to_string(m) + "-" + std::to_string(d));
        y -= m <= 2;
        const int era = (y >= 0 ? y : y - 399) / 400;
        const unsigned yoe = static_cast<unsigned>(y - era * 400);
        const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
        const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return from_serial(era * 146097 + static_cast<int>(doe) - 719468);
    }

    static Date end_of_month(int y, int m) {
        return from_ymd(y, m, days_in_month(y, m));
    }

    // Parses strictly "YYYY-MM-DD".
    static Date parse(const std::string& t) {
        if (t.size() != 10 || t[4] != '-' || t[7] != '-')
            throw std::invalid_argument("bad date '" + t + "', expected YYYY-MM-DD");
        for (int i : {0, 1, 2, 3, 5, 6, 8, 9})
            if (t[i] < '0' || t[i] > '9') throw std::invalid_argument("bad date '" + t + "'");
        return from_ymd(std::stoi(t.substr(0, 4)), std::stoi(t.substr(5, 2)), std::stoi(t.substr(8, 2)));
    }

    constexpr int32_t serial() const { return s_; }

    constexpr Ymd ymd() const {
        const int32_t z = s_ + 719468;
        const int era = (z >= 0 ? z : z - 146096) / 146097;
        const unsigned doe = static_cast<unsigned>(z - era * 146097);
        const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        const int y = static_cast<int>(yoe) + era * 400;
        const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
        const unsigned mp = (5 * doy + 2) / 153;
        const unsigned d = doy - (153 * mp + 2) / 5 + 1;
        const unsigned m = mp < 10 ? mp + 3 : mp - 9;
        return {y + (m <= 2), static_cast<int>(m), static_cast<int>(d)};
    }

    constexpr int year() const { return ymd().y; }
    // 0 = Monday ... 6 = Sunday
    constexpr int weekday() const { int w = (s_ + 3) % 7; return w < 0 ? w + 7 : w; }
    constexpr bool is_weekend() const { return weekday() >= 5; }
    constexpr bool is_end_of_month() const { auto v = ymd(); return v.d == days_in_month(v.y, v.m); }

    // Adds calendar months; clamps day to month length (or pins to EOM when preserve_eom is set).
    Date add_months(int n, bool preserve_eom = false) const {
        auto v = ymd();
        int total = v.y * 12 + (v.m - 1) + n;
        int ny = total >= 0 ? total / 12 : -((-total + 11) / 12);
        int nm = total - ny * 12 + 1;
        int dim = days_in_month(ny, nm);
        return from_ymd(ny, nm, preserve_eom ? dim : std::min(v.d, dim));
    }

    std::string str() const {
        auto v = ymd();
        char buf[48];
        std::snprintf(buf, sizeof buf, "%04d-%02d-%02d", v.y, v.m, v.d);
        return buf;
    }

    friend constexpr bool operator==(Date a, Date b) { return a.s_ == b.s_; }
    friend constexpr bool operator!=(Date a, Date b) { return a.s_ != b.s_; }
    friend constexpr bool operator<(Date a, Date b) { return a.s_ < b.s_; }
    friend constexpr bool operator<=(Date a, Date b) { return a.s_ <= b.s_; }
    friend constexpr bool operator>(Date a, Date b) { return a.s_ > b.s_; }
    friend constexpr bool operator>=(Date a, Date b) { return a.s_ >= b.s_; }
    friend constexpr int32_t operator-(Date a, Date b) { return a.s_ - b.s_; }
    constexpr Date operator+(int n) const { return from_serial(s_ + n); }

private:
    int32_t s_ = 0;
};

}  // namespace bond
