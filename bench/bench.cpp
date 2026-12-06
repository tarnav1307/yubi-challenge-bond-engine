// Throughput and latency benchmark on a synthetic portfolio. Reports measured numbers only.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>
#include <thread>
#include "../src/curve.hpp"
#include "../src/engine.hpp"

using namespace bond;
using Clock = std::chrono::steady_clock;
static double ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }

int main(int argc, char** argv) {
    const size_t n = argc > 1 ? size_t(std::atol(argv[1])) : 100000;
    Calendar cal;
    std::mt19937 g(2026);
    static const int fr[4] = {1, 2, 4, 12};
    static const DayCount dcs[4] = {DayCount::Thirty360US, DayCount::ActActICMA, DayCount::Act365F, DayCount::Act360};
    std::vector<BondRequest> reqs(n);
    const Date settle = Date::parse("2026-12-07");

    auto t0 = Clock::now();
    for (size_t i = 0; i < n; ++i) {
        BondRequest& r = reqs[i];
        Date issue = Date::parse("2020-01-01") + int(g() % 2500);
        r.terms.id = "B" + std::to_string(i);
        r.terms.issue = issue;
        r.terms.maturity = settle + 200 + int(g() % 9000);
        r.terms.coupon = 3.0 + (g() % 900) / 100.0;
        r.terms.freq = fr[g() % 4];
        r.terms.dc = dcs[g() % 4];
        r.terms.roll_coupon = Roll::Following;
        r.terms.roll_maturity = Roll::Preceding;
        try { r.sched = build_schedule(r.terms, cal); r.schedule_ok = true; } catch (...) {}
        r.qtype = Quote::Price;
        r.quote = 92.0 + (g() % 1800) / 100.0;
    }
    auto t1 = Clock::now();
    std::printf("portfolio: %zu synthetic bonds, schedule build %.1f ms (%.0f schedules/s)\n",
                n, ms(t0, t1), n / (ms(t0, t1) / 1000.0));

    // Curve bootstrap benchmark (1,000 bootstraps of an 8-pillar curve)
    std::vector<ParQuote> q = {{0.5, 0.059, 0}, {1.0, 0.0605, 0}, {2.0, 0.063, 2}, {3.0, 0.0648, 2},
                               {5.0, 0.067, 2}, {7.0, 0.0682, 2}, {10.0, 0.0695, 2}, {15.0, 0.0705, 2}};
    auto bt0 = Clock::now();
    volatile double df_sink = 0;
    for (int r = 0; r < 1000; ++r) {
        Curve cv = bootstrap(settle, q);
        df_sink = cv.df(10.0);
    }
    (void)df_sink;
    double bms = ms(bt0, Clock::now());
    std::printf("curve bootstrap (8 pillars x 1000): %.2f ms (%.2f us/bootstrap)\n", bms, bms);

    // Per-bond latency (single thread, price -> yield -> risk)
    std::vector<double> lat;
    lat.reserve(20000);
    for (size_t i = 0; i < std::min<size_t>(n, 20000); ++i) {
        auto a = Clock::now();
        volatile double sink = analyze(reqs[i], settle, nullptr).yield;
        (void)sink;
        lat.push_back(std::chrono::duration<double, std::micro>(Clock::now() - a).count());
    }
    std::sort(lat.begin(), lat.end());
    auto pct = [&](double p) { return lat[size_t(p * (lat.size() - 1))]; };
    std::printf("single-bond latency (us): p50 %.2f  p90 %.2f  p99 %.2f  p99.9 %.2f  max %.2f\n",
                pct(0.5), pct(0.9), pct(0.99), pct(0.999), lat.back());

    std::printf("threads  best-of-5 time (ms)  bonds/s      speedup\n");
    double base = 0;
    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    for (unsigned th : {1u, 2u, 4u, 8u}) {
        double best = 1e18;
        for (int rep = 0; rep < 5; ++rep) {
            auto a = Clock::now();
            auto out = price_batch(reqs, settle, nullptr, th);
            best = std::min(best, ms(a, Clock::now()));
            if (out.empty()) return 1;
        }
        if (th == 1) base = best;
        std::printf("%-8u %-19.1f %-12.0f %.2fx\n", th, best, n / (best / 1000.0), base / best);
    }
    std::printf("environment: hardware threads %u, %s, compiled -O2 (see CMakeLists.txt)\n", hw, __VERSION__);
    return 0;
}
