// Tiny dependency-free test harness (keeps the build fully pinned: compiler + CMake only).
#pragma once
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

struct TestCase { std::string name; std::function<void()> fn; };
inline std::vector<TestCase>& registry() { static std::vector<TestCase> r; return r; }
inline int& failures() { static int f = 0; return f; }
inline int& checks() { static int c = 0; return c; }
struct Registrar { Registrar(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); } };

#define TEST(name) static void name(); static Registrar reg_##name(#name, name); static void name()
#define CHECK(cond) do { ++checks(); if (!(cond)) { ++failures(); std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_NEAR(a, b, tol) do { ++checks(); double _a = (a), _b = (b); if (!(std::fabs(_a - _b) <= (tol))) { ++failures(); std::printf("  FAIL %s:%d  %s = %.12g vs %.12g (tol %g)\n", __FILE__, __LINE__, #a, _a, _b, double(tol)); } } while (0)
#define CHECK_THROWS(expr) do { ++checks(); bool _t = false; try { expr; } catch (...) { _t = true; } if (!_t) { ++failures(); std::printf("  FAIL %s:%d  expected exception: %s\n", __FILE__, __LINE__, #expr); } } while (0)

inline int run_all() {
    for (auto& t : registry()) {
        int before = failures();
        try { t.fn(); } catch (const std::exception& e) { ++failures(); std::printf("  EXCEPTION in %s: %s\n", t.name.c_str(), e.what()); }
        std::printf("[%s] %s\n", failures() == before ? " ok " : "FAIL", t.name.c_str());
    }
    std::printf("\n%zu tests, %d checks, %d failures\n", registry().size(), checks(), failures());
    return failures() == 0 ? 0 : 1;
}
