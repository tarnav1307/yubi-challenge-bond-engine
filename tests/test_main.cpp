#include <cstring>
#include <random>
#include "../src/elasticity.hpp"
#include "../src/engine.hpp"
#include "../src/io.hpp"
#include "../src/report.hpp"
#include "minitest.hpp"

using namespace bond;

static BondTerms make(const char* id, Date issue, Date mat, double cpn, int freq, DayCount dc = DayCount::Thirty360US) {
    BondTerms t;
    t.id = id;
    t.issue = issue;
    t.maturity = mat;
    t.coupon = cpn;
    t.freq = freq;
    t.dc = dc;
    t.roll_coupon = Roll::None;
    t.roll_maturity = Roll::None;
    return t;
}
static Date D(const char* s) { return Date::parse(s); }

// ---------- dates ----------
TEST(date_roundtrip_every_day_1900_2200) {
    Date d = D("1900-01-01");
    for (int i = 0; i < 110000; ++i) {
        auto v = d.ymd();
        CHECK(Date::from_ymd(v.y, v.m, v.d) == d);
        d = d + 1;
    }
}
TEST(date_known_values) {
    CHECK(D("1970-01-01").serial() == 0);
    CHECK(D("2000-03-01") - D("2000-02-28") == 2);
    CHECK(D("1900-03-01") - D("1900-02-28") == 1);
    CHECK(D("2026-12-06").weekday() == 6);
    CHECK(D("2024-02-29").add_months(12) == D("2025-02-28"));
    CHECK(D("2024-08-31").add_months(6) == D("2025-02-28"));
    CHECK_THROWS(Date::parse("2025-02-29"));
    CHECK_THROWS(Date::parse("2025/02/20"));
}

// ---------- day counts ----------
TEST(daycount_reference_values) {
    CHECK_NEAR(8.83 * year_fraction(DayCount::Thirty360US, D("2022-01-08"), D("2022-03-13")), 1.5943, 1e-3);
    CHECK_NEAR(year_fraction(DayCount::Act365F, D("2025-01-01"), D("2026-01-01")), 1.0, 1e-15);
    CHECK_NEAR(year_fraction(DayCount::Act360, D("2025-01-01"), D("2026-01-01")), 365.0 / 360.0, 1e-15);
    CHECK_NEAR(year_fraction(DayCount::ActActISDA, D("2023-11-01"), D("2024-05-01")), 61.0 / 365.0 + 121.0 / 366.0, 1e-14);
    CHECK_NEAR(year_fraction(DayCount::Thirty360US, D("2025-01-31"), D("2025-03-31")), 60.0 / 360.0, 1e-15);
    CHECK_NEAR(year_fraction(DayCount::Thirty360E, D("2025-01-30"), D("2025-03-31")), 60.0 / 360.0, 1e-15);
    // ACT/365L leap-year denominator check vs non-leap year
    CHECK_NEAR(year_fraction(DayCount::Act365L, D("2024-01-01"), D("2024-07-01"), D("2024-01-01"), D("2024-07-01"), 2), 182.0 / 366.0, 1e-15);
    CHECK_NEAR(year_fraction(DayCount::Act365L, D("2025-01-01"), D("2025-07-01"), D("2025-01-01"), D("2025-07-01"), 2), 181.0 / 365.0, 1e-15);
    // 30E/360-ISDA: Feb 28/29 adjusted to 30 when NOT maturity, unadjusted at maturity
    CHECK_NEAR(year_fraction(DayCount::Thirty360E_ISDA, D("2024-02-29"), D("2024-08-31"), Date(), Date(), 2, false, false, false), 180.0 / 360.0, 1e-15);
    CHECK_NEAR(year_fraction(DayCount::Thirty360E_ISDA, D("2024-01-31"), D("2024-02-29"), Date(), Date(), 2, false, false, true), 29.0 / 360.0, 1e-15);
}
TEST(daycount_additivity_and_antisymmetry) {
    std::mt19937 g(7);
    for (int i = 0; i < 2000; ++i) {
        Date a = D("2000-01-01") + int(g() % 9000), b = a + int(g() % 3000), c = b + int(g() % 3000);
        CHECK_NEAR(year_fraction(DayCount::ActActISDA, a, c), year_fraction(DayCount::ActActISDA, a, b) + year_fraction(DayCount::ActActISDA, b, c), 1e-12);
        CHECK_NEAR(year_fraction(DayCount::Act365F, a, b), -year_fraction(DayCount::Act365F, b, a), 1e-15);
    }
}

