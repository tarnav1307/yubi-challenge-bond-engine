// Holiday calendar and business-day adjustment. Immutable after construction, safe to share across threads.
#pragma once
#include <algorithm>
#include <string>
#include <vector>
#include "date.hpp"

namespace bond {

enum class Roll { None, Following, ModifiedFollowing, Preceding, ModifiedPreceding };

inline Roll parse_roll(const std::string& s) {
    if (s == "none" || s == "unadjusted") return Roll::None;
    if (s == "following") return Roll::Following;
    if (s == "modfol" || s == "modified_following") return Roll::ModifiedFollowing;
    if (s == "preceding") return Roll::Preceding;
    if (s == "modprec" || s == "modified_preceding") return Roll::ModifiedPreceding;
    throw std::invalid_argument("unknown roll convention '" + s + "'");
}

class Calendar {
public:
    Calendar() = default;
    explicit Calendar(std::vector<Date> holidays) : hol_(std::move(holidays)) {
        std::sort(hol_.begin(), hol_.end());
        hol_.erase(std::unique(hol_.begin(), hol_.end()), hol_.end());
    }

    bool is_business_day(Date d) const {
        return !d.is_weekend() && !std::binary_search(hol_.begin(), hol_.end(), d);
    }

    Date adjust(Date d, Roll r) const {
        if (r == Roll::None) return d;
        if (r == Roll::Following) return step_to_bday(d, 1);
        if (r == Roll::Preceding) return step_to_bday(d, -1);
        if (r == Roll::ModifiedFollowing) {
            Date f = step_to_bday(d, 1);
            return (f.ymd().m != d.ymd().m) ? step_to_bday(d, -1) : f;
        }
        // ModifiedPreceding: step backwards unless month changes, then step forwards
        Date p = step_to_bday(d, -1);
        return (p.ymd().m != d.ymd().m) ? step_to_bday(d, 1) : p;
    }

    Date add_business_days(Date d, int n) const {
        if (n == 0) return d;
        const int step = n > 0 ? 1 : -1;
        int rem = n > 0 ? n : -n;
        while (rem > 0) {
            d = d + step;
            if (is_business_day(d)) --rem;
        }
        return d;
    }

    int business_days_between(Date a, Date b) const {
        if (a == b) return 0;
        if (b < a) return -business_days_between(b, a);
        int cnt = 0;
        for (Date d = a; d < b; d = d + 1)
            if (is_business_day(d)) ++cnt;
        return cnt;
    }

    size_t holiday_count() const { return hol_.size(); }

private:
    Date step_to_bday(Date d, int dir) const {
        while (!is_business_day(d)) d = d + dir;
        return d;
    }

    std::vector<Date> hol_;
};

}  // namespace bond
