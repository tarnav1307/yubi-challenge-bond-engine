// Price elasticity of demand: log-log OLS, exact Student-t CIs, HC1 robust SEs, Huber IRLS, and yield-elasticity bridge.
#pragma once
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace bond {

struct Elasticity {
    double alpha = 0.0;      // log-space intercept
    double beta = 0.0;       // price elasticity of demand (d ln Q / d ln P)
    double std_err = 0.0;    // classical OLS standard error
    double hc1_std_err = 0.0;// heteroskedasticity-consistent (White HC1) standard error
    double ci_low = 0.0;     // 95% Student-t CI lower bound
    double ci_high = 0.0;    // 95% Student-t CI upper bound
    double t_stat = 0.0;
    double p_value = 0.0;
    double r2 = 0.0;
    double adj_r2 = 0.0;
    double rmse = 0.0;
    double durbin_watson = 0.0;
    double robust_beta = 0.0;// Huber IRLS slope resistant to bid outliers
    size_t n = 0;
    bool elastic = false;    // |beta| > 1
};

// Regularized incomplete beta I_x(a, b) via Lentz's continued fraction (Numerical Recipes).
inline double betacf(double a, double b, double x) {
    constexpr int MAXIT = 200;
    constexpr double EPS = 3e-14, FPMIN = 1e-300;
    const double qab = a + b, qap = a + 1.0, qam = a - 1.0;
    double c = 1.0, d = 1.0 - qab * x / qap;
    if (std::fabs(d) < FPMIN) d = FPMIN;
    d = 1.0 / d;
    double h = d;
    for (int m = 1; m <= MAXIT; ++m) {
        const double m2 = 2.0 * m;
        double aa = m * (b - m) * x / ((qam + m2) * (a + m2));
        d = 1.0 + aa * d;
        if (std::fabs(d) < FPMIN) d = FPMIN;
        c = 1.0 + aa / c;
        if (std::fabs(c) < FPMIN) c = FPMIN;
        d = 1.0 / d;
        h *= d * c;
        aa = -(a + m) * (qab + m) * x / ((a + m2) * (qap + m2));
        d = 1.0 + aa * d;
        if (std::fabs(d) < FPMIN) d = FPMIN;
        c = 1.0 + aa / c;
        if (std::fabs(c) < FPMIN) c = FPMIN;
        d = 1.0 / d;
        const double del = d * c;
        h *= del;
        if (std::fabs(del - 1.0) <= EPS) break;
    }
    return h;
}

inline double betai(double a, double b, double x) {
    if (x <= 0.0) return 0.0;
    if (x >= 1.0) return 1.0;
    const double bt = std::exp(std::lgamma(a + b) - std::lgamma(a) - std::lgamma(b) +
                               a * std::log(x) + b * std::log(1.0 - x));
    if (x < (a + 1.0) / (a + b + 2.0)) return bt * betacf(a, b, x) / a;
    return 1.0 - bt * betacf(b, a, 1.0 - x) / b;
}

// Two-sided Student-t p-value for statistic |t| with df degrees of freedom.
inline double student_t_pvalue(double t_abs, double df) {
    if (df <= 0.0 || !std::isfinite(t_abs)) return NAN;
    const double x = df / (df + t_abs * t_abs);
    return betai(0.5 * df, 0.5, x);
}

// Exact two-sided 95% Student-t critical value for any df >= 1 via bisection on student_t_pvalue.
inline double t_crit95(size_t df) {
    if (df == 0) return NAN;
    double lo = 1.9, hi = (df == 1 ? 13.0 : (df <= 3 ? 5.0 : 3.2));
    const double d = double(df);
    while (student_t_pvalue(hi, d) > 0.05) hi *= 1.5;
    for (int it = 0; it < 60; ++it) {
        const double mid = 0.5 * (lo + hi);
        if (student_t_pvalue(mid, d) > 0.05) lo = mid;
        else hi = mid;
    }
    return 0.5 * (lo + hi);
}

inline Elasticity estimate_elasticity(const std::vector<double>& price, const std::vector<double>& qty) {
    const size_t n = price.size();
    if (n != qty.size()) throw std::invalid_argument("price and quantity length differ");
    if (n < 3) throw std::invalid_argument("elasticity needs at least 3 observations");
    std::vector<double> x(n), y(n);
    double mx = 0.0, my = 0.0;
    for (size_t i = 0; i < n; ++i) {
        if (!(price[i] > 0.0) || !(qty[i] > 0.0))
            throw std::invalid_argument("prices and quantities must be positive");
        x[i] = std::log(price[i]);
        y[i] = std::log(qty[i]);
        mx += x[i];
        my += y[i];
    }
    mx /= double(n);
    my /= double(n);

    double sxx = 0.0, sxy = 0.0, syy = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double dx = x[i] - mx, dy = y[i] - my;
        sxx += dx * dx;
        sxy += dx * dy;
        syy += dy * dy;
    }
    if (sxx < 1e-18) throw std::invalid_argument("no price variation: elasticity is not identified");

    Elasticity e;
    e.n = n;
    e.beta = sxy / sxx;
    e.alpha = my - e.beta * mx;

    double sse = 0.0, hc_num = 0.0, dw_num = 0.0, prev_res = 0.0;
    std::vector<double> res(n);
    for (size_t i = 0; i < n; ++i) {
        const double r = y[i] - (e.alpha + e.beta * x[i]);
        res[i] = r;
        sse += r * r;
        const double dx = x[i] - mx;
        hc_num += dx * dx * r * r;
        if (i > 0) {
            const double dr = r - prev_res;
            dw_num += dr * dr;
        }
        prev_res = r;
    }

    const double df = double(n - 2);
    const double s2 = sse / df;
    e.rmse = std::sqrt(sse / double(n));
    e.std_err = std::sqrt(s2 / sxx);
    e.hc1_std_err = std::sqrt((double(n) / df) * hc_num / (sxx * sxx));
    e.t_stat = (e.std_err > 0.0) ? e.beta / e.std_err : 0.0;
    e.p_value = (e.std_err > 0.0) ? student_t_pvalue(std::fabs(e.t_stat), df) : 0.0;
    const double tc = t_crit95(n - 2);
    e.ci_low = e.beta - tc * e.std_err;
    e.ci_high = e.beta + tc * e.std_err;
    e.r2 = syy > 0.0 ? 1.0 - sse / syy : 1.0;
    e.adj_r2 = 1.0 - (1.0 - e.r2) * double(n - 1) / df;
    e.durbin_watson = sse > 1e-18 ? dw_num / sse : 2.0;
    e.elastic = std::fabs(e.beta) > 1.0;

    // Huber IRLS robust regression (1.345 * MAD scale) for outlier resistance
    std::vector<double> abs_r(n);
    for (size_t i = 0; i < n; ++i) abs_r[i] = std::fabs(res[i]);
    std::nth_element(abs_r.begin(), abs_r.begin() + n / 2, abs_r.end());
    const double scale = std::max(1e-9, 1.4826 * abs_r[n / 2]);
    const double k_hub = 1.345 * scale;
    double ra = e.alpha, rb = e.beta;
    for (int it = 0; it < 15; ++it) {
        double sw = 0.0, swx = 0.0, swy = 0.0;
        std::vector<double> w(n);
        for (size_t i = 0; i < n; ++i) {
            const double r = std::fabs(y[i] - (ra + rb * x[i]));
            w[i] = (r <= k_hub) ? 1.0 : k_hub / r;
            sw += w[i];
            swx += w[i] * x[i];
            swy += w[i] * y[i];
        }
        const double wmx = swx / sw, wmy = swy / sw;
        double wsxx = 0.0, wsxy = 0.0;
        for (size_t i = 0; i < n; ++i) {
            wsxx += w[i] * (x[i] - wmx) * (x[i] - wmx);
            wsxy += w[i] * (x[i] - wmx) * (y[i] - wmy);
        }
        if (wsxx < 1e-18) break;
        const double next_b = wsxy / wsxx;
        const double next_a = wmy - next_b * wmx;
        if (std::fabs(next_b - rb) < 1e-12) { rb = next_b; break; }
        ra = next_a;
        rb = next_b;
    }
    e.robust_beta = rb;
    return e;
}

// Bridges price elasticity beta to demand sensitivity per +100bp yield increase: d ln Q / dy (in %).
inline double yield_demand_sensitivity(double price_elasticity, double mod_duration) {
    return -price_elasticity * mod_duration;
}

}  // namespace bond
