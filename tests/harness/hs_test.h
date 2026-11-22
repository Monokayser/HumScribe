// Minimal dependency-free test harness.
//
//   HS_TEST (my_test_name) { HS_CHECK (1 + 1 == 2); HS_CHECK_NEAR (x, 1.0, 1e-3); }
//
// Run all: hs_tests_xxx        Run a subset: hs_tests_xxx substring
// Exit code is the number of failed tests (0 = success).
#pragma once

#include <cmath>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace hs_test
{

struct TestCase { const char* name; std::function<void()> fn; };

inline std::vector<TestCase>& registry() { static std::vector<TestCase> r; return r; }
inline int& failuresInCurrentTest() { static int n = 0; return n; }

struct Registrar
{
    Registrar (const char* name, std::function<void()> fn) { registry().push_back ({ name, std::move (fn) }); }
};

struct RequireFailed : std::runtime_error { using std::runtime_error::runtime_error; };

/** Called by main() after the last test and before static destruction (e.g. to shut JUCE
    down while everything it owns still exists). */
inline std::function<void()>& onFinished() { static std::function<void()> f; return f; }

inline void reportFailure (const char* file, int line, const std::string& message)
{
    ++failuresInCurrentTest();
    std::printf ("    FAILED %s:%d  %s\n", file, line, message.c_str());
}

} // namespace hs_test

#define HS_TEST(name) \
    static void name(); \
    static ::hs_test::Registrar hs_registrar_##name (#name, name); \
    static void name()

#define HS_CHECK(cond) \
    do { if (! (cond)) ::hs_test::reportFailure (__FILE__, __LINE__, #cond); } while (false)

#define HS_CHECK_MSG(cond, msg) \
    do { if (! (cond)) ::hs_test::reportFailure (__FILE__, __LINE__, std::string (#cond) + "  -- " + (msg)); } while (false)

#define HS_CHECK_NEAR(a, b, tol) \
    do { const double hs_a = (double) (a), hs_b = (double) (b); \
         if (! (std::abs (hs_a - hs_b) <= (double) (tol))) \
             ::hs_test::reportFailure (__FILE__, __LINE__, std::string (#a " ~= " #b) + "  got " + std::to_string (hs_a) + " vs " + std::to_string (hs_b)); } while (false)

#define HS_REQUIRE(cond) \
    do { if (! (cond)) { ::hs_test::reportFailure (__FILE__, __LINE__, #cond); throw ::hs_test::RequireFailed (#cond); } } while (false)

#define HS_REQUIRE_MSG(cond, msg)     do { if (! (cond)) { ::hs_test::reportFailure (__FILE__, __LINE__, std::string (#cond) + "  -- " + (msg));                          throw ::hs_test::RequireFailed (#cond); } } while (false)

/** Prints a measurement line that the QA report can quote: "    [metric] name = value". */
#define HS_METRIC(name, value) std::printf ("    [metric] %s = %g\n", name, (double) (value))
