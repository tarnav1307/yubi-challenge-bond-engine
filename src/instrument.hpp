// Bond term sheet and cash-flow schedule builder. Built once per bond, immutable across pricing threads.
#pragma once
#include <algorithm>
#include <string>
#include <utility>
#include <vector>
#include "calendar.hpp"
#include "date.hpp"
#include "daycount.hpp"

namespace bond {

enum class StubRule { ShortFront, LongFront, ShortBack, LongBack };
enum class CouponBasis { Period, DayCount };

inline StubRule parse_stub_rule(const std::string& s) {
    if (s.empty() || s == "short_front" || s == "auto") return StubRule::ShortFront;
    if (s == "long_front") return StubRule::LongFront;
    if (s == "short_back") return StubRule::ShortBack;
    if (s == "long_back") return StubRule::LongBack;
    throw std::invalid_argument("unknown stub rule '" + s + "'");
}

inline CouponBasis parse_coupon_basis(const std::string& s) {
    if (s.empty() || s == "period" || s == "fixed") return CouponBasis::Period;
    if (s == "daycount" || s == "actual") return CouponBasis::DayCount;
    throw std::invalid_argument("unknown coupon_basis '" + s + "'");
}

struct BondTerms {
    std::string id;
    Date issue, maturity;
    double coupon = 0.0;  // annual rate in percent
    int freq = 2;         // coupons per year; 0 = zero coupon
    DayCount dc = DayCount::Thirty360US;
    Roll roll_coupon = Roll::Following;   // Indian G-Secs: coupon on a holiday is paid next working day
    Roll roll_maturity = Roll::Preceding; // ... while redemption is paid on the previous working day
    bool eom = false;                     // end-of-month rule for schedule generation
    StubRule stub = StubRule::ShortFront;
    CouponBasis coupon_basis = CouponBasis::Period;
    int ex_coupon_days = 0;               // calendar days before payment date when bond trades ex-coupon
    std::vector<std::pair<Date, double>> step;   // (effective date, new annual rate %)
    std::vector<std::pair<Date, double>> amort;  // (coupon date, % of original face repaid)
    std::vector<std::pair<Date, double>> calls;  // (coupon date, call price per 100 of outstanding)
    std::vector<std::pair<Date, double>> puts;   // (coupon date, put price per 100 of outstanding)
};

// Struct of arrays: tight loops in the pricer walk contiguous memory.
struct Schedule {
    std::string id;
    int freq = 0;
    DayCount dc = DayCount::Thirty360US;
    bool eom = false;
    bool forward_stub = false;
    int ex_coupon_days = 0;
    std::vector<Date> acc_start, acc_end, ref_start, ref_end, pay, ex_date;
    std::vector<double> coupon;       // coupon cash per 100 original face
    std::vector<double> principal;    // principal repaid on pay date
    std::vector<double> outstanding;  // principal outstanding at the START of the period
    std::vector<char> regular;        // 1 if a full nominal period
    std::vector<Date> call_dates, put_dates;
    std::vector<double> call_prices, put_prices;

    void reserve(size_t n) {
        acc_start.reserve(n);
        acc_end.reserve(n);
        ref_start.reserve(n);
        ref_end.reserve(n);
        pay.reserve(n);
        ex_date.reserve(n);
        coupon.reserve(n);
        principal.reserve(n);
        outstanding.reserve(n);
        regular.reserve(n);
    }