// ---------- calendar ----------
TEST(business_day_rolls) {
    Calendar cal({D("2026-12-25")});
    CHECK(cal.adjust(D("2026-12-25"), Roll::Following) == D("2026-12-28"));
    CHECK(cal.adjust(D("2026-12-25"), Roll::Preceding) == D("2026-12-24"));
    CHECK(cal.adjust(D("2026-12-25"), Roll::None) == D("2026-12-25"));
    Calendar c2({D("2026-07-31")});
    CHECK(c2.adjust(D("2026-07-31"), Roll::Following) == D("2026-08-03"));
    CHECK(c2.adjust(D("2026-07-31"), Roll::ModifiedFollowing) == D("2026-07-30"));
    Calendar c3({D("2026-08-03")});  // Monday
    CHECK(c3.adjust(D("2026-08-03"), Roll::ModifiedPreceding) == D("2026-08-04"));
    CHECK(cal.add_business_days(D("2026-12-24"), 1) == D("2026-12-28"));
}

// ---------- schedules ----------
TEST(schedule_regular_and_stub) {
    Calendar cal;
    auto s = build_schedule(make("A", D("2025-01-15"), D("2030-01-15"), 6.0, 2), cal);
    CHECK(s.size() == 10);
    CHECK_NEAR(s.coupon[0], 3.0, 1e-12);
    CHECK(s.regular[0] == 1);

    auto st = build_schedule(make("B", D("2025-03-01"), D("2027-01-15"), 6.0, 2), cal);
    CHECK(st.regular[0] == 0);
    CHECK(st.coupon[0] < 3.0 && st.coupon[0] > 0.0);
    CHECK(st.acc_start[0] == D("2025-03-01"));
    CHECK(st.ref_start[0] == D("2025-01-15"));
    for (size_t i = 1; i < st.size(); ++i) CHECK(st.pay[i] > st.pay[i - 1]);
}
TEST(schedule_long_front_and_back_stubs) {
    Calendar cal;
    // Long front stub under ACT/ACT-ICMA: 2025-05-01 -> 2027-01-15 (8.5m first coupon > 3.0)
    auto t = make("LF", D("2025-05-01"), D("2027-01-15"), 6.0, 2, DayCount::ActActICMA);
    t.stub = StubRule::LongFront;
    auto lf = build_schedule(t, cal);
    CHECK(lf.size() == 3);
    CHECK(lf.acc_start[0] == D("2025-05-01"));
    CHECK(lf.acc_end[0] == D("2026-01-15"));
    CHECK(lf.regular[0] == 0);
    CHECK(lf.coupon[0] > 3.0 && lf.coupon[0] < 6.0);
    // ICMA Rule 251: full quasi-period [2025-07-15..2026-01-15] gives 3.0 + partial [2025-05-01..2025-07-15]
    double part = double(D("2025-07-15") - D("2025-05-01")) / (2.0 * double(D("2025-07-15") - D("2025-01-15")));
    CHECK_NEAR(lf.coupon[0], 6.0 * (0.5 + part), 1e-12);

    // Long back stub
    auto tb = make("LB", D("2025-01-15"), D("2026-09-01"), 6.0, 2, DayCount::ActActICMA);
    tb.stub = StubRule::LongBack;
    auto lb = build_schedule(tb, cal);
    CHECK(lb.size() == 3);
    CHECK(lb.acc_start.back() == D("2026-01-15"));
    CHECK(lb.acc_end.back() == D("2026-09-01"));
    CHECK(lb.coupon.back() > 3.0);

    // Short back stub
    auto sb_t = make("SB", D("2025-01-15"), D("2026-09-01"), 6.0, 2, DayCount::Thirty360US);
    sb_t.stub = StubRule::ShortBack;
    auto sb = build_schedule(sb_t, cal);
    CHECK(sb.size() == 4);
    CHECK(sb.regular.back() == 0);
    CHECK(sb.coupon.back() < 3.0);
}
TEST(schedule_eom_rule_keeps_month_end) {
    Calendar cal;
    auto t = make("E", D("2025-02-28"), D("2027-02-28"), 5.0, 2);
    t.eom = true;
    auto s = build_schedule(t, cal);
    CHECK(s.acc_end[0] == D("2025-08-31"));
    CHECK(s.acc_end[1] == D("2026-02-28"));
    auto t2 = t;
    t2.eom = false;
    CHECK(build_schedule(t2, cal).acc_end[0] == D("2025-08-28"));
}
TEST(schedule_rejects_bad_terms) {
    Calendar cal;
    CHECK_THROWS(build_schedule(make("x", D("2025-01-01"), D("2024-01-01"), 5, 2), cal));
    CHECK_THROWS(build_schedule(make("x", D("2025-01-01"), D("2030-01-01"), 5, 5), cal));
    auto t = make("x", D("2025-01-01"), D("2030-01-01"), 5, 2);
    t.amort = {{D("2026-03-03"), 10.0}};
    CHECK_THROWS(build_schedule(t, cal));
    t.amort = {{D("2026-01-01"), 150.0}};
    CHECK_THROWS(build_schedule(t, cal));
}
TEST(holiday_roll_opposite_directions_for_gsec) {
    Calendar cal({D("2026-07-08"), D("2028-01-10")});
    BondTerms t = make("G", D("2018-01-08"), D("2028-01-08"), 7.0, 2);
    t.roll_coupon = Roll::Following;
    t.roll_maturity = Roll::Preceding;
    auto s = build_schedule(t, cal);
    for (size_t i = 0; i < s.size(); ++i)
        if (s.acc_end[i] == D("2026-07-08")) CHECK(s.pay[i] == D("2026-07-09"));
    CHECK(s.pay.back() == D("2028-01-07"));
}

