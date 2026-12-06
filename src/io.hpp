// RFC-4180 CSV parser, JSON serializer, and fixed-format output.
// Malformed rows are isolated with exact line numbers and never abort the batch.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "curve.hpp"
#include "elasticity.hpp"
#include "engine.hpp"

namespace bond {

inline std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

inline std::vector<std::string> split(const std::string& line, char sep) {
    std::vector<std::string> out;
    if (sep != ',') {
        std::string cur;
        std::stringstream ss(line);
        while (std::getline(ss, cur, sep)) out.push_back(trim(cur));
        if (!line.empty() && line.back() == sep) out.push_back("");
        return out;
    }
    // RFC-4180 CSV parsing for comma-delimited rows
    std::string cur;
    bool in_quotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (in_quotes) {
            if (ch == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    cur.push_back('"');
                    ++i;
                } else {
                    in_quotes = false;
                }
            } else {
                cur.push_back(ch);
            }
        } else {
            if (ch == '"') {
                in_quotes = true;
            } else if (ch == ',') {
                out.push_back(trim(cur));
                cur.clear();
            } else {
                cur.push_back(ch);
            }
        }
    }
    out.push_back(trim(cur));
    return out;
}

inline double parse_double(const std::string& s, const char* what) {
    if (s.empty()) throw std::invalid_argument(std::string("missing ") + what);
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end != '\0' || !std::isfinite(v))
        throw std::invalid_argument(std::string("bad number for ") + what + ": '" + s + "'");
    return v;
}

inline int parse_int(const std::string& s, const char* what) {
    const double v = parse_double(s, what);
    if (v != std::floor(v) || std::fabs(v) > 1e6)
        throw std::invalid_argument(std::string("bad integer for ") + what + ": '" + s + "'");
    return int(v);
}

inline std::vector<std::pair<Date, double>> parse_pairs(const std::string& s, const char* what) {
    std::vector<std::pair<Date, double>> out;
    if (s.empty()) return out;
    for (auto& item : split(s, ';')) {
        if (item.empty()) continue;
        auto kv = split(item, ':');
        if (kv.size() != 2)
            throw std::invalid_argument(std::string("bad ") + what + " list item '" + item + "' (expected YYYY-MM-DD:value)");
        out.emplace_back(Date::parse(kv[0]), parse_double(kv[1], what));
    }
    return out;
}

inline std::vector<std::string> data_lines(const std::string& text, std::vector<int>* numbers = nullptr) {
    std::vector<std::string> out;
    std::stringstream ss(text);
    std::string line;
    int n = 0;
    while (std::getline(ss, line)) {
        ++n;
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        out.push_back(line);
        if (numbers) numbers->push_back(n);
    }
    return out;
}

inline std::string read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open file: " + path);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

inline std::vector<BondRequest> parse_bonds_csv(const std::string& text, const Calendar& cal) {
    std::vector<int> nums;
    auto lines = data_lines(text, &nums);
    if (lines.empty()) throw std::runtime_error("bond file is empty");
    std::map<std::string, size_t> col;
    auto head = split(lines[0], ',');
    for (size_t i = 0; i < head.size(); ++i) col[head[i]] = i;
    for (const char* req : {"id", "issue", "maturity", "coupon", "freq", "daycount", "quote_type", "quote"})
        if (!col.count(req)) throw std::runtime_error(std::string("bond file is missing column '") + req + "'");

    std::vector<BondRequest> out;
    out.reserve(lines.size() - 1);
    for (size_t li = 1; li < lines.size(); ++li) {
        BondRequest rq;
        auto f = split(lines[li], ',');
        auto get = [&](const char* name) -> std::string {
            auto it = col.find(name);
            return (it == col.end() || it->second >= f.size()) ? std::string() : f[it->second];
        };
        rq.terms.id = get("id");
        try {
            if (rq.terms.id.empty()) throw std::invalid_argument("missing id");
            BondTerms& t = rq.terms;
            t.issue = Date::parse(get("issue"));
            t.maturity = Date::parse(get("maturity"));
            t.coupon = parse_double(get("coupon"), "coupon");
            t.freq = parse_int(get("freq"), "freq");
            t.dc = parse_daycount(get("daycount"));
            if (!get("roll_coupon").empty()) t.roll_coupon = parse_roll(get("roll_coupon"));
            if (!get("roll_maturity").empty()) t.roll_maturity = parse_roll(get("roll_maturity"));
            t.eom = get("eom") == "1" || get("eom") == "true";
            if (!get("stub").empty()) t.stub = parse_stub_rule(get("stub"));
            if (!get("coupon_basis").empty()) t.coupon_basis = parse_coupon_basis(get("coupon_basis"));
            if (!get("ex_coupon_days").empty()) t.ex_coupon_days = parse_int(get("ex_coupon_days"), "ex_coupon_days");
            t.step = parse_pairs(get("step"), "step");
            t.amort = parse_pairs(get("amort"), "amort");
            t.calls = parse_pairs(get("calls"), "calls");
            t.puts = parse_pairs(get("puts"), "puts");

            const std::string qt = get("quote_type");
            if (qt == "price") rq.qtype = Quote::Price;
            else if (qt == "yield") rq.qtype = Quote::Yield;
            else throw std::invalid_argument("quote_type must be price or yield");
            rq.quote = parse_double(get("quote"), "quote");
            if (rq.qtype == Quote::Yield) rq.quote /= 100.0;
            rq.sched = build_schedule(t, cal);
            rq.schedule_ok = true;
        } catch (const std::exception& e) {
            rq.schedule_ok = false;
            rq.schedule_error = "line " + std::to_string(nums[li]) + ": " + e.what();
        }
        out.push_back(std::move(rq));
    }
    return out;
}

