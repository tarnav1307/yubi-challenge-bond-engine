// bondpx: cross-platform CLI front end for bond pricing, curve analytics, demand elasticity, and reporting.
#ifdef _WIN32
#include <io.h>
#define BONDPX_ISATTY(fd) _isatty(fd)
#define BONDPX_STDOUT_FD _fileno(stdout)
#else
#include <unistd.h>
#define BONDPX_ISATTY(fd) isatty(fd)
#define BONDPX_STDOUT_FD STDOUT_FILENO
#endif

#include <chrono>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include "dashboard.hpp"
#include "elasticity.hpp"
#include "engine.hpp"
#include "io.hpp"
#include "report.hpp"

using namespace bond;

static const char* USAGE =
    "usage:\n"
    "  bondpx demo       [--data DIR] [--out DIR] [--interp loglinear|cubic]\n"
    "  bondpx price      --bonds F [--market F] [--holidays F] [--demand F] [--krd ID] [--settle YYYY-MM-DD] [--threads N] [--interp loglinear|cubic] [--out F] [--json F]\n"
    "  bondpx dashboard  --bonds F [--market F] [--holidays F] [--settle YYYY-MM-DD] [--krd ID] [--demand F] [--interp loglinear|cubic] [--html F] [--color]\n"
    "  bondpx elasticity --demand F\n";

using Args = std::map<std::string, std::string>;

static Args parse_args(int argc, char** argv, int from) {
    Args a;
    for (int i = from; i < argc; ++i) {
        std::string k = argv[i];
        if (k.rfind("--", 0) != 0) throw std::runtime_error("unexpected argument '" + k + "'");
        k = k.substr(2);
        if (k == "color") { a[k] = "1"; continue; }
        if (i + 1 >= argc) throw std::runtime_error("--" + k + " needs a value");
        a[k] = argv[++i];
    }
    return a;
}

static std::string get(const Args& a, const char* k, const std::string& def = "") {
    auto it = a.find(k);
    return it == a.end() ? def : it->second;
}

struct Run {
    std::optional<Curve> owned_curve;
    DashboardInput dash;
    std::vector<BondResult> results;
    std::string csv;
};

static Run execute_run(const Args& a, bool want_dashboard) {
    Calendar cal;
    if (!get(a, "holidays").empty()) cal = parse_holidays(read_file(get(a, "holidays")));
    auto reqs = parse_bonds_csv(read_file(get(a, "bonds")), cal);

    const CurveInterp interp = parse_interp(get(a, "interp"));
    Market mkt;
    const bool have_market = !get(a, "market").empty();
    Run r;
    if (have_market) {
        mkt = parse_market(read_file(get(a, "market")));
        r.owned_curve = bootstrap(mkt.valuation, mkt.quotes, -1, 0.0, interp);
    }

    Date settle;
    if (!get(a, "settle").empty()) settle = Date::parse(get(a, "settle"));
    else if (have_market) settle = mkt.valuation;
    else throw std::runtime_error("need --settle or --market");

    int raw_threads = get(a, "threads").empty()
                          ? int(std::min(8u, std::max(1u, std::thread::hardware_concurrency())))
                          : parse_int(get(a, "threads"), "threads");
    if (raw_threads < 1) throw std::invalid_argument("--threads must be >= 1");
    const unsigned threads = unsigned(raw_threads);

    const Curve* curve_ptr = r.owned_curve ? &(*r.owned_curve) : nullptr;
    const auto t0 = std::chrono::steady_clock::now();
    r.results = price_batch(reqs, settle, curve_ptr, threads);
    const auto t1 = std::chrono::steady_clock::now();
    r.csv = results_csv(r.results);

    r.dash.results = r.results;
    r.dash.settle = settle;
    r.dash.threads = threads;
    r.dash.elapsed_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    r.dash.color = get(a, "color") == "1" || (BONDPX_ISATTY(BONDPX_STDOUT_FD) && want_dashboard);
    r.dash.curve = curve_ptr;

    if (curve_ptr && settle >= curve_ptr->valuation_date()) {
        std::string id = get(a, "krd");
        if (id.empty())
            for (const auto& q : reqs)
                if (q.schedule_ok && q.terms.id == "GS-2036-7.10") id = q.terms.id;
        if (id.empty())
            for (const auto& q : reqs)
                if (q.schedule_ok) { id = q.terms.id; break; }

        for (const auto& q : reqs) {
            if (q.schedule_ok && q.terms.id == id) {
                try {
                    r.dash.krd = key_rate_durations(q.sched, settle, *curve_ptr);
                    r.dash.krd_id = id;
                } catch (const std::exception& e) {
                    std::fprintf(stderr, "krd skipped: %s\n", e.what());
                }
                break;
            }
        }
        r.dash.scenarios = curve_stress_scenarios(reqs, settle, *curve_ptr);
    }
    return r;
}