// ---------- pricing invariants ----------
TEST(par_bond_prices_at_par_on_coupon_date) {
    Calendar cal;
    for (int f : {1, 2, 4, 12})
        for (double c : {0.5, 4.0, 7.25, 12.0}) {
            auto s = build_schedule(make("P", D("2025-01-15"), D("2032-01-15"), c, f), cal);
            Pos pos = locate(s, D("2025-01-15"));
            auto wos = workouts(s, pos, D("2025-01-15"));
            CHECK_NEAR(eval_yield(s, pos, wos.back(), c / 100.0).p, 100.0, 1e-9);
        }
}
TEST(accrued_is_zero_on_coupon_date_and_full_before_pay) {
    Calendar cal;
    for (auto dc : {DayCount::Thirty360US, DayCount::Thirty360E, DayCount::Act360, DayCount::Act365F, DayCount::ActActISDA, DayCount::ActActICMA}) {
        auto s = build_schedule(make("Z", D("2025-01-15"), D("2030-01-15"), 6.0, 2, dc), cal);
        CHECK_NEAR(locate(s, D("2026-01-15")).accrued, 0.0, 1e-12);
        CHECK_NEAR(locate(s, D("2026-01-14")).accrued, s.coupon[2], 0.05);
    }
}
TEST(accrued_monotone_within_period) {
    Calendar cal;
    auto s = build_schedule(make("M", D("2025-01-15"), D("2030-01-15"), 6.0, 2, DayCount::ActActICMA), cal);
    double prev = -1;
    for (Date d = D("2026-01-15"); d < D("2026-07-15"); d = d + 1) {
        double a = locate(s, d).accrued;
        CHECK(a >= prev);
        prev = a;
    }
}
TEST(ex_coupon_shut_period_invariants) {
    Calendar cal;
    auto t = make("EX", D("2024-07-15"), D("2030-07-15"), 8.0, 2);
    t.ex_coupon_days = 7;
    auto s = build_schedule(t, cal);
    // Next coupon is 2026-07-15 (coupon = 4.0); ex_date is 2026-07-08
    Date cum = D("2026-07-07"), ex = D("2026-07-08");
    auto r_cum = analyze(s, cum, Quote::Yield, 0.08, nullptr);
    auto r_ex = analyze(s, ex, Quote::Yield, 0.08, nullptr);
    CHECK(r_cum.ok && r_ex.ok);
    CHECK(!r_cum.ex_coupon && r_ex.ex_coupon);
    CHECK(r_cum.accrued > 3.5);
    CHECK(r_ex.accrued < 0.0);
    // Dirty price drops by ~coupon (4.0) across ex-date while clean price remains nearly continuous!
    CHECK_NEAR(r_cum.dirty - r_ex.dirty, 4.0, 0.05);
    CHECK_NEAR(r_cum.clean, r_ex.clean, 0.05);
    // Roundtrip price -> yield -> price inside ex-coupon window
    auto rt = analyze(s, ex, Quote::Price, r_ex.clean, nullptr);
    CHECK_NEAR(rt.yield, 0.08, 1e-10);
}
TEST(price_decreases_as_yield_rises_incl_negative_yield) {
    Calendar cal;
    auto s = build_schedule(make("Q", D("2025-01-15"), D("2035-01-15"), 5.0, 2), cal);
    Pos pos = locate(s, D("2026-03-10"));
    auto w = workouts(s, pos, D("2026-03-10")).back();
    double prev = 1e300;
    for (double y = -0.03; y < 0.40; y += 0.0025) {
        double p = eval_yield(s, pos, w, y).p;
        CHECK(p < prev);
        prev = p;
    }
}
TEST(roundtrip_price_yield_price_randomised) {
    Calendar cal;
    std::mt19937 g(42);
    std::uniform_real_distribution<double> U(0, 1);
    int freqs[] = {1, 2, 4, 12};
    DayCount dcs[] = {DayCount::Thirty360US, DayCount::Thirty360E, DayCount::Act360,
                      DayCount::Act365F, DayCount::ActActISDA, DayCount::ActActICMA};
    StubRule stubs[] = {StubRule::ShortFront, StubRule::LongFront, StubRule::ShortBack, StubRule::LongBack};
    for (int i = 0; i < 4000; ++i) {
        Date issue = D("2015-01-01") + int(g() % 3000);
        Date mat = issue + 400 + int(g() % 9000);
        auto t = make("R", issue, mat, U(g) * 14.0, freqs[g() % 4], dcs[g() % 6]);
        t.stub = stubs[g() % 4];
        auto s = build_schedule(t, cal);
        Date settle = issue + int(g() % uint32_t(std::max(1, mat - issue - 1)));
        Pos pos;
        try { pos = locate(s, settle); } catch (...) { continue; }
        auto w = workouts(s, pos, settle).back();
        double y = -0.01 + U(g) * 0.30;
        double dirty = eval_yield(s, pos, w, y).p;
        double y2 = solve_yield(s, pos, w, dirty);
        CHECK_NEAR(y2, y, 1e-9);
        CHECK_NEAR(eval_yield(s, pos, w, y2).p, dirty, 1e-8);
    }
}
TEST(analytic_risk_matches_finite_difference) {
    Calendar cal;
    std::mt19937 g(9);
    for (int i = 0; i < 300; ++i) {
        Date issue = D("2020-01-01") + int(g() % 1000);
        auto s = build_schedule(make("D", issue, issue + 800 + int(g() % 7000), 1.0 + (g() % 1000) / 100.0, 2), cal);
        Date settle = issue + int(g() % 700);
        Pos pos = locate(s, settle);
        auto w = workouts(s, pos, settle).back();
        double y = 0.02 + (g() % 1000) / 10000.0, h = 1e-5;
        double pm = eval_yield(s, pos, w, y - h).p, p0 = eval_yield(s, pos, w, y).p, pp = eval_yield(s, pos, w, y + h).p;
        Risk r = risk_at(s, pos, w, y);
        CHECK_NEAR(r.mod_dur, -(pp - pm) / (2 * h) / p0, 1e-5);
        CHECK_NEAR(r.convexity, (pp - 2 * p0 + pm) / (h * h) / p0, 1e-2);
        CHECK(r.macaulay > r.mod_dur);
    }
}
TEST(zero_coupon_pricing) {
    Calendar cal;
    auto s = build_schedule(make("Z0", D("2026-01-01"), D("2031-01-01"), 0.0, 0, DayCount::Act365F), cal);
    Pos pos = locate(s, D("2026-01-01"));
    auto w = workouts(s, pos, D("2026-01-01")).back();
    double t = year_fraction(DayCount::Act365F, D("2026-01-01"), D("2031-01-01"));
    CHECK_NEAR(eval_yield(s, pos, w, 0.07).p, 100.0 / std::pow(1.07, t), 1e-10);
    CHECK_NEAR(locate(s, D("2027-06-01")).accrued, 0.0, 1e-15);
}
TEST(amortising_bond_principal_conservation) {
    Calendar cal;
    auto t = make("AM", D("2025-01-15"), D("2030-01-15"), 8.0, 2);
    t.amort = {{D("2026-01-15"), 20.0}, {D("2027-01-15"), 20.0}, {D("2028-01-15"), 20.0}};
    auto s = build_schedule(t, cal);
    double sum = 0;
    for (double p : s.principal) sum += p;
    CHECK_NEAR(sum, 100.0, 1e-12);
    for (size_t i = 1; i < s.size(); ++i) CHECK_NEAR(s.outstanding[i], s.outstanding[i - 1] - s.principal[i - 1], 1e-12);
    CHECK(s.coupon.back() < s.coupon.front());
    Pos pos = locate(s, D("2025-01-15"));
    auto w = workouts(s, pos, D("2025-01-15")).back();
    CHECK_NEAR(eval_yield(s, pos, w, 0.08).p, 100.0, 1e-9);
}
TEST(step_up_coupon_applies_from_effective_date) {
    Calendar cal;
    auto t = make("SU", D("2025-01-15"), D("2029-01-15"), 5.0, 2);
    t.step = {{D("2027-01-15"), 7.0}};
    auto s = build_schedule(t, cal);
    CHECK_NEAR(s.coupon[0], 2.5, 1e-12);
    CHECK_NEAR(s.coupon[3], 2.5, 1e-12);
    CHECK_NEAR(s.coupon[4], 3.5, 1e-12);
}
TEST(callable_and_puttable_bond_workouts) {
    Calendar cal;
    auto t = make("C", D("2025-01-15"), D("2035-01-15"), 9.0, 2);
    t.calls = {{D("2030-01-15"), 100.0}};
    auto s = build_schedule(t, cal);
    auto prem = analyze(s, D("2026-01-15"), Quote::Price, 112.0, nullptr);
    CHECK(prem.ok);
    CHECK(prem.worst.rfind("call", 0) == 0);
    CHECK(prem.yield < prem.ytm);

    auto disc = analyze(s, D("2026-01-15"), Quote::Price, 90.0, nullptr);
    CHECK(disc.ok);
    CHECK(disc.worst == "maturity");
    CHECK_NEAR(disc.yield, disc.ytm, 1e-12);

    auto back = analyze(s, D("2026-01-15"), Quote::Yield, prem.yield, nullptr);
    CHECK_NEAR(back.clean, 112.0, 1e-8);

    // Puttable discount bond: YTP > YTM
    auto tp = make("PUT", D("2024-07-01"), D("2032-07-01"), 6.4, 2);
    tp.puts = {{D("2029-07-01"), 100.0}};
    auto sp = build_schedule(tp, cal);
    auto put_res = analyze(sp, D("2026-12-07"), Quote::Price, 95.0, nullptr);
    CHECK(put_res.ok);
    CHECK(!std::isnan(put_res.ytp));
    CHECK(put_res.ytp > put_res.ytm);
}
TEST(solver_failure_modes_return_errors_not_garbage) {
    Calendar cal;
    auto s = build_schedule(make("F", D("2025-01-15"), D("2030-01-15"), 5.0, 2), cal);
    CHECK(!analyze(s, D("2026-01-15"), Quote::Price, -5.0, nullptr).ok);
    CHECK(!analyze(s, D("2031-01-15"), Quote::Price, 100.0, nullptr).ok);
    CHECK(!analyze(s, D("2026-01-15"), Quote::Price, 1e12, nullptr).ok);
    CHECK(analyze(s, D("2029-07-14"), Quote::Price, 100.0, nullptr).ok);
    CHECK(analyze(s, D("2026-01-15"), Quote::Price, 0.01, nullptr).ok);
}

