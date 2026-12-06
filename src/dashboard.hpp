// Terminal dashboard: portfolio summary, bond table with yield bars, zero-rate curve sketch,
// key-rate duration ladder, curve stress scenarios, and elasticity inference box.
#pragma once
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#include "elasticity.hpp"
#include "engine.hpp"

namespace bond {

struct DashboardInput {
    std::vector<BondResult> results;
    const Curve* curve = nullptr;
    Date settle;
    std::string krd_id;
    std::vector<KeyRate> krd;
    std::vector<KeyRate> port_krd;
    std::vector<ScenarioPoint> scenarios;
    const Elasticity* elasticity = nullptr;
    bool color = false;
    unsigned threads = 1;
    double elapsed_ms = 0;
};

inline std::string render_dashboard(const DashboardInput& in) {
    const char* B = in.color ? "\x1b[1m" : "";
    const char* G = in.color ? "\x1b[32m" : "";
    const char* R = in.color ? "\x1b[31m" : "";
    const char* C = in.color ? "\x1b[36m" : "";
    const char* Y = in.color ? "\x1b[33m" : "";
    const char* Z = in.color ? "\x1b[0m" : "";
    std::string o;
    char b[512];
    auto line = [&](const std::string& s) { o += s + "\n"; };
    auto bar = [](double v, double lo, double hi, int w) {
        int n = hi > lo ? int(std::lround((v - lo) / (hi - lo) * w)) : 0;
        n = std::max(0, std::min(w, n));
        std::string s;
        for (int i = 0; i < w; ++i) s += i < n ? "#" : ".";
        return s;
    };

    int ok = 0, bad = 0;
    double sy = 0, sd = 0, sdv = 0, ymin = 1e9, ymax = -1e9;
    for (const auto& r : in.results) {
        if (r.ok) {
            ++ok;
            sy += r.yield;
            sd += r.mod_dur;
            sdv += r.dv01;
            ymin = std::min(ymin, r.yield);
            ymax = std::max(ymax, r.yield);
        } else {
            ++bad;
        }
    }
    line(std::string(B) + C + "==================  BONDPX HIGH-PRECISION ENGINE  ==================" + Z);
    std::snprintf(b, sizeof b, "Settlement %s   Bonds %zu   Priced %s%d%s   Rejected %s%d%s   Threads %u   Batch %.2f ms",
                  in.settle.str().c_str(), in.results.size(), G, ok, Z, bad ? R : "", bad, Z, in.threads, in.elapsed_ms);
    line(b);
    if (ok) {
        const double avg_dur = sd / ok;
        std::snprintf(b, sizeof b, "Avg Yield %.3f%%   Avg ModDur %.2f   Sum DV01 (per 100 face) %.4f",
                      100.0 * sy / ok, avg_dur, sdv);
        line(b);
    }
    line("");
    line(std::string(B) + "ID                 CLEAN    YIELD%  DUR   DV01    Z-SPR(bp)  RICH/CHEAP  WORST           YIELD BAR" + Z);
    for (const auto& r : in.results) {
        if (!r.ok) {
            std::snprintf(b, sizeof b, "%s%-17.17s  rejected: %.75s%s", R, r.id.c_str(), r.error.c_str(), Z);
            line(b);
            continue;
        }
        std::string zs = std::isnan(r.z_spread_bp) ? "     -" : (std::snprintf(b, sizeof b, "%6.1f", r.z_spread_bp), std::string(b));
        std::string rc = std::isnan(r.rich_cheap) ? "      -" : (std::snprintf(b, sizeof b, "%+7.3f", r.rich_cheap), std::string(b));
        const char* col = std::isnan(r.rich_cheap) ? "" : (r.rich_cheap > 0.05 ? Y : (r.rich_cheap < -0.05 ? G : ""));
        std::snprintf(b, sizeof b, "%-17.17s %8.3f  %6.3f  %5.2f %6.4f   %s   %s%s%s   %-14.14s  %s",
                      r.id.c_str(), r.clean, r.yield * 100, r.mod_dur, r.dv01,
                      zs.c_str(), col, rc.c_str(), Z, r.worst.c_str(), bar(r.yield, ymin, ymax, 22).c_str());
        line(b);
    }
    line(std::string("RICH/CHEAP = market clean minus curve clean: ") + Y + "positive = rich" + Z + ", " + G + "negative = cheap" + Z + " (beyond 5 paise)");

    if (in.curve && !in.curve->pillars().empty()) {
        line("");
        const char* interp_lbl = in.curve->interp() == CurveInterp::MonotoneCubicZero ? "Monotone-Cubic Zero" : "Log-Linear DF";
        line(std::string(B) + "Zero-rate curve (" + interp_lbl + "), 0 to " + std::to_string(int(in.curve->pillars().back())) + " years" + Z);
        const int rows = 8, cols = 56;
        const double tmax = in.curve->pillars().back();
        std::vector<double> z(cols);
        double zlo = 1e9, zhi = -1e9;
        for (int c = 0; c < cols; ++c) {
            z[c] = in.curve->zero_rate(tmax * (c + 1) / cols);
            zlo = std::min(zlo, z[c]);
            zhi = std::max(zhi, z[c]);
        }
        for (int r = rows - 1; r >= 0; --r) {
            std::string s(cols, ' ');
            for (int c = 0; c < cols; ++c) {
                int lvl = zhi > zlo ? int(std::lround((z[c] - zlo) / (zhi - zlo) * (rows - 1))) : 0;
                if (lvl == r) s[c] = '*';
            }
            std::snprintf(b, sizeof b, "%6.2f%% |%s", (zlo + (zhi - zlo) * r / (rows - 1)) * 100, s.c_str());
            line(b);
        }
    }
    if (!in.krd.empty()) {
        line("");
        line(std::string(B) + "Key-rate durations for " + in.krd_id + Z);
        double mx = 0;
        for (const auto& k : in.krd) mx = std::max(mx, std::fabs(k.krd));
        double total = 0;
        for (const auto& k : in.krd) {
            total += k.krd;
            std::snprintf(b, sizeof b, "%5.1fy  %7.3f  %s", k.tenor, k.krd, bar(std::fabs(k.krd), 0, mx, 30).c_str());
            line(b);
        }
        std::snprintf(b, sizeof b, "Total  %7.3f", total);
        line(b);
    }
    if (!in.scenarios.empty()) {
        line("");
        line(std::string(B) + "Parallel curve stress scenarios (portfolio mark-to-market)" + Z);
        for (const auto& sc : in.scenarios) {
            std::snprintf(b, sizeof b, "%-16s  avg dP %+7.3f   total PnL %+9.3f",
                          sc.name.c_str(), sc.avg_clean_change, sc.total_pnl);
            line(b);
        }
    }
    if (in.elasticity) {
        const Elasticity& e = *in.elasticity;
        line("");
        line(std::string(B) + "Price elasticity of demand (log-log OLS + HC1 + Huber IRLS)" + Z);
        std::snprintf(b, sizeof b, "beta %.3f   95%% CI [%.3f, %.3f]   SE %.4f (HC1 %.4f)   Huber %.3f   R2 %.3f   DW %.2f   p %.2e   n %zu (%s)",
                      e.beta, e.ci_low, e.ci_high, e.std_err, e.hc1_std_err, e.robust_beta, e.r2, e.durbin_watson,
                      e.p_value, e.n, e.elastic ? "elastic" : "inelastic");
        line(b);
        if (ok) {
            const double avg_dur = sd / ok;
            const double yd_sens = yield_demand_sensitivity(e.beta, avg_dur);
            std::snprintf(b, sizeof b, "Primary issuance bridge: +100bp yield concession -> %+.2f%% demand shift (at avg ModDur %.2f)",
                          yd_sens, avg_dur);
            line(b);
        }
    }
    return o;
}

}  // namespace bond