static void write_file(const std::string& path, const std::string& text) {
    const std::filesystem::path p(path);
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path());
    std::ofstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot write " + path);
    f << text;
}

int main(int argc, char** argv) {
    try {
        if (argc < 2) { std::fputs(USAGE, stderr); return 2; }
        const std::string cmd = argv[1];
        Args a = parse_args(argc, argv, 2);

        if (cmd == "price") {
            if (get(a, "bonds").empty()) throw std::runtime_error("--bonds is required");
            Run r = execute_run(a, false);
            Elasticity el;
            const Elasticity* el_ptr = nullptr;
            std::vector<double> dp, dq;
            if (!get(a, "demand").empty()) {
                parse_demand(read_file(get(a, "demand")), dp, dq);
                el = estimate_elasticity(dp, dq);
                el_ptr = &el;
            }
            if (!get(a, "out").empty()) write_file(get(a, "out"), r.csv);
            else if (get(a, "json").empty()) std::fputs(r.csv.c_str(), stdout);
            if (!get(a, "json").empty()) {
                const std::string j = results_json(r.results, r.dash.settle, r.dash.elapsed_ms, el_ptr,
                                                   r.dash.curve, r.dash.krd_id, &r.dash.krd,
                                                   &r.dash.scenarios, &dp, &dq);
                if (get(a, "json") == "-") std::fputs(j.c_str(), stdout);
                else write_file(get(a, "json"), j);
            }
        } else if (cmd == "dashboard") {
            if (get(a, "bonds").empty()) throw std::runtime_error("--bonds is required");
            Run r = execute_run(a, true);
            Elasticity el;
            std::vector<double> dp, dq;
            if (!get(a, "demand").empty()) {
                parse_demand(read_file(get(a, "demand")), dp, dq);
                el = estimate_elasticity(dp, dq);
                r.dash.elasticity = &el;
            }
            std::fputs(render_dashboard(r.dash).c_str(), stdout);
            if (!get(a, "html").empty())
                write_file(get(a, "html"), render_html_report(r.dash, dp, dq));
        } else if (cmd == "elasticity") {
            if (get(a, "demand").empty()) throw std::runtime_error("--demand is required");
            std::vector<double> p, q;
            parse_demand(read_file(get(a, "demand")), p, q);
            Elasticity e = estimate_elasticity(p, q);
            std::printf("elasticity,%.6f\nstd_err,%.6f\nhc1_std_err,%.6f\nci95_low,%.6f\nci95_high,%.6f\n"
                        "robust_beta,%.6f\nr2,%.6f\ndurbin_watson,%.4f\np_value,%.6e\nn,%zu\n",
                        e.beta, e.std_err, e.hc1_std_err, e.ci_low, e.ci_high,
                        e.robust_beta, e.r2, e.durbin_watson, e.p_value, e.n);
        } else if (cmd == "demo") {
            const std::string dir = get(a, "data", "data"), out = get(a, "out", "out");
            Args b{{"bonds", dir + "/bonds.csv"}, {"market", dir + "/market.csv"}, {"holidays", dir + "/holidays.csv"}};
            if (!get(a, "interp").empty()) b["interp"] = get(a, "interp");
            Run r = execute_run(b, true);
            std::vector<double> dp, dq;
            parse_demand(read_file(dir + "/demand.csv"), dp, dq);
            Elasticity el = estimate_elasticity(dp, dq);
            r.dash.elasticity = &el;
            std::fputs(render_dashboard(r.dash).c_str(), stdout);

            std::filesystem::create_directories(out);
            write_file(out + "/results.csv", r.csv);
            write_file(out + "/results.json", results_json(r.results, r.dash.settle, r.dash.elapsed_ms, &el,
                                                           r.dash.curve, r.dash.krd_id, &r.dash.krd,
                                                           &r.dash.scenarios, &dp, &dq));
            write_file(out + "/report.html", render_html_report(r.dash, dp, dq));
            std::printf("\nWrote %s/results.csv, %s/results.json, and %s/report.html (%zu rows)\n",
                        out.c_str(), out.c_str(), out.c_str(), r.results.size());
        } else {
            std::fputs(USAGE, stderr);
            return 2;
        }
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 2;
    }
}