// ---------- curve ----------
static std::vector<ParQuote> sample_quotes() {
    return {{0.5, 0.0640, 0}, {1.0, 0.0655, 0}, {2.0, 0.0680, 2}, {3.0, 0.0695, 2},
            {5.0, 0.0715, 2}, {7.0, 0.0725, 2}, {10.0, 0.0735, 2}, {15.0, 0.0745, 2}};
}
TEST(bootstrap_reprices_its_own_par_instruments) {
    auto q = sample_quotes();
    for (auto interp : {CurveInterp::LogLinearDF, CurveInterp::MonotoneCubicZero}) {
        Curve cv = bootstrap(D("2026-12-06"), q, -1, 0.0, interp);
        for (const auto& pq : q) {
            if (pq.freq == 0) {
                CHECK_NEAR(cv.df(pq.tenor), 1.0 / (1.0 + pq.rate * pq.tenor), 1e-12);
                continue;
            }
            double pv = cv.df(pq.tenor);
            for (int i = 1; i <= int(pq.tenor * pq.freq + 0.5); ++i)
                pv += pq.rate / pq.freq * cv.df(double(i) / pq.freq);
            CHECK_NEAR(pv, 1.0, 1e-11);
        }
    }
}
TEST(curve_discount_factors_monotone_for_positive_rates) {
    for (auto interp : {CurveInterp::LogLinearDF, CurveInterp::MonotoneCubicZero}) {
        Curve cv = bootstrap(D("2026-12-06"), sample_quotes(), -1, 0.0, interp);
        double prev = 1.0;
        for (double t = 0.01; t < 30; t += 0.05) {
            double d = cv.df(t);
            CHECK(d > 0 && d < prev);
            prev = d;
        }
        CHECK(cv.forward_rate(2.0, 5.0) > 0.0);
    }
}
TEST(curve_pricing_par_bond_and_forward_settle) {
    Date val = D("2026-12-06");
    Calendar cal;
    auto s = build_schedule(make("PC", val, val.add_months(60), 7.15, 2), cal);
    Curve cv = bootstrap(val, sample_quotes());
    CHECK_NEAR(curve_dirty(s, locate(s, val), cv, 0.0), 100.0, 0.02);
    // Forward settlement after curve valuation date still prices cleanly
    auto fwd = analyze(s, val + 30, Quote::Price, 100.0, &cv);
    CHECK(fwd.ok && !std::isnan(fwd.z_spread_bp) && !std::isnan(fwd.g_spread_bp));
}
TEST(zspread_roundtrip) {
    Date val = D("2026-12-06");
    Calendar cal;
    auto s = build_schedule(make("ZS", D("2024-06-06"), D("2034-06-06"), 8.0, 2), cal);
    Curve cv = bootstrap(val, sample_quotes());
    Pos pos = locate(s, val);
    for (double z : {-0.005, 0.0, 0.0125, 0.04}) {
        double dirty = curve_dirty(s, pos, cv, z);
        CHECK_NEAR(solve_zspread(s, pos, cv, dirty), z, 1e-12);
    }
}
TEST(key_rate_durations_sum_to_parallel_duration) {
    Date val = D("2026-12-06");
    Calendar cal;
    auto s = build_schedule(make("K", D("2024-06-06"), D("2036-06-06"), 7.5, 2), cal);
    auto q = sample_quotes();
    auto krd = key_rate_durations(s, val, val, q);
    double sum = 0;
    for (const auto& k : krd) {
        sum += k.krd;
        CHECK(k.krd > -1e-9);
    }
    Pos pos = locate(s, val);
    Curve base = bootstrap(val, q);
    double p0 = curve_dirty(s, pos, base, 0), p1 = curve_dirty(s, pos, base.shifted(1e-4), 0);
    CHECK_NEAR(sum, -(p1 - p0) / (p0 * 1e-4), 2e-3);
    CHECK(sum > 0);
    CHECK_NEAR(krd.back().krd, 0.0, 1e-12);
}

