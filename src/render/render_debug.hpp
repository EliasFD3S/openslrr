#pragma once
// Renderer debug overrides and statistics for the OpenSLRR Debug menu (#243).
// Every override defaults to the normal renderer behaviour and is never saved:
// the menu only changes this struct. Options that already exist (Enhanced
// graphics, the debug overlay's RenderOptions) stay where they are and are
// edited in place, so the menu and the real options cannot disagree.
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <bgfx/bgfx.h>

#include "slrr/frame_profiler.hpp"

namespace slrr {

// Clean sun depth is rendered before the live atlas when separating
// stationary scenery from animated characters.
inline constexpr uint16_t kSunBackdropView = 155;
inline constexpr uint16_t kSunBackdropViews = 4;
inline bool sun_depth_view(uint16_t view) {
  return (view <= 4 && view != 1) ||
         (view >= kSunBackdropView && view < kSunBackdropView + kSunBackdropViews);
}

struct RenderDebugOverrides {
  // Pass toggles. false removes the pass (its view stays empty).
  bool ambient_occlusion = true;
  // The depth prepass for soft tyre smoke while AO is off (#454).
  bool soft_particles = true;
  std::array<bool, 4> sun_cascades{true, true, true, true};
  bool shadow_caching = true;      // false redraws cached shadow maps every frame
  // While the camera moves, sun cascades 2 and 3 redraw on alternate frames
  // and keep their previous tile and matrix in between (#361).
  bool cascade_alternation = true;
  // AO prepass, car tiles, sun cascades (#359), reflections on worker encoders (#270). On by
  // default since the in-game A/B (Valo City night, 2560x1440): renderer
  // host time 5.80 -> 5.13 ms, frame 8.15 -> 7.35 ms. Fewer than 3 pool
  // threads still submit on the host.
  bool worker_encoders = true;
  bool skinned_casters = true;     // characters in sun cascades and lamp tiles
  bool fixture_shadows = true;     // garage fixture shadow atlas
  bool lamp_lighting = true;       // street lamps outside garages
  bool car_lights = true;          // headlight beams and brake lights (#279)
  bool headlight_shadows = true;   // shadow tiles for headlight beams (#283)
  bool lamp_shadows = true;        // scenery lamp shadow tiles
  bool car_lamp_tiles = true;      // car-only lamp shadow tiles
  bool lamp_shadow_reference = false; // #237 lamp shadow loop (no early-out, full kernel)
  bool reflections = true;         // dynamic reflection cubemap
  bool sky = true;                 // sky dome instances
  bool clouds = true;              // volumetric clouds (with the saved option)
  bool fog = true;
  bool msaa = true;                // with the saved MSAA level
  // HDR scene target (#598): the world, its insets and the under-world UI
  // draw into an RGBA16F target that the present pass copies to the window
  // before the OSD. Off draws straight to the backbuffer, as before.
  bool hdr_scene_target = true;
  // #605: the scene target and bloom chain in RG11B10F (half the memory
  // and bandwidth, no alpha, no sign) when the GPU renders and multisamples
  // it; false forces RGBA16F.
  bool hdr_compact_format = true;
  // Present tonemap (#600): 0 none, 1 ACES, 2 shoulder (identity below the
  // knee, hue-preserving roll-off above). ACES shifted the stock art.
  // The tonemap mode, auto exposure on/off and the manual exposure are saved
  // options since #609 (host_enhanced_graphics().tonemap, auto_exposure,
  // exposure); their tuning stays here.
  float gt7_blend = .6f;           // GT7: per-channel vs chroma-faded mix
  float gt7_fade_start = .98f;     // GT7: chroma fade, x target luminance
  float gt7_fade_end = 1.16f;
  float gt7_input_scale = 2.5f;    // this scene's white = GT SDR paper white
  float tonemap_knee = .9f;
  // Grading after the tonemap, as an Assetto Corsa ppfilter's GAMMA,
  // [COLOR] SATURATION/CONTRAST and [VIGNETTING] STRENGTH. Neutral defaults.
  float grade_gamma = 1.f;
  float grade_saturation = 1.f;
  float grade_contrast = 1.f;
  float grade_vignette = 0.f;
  // Auto exposure (#605): the linear gain target / average luminance, clamped,
  // adapted over time. Target: the Tsukuba noon average (log2 -3.42), so noon
  // stays at 1; min/max: Assetto Corsa's 0.2-0.5 around its 0.28 exposure.
  float auto_exposure_target = .093f;
  float auto_exposure_min = .7f;
  float auto_exposure_max = 1.8f;
  float auto_exposure_speed = 1.f;  // per second
  // Bloom (#599): the pass switch on top of the saved option, and its tuning.
  bool bloom = true;
  float bloom_threshold = 1.3f;    // brightest channel where the glow starts (Elias's pick)
  // Soft ramp either side of the threshold. 0.5 veiled the sunlit road
  // (scenery reaches about 0.8 before HDR lighting); 0.1 starts at 0.9.
  float bloom_knee = .1f;
  float bloom_strength = .12f;     // scale at 100 % of the saved intensity
  float bloom_radius = 1.f;        // upsample tent radius, in source texels
  // Lit lamp glass, night facades and self-lit fixtures in the HDR target:
  // above the bloom threshold, brought back by the tonemap.
  float emissive_gain = 4.f;
  bool anisotropic = true;         // with the saved anisotropic option
  bool map_props = true;           // ground placements (instanced and single)
  bool vehicles = true;            // vehicle parts (draw, shadows, AO)
  bool characters = true;          // skinned characters
  // Budgets. Negative or zero means "renderer default" where noted.
  int lamp_budget = -1;            // frustum-selected lamps, default 40
  float lamp_distance = -1.f;      // metres, default 500
  // Seconds a street lamp takes to reach its new intensity when the lit
  // set changes (#608), as the lamp shadow slots fade; 0 switches at once.
  float lamp_fade = .8f;
  int shadowed_lamps = -1;         // scenery lamp shadow slots, default 6
  int car_tiles = -1;              // car-only tiles, default 16
  int headlight_tiles = -1;        // headlight shadow tiles, default 6
  int local_shadow_tile = 0;       // 0: from Shadow quality, else 256/512/1024
  int sun_shadow_size = 0;         // 0: from Shadow quality, else 1024/2048/4096
  float cascade_scale = 1.f;       // multiplies the four cascade radii
  // The sun shadow maps keep their light direction until the sun has moved
  // this many degrees (#371): a direction rotating every frame flips caster
  // texels everywhere. 0 follows the sun every frame.
  float shadow_sun_step = .05f;
  // Seconds over which the shadows crossfade from the previous sun step's
  // atlas to the new one (#371). 0 jumps at once. 3 s, about the time
  // between two steps at timeFactor 4, makes the shadows glide (#644).
  float shadow_crossfade = 3.f;
  // Reuse the sun's outer-frustum map props across frames (#359).
  bool sun_batch_cache = true;
  // Static depth cells (#613): map props merged per 128 m cell for the sun
  // cascades and the AO prepass.
  bool depth_cells = true;
  // Casters whose whole shadow lies where a finer cascade is read skip the
  // coarser cascades (#613).
  bool cascade_caster_skip = true;
  // The two coarse cascades draw map props' near meshes as their far LOD (#613).
  bool cascade_far_lod = true;
  // Map props' colour pass from texture arrays, one indirect draw per key (#619).
  bool prop_arrays = true;
  // Identical car parts of several cars drawn as one instanced submit
  // (colour, car depth, AO prepass, car tiles); car parts culled to the
  // camera (colour, AO prepass) and to the car depth map's box (#625).
  bool car_instancing = true;
  bool walker_instancing = true;
  float ao_resolution_scale = 1.f; // multiplies the half-res AO buffer (0.25-2, 2 = full)
  bool ao_reference = false;       // AO pass 1 samples the full-res depth (pre-#256)
  bool ao_temporal = true;         // High quality reprojects the filtered field
  float lod_bias = 1.f;            // map prop LOD distance multiplier (>1: lower detail sooner)
  bool force_highest_lod = false;  // map props always at their highest LOD (pre-#252)
  float far_cull_px = 4.f;         // beyond 40 m, props under this projected size are dropped
  bool operator==(const RenderDebugOverrides &) const = default;
};

// Per-frame numbers the renderer publishes for the menu.
struct RenderDebugStats {
  uint32_t instances = 0, batches = 0, batch_instances = 0;
  uint32_t car_batches = 0, car_batch_parts = 0;  // instanced car parts
  uint32_t car_culled_parts = 0;  // car parts outside the camera (colour, AO)
  uint32_t lamps_registered = 0, lamps_lit = 0, lamps_shadowed = 0, car_tiles = 0;
  uint32_t headlight_tiles = 0;  // headlight shadow tiles drawn this frame (#283)
  uint64_t lamp_tile_redraws = 0, car_tile_redraws = 0, sun_atlas_redraws = 0;
  bool sun_cascades = false, fixture_atlas = false, ao = false, reflections = false;
  bgfx::TextureHandle fixture_atlas_texture = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle sun_atlas_texture = BGFX_INVALID_HANDLE;
  bgfx::TextureHandle ao_texture = BGFX_INVALID_HANDLE;
  uint16_t fixture_tile = 0, sun_atlas_size = 0, ao_width = 0, ao_height = 0;
  std::array<uint32_t, 256> view_draws{};  // draws submitted per view (#264)
  // Draws by kind x pass (#613), kind-major: batched, prop, ped, car, other x
  // world, sun cascades, AO, reflections, lamp tiles, other.
  std::array<uint32_t, 30> kind_draws{};
  const char* reflection_status = "";  // the Renderer tab's reflection line
};

// The bgfx frame stats the debug menu shows (#676). The submission copies
// them after bgfx::frame while the menu is open; the menu reads the copy
// while the collection builds it, so it makes no bgfx call of its own.
struct RenderFrameStats {
  bool valid = false;
  bgfx::Stats stats{};
  std::vector<bgfx::ViewStats> views;
  const bgfx::Stats* get() const { return valid ? &stats : nullptr; }
};

inline RenderDebugOverrides &render_debug() {
  static RenderDebugOverrides overrides;
  return overrides;
}
inline RenderDebugStats &render_debug_stats() {
  static RenderDebugStats stats;
  return stats;
}
inline RenderFrameStats &render_frame_stats() {
  static RenderFrameStats stats;
  return stats;
}
// Submission side: copy bgfx's stats, view list included (bgfx reuses it).
inline void render_frame_stats_capture() {
  auto &copy = render_frame_stats();
  const bgfx::Stats *live = bgfx::getStats();
  copy.valid = live != nullptr;
  if (!live) return;
  copy.stats = *live;
  copy.views.assign(live->viewStats, live->viewStats + live->numViews);
  copy.stats.viewStats = copy.views.data();
  copy.stats.numEncoders = 0;
  copy.stats.encoderStats = nullptr;
}

// Effective budgets (overrides clamped to what the shaders hold).
inline int render_debug_budget(int value, int fallback, int maximum) {
  return value < 0 ? fallback : value > maximum ? maximum : value;
}

// One "name = value" line per override that differs from its default, for
// the snapshot header (#243). Empty when every override is at its default.
inline std::string render_debug_overrides_text(const RenderDebugOverrides &o) {
  const RenderDebugOverrides d;
  std::string out;
  char line[96];
  const auto flag = [&](const char *name, bool value, bool fallback) {
    if (value == fallback) return;
    std::snprintf(line, sizeof(line), "  %s = %s\n", name, value ? "on" : "off");
    out += line;
  };
  const auto number = [&](const char *name, double value, double fallback, const char *unit) {
    if (value == fallback) return;
    std::snprintf(line, sizeof(line), "  %s = %g%s\n", name, value, unit);
    out += line;
  };
  flag("ambient occlusion", o.ambient_occlusion, d.ambient_occlusion);
  flag("soft particles", o.soft_particles, d.soft_particles);
  for (size_t i = 0; i < o.sun_cascades.size(); ++i) {
    char name[32];
    std::snprintf(name, sizeof(name), "sun cascade %zu", i);
    flag(name, o.sun_cascades[i], d.sun_cascades[i]);
  }
  flag("shadow caching", o.shadow_caching, d.shadow_caching);
  flag("cascade alternation", o.cascade_alternation, d.cascade_alternation);
  flag("sun prop cache", o.sun_batch_cache, d.sun_batch_cache);
  flag("static depth cells", o.depth_cells, d.depth_cells);
  flag("cascade caster skip", o.cascade_caster_skip, d.cascade_caster_skip);
  flag("cascade far LOD", o.cascade_far_lod, d.cascade_far_lod);
  flag("prop texture arrays", o.prop_arrays, d.prop_arrays);
  flag("car instancing", o.car_instancing, d.car_instancing);
  flag("walker instancing", o.walker_instancing, d.walker_instancing);
  flag("worker encoders", o.worker_encoders, d.worker_encoders);
  flag("character casters", o.skinned_casters, d.skinned_casters);
  flag("garage fixture shadows", o.fixture_shadows, d.fixture_shadows);
  flag("street lamp lighting", o.lamp_lighting, d.lamp_lighting);
  flag("car lights", o.car_lights, d.car_lights);
  flag("street lamp shadows", o.lamp_shadows, d.lamp_shadows);
  flag("car lamp tiles", o.car_lamp_tiles, d.car_lamp_tiles);
  flag("headlight shadows", o.headlight_shadows, d.headlight_shadows);
  flag("lamp shadow reference path", o.lamp_shadow_reference, d.lamp_shadow_reference);
  flag("reflections", o.reflections, d.reflections);
  flag("sky", o.sky, d.sky);
  flag("clouds", o.clouds, d.clouds);
  flag("fog", o.fog, d.fog);
  flag("MSAA", o.msaa, d.msaa);
  flag("anisotropic", o.anisotropic, d.anisotropic);
  flag("map props", o.map_props, d.map_props);
  flag("vehicles", o.vehicles, d.vehicles);
  flag("characters", o.characters, d.characters);
  number("lit lamp budget", o.lamp_budget, d.lamp_budget, "");
  number("lamp distance", o.lamp_distance, d.lamp_distance, " m");
  number("shadowed lamps", o.shadowed_lamps, d.shadowed_lamps, "");
  number("car lamp tiles budget", o.car_tiles, d.car_tiles, "");
  number("headlight shadow tiles budget", o.headlight_tiles, d.headlight_tiles, "");
  number("local shadow tile", o.local_shadow_tile, d.local_shadow_tile, " px");
  number("sun cascade tile", o.sun_shadow_size, d.sun_shadow_size, " px");
  number("cascade radius scale", o.cascade_scale, d.cascade_scale, "x");
  number("shadow sun step", o.shadow_sun_step, d.shadow_sun_step, " deg");
  number("shadow crossfade", o.shadow_crossfade, d.shadow_crossfade, " s");
  number("AO resolution scale", o.ao_resolution_scale, d.ao_resolution_scale, "x");
  flag("AO reference sampling", o.ao_reference, d.ao_reference);
  flag("Temporal AO (High)", o.ao_temporal, d.ao_temporal);
  number("prop LOD bias", o.lod_bias, d.lod_bias, "x");
  flag("force highest prop LOD", o.force_highest_lod, d.force_highest_lod);
  number("far size cull", o.far_cull_px, d.far_cull_px, " px");
  return out;
}

// Display name of a bgfx view id for the per-view timing table.
inline const char *render_debug_view_name(uint16_t view) {
  switch (view) {
  case 0: return "Sun cascade 0 / point face 0";
  case 1: return "Vehicle depth (sun) / point face 1";
  case 2: return "Sun cascade 1 / point face 2";
  case 3: return "Sun cascade 2 / point face 3";
  case 4: return "Sun cascade 3 / point face 4";
  case 5: return "World";
  case 151: return "World opaque (sky, prop batches)";
  case 191: return "Cloud noise grid";
  case 192: return "Cloud shadows";
  case 152: case 153: case 154: return "World opaque (instances)";
  case 6: return "FMV layer";
  case 7: return "OSD under world";
  case 64: return "Point face 5";
  case 65: return "Interior sun";
  case 66: return "Interior sun aperture";
  case 70: return "OSD";
  case 71: return "Debug overlay";
  case 136: return "Car lamp tiles";
  case 140: return "AO depth prepass";
  case 141: return "AO geometry";
  case 142: return "AO pass 1";
  case 143: return "AO pass 2";
  case 144: return "AO pass 3";
  default: break;
  }
  if (view >= kSunBackdropView && view < kSunBackdropView + kSunBackdropViews)
    return "Sun cascade scenery";
  if (view >= 8 && view < 64) return "Script viewport preview";
  if (view >= 72 && view < 84) return "Reflection face";
  if (view >= 128 && view < 136) return "Fixture / lamp shadow tile";
  if (view == 139) return "Smoke shadow";
  if (view >= 145 && view < 151) return "Headlight shadow tile";
  return "Other";
}

// The --perf-log GPU pass of a bgfx view (#362), in the view layout above.
inline perf::GpuPass render_gpu_pass(uint16_t view) {
  using perf::GpuPass;
  if (sun_depth_view(view)) return GpuPass::MapShadows;
  if (view == 64) return GpuPass::MapShadows;
  if (view == 1 || view == 139) return GpuPass::CarDepth;
  if (view == 65 || view == 66) return GpuPass::InteriorSun;
  if (view == 5 || (view >= 151 && view <= 154) || view == 192) return GpuPass::World;
  if (view == 140) return GpuPass::AoPrepass;
  if (view >= 141 && view <= 144) return GpuPass::AmbientOcclusion;
  if (view >= 72 && view < 84) return GpuPass::Reflections;
  if (view >= 128 && view <= 136) return GpuPass::LampTiles;
  if (view >= 145 && view <= 150) return GpuPass::HeadlightTiles;
  if (view >= 8 && view < 64) return GpuPass::Previews;
  if (view == 6 || view == 7 || view == 70 || view == 71) return GpuPass::Osd;
  return GpuPass::Other;
}
} // namespace slrr
