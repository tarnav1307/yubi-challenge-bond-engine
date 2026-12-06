// Yield-based pricing: Horner-form evaluation, accrued interest (with ex-coupon support),
// analytic risk, safeguarded Newton-Bisection yield solver, and call/put workout analysis.
#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
#include "instrument.hpp"

namespace bond {

// Where a settlement date sits in the schedule.
struct Pos {
    size_t k = 0;         // first cash flow index whose payment date > settle
    double frac = 0.0;    // fraction of the current coupon period already accrued, in [0, 1]
    double w = 1.0;       // remaining coupon periods to cash flow k
    double accrued = 0;   // accrued interest per 100 original face (negative if ex-coupon)
    double zero_t = 0;    // zero-coupon only: year fraction settle -> maturity
    bool ex_coupon = false;
};

enum class WorkoutKind { Maturity, Call, Put };

struct Workout {  // candidate redemption: maturity, call, or put
    size_t last;        // index of the final cash flow
    double extra;       // extra cash on the last flow (option price * remaining outstanding - scheduled principal)
    Date date;
    WorkoutKind kind;
    bool is_call() const { return kind == WorkoutKind::Call; }
    bool is_put() const { return kind == WorkoutKind::Put; }
};

inline Pos locate(const Schedule& s, Date settle) {
    Pos p;
    size_t k = 0;
    while (k < s.size() && !(s.pay[k] > settle)) ++k;
    if (k == s.size()) throw std::invalid_argument(s.id + ": settlement is on or after the final payment");
    p.k = k;
    if (s.freq == 0) {
        p.frac = 0.0;
        p.w = 1.0;
        p.accrued = 0.0;
        const DayCount zdc = (s.dc == DayCount::ActActICMA) ? DayCount::ActActISDA : s.dc;
        p.zero_t = year_fraction(zdc, settle, s.acc_end[k], Date(), Date(), 0, s.eom, false, true);
        if (p.zero_t < 0.0) p.zero_t = 0.0;
        return p;
    }

    const bool is_last = (k + 1 == s.size());
    const bool in_ex = (s.ex_coupon_days > 0 && settle >= s.ex_date[k] && settle < s.pay[k]);
    p.ex_coupon = in_ex;

    if (settle <= s.acc_start[k]) {
        p.frac = 0.0;
    } else if (settle >= s.acc_end[k]) {
        p.frac = 1.0;
    } else {
        const double part = year_fraction(s.dc, s.acc_start[k], settle, s.ref_start[k], s.ref_end[k],
                                          s.freq, s.eom, s.forward_stub, is_last);
        const double whole = year_fraction(s.dc, s.acc_start[k], s.acc_end[k], s.ref_start[k], s.ref_end[k],
                                           s.freq, s.eom, s.forward_stub, is_last);
        p.frac = whole > 0.0 ? std::min(1.0, std::max(0.0, part / whole)) : 0.0;
        if (!s.regular[k] && whole * s.freq > 1.0 + 1e-6) {
            // Long stub: street convention measures remaining quasi-periods from settlement to acc_end
            p.w = std::max(0.0, (whole - part) * double(s.freq));
            p.accrued = in_ex ? -s.coupon[k] * (1.0 - p.frac) : s.coupon[k] * p.frac;
            return p;
        }
    }
    p.w = 1.0 - p.frac;
    p.accrued = in_ex ? -s.coupon[k] * (1.0 - p.frac) : s.coupon[k] * p.frac;
    return p;
}

inline std::vector<Workout> workouts(const Schedule& s, const Pos& p, Date settle) {
    std::vector<Workout> out;
    out.reserve(1 + s.call_dates.size() + s.put_dates.size());
    auto append_opts = [&](const std::vector<Date>& dates, const std::vector<double>& prices, WorkoutKind kind) {
        for (size_t c = 0; c < dates.size(); ++c) {
            for (size_t j = p.k; j < s.size(); ++j) {
                if (s.acc_end[j] == dates[c] && s.pay[j] > settle) {
                    out.push_back({j, s.outstanding_after(j) * prices[c] / 100.0, dates[c], kind});
                    break;
                }
            }
        }
    };
    append_opts(s.call_dates, s.call_prices, WorkoutKind::Call);
    append_opts(s.put_dates, s.put_prices, WorkoutKind::Put);
    out.push_back({s.size() - 1, 0.0, s.acc_end[s.size() - 1], WorkoutKind::Maturity});
    return out;
}

struct Eval { double p, d1, d2; };  // dirty price, dP/dy, d2P/dy2 (per 100 face)

// Evaluates dirty price and its first two derivatives wrt yield using Horner's method in u = 1 / (1 + y/f).
// Reduces per-evaluation std::pow calls from O(N) to at most 1 (0 on exact coupon dates).
inline Eval eval_yield(const Schedule& s, const Pos& pos, const Workout& wo, double y) {
    const double f = s.freq == 0 ? 1.0 : double(s.freq);
    const double v = 1.0 + y / f;
    if (!(v > 0.0)) return {std::numeric_limits<double>::infinity(), 0.0, 0.0};

    if (s.freq == 0) {
        const double cf = s.coupon[pos.k] + s.principal[pos.k] + (pos.k == wo.last ? wo.extra : 0.0);
        const double e = pos.zero_t;
        const double pw = std::pow(v, -e);
        const double p = cf * pw;
        const double d1 = -cf * e / f * pw / v;
        const double d2 = cf * e * (e + 1.0) / (f * f) * pw / (v * v);
        return {p, d1, d2};
    }

    const double u = 1.0 / v;
    const double* cpn = s.coupon.data();
    const double* prin = s.principal.data();
    const size_t k = pos.k;
    const size_t last = wo.last;
    const double w = pos.w;

    double s0 = 0.0, s1 = 0.0, s2 = 0.0;
    for (size_t idx = last + 1; idx-- > k;) {
        double cf = ((idx == k && pos.ex_coupon) ? 0.0 : cpn[idx]) + prin[idx];
        if (idx == last) cf += wo.extra;
        const double e = w + double(idx - k);
        s0 = s0 * u + cf;
        s1 = s1 * u + e * cf;
        s2 = s2 * u + e * (e + 1.0) * cf;
    }

    const double pw0 = (w == 0.0) ? 1.0 : (w == 1.0 ? u : std::pow(v, -w));
    const double p = pw0 * s0;
    const double d1 = -(pw0 * u / f) * s1;
    const double d2 = (pw0 * u * u / (f * f)) * s2;
    return {p, d1, d2};
}

struct SolveResult {
    double yield;
    Eval eval;
};

// Solves dirty(y) = target_dirty using safeguarded Newton-Raphson inside a shrinking bracket.
inline SolveResult solve_yield_full(const Schedule& s, const Pos& pos, const Workout& wo, double target_dirty) {
    if (!(target_dirty > 0.0)) throw std::invalid_argument(s.id + ": price must be positive");
    double lo = -0.5, hi = 1.0;  // supported yield floor -50%
    if (eval_yield(s, pos, wo, lo).p < target_dirty)
        throw std::runtime_error(s.id + ": price implies yield below the supported floor");
    while (eval_yield(s, pos, wo, hi).p > target_dirty) {
        hi *= 2.0;
        if (hi > 1e4) throw std::runtime_error(s.id + ": price implies an unbounded yield");
    }
    double y = 0.05;
    if (!(y > lo && y < hi)) y = 0.5 * (lo + hi);
    const double tol = 1e-13 * std::max(1.0, target_dirty);
    for (int it = 0; it < 200; ++it) {
        const Eval e = eval_yield(s, pos, wo, y);
        const double g = e.p - target_dirty;
        if (std::fabs(g) <= tol) return {y, e};
        if (g > 0.0) lo = y; else hi = y;
        double yn = (e.d1 < 0.0) ? y - g / e.d1 : 0.5 * (lo + hi);
        if (!(yn > lo && yn < hi) || !std::isfinite(yn)) yn = 0.5 * (lo + hi);
        if (std::fabs(yn - y) < 1e-16) return {yn, eval_yield(s, pos, wo, yn)};
        y = yn;
    }
    throw std::runtime_error(s.id + ": yield solver did not converge");
}

inline double solve_yield(const Schedule& s, const Pos& pos, const Workout& wo, double target_dirty) {
    return solve_yield_full(s, pos, wo, target_dirty).yield;
}

struct Risk { double mod_dur, macaulay, convexity, dv01; };

inline Risk risk_from_eval(const Schedule& s, double y, const Eval& e) {
    const double f = s.freq == 0 ? 1.0 : double(s.freq);
    Risk r;
    r.mod_dur = -e.d1 / e.p;
    r.macaulay = r.mod_dur * (1.0 + y / f);
    r.convexity = e.d2 / e.p;
    r.dv01 = -e.d1 * 1e-4;
    return r;
}

inline Risk risk_at(const Schedule& s, const Pos& pos, const Workout& wo, double y) {
    return risk_from_eval(s, y, eval_yield(s, pos, wo, y));
}

}  // namespace bond
