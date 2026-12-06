// Day-count conventions including ICMA Rule 251 quasi-coupon splitting for long stubs.
#pragma once
#include <algorithm>
#include <string>
#include "date.hpp"

namespace bond {

enum class DayCount {
    Thirty360US,
    Thirty360E,
    Thirty360E_ISDA,
    Act360,
    Act365F,
    Act365L,
    ActActISDA,
    ActActICMA
};

inline DayCount parse_daycount(const std::string& s) {
    if (s == "30/360" || s == "30/360US") return DayCount::Thirty360US;
    if (s == "30E/360") return DayCount::Thirty360E;
    if (s == "30E/360-ISDA" || s == "30E/360ISDA") return DayCount::Thirty360E_ISDA;
    if (s == "ACT/360") return DayCount::Act360;
    if (s == "ACT/365F" || s == "ACT/365") return DayCount::Act365F;
    if (s == "ACT/365L") return DayCount::Act365L;
    if (s == "ACT/ACT" || s == "ACT/ACT-ISDA") return DayCount::ActActISDA;
    if (s == "ACT/ACT-ICMA") return DayCount::ActActICMA;
    throw std::invalid_argument("unknown day count '" + s + "'");
}

inline int days_30_360(Date a, Date b, bool european, bool is_maturity = false, bool e_isda = false) {
    auto x = a.ymd(), y = b.ymd();
    int d1 = x.d, d2 = y.d;
    if (e_isda) {
        if (d1 == 31 || (x.m == 2 && a.is_end_of_month())) d1 = 30;
        if (d2 == 31 || (!is_maturity && y.m == 2 && b.is_end_of_month())) d2 = 30;
    } else if (european) {
        if (d1 == 31) d1 = 30;
        if (d2 == 31) d2 = 30;
    } else {  // US bond basis
        if (d1 == 31) d1 = 30;
        if (d2 == 31 && d1 == 30) d2 = 30;
    }
    return 360 * (y.y - x.y) + 30 * (y.m - x.m) + (d2 - d1);
}

// ACT/ACT ISDA: days falling in each calendar year over that year's actual length.
inline double act_act_isda(Date a, Date b) {
    if (a == b) return 0.0;
    if (b < a) return -act_act_isda(b, a);
    int ya = a.ymd().y, yb = b.ymd().y;
    if (ya == yb) return double(b - a) / (is_leap(ya) ? 366.0 : 365.0);
    double s = double(Date::from_ymd(ya + 1, 1, 1) - a) / (is_leap(ya) ? 366.0 : 365.0);
    s += (yb - ya - 1);
    s += double(b - Date::from_ymd(yb, 1, 1)) / (is_leap(yb) ? 366.0 : 365.0);
    return s;
}

// ACT/365L (ISMA-Year): 366 denominator if Feb 29 falls in (a, b] (for annual/zero) or in ref_end's year.
inline double act_365_leap(Date a, Date b, Date ref_end, int freq) {
    if (a == b) return 0.0;
    if (b < a) return -act_365_leap(b, a, ref_end, freq);
    double denom = 365.0;
    if (freq == 1 || freq <= 0) {
        const int y1 = a.ymd().y, y2 = b.ymd().y;
        for (int y = y1; y <= y2; ++y) {
            if (is_leap(y)) {
                Date feb29 = Date::from_ymd(y, 2, 29);
                if (a < feb29 && feb29 <= b) { denom = 366.0; break; }
            }
        }
    } else if (is_leap(ref_end.ymd().y)) {
        denom = 366.0;
    }
    return double(b - a) / denom;
}

// ICMA Rule 251: splits any long stub (a..b spanning multiple quasi-periods) into notional quasi-periods
// anchored at ref_end (walking backwards for front stubs) or ref_start (walking forwards for back stubs).
inline double act_act_icma_full(Date a, Date b, Date ref_start, Date ref_end, int freq, bool eom = false, bool forward = false) {
    if (a == b) return 0.0;
    if (b < a) return -act_act_icma_full(b, a, ref_start, ref_end, freq, eom, forward);
    if (freq <= 0 || ref_end <= ref_start) throw std::invalid_argument("ACT/ACT-ICMA needs a reference period");
    if (a >= ref_start && b <= ref_end)
        return double(b - a) / (double(freq) * double(ref_end - ref_start));

    const int m = 12 / freq;
    double sum = 0.0;
    if (!forward) {
        // Walk backwards in quasi-coupon steps from ref_end until passing a
        Date cur_end = ref_end;
        Date cur_start = ref_start;
        for (int guard = 0; guard < 120; ++guard) {
            Date ov_a = std::max(a, cur_start);
            Date ov_b = std::min(b, cur_end);
            if (ov_b > ov_a)
                sum += double(ov_b - ov_a) / (double(freq) * double(cur_end - cur_start));
            if (cur_start <= a) break;
            cur_end = cur_start;
            cur_start = ref_end.add_months(-(guard + 2) * m, eom);
        }
    } else {
        Date cur_start = ref_start;
        Date cur_end = ref_end;
        for (int guard = 0; guard < 120; ++guard) {
            Date ov_a = std::max(a, cur_start);
            Date ov_b = std::min(b, cur_end);
            if (ov_b > ov_a)
                sum += double(ov_b - ov_a) / (double(freq) * double(cur_end - cur_start));
            if (cur_end >= b) break;
            cur_start = cur_end;
            cur_end = ref_start.add_months((guard + 2) * m, eom);
        }
    }
    return sum;
}

inline double year_fraction(DayCount dc, Date a, Date b, Date ref_start = Date(), Date ref_end = Date(),
                            int freq = 0, bool eom = false, bool forward_stub = false, bool is_maturity = false) {
    switch (dc) {
        case DayCount::Thirty360US: return days_30_360(a, b, false) / 360.0;
        case DayCount::Thirty360E: return days_30_360(a, b, true) / 360.0;
        case DayCount::Thirty360E_ISDA: return days_30_360(a, b, false, is_maturity, true) / 360.0;
        case DayCount::Act360: return double(b - a) / 360.0;
        case DayCount::Act365F: return double(b - a) / 365.0;
        case DayCount::Act365L: return act_365_leap(a, b, ref_end > Date() ? ref_end : b, freq);
        case DayCount::ActActISDA: return act_act_isda(a, b);
        case DayCount::ActActICMA: return act_act_icma_full(a, b, ref_start, ref_end, freq, eom, forward_stub);
    }
    return 0.0;
}

}  // namespace bond
