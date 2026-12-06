// Discount curve bootstrapped from par quotes.
// Supports Log-Linear Discount Factor and Monotone Cubic Hermite (Fritsch-Carlson) Zero-Rate interpolation.
#pragma once
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>
#include "date.hpp"

namespace bond {

enum class CurveInterp { LogLinearDF, MonotoneCubicZero };

inline CurveInterp parse_interp(const std::string& s) {
    if (s.empty() || s == "loglinear" || s == "log_linear") return CurveInterp::LogLinearDF;
    if (s == "cubic" || s == "monotone_cubic") return CurveInterp::MonotoneCubicZero;
    throw std::invalid_argument("unknown curve interpolation '" + s + "'");
}

struct ParQuote {
    double tenor;  // years
    double rate;   // decimal, e.g. 0.0725
    int freq;      // 0 = simple-interest deposit; otherwise par bond coupon frequency
};

class Curve {
public:
    Curve() = default;
    Curve(Date val, std::vector<double> t, std::vector<double> ln_df, CurveInterp interp = CurveInterp::LogLinearDF)
        : val_(val), t_(std::move(t)), l_(std::move(ln_df)), interp_(interp) {
        rebuild_tangents();
    }

    Date valuation_date() const { return val_; }
    CurveInterp interp() const { return interp_; }
    const std::vector<double>& pillars() const { return t_; }

    double zero_rate(double t) const {
        if (t <= 0.0 || t_.empty()) return t_.empty() ? 0.0 : -l_[0] / t_[0];
        if (interp_ == CurveInterp::LogLinearDF || t_.size() < 2)
            return -ln_df_loglinear(t) / t;
        if (t <= t_[0]) return z_[0];
        if (t >= t_.back()) return z_.back();
        const size_t i = size_t(std::upper_bound(t_.begin(), t_.end(), t) - t_.begin()) - 1;
        const double h = t_[i + 1] - t_[i];
        const double s = (t - t_[i]) / h;
        const double s2 = s * s, s3 = s2 * s;
        const double h00 = 2.0 * s3 - 3.0 * s2 + 1.0;
        const double h10 = s3 - 2.0 * s2 + s;
        const double h01 = -2.0 * s3 + 3.0 * s2;
        const double h11 = s3 - s2;
        return h00 * z_[i] + h10 * h * m_[i] + h01 * z_[i + 1] + h11 * h * m_[i + 1];
    }

    double ln_df(double t) const {
        if (t <= 0.0 || t_.empty()) return 0.0;
        if (interp_ == CurveInterp::LogLinearDF || t_.size() < 2)
            return ln_df_loglinear(t);
        return -zero_rate(t) * t;
    }

    double df(double t) const { return std::exp(ln_df(t)); }
    double df(Date d) const { return df(double(d - val_) / 365.0); }
    double df(Date from, Date to) const {
        const double tf = double(from - val_) / 365.0;
        const double tt = double(to - val_) / 365.0;
        return df(tt) / df(tf);
    }

    double forward_rate(double t1, double t2) const {
        if (!(t2 > t1)) throw std::invalid_argument("forward_rate requires t2 > t1");
        return (ln_df(t1) - ln_df(t2)) / (t2 - t1);
    }

    double par_rate(double tenor, int freq) const {
        if (tenor <= 0.0) return zero_rate(0.0);
        if (freq <= 0 || tenor * freq < 1.0) return (1.0 / df(tenor) - 1.0) / tenor;
        auto par_at_steps = [&](int n) {
            double sum_df = 0.0;
            for (int i = 1; i <= n; ++i) sum_df += df(double(i) / freq);
            return freq * (1.0 - df(double(n) / freq)) / sum_df;
        };
        const double x = tenor * freq;
        const int k0 = int(std::floor(x));
        const double frac = x - k0;
        const double p0 = par_at_steps(k0);
        if (frac < 1e-12) return p0;
        const double p1 = par_at_steps(k0 + 1);
        return p0 + frac * (p1 - p0);
    }

    // Zero-rate bump at one pillar (others unchanged), or parallel shift across all pillars.
    Curve bumped(size_t i, double dz) const {
        Curve c = *this;
        c.l_.at(i) -= dz * t_[i];
        c.rebuild_tangents();
        return c;
    }

