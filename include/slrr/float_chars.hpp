#pragma once

// Older libc++ releases and macOS targets lack floating-point charconv overloads.
// Boost.Charconv uses the same bounded input and locale-independent grammar.
#ifdef SLRR_USE_BOOST_CHARCONV
#include <boost/charconv/from_chars.hpp>
#include <boost/charconv/to_chars.hpp>
#include <algorithm>
#else
#include <charconv>
#endif

namespace slrr::float_chars {
#ifdef SLRR_USE_BOOST_CHARCONV
using boost::charconv::from_chars;

// The general Boost format can emit e.g. 1.953125e-03. Save files use
// std::to_chars' shortest representation, preferring 0.001953125 on a tie.
inline auto to_chars(char* first, char* last, float value) {
  using boost::charconv::chars_format;
  auto result = boost::charconv::to_chars(first, last, value);
  if (result.ec == std::errc{} && std::find(first, result.ptr, 'e') != result.ptr) {
    char fixed[64];
    auto decimal = boost::charconv::to_chars(fixed, fixed + sizeof(fixed), value, chars_format::fixed);
    if (decimal.ec == std::errc{} && decimal.ptr - fixed <= result.ptr - first)
      result.ptr = std::copy(fixed, decimal.ptr, first);
  }
  return result;
}
#else
using std::from_chars;
using std::to_chars;
#endif
}  // namespace slrr::float_chars
