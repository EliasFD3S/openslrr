#pragma once

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <string>

#define SLRR_TEST(name) void name()
#define SLRR_REQUIRE(expression)                                                    \
  do {                                                                              \
    if (!(expression))                                                              \
      throw std::runtime_error(std::string(#expression) + " at " + __FILE__ +      \
                               ":" + std::to_string(__LINE__));                     \
  } while (false)

// A SLRR_REQUIRE that escapes main() ends in std::terminate. The default
// handler calls abort(), which on Windows is a fail-fast (exit code
// 0xC0000409) that prints nothing and drops buffered stdout. Report the
// failed expression and exit with 1 instead.
inline const bool kReportUncaughtFailures = [] {
  std::set_terminate([] {
    std::fflush(stdout);
    try {
      if (const auto error = std::current_exception()) std::rethrow_exception(error);
      std::fputs("terminate called without an exception\n", stderr);
    } catch (const std::exception& error) {
      std::fprintf(stderr, "uncaught failure: %s\n", error.what());
    } catch (...) {
      std::fputs("uncaught failure of unknown type\n", stderr);
    }
    std::fflush(stderr);
    std::_Exit(1);
  });
  return true;
}();

namespace slrr::standalone {
using Test = void (*)();

template <size_t N>
int run(const char* suite, const Test (&tests)[N]) {
  int failed = 0;
  for (size_t i = 0; i < N; ++i) {
    try {
      tests[i]();
    } catch (const std::exception& error) {
      ++failed;
      std::fprintf(stderr, "[%s] test %zu failed: %s\n", suite, i + 1, error.what());
    } catch (...) {
      ++failed;
      std::fprintf(stderr, "[%s] test %zu failed with an unknown error\n", suite, i + 1);
    }
  }
  std::fprintf(stderr, "[%s] %zu passed, %d failed\n", suite, N - failed, failed);
  return failed ? 1 : 0;
}
}  // namespace slrr::standalone