inline Calendar parse_holidays(const std::string& text) {
    std::vector<Date> h;
    for (auto& l : data_lines(text)) h.push_back(Date::parse(split(l, ',')[0]));
    return Calendar(std::move(h));
}

struct Market { Date valuation; std::vector<ParQuote> quotes; };

// Format:  valuation_date,YYYY-MM-DD   then header  tenor_years,rate_pct,freq   then rows.
inline Market parse_market(const std::string& text) {
    auto lines = data_lines(text);
    if (lines.size() < 3) throw std::runtime_error("market file needs valuation_date, header and at least one quote");
    auto first = split(lines[0], ',');
    if (first.size() != 2 || first[0] != "valuation_date")
        throw std::runtime_error("market file must start with valuation_date,YYYY-MM-DD");
    Market m;
    m.valuation = Date::parse(first[1]);
    for (size_t i = 2; i < lines.size(); ++i) {
        auto f = split(lines[i], ',');
        if (f.size() != 3) throw std::runtime_error("market quote row needs 3 columns: " + lines[i]);
        m.quotes.push_back({parse_double(f[0], "tenor"), parse_double(f[1], "rate") / 100.0, parse_int(f[2], "freq")});
    }
    return m;
}

inline void parse_demand(const std::string& text, std::vector<double>& price, std::vector<double>& qty) {
    auto lines = data_lines(text);
    for (size_t i = 1; i < lines.size(); ++i) {
        auto f = split(lines[i], ',');
        if (f.size() != 2) throw std::runtime_error("demand row needs price,quantity: " + lines[i]);
        price.push_back(parse_double(f[0], "price"));
        qty.push_back(parse_double(f[1], "quantity"));
    }
}

inline std::string num(double v, int prec = 8) {
    if (std::isnan(v) || !std::isfinite(v)) return "";
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", prec, v);
    return b;
}

inline std::string json_num(double v, int prec = 8) {
    if (std::isnan(v) || !std::isfinite(v)) return "null";
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", prec, v);
    return b;
}

