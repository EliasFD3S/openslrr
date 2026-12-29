#pragma once

// Apple libc++ only provides floating-point from_chars from macOS 26.
// Boost.Charconv uses the same bounded input and locale-independent grammar.
#ifdef __APPLE__
#include <boost/charconv/from_chars.hpp>
#else
#include <charconv>
#endif

namespace slrr::float_chars {
#ifdef __APPLE__
using boost::charconv::from_chars;
#else
using std::from_chars;
#endif
}  // namespace slrr::float_chars
