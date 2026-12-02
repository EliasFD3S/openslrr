#pragma once

namespace slrr {

struct SceneSun;

// Weather controller (#612). Host-side state that the sky, the fog, the sun
// and the flare read; scripts drive it through java.game.Weather
// (src/natives/natives_weather.cpp). Rain, snow and thunder are stored but
// have no effect yet.
struct WeatherState {
  float cloud_cover = .45f;   // 0 clear .. 1 overcast; .45 is the pre-#612 sky
  float haze = 0.f;           // 0 .. 1, milky horizon
  float fog = 0.f;            // 0 .. 1, ground fog: 1 is about 60 m visibility
  float cirrus = .25f;        // 0 .. 1, high thin clouds at 8 km
  float wind_speed = 1.6f;    // m/s of game time; moves the cloud field
  float wind_heading = 20.1f; // degrees from +x toward +z
  float rain = 0.f;
  float snow = 0.f;
  float thunder = 0.f;
};

enum class WeatherPreset { Clear, FewClouds, Scattered, Broken, Overcast, Mist, Fog, Count };

const char* weather_preset_name(WeatherPreset preset);
WeatherState weather_preset(WeatherPreset preset);

// Blends from the current state to `target` over `seconds` of real time
// (0 = immediately).
void weather_set_target(const WeatherState& target, float seconds);
void weather_set_preset(WeatherPreset preset, float seconds);
const WeatherState& weather_current();
const WeatherState& weather_target();
bool weather_changing();
// Advances the transition by `dt` real seconds and moves the clouds with the
// game clock (scene_sun_time()).
void weather_tick(float dt);

// Cloud field offset in metres along x and z for the sky shader. Until the
// first tick (tests, tools) it follows the clock directly, as before #612.
void weather_cloud_offset(float out[2]);

// Direct sun share left by the cloud cover: 1 up to scattered, about .25
// under overcast.
float weather_sun_factor(const WeatherState& state);

// Exponential height fog for the renderer (fog.sh): extinction at the base
// height in 1/m, and the height falloff in 1/m. Haze adds a thin layer.
struct WeatherFog {
  float density = 0.f;
  float falloff = 1.f / 250.f;
  float sun = 0.f;  // share of the sun's light the fog scatters toward the eye
};
WeatherFog weather_fog(const WeatherState& state);
// Dims the direct sun and turns the lost light into a greyer, brighter
// ambient. No change at the default (scattered) cover.
void weather_apply_to_sun(SceneSun& light, const WeatherState& state);

}  // namespace slrr