// ---------- elasticity ----------
TEST(elasticity_recovers_known_slope_and_robust_to_outliers) {
    std::mt19937 g(3);
    std::normal_distribution<double> N(0, 0.02);
    std::vector<double> p, q;
    for (int i = 0; i < 400; ++i) {
        double pr = 90 + (g() % 2000) / 100.0;
        p.push_back(pr);
        q.push_back(std::exp(8.0 - 1.8 * std::log(pr) + N(g)));
    }
    auto e = estimate_elasticity(p, q);
    CHECK_NEAR(e.beta, -1.8, 0.02);
    CHECK(e.ci_low < -1.8 && -1.8 < e.ci_high);
    CHECK(e.hc1_std_err > 0.0);
    CHECK(e.p_value < 1e-6);
    CHECK(e.elastic);
    CHECK_NEAR(e.durbin_watson, 2.0, 0.3);

    // Inject severe bid outlier: Huber IRLS stays close to -1.8 while OLS shifts
    p.push_back(120.0);
    q.push_back(5000.0);
    auto eo = estimate_elasticity(p, q);
    CHECK(std::fabs(eo.robust_beta - (-1.8)) < std::fabs(eo.beta - (-1.8)));

    // Exact Student-t critical value sanity check
    CHECK_NEAR(t_crit95(1), 12.7062, 1e-3);
    CHECK_NEAR(t_crit95(10), 2.2281, 1e-3);
    CHECK_NEAR(t_crit95(10000), 1.9602, 1e-3);

    CHECK_THROWS(estimate_elasticity({100, 100, 100, 100}, {1, 2, 3, 4}));
    CHECK_THROWS(estimate_elasticity({100, 101}, {1, 2}));
    CHECK_THROWS(estimate_elasticity({100, -1, 102}, {1, 2, 3}));
}