    size_t size() const { return pay.size(); }
    double outstanding_after(size_t i) const { return outstanding[i] - principal[i]; }
};

inline int months_per_period(int freq) {
    if (freq < 1 || 12 % freq != 0)
        throw std::invalid_argument("frequency must divide 12 (1,2,3,4,6,12) or be 0");
    return 12 / freq;
}

inline Schedule build_schedule(const BondTerms& t, const Calendar& cal) {
    if (!(t.issue < t.maturity)) throw std::invalid_argument(t.id + ": maturity must be after issue");
    if (t.coupon < 0.0 || t.coupon > 100.0) throw std::invalid_argument(t.id + ": coupon out of range");
    if (t.ex_coupon_days < 0 || t.ex_coupon_days > 180)
        throw std::invalid_argument(t.id + ": ex_coupon_days out of range");
    for (const auto& [sd, sr] : t.step) {
        if (sr < 0.0 || sr > 100.0) throw std::invalid_argument(t.id + ": step coupon out of range");
        (void)sd;
    }

    Schedule s;
    s.id = t.id;
    s.freq = t.freq;
    s.dc = t.dc;
    s.ex_coupon_days = t.ex_coupon_days;

    struct PeriodSpec {
        Date start, end, ref_start, ref_end;
        bool regular;
    };
    std::vector<PeriodSpec> periods;

    if (t.freq == 0) {
        periods.push_back({t.issue, t.maturity, t.issue, t.maturity, true});
    } else {
        const int m = months_per_period(t.freq);
        const bool is_fwd = (t.stub == StubRule::ShortBack || t.stub == StubRule::LongBack);
        s.forward_stub = is_fwd;

        if (!is_fwd) {
            const bool eom = t.eom && t.maturity.is_end_of_month();
            s.eom = eom;
            std::vector<Date> nominal;
            const int est = std::max(4, ((t.maturity - t.issue) / 365 + 2) * t.freq);
            nominal.reserve(size_t(est));
            for (int k = 0;; ++k) {
                Date d = t.maturity.add_months(-k * m, eom);
                nominal.push_back(d);
                if (d <= t.issue) break;
                if (k > 12 * 200) throw std::invalid_argument(t.id + ": schedule too long");
            }
            const size_t n = nominal.size() - 1;
            const bool merge_long_first = (t.stub == StubRule::LongFront && n >= 2 && nominal[n] < t.issue);
            periods.reserve(n);
            size_t j = 0;
            if (merge_long_first) {
                periods.push_back({t.issue, nominal[n - 2], nominal[n - 1], nominal[n - 2], false});
                j = 2;
            }
            for (; j < n; ++j) {
                const Date nom_start = nominal[n - j], end = nominal[n - j - 1];
                const bool first = (j == 0);
                const Date start = (first && nom_start < t.issue) ? t.issue : nom_start;
                const bool regular = !(first && nom_start != t.issue);
                periods.push_back({start, end, nom_start, end, regular});
            }
        } else {
            const bool eom = t.eom && t.issue.is_end_of_month();
            s.eom = eom;
            std::vector<Date> nominal;
            const int est = std::max(4, ((t.maturity - t.issue) / 365 + 2) * t.freq);
            nominal.reserve(size_t(est));
            for (int k = 0;; ++k) {
                Date d = t.issue.add_months(k * m, eom);
                nominal.push_back(d);
                if (d >= t.maturity) break;
                if (k > 12 * 200) throw std::invalid_argument(t.id + ": schedule too long");
            }
            const size_t n = nominal.size() - 1;
            const bool merge_long_last = (t.stub == StubRule::LongBack && n >= 2 && nominal[n] > t.maturity);
            periods.reserve(n);
            const size_t limit = merge_long_last ? n - 2 : n;
            for (size_t j = 0; j < limit; ++j) {
                const Date start = nominal[j], nom_end = nominal[j + 1];
                const bool last = (j + 1 == n);
                const Date end = (last && nom_end > t.maturity) ? t.maturity : nom_end;
                const bool regular = !(last && nom_end != t.maturity);
                periods.push_back({start, end, start, nom_end, regular});
            }
            if (merge_long_last) {
                periods.push_back({nominal[n - 2], t.maturity, nominal[n - 2], nominal[n - 1], false});
            }
        }
    }

    auto step_rate = [&](Date d) {
        double r = t.coupon;
        Date best = Date::from_serial(-2147483647);
        for (const auto& [sd, sr] : t.step)
            if (sd <= d && sd >= best) { best = sd; r = sr; }
        return r;
    };

    s.reserve(periods.size());
    double outstanding = 100.0;
    const size_t n = periods.size();
    for (size_t j = 0; j < n; ++j) {
        const auto& p = periods[j];
        const bool last = (j + 1 == n);
        double frac;
        if (t.freq == 0) {
            frac = year_fraction(t.dc, p.start, p.end, p.ref_start, p.ref_end, 1, s.eom, s.forward_stub, last);
        } else if (t.coupon_basis == CouponBasis::DayCount || !p.regular) {
            frac = year_fraction(t.dc, p.start, p.end, p.ref_start, p.ref_end, t.freq, s.eom, s.forward_stub, last);
        } else {
            frac = 1.0 / t.freq;
        }
        const double rate = (t.freq == 0) ? 0.0 : step_rate(p.start);
        double prin = 0.0;
        if (last) {
            prin = outstanding;
        } else {
            for (const auto& [ad, pct] : t.amort)
                if (ad == p.end) prin += pct;
        }
        if (prin < -1e-12) throw std::invalid_argument(t.id + ": negative amortisation");
        if (prin > outstanding + 1e-9) throw std::invalid_argument(t.id + ": amortisation exceeds outstanding principal");

        const Date pay_dt = cal.adjust(p.end, last ? t.roll_maturity : t.roll_coupon);
        s.acc_start.push_back(p.start);
        s.acc_end.push_back(p.end);
        s.ref_start.push_back(p.ref_start);
        s.ref_end.push_back(p.ref_end);
        s.pay.push_back(pay_dt);
        s.ex_date.push_back(t.ex_coupon_days > 0 ? pay_dt + (-t.ex_coupon_days) : pay_dt);
        s.coupon.push_back(rate / 100.0 * outstanding * frac);
        s.principal.push_back(prin);
        s.outstanding.push_back(outstanding);
        s.regular.push_back(p.regular ? 1 : 0);
        outstanding -= prin;
    }

    for (size_t j = 1; j < s.size(); ++j)
        if (s.pay[j] < s.pay[j - 1])
            throw std::invalid_argument(t.id + ": roll conventions produce out-of-order payments");

    for (const auto& [ad, pct] : t.amort) {
        bool ok = false;
        for (size_t j = 0; j + 1 < s.size(); ++j) ok |= (s.acc_end[j] == ad);
        if (!ok) throw std::invalid_argument(t.id + ": amortisation date " + ad.str() + " is not a coupon date");
        (void)pct;
    }

    auto validate_option = [&](const std::vector<std::pair<Date, double>>& opts, const char* kind,
                               std::vector<Date>& out_d, std::vector<double>& out_p) {
        for (const auto& [od, op] : opts) {
            bool ok = false;
            for (size_t j = 0; j + 1 < s.size(); ++j) ok |= (s.acc_end[j] == od);
            if (!ok) throw std::invalid_argument(t.id + ": " + kind + " date " + od.str() + " is not a coupon date before maturity");
            if (!(op > 0.0)) throw std::invalid_argument(t.id + ": " + kind + " price must be positive");
            out_d.push_back(od);
            out_p.push_back(op);
        }
    };
    validate_option(t.calls, "call", s.call_dates, s.call_prices);
    validate_option(t.puts, "put", s.put_dates, s.put_prices);
    return s;
}

}  // namespace bond
