# Problem 1 – High-Precision Bond Pricing Engine

**Candidate Name:** Arnav Tripathi
**Institution & Roll Identifier:** VIT Bhopal University | 23BAI10763
**GitHub Repository Link:** https://github.com/tarnav1307/yubi-challenge-bond-engine
**Target Commit Hash:** 61c25e2047912de66d9ccc90c332678777802840

## 1. Problem Definition
Build a deterministic, high-throughput bond pricing engine (`bondpx`) ingesting market curves, holiday calendars, and complex term sheets to compute clean/dirty prices, accrued interest, YTM, YTW/YTP, duration, convexity, DV01, curve value, z-spread, g-spread, key-rate durations, stress scenarios, and demand elasticity.

## 2. Solution Approach with usecase
An analyst supplies bonds, curve, holidays, and demand data, then runs `make run`:
1. **Validation:** RFC-4180 CSV parser isolates bad rows with line numbers without halting.
2. **Schedule:** Compiles term sheets once into immutable Struct-of-Arrays (SoA) cash flows.
3. **Pricing & Risk:** Street-convention price/yield, analytic sensitivities, and call/put workouts.
4. **Curve:** Bootstraps zero curves for curve value, z-spread, g-spread, KRDs, and parallel shifts.
5. **Outputs:** Emits `results.csv`, `results.json`, terminal dashboard, and `report.html`.

**Trade-off:** Precomputed SoA schedules speed repricing at the cost of rebuilding on term edits; `double` with `-ffp-contract=off` and 8-decimal output trades decimal overhead for deterministic speed.

## 3. User Interface Design
ANSI terminal dashboard (portfolio KPIs, yield bars, rich/cheap flags, ASCII zero curve, KRD ladder, stress table, elasticity box, red rejected rows) plus an offline HTML/SVG report (`out/report.html`) with searchable/sortable tables and inline SVG curve, KRD, stress, and elasticity charts.

## 4. System Architecture & Technical Approach
Dirty price: $P = \sum_{i=k}^{L} CF_i (1 + y/f)^{-(w + i - k)}$, where $w$ is remaining fractional period (ICMA Rule 251 quasi-periods for long stubs; negative accrued and skipped next coupon during ex-coupon shut periods).
- **Horner Kernel:** Evaluates $P$, $dP/dy$, $d^2P/dy^2$ backwards in $u = (1 + y/f)^{-1}$, reducing `std::pow` calls from $O(N)$ to $\le 1$ per evaluation.
- **Yield Solver:** Safeguarded Newton-Raphson inside a shrinking bisection bracket ($y \ge -50\%$).
- **Curve & Spreads:** Zero-allocation sequential Newton par bootstrapper (Log-Linear DF and Fritsch-Carlson Monotone Cubic Zero); Newton z-spread solver; 1bp zero-pillar KRD bumps.
- **Elasticity:** Log-log OLS with exact incomplete-beta Student-t inversion, White HC1 robust SEs, Durbin-Watson check, Huber IRLS outlier resistance, and duration-linked yield-demand sensitivity.
- **Data & Concurrency:** 32-bit Hinnant dates, pre-reserved SoA schedules, atomic work-stealing chunks (`64` bonds/task) writing to dedicated `out[i]` slots.

## 5. Invariants, Concurrency & Edge Conditions
31 tests (154,473 checks, 0 failures):
- Price→yield→price round-trips within `1e-9` across 4,000 random bonds (all stubs, 6 day counts, negative yields).
- Par bonds price at `100` (`1e-9`); amortisation conserves principal (`1e-12`).
- Ex-coupon continuity: dirty price drops by coupon across ex-date while clean price remains continuous.
- Analytic duration/convexity match finite differences; KRDs sum to parallel duration (`2e-3`).
- Both curve models reprice par quotes (`1e-11`) and round-trip z-spreads (`1e-12`).
- Bitwise `memcmp` parity across `1, 2, 3, 8, 64` threads on mixed portfolios; bad rows never poison peers.

Edge cases: 29 Feb, EOM, long/short front & back stubs, opposite rolls, zero-coupons, calls/puts, deep discounts, `-50%` floor, expired bonds, malformed CSVs, outlier bids, zero price variance.

## 6. Empirical Benchmarks & Performance Metrics
Environment: 24 hardware threads (Windows x64), Clang 19.1.7 (`zig c++`), `-std=c++20 -O2 -ffp-contract=off`; 200,000 synthetic bonds, settlement `2026-12-07`:

| Metric | Measured |
| --- | --- |
| Schedule build | 284,438 schedules/s (703.1 ms) |
| Curve bootstrap (8 pillars) | 4.89 µs/bootstrap |
| Single-bond latency | p50 1.20 µs, p99 6.20 µs, p99.9 12.10 µs |
| Throughput (1 thread / 8 threads) | 661,878 / 3,785,692 bonds/s (5.72×) |

## 7. Trade-Off Analysis & Scalability Limits
`double` + SoA vectors trade decimal representation overhead for cache locality and 3.78M bonds/s throughput. At 10× scale (2M bonds), schedule generation (`~7 s`) dominates pricing (`~0.53 s` at 8 threads). Remediation: arena-backed flat cash-flow slabs (1 allocation/batch), chunked mmap CSV streaming, and SIMD across fixed maturities.

## 8. AI Assistance Audit Log (Mandatory)
Tools: Claude (Anthropic) and Gemini (Google) assisted with architecture, C++20 code, optimization, and tests.

Flaws diagnosed and fixed:
1. **Short-end G-spread NaN/Inf:** `par_rate` rounded `tenor * freq` to `0` under 1y (`TBILL-2027-03`, `NEARMAT`), giving `sum_df = 0` (`+inf`/`null`). Fix: simple-rate fallback `(1/df - 1)/t` when `tenor * freq < 1` and linear par interpolation.
2. **Cubic spline stall:** 12 damped fixed-point sweeps stalled at `1.08e-6` PV residual on 15y pillars. Fix: Gauss-Seidel secant refinement (`< 1e-11`).
3. **Portability & leak:** Replaced `<unistd.h>`, `system("mkdir -p")`, `std::jthread`, and `new Curve` leak with cross-platform `isatty`, `std::filesystem`, `std::thread` join guard, and `std::optional<Curve>`.