inline std::string json_escape(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

inline std::string results_csv(const std::vector<BondResult>& rs) {
    std::string o =
        "id,status,clean,dirty,accrued,yield_pct,worst,mod_duration,macaulay,convexity,dv01,"
        "curve_clean,z_spread_bp,rich_cheap,error,ytm_pct,ytp_pct,g_spread_bp,pv01,ex_coupon\n";
    for (const auto& r : rs) {
        o += r.id + "," + (r.ok ? "ok" : "error") + "," + num(r.clean) + "," + num(r.dirty) + "," +
             num(r.accrued) + "," + num(r.yield * 100.0) + "," + r.worst + "," + num(r.mod_dur) + "," +
             num(r.macaulay) + "," + num(r.convexity) + "," + num(r.dv01) + "," + num(r.curve_clean) + "," +
             num(r.z_spread_bp, 4) + "," + num(r.rich_cheap) + ",";
        for (char c : r.error) o += (c == ',' ? ';' : c);
        o += "," + num(r.ytm * 100.0) + "," + num(r.ytp * 100.0) + "," + num(r.g_spread_bp, 4) + "," +
             num(r.pv01) + "," + (r.ok ? (r.ex_coupon ? "1" : "0") : "") + "\n";
    }
    return o;
}

inline std::string results_json(const std::vector<BondResult>& rs, Date settle, double elapsed_ms,
                                const Elasticity* el = nullptr, const Curve* curve = nullptr,
                                const std::string& krd_id = "", const std::vector<KeyRate>* krd = nullptr,
                                const std::vector<ScenarioPoint>* scenarios = nullptr,
                                const std::vector<double>* demand_p = nullptr,
                                const std::vector<double>* demand_q = nullptr) {
    std::string o = "{\n  \"settlement_date\": " + json_escape(settle.str()) + ",\n";
    o += "  \"batch_elapsed_ms\": " + json_num(elapsed_ms, 4) + ",\n";
    if (curve && !curve->pillars().empty()) {
        o += "  \"curve\": {\n    \"valuation_date\": " + json_escape(curve->valuation_date().str()) + ",\n"
             "    \"interp\": " + json_escape(curve->interp() == CurveInterp::MonotoneCubicZero ? "cubic" : "loglinear") + ",\n"
             "    \"pillars\": [";
        const auto& pil = curve->pillars();
        for (size_t i = 0; i < pil.size(); ++i) {
            const double t = pil[i];
            const double z = curve->zero_rate(t) * 100.0;
            const double pr = curve->par_rate(t, t <= 1.0 ? 0 : 2) * 100.0;
            o += "{\"tenor\": " + json_num(t, 4) + ", \"zero_pct\": " + json_num(z, 6) +
                 ", \"par_pct\": " + json_num(pr, 6) + ", \"df\": " + json_num(curve->df(t), 8) + "}";
            if (i + 1 < pil.size()) o += ", ";
        }
        o += "],\n    \"samples\": [";
        const double tmax = pil.back();
        for (int i = 1; i <= 40; ++i) {
            const double t = tmax * i / 40.0;
            o += "{\"tenor\": " + json_num(t, 4) + ", \"zero_pct\": " + json_num(curve->zero_rate(t) * 100.0, 6) + "}";
            if (i < 40) o += ", ";
        }
        o += "]\n  },\n";
    }
    if (krd && !krd->empty()) {
        o += "  \"krd\": {\n    \"id\": " + json_escape(krd_id) + ",\n    \"buckets\": [";
        for (size_t i = 0; i < krd->size(); ++i) {
            o += "{\"tenor\": " + json_num((*krd)[i].tenor, 4) + ", \"krd\": " + json_num((*krd)[i].krd, 6) + "}";
            if (i + 1 < krd->size()) o += ", ";
        }
        o += "]\n  },\n";
    }
    if (scenarios && !scenarios->empty()) {
        o += "  \"scenarios\": [";
        for (size_t i = 0; i < scenarios->size(); ++i) {
            const auto& s = (*scenarios)[i];
            o += "{\"name\": " + json_escape(s.name) + ", \"shift_bp\": " + json_num(s.shift_bp, 2) +
                 ", \"avg_clean_change\": " + json_num(s.avg_clean_change, 6) +
                 ", \"total_pnl\": " + json_num(s.total_pnl, 6) + "}";
            if (i + 1 < scenarios->size()) o += ", ";
        }
        o += "],\n";
    }
    if (el) {
        o += "  \"elasticity\": {\n"
             "    \"alpha\": " + json_num(el->alpha, 6) + ",\n"
             "    \"beta\": " + json_num(el->beta, 6) + ",\n"
             "    \"std_err\": " + json_num(el->std_err, 6) + ",\n"
             "    \"hc1_std_err\": " + json_num(el->hc1_std_err, 6) + ",\n"
             "    \"ci95_low\": " + json_num(el->ci_low, 6) + ",\n"
             "    \"ci95_high\": " + json_num(el->ci_high, 6) + ",\n"
             "    \"r2\": " + json_num(el->r2, 6) + ",\n"
             "    \"p_value\": " + json_num(el->p_value, 8) + ",\n"
             "    \"robust_beta\": " + json_num(el->robust_beta, 6) + ",\n"
             "    \"durbin_watson\": " + json_num(el->durbin_watson, 4) + ",\n"
             "    \"n\": " + std::to_string(el->n) + ",\n"
             "    \"elastic\": " + std::string(el->elastic ? "true" : "false");
        if (demand_p && demand_q && demand_p->size() == demand_q->size()) {
            o += ",\n    \"points\": [";
            for (size_t i = 0; i < demand_p->size(); ++i) {
                o += "{\"price\": " + json_num((*demand_p)[i], 6) + ", \"qty\": " + json_num((*demand_q)[i], 6) + "}";
                if (i + 1 < demand_p->size()) o += ", ";
            }
            o += "]";
        }
        o += "\n  },\n";
    }
    o += "  \"bonds\": [\n";
    for (size_t i = 0; i < rs.size(); ++i) {
        const auto& r = rs[i];
        o += "    {\"id\": " + json_escape(r.id) + ", \"status\": " + json_escape(r.ok ? "ok" : "error") +
             ", \"clean\": " + json_num(r.clean) + ", \"dirty\": " + json_num(r.dirty) +
             ", \"accrued\": " + json_num(r.accrued) + ", \"yield_pct\": " + json_num(r.yield * 100.0) +
             ", \"ytm_pct\": " + json_num(r.ytm * 100.0) + ", \"ytp_pct\": " + json_num(r.ytp * 100.0) +
             ", \"worst\": " + json_escape(r.worst) + ", \"mod_duration\": " + json_num(r.mod_dur) +
             ", \"macaulay\": " + json_num(r.macaulay) + ", \"convexity\": " + json_num(r.convexity) +
             ", \"dv01\": " + json_num(r.dv01) + ", \"pv01\": " + json_num(r.pv01) +
             ", \"curve_clean\": " + json_num(r.curve_clean) + ", \"z_spread_bp\": " + json_num(r.z_spread_bp, 4) +
             ", \"g_spread_bp\": " + json_num(r.g_spread_bp, 4) + ", \"rich_cheap\": " + json_num(r.rich_cheap) +
             ", \"ex_coupon\": " + std::string(r.ex_coupon ? "true" : "false") +
             ", \"error\": " + json_escape(r.error) + "}";
        if (i + 1 < rs.size()) o += ",";
        o += "\n";
    }
    o += "  ]\n}\n";
    return o;
}

}  // namespace bond