// ---------- determinism and concurrency ----------
static std::vector<BondRequest> random_portfolio(size_t n, unsigned seed, const Calendar& cal) {
    std::mt19937 g(seed);
    std::vector<BondRequest> v;
    v.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        BondRequest r;
        Date issue = D("2018-01-01") + int(g() % 2500);
        static const int fr[4] = {0, 1, 2, 4};
        static const DayCount dcs[3] = {DayCount::Thirty360US, DayCount::ActActICMA, DayCount::Act365F};
        const std::string id = "B" + std::to_string(i);
        const int f = fr[g() % 4];
        r.terms = make(id.c_str(), issue, issue + 800 + int(g() % 9000), f == 0 ? 0.0 : 2.0 + (g() % 1000) / 100.0, f, dcs[g() % 3]);
        if (f > 0 && i % 7 == 0) {
            Date mid = issue + 1200;
            if (mid < r.terms.maturity) r.terms.calls = {{r.terms.maturity.add_months(-12), 100.0}};
        }
        try { r.sched = build_schedule(r.terms, cal); r.schedule_ok = true; } catch (const std::exception& e) { r.schedule_error = e.what(); }
        r.qtype = Quote::Price;
        r.quote = 85.0 + (g() % 3000) / 100.0;
        v.push_back(std::move(r));
    }
    return v;
}
TEST(batch_output_identical_across_thread_counts) {
    Calendar cal;
    auto reqs = random_portfolio(2000, 5, cal);
    Date settle = D("2026-12-06");
    auto ref = price_batch(reqs, settle, nullptr, 1);
    for (unsigned th : {2u, 3u, 8u, 64u}) {
        auto got = price_batch(reqs, settle, nullptr, th);
        CHECK(got.size() == ref.size());
        for (size_t i = 0; i < ref.size(); ++i) {
            CHECK(got[i].id == ref[i].id);
            CHECK(got[i].ok == ref[i].ok);
            if (ref[i].ok) {
                CHECK(std::memcmp(&got[i].yield, &ref[i].yield, sizeof(double)) == 0);
                CHECK(std::memcmp(&got[i].dv01, &ref[i].dv01, sizeof(double)) == 0);
            }
        }
    }
}
TEST(one_bad_bond_does_not_poison_batch) {
    Calendar cal;
    auto reqs = random_portfolio(50, 11, cal);
    reqs[10].quote = -1000.0;
    auto out = price_batch(reqs, D("2026-12-06"), nullptr, 4);
    CHECK(!out[10].ok);
    int ok = 0;
    for (const auto& o : out) ok += o.ok;
    CHECK(ok >= 30);
}

