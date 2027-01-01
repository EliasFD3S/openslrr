#pragma once

#include "slrr/types.hpp"

#include <cmath>
#include <cstdint>
#include <string_view>

namespace slrr {

// Java's f2i is defined even for NaN, infinities and out-of-range values.
inline int32_t java_f2i(float v) {
  if (std::isnan(v)) return 0;
  if (v >= 2147483648.f) return INT32_MAX;
  if (v <= -2147483648.f) return INT32_MIN;
  return static_cast<int32_t>(v);
}

// File.write and other overloads use the runtime value tag. A whole number
// stored in a float local or float[] must still reach the float overload.
inline Value numeric_slot_value(std::string_view type, Value value) {
  if (type == "F" && value.tag == ValueTag::Int)
    return Value::make_float(static_cast<float>(value.v.i));
  if ((type == "I" || type == "B" || type == "S" || type == "C" || type == "Z") &&
      value.tag == ValueTag::Float) {
    const int32_t n = java_f2i(value.v.f);
    return Value::make_int(type == "Z" ? int32_t(n != 0) : n);
  }
  return value;
}

inline std::string_view array_element_type(std::string_view descriptor) {
  return descriptor.starts_with('[') ? descriptor.substr(1) : std::string_view{};
}

inline Value array_default(std::string_view type) {
  if (type.empty() || type.front() == 'L' || type.front() == '[')
    return Value::make_obj(nullptr);
  return type == "F" ? Value::make_float(0.f) : Value::make_int(0);
}

}  // namespace slrr
