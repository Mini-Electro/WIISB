// Tiny test harness: TEST(name) { CHECK(...); } ; run with --list / --filter substr.
#pragma once
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

struct TestCase { const char* name; std::function<void()> fn; };
inline std::vector<TestCase>& registry() { static std::vector<TestCase> r; return r; }
inline int& failures() { static int f = 0; return f; }
inline int& checks() { static int c = 0; return c; }
struct Registrar { Registrar(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); } };
#define TEST(name) static void test_##name(); static Registrar reg_##name(#name, test_##name); static void test_##name()
#define CHECK(cond) do { ++checks(); if (!(cond)) { ++failures(); std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_MSG(cond, ...) do { ++checks(); if (!(cond)) { ++failures(); std::printf("  FAIL %s:%d  %s  -> ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)
#define CHECK_EQ(a, b) do { ++checks(); auto _a = (a); auto _b = (b); if (!(_a == _b)) { ++failures(); std::printf("  FAIL %s:%d  %s == %s  (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, (long long)_a, (long long)_b); } } while (0)
#define CHECK_NEAR(a, b, tol) do { ++checks(); double _a = (a), _b = (b); if (std::fabs(_a - _b) > (tol)) { ++failures(); std::printf("  FAIL %s:%d  %s ~ %s  (%g vs %g)\n", __FILE__, __LINE__, #a, #b, _a, _b); } } while (0)
