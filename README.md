# bondpx: High-Precision Bond Pricing Engine (Yubi Problem 1)

A deterministic C++20 fixed-income analytics engine that transforms bond term sheets, par curves, and holiday calendars into clean/dirty prices, accrued interest (including ex-coupon shut periods), yield-to-maturity, yield-to-worst (calls and puts), modified/Macaulay duration, convexity, DV01/PV01, curve-implied values, z-spread, g-spread, key-rate durations, parallel stress scenarios, and econometric price elasticity of demand.

## Run (one command)

```bash
make run
```

Compiles with CMake (or `$(CXX)` fallback), runs the automated invariant & unit test suite, prices the sample portfolio in `data/`, prints the terminal dashboard, and writes:
- `out/results.csv` — fixed-precision tabular valuation & risk output
- `out/results.json` — structured JSON export for downstream systems
- `out/report.html` — self-contained interactive HTML/SVG portfolio, curve, KRD, stress, and elasticity report

Docker alternative (pinned `gcc:14.2.0-bookworm`, zero runtime network calls):

```bash
make docker
```

## Live Web Terminal (Vercel)

Import this repository directly into **Vercel** (zero build configuration required):
- Static web UI: `public/index.html` (live CSV workbench, interactive SVG zero/par curves, KRD ladder, parallel stress scenarios, elasticity regression, sortable valuation table, CSV/JSON export).
- Serverless execution: `api/analyze.mjs` invokes the prebuilt static Linux x86_64 C++20 binary (`api/bin/bondpx`) on each request.

Other CLI commands:

```bash
./build/bondpx price --bonds data/bonds.csv --market data/market.csv --holidays data/holidays.csv --out out/r.csv --json out/r.json
./build/bondpx dashboard --bonds data/bonds.csv --market data/market.csv --holidays data/holidays.csv --demand data/demand.csv --krd GS-2036-7.10 --interp cubic --html out/report.html --color
./build/bondpx elasticity --demand data/demand.csv
make bench     # throughput, curve bootstrap, and single-bond latency on 200,000 synthetic bonds
```

## Execution flow

```text
RFC-4180 CSV inputs -> parse & validate (bad rows isolated with line numbers)
                    -> schedule builder (stubs, EOM, rolls, step-up, amort, calls/puts, ex-coupon)
                    -> immutable struct-of-arrays cash flows
                    -> Horner-form pricing kernel: price <-> yield, accrued, analytic risk, YTM/YTW/YTP
                    -> curve module: Newton par bootstrap (Log-Linear DF / Monotone Cubic Zero), z-spread, KRD, stress
                    -> deterministic work-stealing batch engine (atomic chunks -> dedicated output slot)
                    -> CSV, JSON, terminal dashboard, and interactive HTML/SVG report
```

## Repository layout

| Path | Contents |
| --- | --- |
| `src/date.hpp`, `calendar.hpp`, `daycount.hpp` | 32-bit civil-date engine, business-day rolls, 8 day-count conventions + ICMA Rule 251 |
| `src/instrument.hpp` | Term sheet model and pre-reserved SoA schedule generator (stubs, steps, amort, calls/puts, ex-coupon) |
| `src/pricing.hpp` | Horner-form pricing kernel, safeguarded Newton-Bisection yield solver, analytic risk, workouts |
| `src/curve.hpp` | Zero-allocation Newton par bootstrapper, Log-Linear DF & Fritsch-Carlson Monotone Cubic Zero interpolation |
| `src/engine.hpp` | Bond & portfolio analysis, Newton z-spread, KRD ladder, stress scenarios, deterministic thread pool |
| `src/elasticity.hpp` | Log-log OLS, exact Student-t inversion, White HC1 robust SEs, Huber IRLS, yield-demand bridge |
| `src/io.hpp`, `dashboard.hpp`, `report.hpp`, `main.cpp` | RFC-4180 CSV, JSON, terminal UI, self-contained HTML/SVG report, cross-platform CLI |
| `tests/` | Dependency-free invariant, edge-case, and concurrency test suite |
| `bench/` | Synthetic portfolio throughput, latency percentiles, and bootstrap benchmark |
| `data/` | Sample bonds (G-Secs, T-bills, corporate, long stubs, ex-coupon, step-up, amortising, callable, puttable), curve, holidays, demand |

## Input formats

`bonds.csv` required columns: `id, issue, maturity, coupon, freq, daycount, quote_type, quote`.
Optional columns: `roll_coupon, roll_maturity, eom, step, amort, calls, puts, stub, coupon_basis, ex_coupon_days`.
- `quote_type`: `price` (clean, per 100 face) or `yield` (percent).
- `step`, `amort`, `calls`, `puts`: semicolon-separated `YYYY-MM-DD:value` pairs.
- `daycount`: `30/360`, `30E/360`, `30E/360-ISDA`, `ACT/360`, `ACT/365`, `ACT/365L`, `ACT/ACT`, `ACT/ACT-ICMA`.
- `roll_coupon` / `roll_maturity`: `none`, `following`, `modfol`, `preceding`, `modprec`.
- `stub`: `short_front` (default), `long_front`, `short_back`, `long_back`.
- `coupon_basis`: `period` (default `1/freq` for regular coupons) or `daycount` (actual day-count accrual per period).

## Conventions and limits

- Yield: street convention, compounded at coupon frequency, fractional first period (quasi-coupon periods for long stubs). Zero-coupon bonds use annual compounding on the bond's day-count year fraction.
- Settlement on a coupon payment date excludes that coupon (paid to seller); settlement inside `[pay - ex_coupon_days, pay)` trades ex-coupon with negative accrued interest.
- Curve valuation discounts maturity cash flows (no option lattice/OAS model); callable bonds report yield-to-worst alongside yield-to-maturity.
- Not supported: floating-rate resets (benchmark index projections) and stochastic option-adjusted valuation.
- Sample holidays in `data/holidays.csv` are illustrative, not an official exchange calendar.
