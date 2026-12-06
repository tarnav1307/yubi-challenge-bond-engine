// Self-contained interactive HTML/SVG analytics report generator (zero external assets or network calls).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>
#include "dashboard.hpp"
#include "io.hpp"

namespace bond {

inline std::string html_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out.push_back(c);
    }
    return out;
}

inline std::string render_html_report(const DashboardInput& in,
                                      const std::vector<double>& demand_p = {},
                                      const std::vector<double>& demand_q = {}) {
    int ok = 0, bad = 0;
    double sy = 0, sd = 0, sc = 0, sdv = 0;
    for (const auto& r : in.results) {
        if (r.ok) {
            ++ok;
            sy += r.yield;
            sd += r.mod_dur;
            sc += r.convexity;
            sdv += r.dv01;
        } else {
            ++bad;
        }
    }
    const double avg_y = ok ? (100.0 * sy / ok) : 0.0;
    const double avg_d = ok ? (sd / ok) : 0.0;
    const double avg_c = ok ? (sc / ok) : 0.0;

    std::ostringstream os;
    os << R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8"/>
<meta name="viewport" content="width=device-width, initial-scale=1"/>
<title>bondpx — Fixed-Income Risk &amp; Elasticity Terminal</title>
<style>
  :root {
    --bg: #0b0f17; --card: #121826; --border: #1e293b; --text: #e2e8f0;
    --muted: #94a3b8; --accent: #38bdf8; --green: #22c55e; --amber: #f59e0b; --red: #ef4444;
  }
  * { box-sizing: border-box; }
  body { margin: 0; font-family: ui-sans-serif, system-ui, -apple-system, Segoe UI, Roboto, sans-serif;
         background: var(--bg); color: var(--text); line-height: 1.45; padding: 24px; }
  .wrap { max-width: 1380px; margin: 0 auto; }
  header { display: flex; flex-wrap: wrap; justify-content: space-between; align-items: baseline;
           border-bottom: 1px solid var(--border); padding-bottom: 14px; margin-bottom: 20px; }
  h1 { margin: 0; font-size: 22px; letter-spacing: 0.4px; color: #f8fafc; }
  .meta { color: var(--muted); font-size: 13px; }
  .kpis { display: grid; grid-template-columns: repeat(auto-fit, minmax(175px, 1fr)); gap: 12px; margin-bottom: 20px; }
  .kpi { background: var(--card); border: 1px solid var(--border); border-radius: 10px; padding: 14px 16px; }
  .kpi .lbl { font-size: 11px; text-transform: uppercase; letter-spacing: 0.7px; color: var(--muted); }
  .kpi .val { font-size: 22px; font-weight: 700; margin-top: 4px; font-variant-numeric: tabular-nums; }
  .grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(410px, 1fr)); gap: 16px; margin-bottom: 20px; }
  .card { background: var(--card); border: 1px solid var(--border); border-radius: 10px; padding: 16px; }
  .card h2 { margin: 0 0 10px 0; font-size: 14px; text-transform: uppercase; letter-spacing: 0.6px; color: var(--accent); }
  .toolbar { display: flex; gap: 12px; align-items: center; margin-bottom: 10px; }
  input[type=search] { background: #0b0f17; border: 1px solid var(--border); color: var(--text);
                       padding: 7px 11px; border-radius: 6px; font-size: 13px; width: 260px; }
  table { width: 100%; border-collapse: collapse; font-size: 12.5px; font-variant-numeric: tabular-nums; }
  th, td { padding: 8px 10px; border-bottom: 1px solid var(--border); text-align: right; white-space: nowrap; }
  th:first-child, td:first-child, th:nth-child(2), td:nth-child(2), td.left { text-align: left; }
  th { color: var(--muted); font-weight: 600; cursor: pointer; user-select: none; }
  th:hover { color: var(--accent); }
  tr:hover { background: rgba(56, 189, 248, 0.06); }
  .pill { padding: 2px 7px; border-radius: 999px; font-size: 11px; font-weight: 600; display: inline-block; }
  .ok { background: rgba(34, 197, 94, 0.16); color: var(--green); }
  .err { background: rgba(239, 68, 68, 0.16); color: var(--red); }
  .rich { color: var(--amber); font-weight: 600; }
  .cheap { color: var(--green); font-weight: 600; }
  .tbl-wrap { overflow-x: auto; }
  svg { width: 100%; height: auto; display: block; }
  .note { color: var(--muted); font-size: 12px; margin-top: 8px; }
