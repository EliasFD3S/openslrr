// java.game.Weather natives (#612) drive the host WeatherController.
#include "natives_internal.hpp"
#include "slrr/native_registry.hpp"
#include "slrr/weather.hpp"

#include <cmath>
#include <cstdio>

int main() {
  int failed = 0;
  auto check = [&](bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    failed += !ok;
  };
  slrr::NativeRegistry registry;
  slrr::Jvm jvm{&registry};
  slrr::register_weather_natives(jvm);
  const char* cls = "java.game.Weather";
  using slrr::Value;
  auto call = [&](const char* method, const char* sig, std::vector<Value> args) {
    return registry.invoke(cls, method, sig, nullptr, args);
  };
  auto get = [&](const char* method) { return call(method, "()F", {}).v.f; };

  check(std::abs(get("getCloudCover") - .45f) < 1e-6f, "default cover");
  call("setPreset", "(IF)V", {Value::make_int(4), Value::make_float(0.f)});
  check(std::abs(get("getCloudCover") - .97f) < 1e-6f, "setPreset overcast at once");
  call("setCloudCover", "(FF)V", {Value::make_float(.2f), Value::make_float(10.f)});
  check(call("isChanging", "()I", {}).v.i == 1, "isChanging during a transition");
  slrr::weather_tick(10.f);
  check(std::abs(get("getCloudCover") - .2f) < 1e-6f && call("isChanging", "()I", {}).v.i == 0,
        "setCloudCover reaches the value");
  call("setHaze", "(FF)V", {Value::make_float(3.f), Value::make_int(0)});
  check(std::abs(get("getHaze") - 1.f) < 1e-6f, "haze clamped to 1");
  call("setWind", "(FFF)V", {Value::make_float(5.f), Value::make_float(90.f), Value::make_float(0.f)});
  check(std::abs(get("getWindSpeed") - 5.f) < 1e-6f && std::abs(get("getWindHeading") - 90.f) < 1e-6f,
        "setWind");
  call("setRain", "(FF)V", {Value::make_float(.5f), Value::make_float(0.f)});
  check(std::abs(get("getRain") - .5f) < 1e-6f, "rain stored");
  call("setPreset", "(IF)V", {Value::make_int(42), Value::make_float(0.f)});
  check(std::abs(get("getCloudCover") - .2f) < 1e-6f, "unknown preset ignored");
  return failed ? 1 : 0;
}
