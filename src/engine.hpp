// Ties schedules, pricing, curve valuation, z-spread, key-rate durations, stress scenarios,
// and deterministic work-stealing parallel batching together.
#pragma once
#include <atomic>
#include <cmath>
#include <limits>
#include <string>
#include <thread>
#include <vector>
#include "curve.hpp"
#include "pricing.hpp"

namespace bond {

enum class Quote { Price, Yield };  // Price = clean price per 100

struct BondRequest {
    BondTerms terms;
    Schedule sched;
    bool schedule_ok = false;
    std::string schedule_error;
    Quote qtype = Quote::Price;
    double quote = 0.0;  // clean price, or yield as a decimal
};

struct BondResult {
    std::string id;
    bool ok = false;
    bool ex_coupon = false;
    std::string error;
    double clean = NAN, dirty = NAN, accrued = NAN;
    double yield = NAN;                         // yield to worst (decimal)
    double ytm = NAN;                           // yield to maturity (decimal)
    double ytp = NAN;                           // yield to best put if puts exist (decimal)
    std::string worst;                          // "maturity", "call YYYY-MM-DD", or "put YYYY-MM-DD"
    double mod_dur = NAN, macaulay = NAN, convexity = NAN, dv01 = NAN, pv01 = NAN;
    double curve_clean = NAN, z_spread_bp = NAN, g_spread_bp = NAN;
    double rich_cheap = NAN;                    // market clean minus curve clean
};

struct KeyRate { double tenor; double krd; };

struct ScenarioPoint {
    std::string name;
    double shift_bp;
    double avg_clean_change;
    double total_pnl;
};

constexpr double NaN() { return std::numeric_limits<double>::quiet_NaN(); }

// PV of maturity cash flows after settlement at curve date (or forward-discounted from settle),
// with a continuously compounded z-spread. Respects ex-coupon flag on pos.k.
inline double curve_dirty_and_deriv(const Schedule& s, const Pos& pos, Date settle, const Curve& cv,
                                    double spread, double* dP_dz = nullptr) {
    const double t0 = double(settle - cv.valuation_date()) / 365.0;
    const double df0 = (t0 > 0.0) ? cv.df(t0) : 1.0;
    double pv = 0.0, deriv = 0.0;
    for (size_t i = pos.k; i < s.size(); ++i) {
        const double c = (i == pos.k && pos.ex_coupon) ? 0.0 : s.coupon[i];
        const double cf = c + s.principal[i];
        const double ti = double(s.pay[i] - cv.valuation_date()) / 365.0;
        const double dt = std::max(0.0, ti - std::max(0.0, t0));
        const double term = cf * (cv.df(ti) / df0) * std::exp(-spread * dt);
        pv += term;
        if (dP_dz) deriv -= dt * term;
    }
    if (dP_dz) *dP_dz = deriv;
    return pv;
}

inline double curve_dirty(const Schedule& s, const Pos& pos, const Curve& cv, double spread) {
    return curve_dirty_and_deriv(s, pos, cv.valuation_date(), cv, spread, nullptr);
}

inline double curve_dirty(const Schedule& s, const Pos& pos, Date settle, const Curve& cv, double spread) {
    return curve_dirty_and_deriv(s, pos, settle, cv, spread, nullptr);
}

// Bracketed Newton-Raphson z-spread solver: converges in ~5-7 iterations to 1e-13.
inline double solve_zspread(const Schedule& s, const Pos& pos, const Curve& cv, double target_dirty,
                            Date settle = Date()) {
    const Date eff_settle = (settle == Date()) ? cv.valuation_date() : settle;
    double a = -0.5, b = 2.0;  // curve_dirty strictly decreases in spread
    if (!(curve_dirty(s, pos, eff_settle, cv, a) > target_dirty &&
          curve_dirty(s, pos, eff_settle, cv, b) < target_dirty))
        throw std::runtime_error(s.id + ": z-spread outside [-5000, 20000] bp");

    double z = 0.0;
    const double tol = 1e-13 * std::max(1.0, target_dirty);
    for (int it = 0; it < 100; ++it) {
        double dp = 0.0;
        const double p = curve_dirty_and_deriv(s, pos, eff_settle, cv, z, &dp);
        const double g = p - target_dirty;
        if (std::fabs(g) <= tol) return z;
        if (g > 0.0) a = z; else b = z;
        double zn = (dp < 0.0) ? z - g / dp : 0.5 * (a + b);
        if (!(zn > a && zn < b) || !std::isfinite(zn)) zn = 0.5 * (a + b);
        if (std::fabs(zn - z) < 1e-15) return zn;
        z = zn;
    }
    return 0.5 * (a + b);
}

inline BondResult analyze(const Schedule& s, Date settle, Quote qt, double quote, const Curve* curve) {
    BondResult r;
    r.id = s.id;
    try {
        const Pos pos = locate(s, settle);
        const auto wos = workouts(s, pos, settle);
        r.accrued = pos.accrued;
        r.ex_coupon = pos.ex_coupon;

        size_t mat_idx = wos.size() - 1;
        size_t worst = mat_idx;
        double worst_y = 0.0, dirty = 0.0;
        Eval worst_eval{};

        if (qt == Quote::Price) {
            dirty = quote + pos.accrued;
            double best_call_y = std::numeric_limits<double>::infinity();
            double best_put_y = -std::numeric_limits<double>::infinity();
            bool has_put = false;
            for (size_t i = 0; i < wos.size(); ++i) {
                const SolveResult sr = solve_yield_full(s, pos, wos[i], dirty);
                if (wos[i].kind == WorkoutKind::Maturity) r.ytm = sr.yield;
                if (wos[i].kind == WorkoutKind::Put) {
                    has_put = true;
                    if (sr.yield > best_put_y) best_put_y = sr.yield;
                }
                if (wos[i].kind != WorkoutKind::Put && sr.yield < best_call_y) {
                    best_call_y = sr.yield;
                    worst = i;
                    worst_eval = sr.eval;
                }
            }
            if (has_put) r.ytp = best_put_y;
            worst_y = best_call_y;
        } else {
            double lowest = std::numeric_limits<double>::infinity();
            for (size_t i = 0; i < wos.size(); ++i) {
                if (wos[i].kind == WorkoutKind::Put) continue;
                const Eval ev = eval_yield(s, pos, wos[i], quote);
                if (ev.p < lowest) {
                    lowest = ev.p;
                    worst = i;
                    worst_eval = ev;
                }
            }
            dirty = lowest;
            worst_y = quote;
            r.ytm = quote;
        }

        r.dirty = dirty;
        r.clean = dirty - pos.accrued;
        r.yield = worst_y;
        if (wos[worst].kind == WorkoutKind::Call) r.worst = "call " + wos[worst].date.str();
        else if (wos[worst].kind == WorkoutKind::Put) r.worst = "put " + wos[worst].date.str();
        else r.worst = "maturity";

        const Risk k = risk_from_eval(s, worst_y, worst_eval);
        r.mod_dur = k.mod_dur;
        r.macaulay = k.macaulay;
        r.convexity = k.convexity;
        r.dv01 = k.dv01;

        // Effective numerical PV01 (central 1bp finite difference) to cross-check analytic risk
        const double pm = eval_yield(s, pos, wos[worst], worst_y - 1e-4).p;
        const double pp = eval_yield(s, pos, wos[worst], worst_y + 1e-4).p;
        r.pv01 = 0.5 * (pm - pp);

        if (curve && settle >= curve->valuation_date()) {
            r.curve_clean = curve_dirty(s, pos, settle, *curve, 0.0) - pos.accrued;
            r.rich_cheap = r.clean - r.curve_clean;
            r.z_spread_bp = solve_zspread(s, pos, *curve, dirty, settle) * 1e4;
            const double mat_years = std::max(0.02, double(wos[worst].date - settle) / 365.0);
            const int bench_freq = (mat_years < 1.0) ? 0 : (s.freq == 0 ? 1 : s.freq);
            const double bench_par = curve->par_rate(mat_years, bench_freq);
            r.g_spread_bp = (r.yield - bench_par) * 1e4;
        }
        r.ok = true;
    } catch (const std::exception& e) {
        r.ok = false;
        r.error = e.what();
    }
    return r;
}

inline BondResult analyze(const BondRequest& rq, Date settle, const Curve* curve) {
    if (!rq.schedule_ok) {
        BondResult r;
        r.id = rq.terms.id;
        r.error = rq.schedule_error;
        return r;
    }
    return analyze(rq.sched, settle, rq.qtype, rq.quote, curve);
}

// Deterministic work-stealing batch execution: workers pull chunks via atomic cursor and write only to their own out[i].
// Guarantees 100% bit-identical output across any thread count while avoiding tail-latency skew on mixed portfolios.
inline std::vector<BondResult> price_batch(const std::vector<BondRequest>& reqs, Date settle,
                                           const Curve* curve, unsigned threads) {
    const size_t n = reqs.size();
    std::vector<BondResult> out(n);
    if (n == 0) return out;
    threads = std::max(1u, std::min<unsigned>(threads, unsigned(n)));
    if (threads == 1) {
        for (size_t i = 0; i < n; ++i) out[i] = analyze(reqs[i], settle, curve);
        return out;
    }

    constexpr size_t kChunk = 64;
    std::atomic<size_t> cursor{0};
    auto worker = [&]() {
        while (true) {
            const size_t lo = cursor.fetch_add(kChunk, std::memory_order_relaxed);
            if (lo >= n) break;
            const size_t hi = std::min(n, lo + kChunk);
            for (size_t i = lo; i < hi; ++i) out[i] = analyze(reqs[i], settle, curve);
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(threads);
    struct JoinGuard {
        std::vector<std::thread>& threads_ref;
        ~JoinGuard() { for (auto& th : threads_ref) if (th.joinable()) th.join(); }
    } guard{pool};
    for (unsigned t = 0; t < threads; ++t) pool.emplace_back(worker);
    for (auto& th : pool) th.join();
    return out;
}

// Key-rate durations against a pre-bootstrapped Curve (zero-rate 1bp bump at each pillar).
inline std::vector<KeyRate> key_rate_durations(const Schedule& s, Date settle, const Curve& base, double spread = 0.0) {
    const Pos pos = locate(s, settle);
    const double p0 = curve_dirty(s, pos, settle, base, spread);
    std::vector<KeyRate> out;
    out.reserve(base.pillars().size());
    for (size_t i = 0; i < base.pillars().size(); ++i) {
        const Curve up = base.bumped(i, 1e-4);
        const double p1 = curve_dirty(s, pos, settle, up, spread);
        out.push_back({base.pillars()[i], -(p1 - p0) / (p0 * 1e-4)});
    }
    return out;
}

inline std::vector<KeyRate> key_rate_durations(const Schedule& s, Date settle, Date val,
                                               const std::vector<ParQuote>& quotes, double spread = 0.0,
                                               CurveInterp interp = CurveInterp::LogLinearDF) {
    return key_rate_durations(s, settle, bootstrap(val, quotes, -1, 0.0, interp), spread);
}

// Portfolio-level aggregate KRD ladder across all valid bonds (equal notional 100 face each).
inline std::vector<KeyRate> portfolio_krd(const std::vector<BondRequest>& reqs, Date settle, const Curve& base) {
    if (base.pillars().empty()) return {};
    const size_t P = base.pillars().size();
    std::vector<double> total_dv01_pillar(P, 0.0);
    double total_pv = 0.0;
    std::vector<Curve> bumped;
    bumped.reserve(P);
    for (size_t i = 0; i < P; ++i) bumped.push_back(base.bumped(i, 1e-4));

    for (const auto& rq : reqs) {
        if (!rq.schedule_ok) continue;
        try {
            const Pos pos = locate(rq.sched, settle);
            const double p0 = curve_dirty(rq.sched, pos, settle, base, 0.0);
            total_pv += p0;
            for (size_t i = 0; i < P; ++i) {
                const double p1 = curve_dirty(rq.sched, pos, settle, bumped[i], 0.0);
                total_dv01_pillar[i] += -(p1 - p0) / 1e-4;
            }
        } catch (...) {
        }
    }
    std::vector<KeyRate> out;
    out.reserve(P);
    for (size_t i = 0; i < P; ++i)
        out.push_back({base.pillars()[i], total_pv > 0.0 ? total_dv01_pillar[i] / total_pv : 0.0});
    return out;
}

// Parallel curve shift stress scenarios (-100bp, -50bp, +50bp, +100bp, +200bp).
inline std::vector<ScenarioPoint> curve_stress_scenarios(const std::vector<BondRequest>& reqs, Date settle,
                                                         const Curve& base) {
    static constexpr double shifts_bp[5] = {-100.0, -50.0, 50.0, 100.0, 200.0};
    static constexpr const char* names[5] = {"-100bp Rally", "-50bp Rally", "+50bp Selloff", "+100bp Selloff", "+200bp Shock"};
    std::vector<ScenarioPoint> out;
    for (int s_idx = 0; s_idx < 5; ++s_idx) {
        const Curve shifted = base.shifted(shifts_bp[s_idx] * 1e-4);
        double pnl = 0.0;
        int cnt = 0;
        for (const auto& rq : reqs) {
            if (!rq.schedule_ok) continue;
            try {
                const Pos pos = locate(rq.sched, settle);
                const double p0 = curve_dirty(rq.sched, pos, settle, base, 0.0);
                const double p1 = curve_dirty(rq.sched, pos, settle, shifted, 0.0);
                pnl += (p1 - p0);
                ++cnt;
            } catch (...) {
            }
        }
        out.push_back({names[s_idx], shifts_bp[s_idx], cnt > 0 ? pnl / cnt : 0.0, pnl});
    }
    return out;
}

}  // namespace bond