// ---------- io & report ----------
TEST(csv_rfc4180_and_malformed_row_isolation) {
    Calendar cal;
    std::string text =
        "id,issue,maturity,coupon,freq,daycount,quote_type,quote,step\n"
        "\"OK,1\",2024-01-15,2030-01-15,7.0,2,30/360,price,99.5,\"2027-01-15:8.0\"\n"
        "BAD1,2024-01-15,2030-02-30,7.0,2,30/360,price,99.5,\n"
        "BAD2,2024-01-15,2030-01-15,seven,2,30/360,price,99.5,\n"
        "BAD3,2024-01-15,2030-01-15,7.0,2,WEIRD,price,99.5,\n";
    auto reqs = parse_bonds_csv(text, cal);
    CHECK(reqs.size() == 4);
    CHECK(reqs[0].schedule_ok && reqs[0].terms.id == "OK,1");
    for (int i = 1; i < 4; ++i) {
        CHECK(!reqs[i].schedule_ok);
        CHECK(reqs[i].schedule_error.find("line") != std::string::npos);
    }
    auto res = price_batch(reqs, D("2026-12-06"), nullptr, 2);
    auto j = results_json(res, D("2026-12-06"), 1.25);
    CHECK(j.find("\"bonds\"") != std::string::npos);
    DashboardInput di;
    di.results = res;
    di.settle = D("2026-12-06");
    auto html = render_html_report(di);
    CHECK(html.find("<!DOCTYPE html>") != std::string::npos);
}

int main() { return run_all(); }
