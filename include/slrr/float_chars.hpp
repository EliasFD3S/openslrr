#pragma once

// Older libc++ releases and macOS targets lack floating-point from_chars.
// Boost.Charconv uses the same bounded input and locale-independent grammar.
#ifdef SLRR_USE_BOOST_CHARCONV
#include <boost/charconv/from_chars.hpp>
#else
#include <charconv>
#endif

namespace slrr::float_chars {
#ifdef SLRR_USE_BOOST_CHARCONV
using boost::charconv::from_chars;
#else
using std::from_chars;
#endif
}  // namespace slrr::float_chars