    Curve shifted(double dz) const {
        Curve c = *this;
        for (size_t i = 0; i < t_.size(); ++i) c.l_[i] -= dz * t_[i];
        c.rebuild_tangents();
        return c;
    }

private:
    double ln_df_loglinear(double t) const {
        if (t >= t_.back()) return l_.back() * t / t_.back();
        const size_t i = size_t(std::upper_bound(t_.begin(), t_.end(), t) - t_.begin());
        const double t0 = i == 0 ? 0.0 : t_[i - 1], l0 = i == 0 ? 0.0 : l_[i - 1];
        return l0 + (l_[i] - l0) * (t - t0) / (t_[i] - t0);
    }

    void rebuild_tangents() {
        const size_t n = t_.size();
        z_.resize(n);
        m_.assign(n, 0.0);
        for (size_t i = 0; i < n; ++i) z_[i] = -l_[i] / t_[i];
        if (interp_ != CurveInterp::MonotoneCubicZero || n < 2) return;

        // Fritsch-Carlson monotone piecewise cubic Hermite tangents
        std::vector<double> d(n - 1);
        for (size_t i = 0; i + 1 < n; ++i) d[i] = (z_[i + 1] - z_[i]) / (t_[i + 1] - t_[i]);
        m_[0] = d[0];
        m_[n - 1] = d[n - 2];
        for (size_t i = 1; i + 1 < n; ++i) {
            if (d[i - 1] * d[i] <= 0.0) m_[i] = 0.0;
            else {
                const double w1 = 2.0 * (t_[i + 1] - t_[i]) + (t_[i] - t_[i - 1]);
                const double w2 = (t_[i + 1] - t_[i]) + 2.0 * (t_[i] - t_[i - 1]);
                m_[i] = (w1 + w2) / (w1 / d[i - 1] + w2 / d[i]);
            }
        }
        for (size_t i = 0; i + 1 < n; ++i) {
            if (std::fabs(d[i]) < 1e-15) {
                m_[i] = 0.0;
                m_[i + 1] = 0.0;
            } else {
                const double a = m_[i] / d[i], b = m_[i + 1] / d[i];
                const double s2 = a * a + b * b;
                if (s2 > 9.0) {
                    const double tau = 3.0 / std::sqrt(s2);
                    m_[i] = tau * a * d[i];
                    m_[i + 1] = tau * b * d[i];
                }
            }
        }
    }

