#include "slrr/weather.hpp"

#include "slrr/scene_sun.hpp"

#include <algorithm>
#include <cmath>

namespace slrr {
namespace {
constexpr float kNoon = 12.f * 3600.f;
constexpr float kDegrees = 3.14159265f / 180.f;

WeatherState g_from, g_current, g_target;
float g_elapsed = 0.f, g_duration = 0.f;
bool g_ticked = false;
float g_last_clock = 0.f;
float g_offset[2] = {0.f, 0.f};

float smooth(float edge0, float edge1, float x) {
  const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

float lerp(float a, float b, float t) { return a + (b - a) * t; }

void wind_velocity(const WeatherState& state, float out[2]) {
  out[0] = state.wind_speed * std::cos(state.wind_heading * kDegrees);
  out[1] = state.wind_speed * std::sin(state.wind_heading * kDegrees);
}

WeatherState blend(const WeatherState& a, const WeatherState& b, float t) {
  WeatherState s;
  s.cloud_cover = lerp(a.cloud_cover, b.cloud_cover, t);
  s.haze = lerp(a.haze, b.haze, t);
  s.fog = lerp(a.fog, b.fog, t);
  s.cirrus = lerp(a.cirrus, b.cirrus, t);
  s.wind_speed = lerp(a.wind_speed, b.wind_speed, t);
  // Shortest way round.
  float turn = std::fmod(b.wind_heading - a.wind_heading + 540.f, 360.f) - 180.f;
  s.wind_heading = a.wind_heading + turn * t;
  s.rain = lerp(a.rain, b.rain, t);
  s.snow = lerp(a.snow, b.snow, t);
  s.thunder = lerp(a.thunder, b.thunder, t);
  return s;
}

void reset_offset(float clock) {
  float velocity[2];
  wind_velocity(g_current, velocity);
  g_offset[0] = (clock - kNoon) * velocity[0];
  g_offset[1] = (clock - kNoon) * velocity[1];
}
}  // namespace

const char* weather_preset_name(WeatherPreset preset) {
  switch (preset) {
    case WeatherPreset::Clear: return "Clear";
    case WeatherPreset::FewClouds: return "Few clouds";
    case WeatherPreset::Scattered: return "Scattered";
    case WeatherPreset::Broken: return "Broken";
    case WeatherPreset::Overcast: return "Overcast";
    case WeatherPreset::Mist: return "Mist";
    case WeatherPreset::Fog: return "Fog";
    default: return "?";
  }
}

WeatherState weather_preset(WeatherPreset preset) {
  WeatherState s;
  switch (preset) {
    case WeatherPreset::Clear: s.cloud_cover = 0.f; s.cirrus = .35f; s.wind_speed = 1.2f; break;
    case WeatherPreset::FewClouds: s.cloud_cover = .25f; s.cirrus = .4f; break;
    case WeatherPreset::Scattered: break;
    case WeatherPreset::Broken: s.cloud_cover = .7f; s.haze = .12f; s.cirrus = .15f; s.wind_speed = 2.4f; break;
    case WeatherPreset::Overcast: s.cloud_cover = .97f; s.haze = .3f; s.cirrus = 0.f; s.wind_speed = 3.f; break;
    case WeatherPreset::Mist: s.cloud_cover = .6f; s.haze = .35f; s.fog = .35f; s.cirrus = .1f; s.wind_speed = .8f; break;
    case WeatherPreset::Fog: s.cloud_cover = .9f; s.haze = .5f; s.fog = .8f; s.cirrus = 0.f; s.wind_speed = .4f; break;
    default: break;
  }
  return s;
}

void weather_set_target(const WeatherState& target, float seconds) {
  g_target = target;
  g_target.cloud_cover = std::clamp(target.cloud_cover, 0.f, 1.f);
  g_target.haze = std::clamp(target.haze, 0.f, 1.f);
  g_target.fog = std::clamp(target.fog, 0.f, 1.f);
  g_target.cirrus = std::clamp(target.cirrus, 0.f, 1.f);
  g_target.wind_speed = std::max(target.wind_speed, 0.f);
  if (!(seconds > 0.f)) {
    g_current = g_from = g_target;
    g_elapsed = g_duration = 0.f;
    return;
  }
  g_from = g_current;
  g_elapsed = 0.f;
  g_duration = seconds;
}

void weather_set_preset(WeatherPreset preset, float seconds) {
  weather_set_target(weather_preset(preset), seconds);
}

const WeatherState& weather_current() { return g_current; }
const WeatherState& weather_target() { return g_target; }
bool weather_changing() { return g_duration > 0.f; }

void weather_tick(float dt) {
  if (g_duration > 0.f && std::isfinite(dt) && dt > 0.f) {
    g_elapsed = std::min(g_elapsed + dt, g_duration);
    const float t = g_elapsed / g_duration;
    g_current = blend(g_from, g_target, t * t * (3.f - 2.f * t));
    if (g_elapsed >= g_duration) {
      g_current = g_target;
      g_duration = 0.f;
    }
  }
  const float clock = scene_sun_time();
  const float step = clock - g_last_clock;
  // A clock jump (time set from a menu, a new day) restarts the field where
  // the clock alone puts it, so the same hour shows the same clouds.
  if (!g_ticked || !(std::abs(step) < 900.f)) {
    reset_offset(clock);
  } else {
    float velocity[2];
    wind_velocity(g_current, velocity);
    g_offset[0] += step * velocity[0];
    g_offset[1] += step * velocity[1];
  }
  g_last_clock = clock;
  g_ticked = true;
}

void weather_cloud_offset(float out[2]) {
  if (!g_ticked) {
    reset_offset(scene_sun_time());
  }
  out[0] = g_offset[0];
  out[1] = g_offset[1];
}

WeatherFog weather_fog(const WeatherState& state) {
  WeatherFog fog;
  // Koschmieder: visibility = 3.912 / extinction. No fog keeps 30 km of
  // clear air; full fog comes down to about 60 m at the base.
  const float f = std::clamp(state.fog, 0.f, 1.f);
  const float visibility = 1.f / (1.f / 30000.f + f * f / 60.f);
  fog.density = 3.912f / visibility + std::clamp(state.haze, 0.f, 1.f) * 3.912f / 6000.f;
  // Thick fog hugs the ground; light haze reaches higher.
  fog.falloff = 1.f / lerp(250.f, 35.f, f);
  fog.sun = std::clamp(f + .5f * state.haze, 0.f, 1.f);
  return fog;
}

float weather_sun_factor(const WeatherState& state) {
  return 1.f - .78f * smooth(.5f, 1.f, state.cloud_cover);
}

void weather_apply_to_sun(SceneSun& light, const WeatherState& state) {
  const float grey = smooth(.5f, 1.f, state.cloud_cover);
  if (grey <= 0.f) return;
  const float factor = weather_sun_factor(state);
  const float luma = light.diffuse[0] * .2126f + light.diffuse[1] * .7152f +
                     light.diffuse[2] * .0722f;
  const float lost = luma * (1.f - factor);
  const float ambient_luma = light.ambient[0] * .2126f + light.ambient[1] * .7152f +
                             light.ambient[2] * .0722f;
  // Overcast light is a cool, flat grey from the whole dome.
  constexpr float tint[] = {.94f, .97f, 1.f};
  for (int i = 0; i < 3; ++i) {
    light.diffuse[i] *= factor;
    light.specular[i] *= factor;
    light.ambient[i] = lerp(light.ambient[i], ambient_luma * tint[i], .6f * grey) +
                       lost * .3f * tint[i];
  }
}

}  // namespace slrr