</style>
</head>
<body>
<div class="wrap">
<header>
  <h1>bondpx — Deterministic Fixed-Income Analytics</h1>
  <div class="meta">Settlement: )HTML" << in.settle.str()
       << " &middot; Threads: " << in.threads
       << " &middot; Batch Latency: " << num(in.elapsed_ms, 2) << " ms</div>\n</header>\n";

    // KPI Cards
    os << "<div class='kpis'>\n"
       << "<div class='kpi'><div class='lbl'>Priced / Total</div><div class='val'>" << ok << " / " << in.results.size() << "</div></div>\n"
       << "<div class='kpi'><div class='lbl'>Rejected Rows</div><div class='val' style='color:" << (bad ? "var(--red)" : "var(--green)") << "'>" << bad << "</div></div>\n"
       << "<div class='kpi'><div class='lbl'>Avg YTW</div><div class='val'>" << num(avg_y, 3) << "%</div></div>\n"
       << "<div class='kpi'><div class='lbl'>Avg Mod Duration</div><div class='val'>" << num(avg_d, 2) << "y</div></div>\n"
       << "<div class='kpi'><div class='lbl'>Avg Convexity</div><div class='val'>" << num(avg_c, 2) << "</div></div>\n"
       << "<div class='kpi'><div class='lbl'>Portfolio DV01</div><div class='val'>" << num(sdv, 4) << "</div></div>\n"
       << "</div>\n";

    os << "<div class='grid'>\n";

    // 1. Zero-rate & Par Curve SVG
    if (in.curve && !in.curve->pillars().empty()) {
        const auto& pil = in.curve->pillars();
        const double tmax = pil.back();
        const int W = 440, H = 220, padL = 48, padR = 16, padT = 18, padB = 30;
        std::vector<double> ts, zs, ps;
        double ymin = 1e9, ymax = -1e9;
        for (int i = 1; i <= 60; ++i) {
            const double t = tmax * i / 60.0;
            const double z = in.curve->zero_rate(t) * 100.0;
            ts.push_back(t);
            zs.push_back(z);
            ymin = std::min(ymin, z);
            ymax = std::max(ymax, z);
        }
        for (double pt : pil) {
            const double pr = in.curve->par_rate(pt, pt <= 1.0 ? 0 : 2) * 100.0;
            ps.push_back(pr);
            ymin = std::min(ymin, pr);
            ymax = std::max(ymax, pr);
        }
        ymin -= 0.15;
        ymax += 0.15;
        auto sx = [&](double t) { return padL + (t / tmax) * (W - padL - padR); };
        auto sy_px = [&](double y) { return H - padB - ((y - ymin) / (ymax - ymin)) * (H - padT - padB); };

        os << "<div class='card'><h2>Bootstrapped Zero &amp; Par Curves</h2>\n"
           << "<svg viewBox='0 0 " << W << " " << H << "'>\n";
        for (int g = 0; g <= 4; ++g) {
            const double yv = ymin + (ymax - ymin) * g / 4.0;
            const double py = sy_px(yv);
            os << "<line x1='" << padL << "' y1='" << py << "' x2='" << (W - padR) << "' y2='" << py << "' stroke='#1e293b'/>\n"
               << "<text x='" << (padL - 6) << "' y='" << (py + 4) << "' fill='#94a3b8' font-size='10' text-anchor='end'>" << num(yv, 2) << "%</text>\n";
        }
        os << "<polyline fill='none' stroke='#38bdf8' stroke-width='2.2' points='";
        for (size_t i = 0; i < ts.size(); ++i) os << sx(ts[i]) << "," << sy_px(zs[i]) << " ";
        os << "'/>\n<polyline fill='none' stroke='#f59e0b' stroke-width='1.8' stroke-dasharray='4,3' points='";
        for (size_t i = 0; i < pil.size(); ++i) os << sx(pil[i]) << "," << sy_px(ps[i]) << " ";
        os << "'/>\n";
        for (size_t i = 0; i < pil.size(); ++i) {
            os << "<circle cx='" << sx(pil[i]) << "' cy='" << sy_px(in.curve->zero_rate(pil[i]) * 100.0)
               << "' r='3.5' fill='#38bdf8'/>\n"
               << "<text x='" << sx(pil[i]) << "' y='" << (H - 10) << "' fill='#94a3b8' font-size='9.5' text-anchor='middle'>"
               << num(pil[i], 1) << "y</text>\n";
        }
        os << "</svg>\n<div class='note'>Solid cyan: continuously compounded zero rate &middot; Dashed amber: par curve.</div></div>\n";
    }

    // 2. Key-Rate Duration Ladder SVG
    if (!in.krd.empty()) {
        const int W = 440, H = 220, padL = 44, padR = 16, padT = 18, padB = 30;
        double mx = 0.01;
        for (const auto& k : in.krd) mx = std::max(mx, std::fabs(k.krd));
        const double bw = (W - padL - padR) / double(in.krd.size());
        os << "<div class='card'><h2>Key-Rate Duration Ladder (" << html_escape(in.krd_id) << ")</h2>\n"
           << "<svg viewBox='0 0 " << W << " " << H << "'>\n";
        for (size_t i = 0; i < in.krd.size(); ++i) {
            const double h = (std::fabs(in.krd[i].krd) / mx) * (H - padT - padB);
            const double x = padL + i * bw + bw * 0.18;
            const double y = H - padB - h;
            os << "<rect x='" << x << "' y='" << y << "' width='" << (bw * 0.64) << "' height='" << h
               << "' rx='3' fill='#38bdf8'/>\n"
               << "<text x='" << (x + bw * 0.32) << "' y='" << (y - 4) << "' fill='#e2e8f0' font-size='9.5' text-anchor='middle'>"
               << num(in.krd[i].krd, 2) << "</text>\n"
               << "<text x='" << (x + bw * 0.32) << "' y='" << (H - 10) << "' fill='#94a3b8' font-size='9.5' text-anchor='middle'>"
               << num(in.krd[i].tenor, 1) << "y</text>\n";
        }
        os << "</svg>\n<div class='note'>1bp zero-rate pillar bumps; sums to parallel curve duration.</div></div>\n";
    }

    // 3. Curve Stress Scenarios SVG
    if (!in.scenarios.empty()) {
        const int W = 440, H = 220, padL = 56, padR = 16, padT = 20, padB = 30;
        double mx = 1.0;
        for (const auto& s : in.scenarios) mx = std::max(mx, std::fabs(s.total_pnl));
        const double midY = padT + (H - padT - padB) * 0.5;
        const double halfH = (H - padT - padB) * 0.45;
        const double bw = (W - padL - padR) / double(in.scenarios.size());
        os << "<div class='card'><h2>Parallel Curve Stress Scenarios (Total PnL)</h2>\n"
           << "<svg viewBox='0 0 " << W << " " << H << "'>\n"
           << "<line x1='" << padL << "' y1='" << midY << "' x2='" << (W - padR) << "' y2='" << midY << "' stroke='#475569'/>\n";
        for (size_t i = 0; i < in.scenarios.size(); ++i) {
            const auto& s = in.scenarios[i];
            const double bh = (std::fabs(s.total_pnl) / mx) * halfH;
            const double x = padL + i * bw + bw * 0.2;
            const double y = s.total_pnl >= 0 ? (midY - bh) : midY;
            const char* fill = s.total_pnl >= 0 ? "#22c55e" : "#ef4444";
            os << "<rect x='" << x << "' y='" << y << "' width='" << (bw * 0.6) << "' height='" << bh << "' rx='3' fill='" << fill << "'/>\n"
               << "<text x='" << (x + bw * 0.3) << "' y='" << (s.total_pnl >= 0 ? y - 4 : y + bh + 11)
               << "' fill='#e2e8f0' font-size='9.5' text-anchor='middle'>" << num(s.total_pnl, 1) << "</text>\n"
               << "<text x='" << (x + bw * 0.3) << "' y='" << (H - 8) << "' fill='#94a3b8' font-size='9.5' text-anchor='middle'>"
               << (s.shift_bp > 0 ? "+" : "") << num(s.shift_bp, 0) << "bp</text>\n";
        }
        os << "</svg>\n<div class='note'>Full revaluation PnL per 100 face across all valid curve-eligible bonds.</div></div>\n";
    }

    // 4. Demand Elasticity Log-Log Regression SVG
    if (in.elasticity && !demand_p.empty() && demand_p.size() == demand_q.size()) {
        const auto& e = *in.elasticity;
        const int W = 440, H = 220, padL = 48, padR = 16, padT = 18, padB = 30;
        double xmin = 1e9, xmax = -1e9, ymin = 1e9, ymax = -1e9;
        for (size_t i = 0; i < demand_p.size(); ++i) {
            const double lx = std::log(demand_p[i]), ly = std::log(demand_q[i]);
            xmin = std::min(xmin, lx); xmax = std::max(xmax, lx);
            ymin = std::min(ymin, ly); ymax = std::max(ymax, ly);
        }
        const double xr = std::max(1e-4, xmax - xmin), yr = std::max(1e-4, ymax - ymin);
        xmin -= xr * 0.08; xmax += xr * 0.08; ymin -= yr * 0.12; ymax += yr * 0.12;
        auto sx = [&](double x) { return padL + ((x - xmin) / (xmax - xmin)) * (W - padL - padR); };
        auto sy_px = [&](double y) { return H - padB - ((y - ymin) / (ymax - ymin)) * (H - padT - padB); };

        os << "<div class='card'><h2>Price Elasticity of Demand (Log-Log OLS)</h2>\n"
           << "<svg viewBox='0 0 " << W << " " << H << "'>\n";
        const double y1 = e.alpha + e.beta * xmin, y2 = e.alpha + e.beta * xmax;
        os << "<line x1='" << sx(xmin) << "' y1='" << sy_px(y1) << "' x2='" << sx(xmax) << "' y2='" << sy_px(y2)
           << "' stroke='#f59e0b' stroke-width='2'/>\n";
        for (size_t i = 0; i < demand_p.size(); ++i) {
            os << "<circle cx='" << sx(std::log(demand_p[i])) << "' cy='" << sy_px(std::log(demand_q[i]))
               << "' r='3.5' fill='#38bdf8' opacity='0.88'/>\n";
        }
        os << "</svg>\n<div class='note'>&beta; = " << num(e.beta, 3) << " (95% CI [" << num(e.ci_low, 3)
           << ", " << num(e.ci_high, 3) << "]), Huber &beta; = " << num(e.robust_beta, 3)
           << ", R&sup2; = " << num(e.r2, 3) << ", DW = " << num(e.durbin_watson, 2) << ".</div></div>\n";
    }

    os << "</div>\n";

    // Results Table
    os << "<div class='card'><h2>Portfolio Pricing &amp; Risk Breakdown</h2>\n"
       << "<div class='toolbar'><input id='q' type='search' placeholder='Filter by Bond ID, status, or workout...'/></div>\n"
       << "<div class='tbl-wrap'><table id='tbl'><thead><tr>"
       << "<th>ID</th><th>Status</th><th>Clean</th><th>Dirty</th><th>Accrued</th><th>YTW %</th><th>YTM %</th>"
       << "<th>ModDur</th><th>Conv</th><th>DV01</th><th>Z-Spr (bp)</th><th>G-Spr (bp)</th><th>Rich/Cheap</th><th>Workout</th>"
       << "</tr></thead><tbody>\n";

    for (const auto& r : in.results) {
        if (!r.ok) {
            os << "<tr><td>" << html_escape(r.id) << "</td><td><span class='pill err'>rejected</span></td>"
               << "<td class='left' colspan='12' style='color:var(--red)'>" << html_escape(r.error) << "</td></tr>\n";
            continue;
        }
        const char* rc_cls = std::isnan(r.rich_cheap) ? "" : (r.rich_cheap > 0.05 ? "rich" : (r.rich_cheap < -0.05 ? "cheap" : ""));
        os << "<tr><td>" << html_escape(r.id) << (r.ex_coupon ? " <span class='pill' style='background:#334155'>EX</span>" : "") << "</td>"
           << "<td><span class='pill ok'>ok</span></td>"
           << "<td>" << num(r.clean, 4) << "</td>"
           << "<td>" << num(r.dirty, 4) << "</td>"
           << "<td>" << num(r.accrued, 4) << "</td>"
           << "<td>" << num(r.yield * 100.0, 3) << "</td>"
           << "<td>" << num(r.ytm * 100.0, 3) << "</td>"
           << "<td>" << num(r.mod_dur, 3) << "</td>"
           << "<td>" << num(r.convexity, 2) << "</td>"
           << "<td>" << num(r.dv01, 4) << "</td>"
           << "<td>" << (std::isnan(r.z_spread_bp) ? "-" : num(r.z_spread_bp, 1)) << "</td>"
           << "<td>" << (std::isnan(r.g_spread_bp) ? "-" : num(r.g_spread_bp, 1)) << "</td>"
           << "<td class='" << rc_cls << "'>" << (std::isnan(r.rich_cheap) ? "-" : num(r.rich_cheap, 3)) << "</td>"
           << "<td class='left'>" << html_escape(r.worst) << "</td></tr>\n";
    }
    os << R"HTML(</tbody></table></div></div></div>
<script>
const q=document.getElementById('q'),tb=document.querySelector('#tbl tbody');
q.addEventListener('input',()=>{const s=q.value.toLowerCase();for(const r of tb.rows)r.style.display=r.innerText.toLowerCase().includes(s)?'':'none';});
document.querySelectorAll('#tbl th').forEach((th,i)=>th.addEventListener('click',()=>{
  const rows=[...tb.rows],asc=th.dataset.asc=!(th.dataset.asc==='true');
  rows.sort((a,b)=>{const x=a.cells[i]?.innerText||'',y=b.cells[i]?.innerText||'';
    const nx=parseFloat(x),ny=parseFloat(y);
    return(!isNaN(nx)&&!isNaN(ny)?nx-ny:x.localeCompare(y))*(asc?1:-1);});
  rows.forEach(r=>tb.appendChild(r));
}));
</script>
</body></html>)HTML";
    return os.str();
}

}  // namespace bond