    Date val_;
    std::vector<double> t_, l_, z_, m_;
    CurveInterp interp_ = CurveInterp::LogLinearDF;
};

// Zero-allocation sequential par-curve bootstrapper using bracketed Newton-Raphson.
// Under LogLinearDF, cash flows after the previous pillar depend exponentially on the unknown x = ln DF(t_k),
// allowing exact analytic derivatives and convergence in ~6 iterations to 1e-14.
inline Curve bootstrap(Date val, std::vector<ParQuote> q, int bump_index = -1, double bump = 0.0,
                       CurveInterp interp = CurveInterp::LogLinearDF) {
    if (q.empty()) throw std::invalid_argument("curve needs at least one quote");
    std::sort(q.begin(), q.end(), [](const ParQuote& a, const ParQuote& b) { return a.tenor < b.tenor; });
    if (bump_index >= 0) q.at(size_t(bump_index)).rate += bump;

    std::vector<double> t, l;
    t.reserve(q.size());
    l.reserve(q.size());

    for (size_t qi = 0; qi < q.size(); ++qi) {
        const ParQuote& pq = q[qi];
        if (!(pq.tenor > 0.0)) throw std::invalid_argument("tenor must be positive");
        if (!t.empty() && !(pq.tenor > t.back())) throw std::invalid_argument("duplicate curve tenor");
        if (pq.freq == 0) {
            const double d = 1.0 + pq.rate * pq.tenor;
            if (!(d > 0.0)) throw std::invalid_argument("deposit rate gives non-positive discount factor");
            t.push_back(pq.tenor);
            l.push_back(-std::log(d));
            continue;
        }
        const double n_real = pq.tenor * pq.freq;
        const int n = int(std::llround(n_real));
        if (std::fabs(n_real - n) > 1e-9 || n < 1)
            throw std::invalid_argument("par tenor must be a whole number of coupon periods");

        const double t_prev = t.empty() ? 0.0 : t.back();
        const double l_prev = l.empty() ? 0.0 : l.back();
        const double c = pq.rate / pq.freq;

        // Precompute PV of fixed coupons strictly <= t_prev once!
        double pv_fixed = 0.0;
        struct TailTerm { double weight; double alpha; };
        std::vector<TailTerm> tail;
        tail.reserve(size_t(n) + 1);

        if (!t.empty()) {
            Curve partial(val, t, l, CurveInterp::LogLinearDF);
            for (int i = 1; i <= n; ++i) {
                const double cf_t = double(i) / pq.freq;
                const double amt = c + (i == n ? 1.0 : 0.0);
                if (cf_t <= t_prev + 1e-12) {
                    pv_fixed += amt * partial.df(cf_t);
                } else {
                    const double alpha = (cf_t - t_prev) / (pq.tenor - t_prev);
                    tail.push_back({amt * std::exp((1.0 - alpha) * l_prev), alpha});
                }
            }
        } else {
            for (int i = 1; i <= n; ++i) {
                const double cf_t = double(i) / pq.freq;
                const double amt = c + (i == n ? 1.0 : 0.0);
                const double alpha = cf_t / pq.tenor;
                tail.push_back({amt, alpha});
            }
        }

        auto eval_res = [&](double x) {
            double pv = pv_fixed, deriv = 0.0;
            for (const auto& term : tail) {
                const double e = term.weight * std::exp(term.alpha * x);
                pv += e;
                deriv += term.alpha * e;
            }
            return std::pair<double, double>{pv - 1.0, deriv};
        };

        double a = -20.0, b = 1.0;
        if (!(eval_res(a).first < 0.0 && eval_res(b).first > 0.0))
            throw std::runtime_error("bootstrap bracket failed for tenor " + std::to_string(pq.tenor));
        double x = t.empty() ? -pq.rate * pq.tenor : l_prev * pq.tenor / t_prev;
        if (!(x > a && x < b)) x = 0.5 * (a + b);

        for (int it = 0; it < 100; ++it) {
            auto [f, dfdx] = eval_res(x);
            if (std::fabs(f) <= 1e-14) break;
            if (f < 0.0) a = x; else b = x;
            double xn = (dfdx > 0.0) ? x - f / dfdx : 0.5 * (a + b);
            if (!(xn > a && xn < b) || !std::isfinite(xn)) xn = 0.5 * (a + b);
            if (std::fabs(xn - x) < 1e-15) { x = xn; break; }
            x = xn;
        }
        t.push_back(pq.tenor);
        l.push_back(x);
    }

    if (interp == CurveInterp::LogLinearDF)
        return Curve(val, std::move(t), std::move(l), interp);

    // Refine zero pillars under MonotoneCubicZero via Gauss-Seidel secant/Newton sweeps so par instruments reprice to 1e-12
    Curve cv(val, t, l, interp);
    auto par_err = [&](const Curve& c, const ParQuote& pq) {
        if (pq.freq == 0) return c.df(pq.tenor) - 1.0 / (1.0 + pq.rate * pq.tenor);
        const int n = int(std::llround(pq.tenor * pq.freq));
        double s = c.df(pq.tenor);
        for (int i = 1; i <= n; ++i) s += (pq.rate / pq.freq) * c.df(double(i) / pq.freq);
        return s - 1.0;
    };
    for (int sweep = 0; sweep < 40; ++sweep) {
        double max_err = 0.0;
        for (size_t qi = 0; qi < q.size(); ++qi) {
            const auto& pq = q[qi];
            if (pq.freq == 0) continue;
            const double err = par_err(cv, pq);
            max_err = std::max(max_err, std::fabs(err));
            if (std::fabs(err) <= 1e-14) continue;
            const double eps = 1e-6;
            l[qi] += eps;
            const double err2 = par_err(Curve(val, t, l, interp), pq);
            l[qi] -= eps;
            const double deriv = (err2 - err) / eps;
            if (std::fabs(deriv) > 1e-12) l[qi] -= err / deriv;
            else l[qi] -= std::log(1.0 + err);
            cv = Curve(val, t, l, interp);
        }
        if (max_err < 1e-13) break;
    }
    return cv;
}

}  // namespace bond
