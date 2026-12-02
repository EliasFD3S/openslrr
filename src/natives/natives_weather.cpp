#include "natives_internal.hpp"

#include "slrr/weather.hpp"

#include <algorithm>

namespace slrr {

// java.game.Weather (#612): scripts drive the host WeatherController. Each
// setter changes one field of the target weather and blends to it.
void register_weather_natives(Jvm& jvm) {
  auto& natives = jvm.natives();
  constexpr const char* kClass = "java.game.Weather";
  const auto seconds = [](const std::vector<Value>& args, size_t i) {
    return std::max(native_arg_number(args, i, 0.f), 0.f);
  };
  natives.register_method(kClass, "setPreset", "(IF)V",
      [seconds](Object*, const std::vector<Value>& args) {
        const int preset = native_arg_integer(args, 0, -1);
        if (preset >= 0 && preset < int(WeatherPreset::Count))
          weather_set_preset(WeatherPreset(preset), seconds(args, 1));
        return Value::make_void();
      });
  // One float field: setX(value, seconds) / getX().
  const auto field = [&](const char* name, float WeatherState::*member) {
    natives.register_method(kClass, std::string("set") + name, "(FF)V",
        [member, seconds](Object*, const std::vector<Value>& args) {
          if (args.empty()) return Value::make_void();
          WeatherState target = weather_target();
          target.*member = std::clamp(native_arg_number(args, 0, target.*member), 0.f, 1.f);
          weather_set_target(target, seconds(args, 1));
          return Value::make_void();
        });
    natives.register_method(kClass, std::string("get") + name, "()F",
        [member](Object*, const std::vector<Value>&) {
          return Value::make_float(weather_current().*member);
        });
  };
  field("CloudCover", &WeatherState::cloud_cover);
  field("Haze", &WeatherState::haze);
  field("Fog", &WeatherState::fog);
  field("Cirrus", &WeatherState::cirrus);
  field("Rain", &WeatherState::rain);
  field("Snow", &WeatherState::snow);
  field("Thunder", &WeatherState::thunder);
  natives.register_method(kClass, "setWind", "(FFF)V",
      [seconds](Object*, const std::vector<Value>& args) {
        WeatherState target = weather_target();
        target.wind_speed = std::max(native_arg_number(args, 0, target.wind_speed), 0.f);
        target.wind_heading = native_arg_number(args, 1, target.wind_heading);
        weather_set_target(target, seconds(args, 2));
        return Value::make_void();
      });
  natives.register_method(kClass, "getWindSpeed", "()F",
      [](Object*, const std::vector<Value>&) {
        return Value::make_float(weather_current().wind_speed);
      });
  natives.register_method(kClass, "getWindHeading", "()F",
      [](Object*, const std::vector<Value>&) {
        return Value::make_float(weather_current().wind_heading);
      });
  natives.register_method(kClass, "isChanging", "()I",
      [](Object*, const std::vector<Value>&) {
        return Value::make_int(weather_changing() ? 1 : 0);
      });
}

}  // namespace slrr
