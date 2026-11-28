#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string_view>
#include <vector>

// A hand-written test harness: registration plus assertions, no third-party
// framework. Tests live in their own translation units and register
// themselves at static-initialization time with AURORA_TEST.
namespace aurora::test {

struct TestCase {
    const char* name;
    void (*function)();
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

inline int& failure_count() {
    static int count = 0;
    return count;
}

struct Registrar {
    Registrar(const char* name, void (*function)()) {
        registry().push_back(TestCase{name, function});
    }
};

inline void report_failure(const char* file, int line, std::string_view detail) {
    ++failure_count();
    std::fprintf(stderr, "%s:%d: check failed: %.*s\n", file, line, static_cast<int>(detail.size()),
                 detail.data());
}

template <typename Actual, typename Expected>
void report_comparison_failure(const char* file, int line, std::string_view expression,
                               const Actual& actual, const Expected& expected) {
    std::ostringstream detail;
    detail << expression << '\n' << "  actual:   " << actual << '\n' << "  expected: " << expected;
    report_failure(file, line, detail.str());
}

inline void check_str_eq(const char* file, int line, const char* expression,
                         std::string_view actual, std::string_view expected) {
    if (actual != expected) {
        report_comparison_failure(file, line, expression, actual, expected);
    }
}

template <typename Actual, typename Expected>
void check_eq(const char* file, int line, const char* expression, const Actual& actual,
              const Expected& expected) {
    if (actual != expected) {
        report_comparison_failure(file, line, expression, actual, expected);
    }
}

// Floating-point comparison used by CHECK_NEAR and the math test helpers.
// The tolerance is scale-relative so the same value works near zero and for
// larger inputs. Non-finite values never compare equal.
inline bool near(double actual, double expected, double tolerance) noexcept {
    const double magnitude = std::max({1.0, std::abs(actual), std::abs(expected)});
    return std::isfinite(actual) && std::isfinite(expected) &&
           std::abs(actual - expected) <= tolerance * magnitude;
}

inline void check_near(const char* file, int line, const char* expression, double actual,
                       double expected, double tolerance) {
    if (!near(actual, expected, tolerance)) {
        std::ostringstream detail;
        detail << expression << '\n'
               << "  actual:    " << actual << '\n'
               << "  expected:  " << expected << '\n'
               << "  tolerance: " << tolerance;
        report_failure(file, line, detail.str());
    }
}

inline int run_all() {
    std::printf("Running %zu test(s)\n", registry().size());
    for (const TestCase& test : registry()) {
        const int failures_before = failure_count();
        test.function();
        const bool passed = failure_count() == failures_before;
        std::printf("[%s] %s\n", passed ? "PASS" : "FAIL", test.name);
    }

    const int failures = failure_count();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("All %zu test(s) passed\n", registry().size());
    return 0;
}

}  // namespace aurora::test

#define AURORA_TEST(name)                                                                          \
    static void name();                                                                            \
    static const ::aurora::test::Registrar name##_registrar{#name, &name};                         \
    static void name()

#define CHECK(condition)                                                                           \
    ::aurora::test::check_eq(__FILE__, __LINE__, #condition, bool(condition), true)

#define CHECK_EQ(actual, expected)                                                                 \
    ::aurora::test::check_eq(__FILE__, __LINE__, #actual " == " #expected, (actual), (expected))

#define CHECK_STR_EQ(actual, expected)                                                             \
    ::aurora::test::check_str_eq(__FILE__, __LINE__, #actual " == " #expected, (actual), (expected))

#define CHECK_NEAR(actual, expected, tolerance)                                                    \
    ::aurora::test::check_near(__FILE__, __LINE__, #actual " ~= " #expected, (actual), (expected), \
                               (tolerance))
