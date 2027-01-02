#include "debug_overlay.hpp"
#include "slrr/frame_profiler.hpp"

#include "slrr/host_clipboard.hpp"
#include "slrr/host_game_options.hpp"
#include "slrr/host_input.hpp"
#include "slrr/host_sfx.hpp"
#include "slrr/gameref.hpp"
#include "slrr/osd_registry.hpp"
#include "slrr/scene_instances.hpp"
#include "slrr/scene_presentation.hpp"
#include "slrr/section_machine.hpp"
#include "slrr/tire_model.hpp"
#include "slrr/weather.hpp"
#include "render_debug.hpp"
#include "debug_menu_stats.hpp"

#include <imgui/imgui.h>
#ifndef _WIN32
#include <SDL3/SDL.h>
#endif

#include <cfloat>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace slrr {
namespace {
constexpr bgfx::ViewId kDebugView = 71;
constexpr double kDegrees = 57.29577951308232;

void draw_render_session(Jvm* vm) {
  if (const auto* stats = render_frame_stats().get()) {
    const auto ms = [](int64_t ticks, int64_t frequency) {
      return frequency > 0 ? ticks * 1000. / frequency : 0.;
    };
    const auto frame = ms(stats->cpuTimeFrame, stats->cpuTimerFreq);
    ImGui::Text("%.1f FPS | %.2f ms/frame", frame > 0 ? 1000. / frame : 0., frame);
    ImGui::Text("CPU render %.2f ms | GPU %.2f ms",
                ms(stats->cpuTimeEnd - stats->cpuTimeBegin, stats->cpuTimerFreq),
                ms(stats->gpuTimeEnd - stats->gpuTimeBegin, stats->gpuTimerFreq));
    ImGui::Text("%u draws | %u textures | %u views", stats->numDraw,
                stats->numTextures, stats->numViews);
  }
  const auto timing = perf::snapshot();
  if (timing.ready) {
    auto ms = [&](perf::Zone z) {
      return timing.zones[static_cast<size_t>(z)];
    };
    ImGui::Text("CPU scripts %.2f | traffic %.2f | physics %.2f ms",
                ms(perf::Zone::Scripts), ms(perf::Zone::Traffic),
                ms(perf::Zone::Physics));
    ImGui::Text("Physics thread %.2f | pedestrians %.2f | collision %.2f ms",
                ms(perf::Zone::Vehicles), ms(perf::Zone::Pedestrians),
                ms(perf::Zone::Collision));
    ImGui::Text("CPU collect %.2f | shadows %.2f | reflections %.2f ms",
                ms(perf::Zone::Collect), ms(perf::Zone::Shadows),
                ms(perf::Zone::Reflections));
    // Render flush and the submission thread as work and wait (#742).
    const double flush_wait = std::min(ms(perf::Zone::SubmissionWait), ms(perf::Zone::Flush));
    ImGui::Text("CPU flush %.2f: work %.2f | wait for the previous frame %.2f ms",
                ms(perf::Zone::Flush), ms(perf::Zone::Flush) - flush_wait, flush_wait);
    ImGui::Text("Submission %.2f: work %.2f | present wait %.2f | peak frame %.2f ms",
                ms(perf::Zone::Submission),
                std::max(0., ms(perf::Zone::Submission) - ms(perf::Zone::Present)),
                ms(perf::Zone::Present), timing.worst_ms);
    const double measured = ms(perf::Zone::Scripts) + ms(perf::Zone::Traffic) +
                            ms(perf::Zone::Physics) + ms(perf::Zone::Flush) +
                            ms(perf::Zone::Gc);
    ImGui::Text("CPU GC %.2f | other host/wait %.2f ms", ms(perf::Zone::Gc),
                std::max(0., timing.frame_ms - measured));
  }
  ImGui::Text("Collision mesh rebuilds: %llu",
              static_cast<unsigned long long>(scene_instances_floor_builds()));
  const auto audio = host_sfx_stats();
  ImGui::Text("SFX voices: %u | Coalesced: %llu", audio.active,
              static_cast<unsigned long long>(audio.coalesced));
}

// Game clock and weather (#612).
void draw_world(Jvm* vm) {
  if (vm) {
    float hour = std::fmod(scene_sun_time(), 86400.f) / 3600.f;
    const int minutes = static_cast<int>(hour * 60.f);
    ImGui::Text("Game time %02d:%02d", minutes / 60, minutes % 60);
    if (ImGui::SliderFloat("Time of day", &hour, 0.f, 23.999f, "%.2f h")) {
      vm->invoke("java.game.GameLogic", "setTime", "(F)V",
                 {Value::make_float(hour * 3600.f)}, true);
      scene_sun_set_time(hour * 3600.f);
    }
    const auto time_factor = vm->get_static("java.game.GameLogic", "timeFactor");
    float rate = time_factor.tag == ValueTag::Float ? time_factor.v.f : 4.f;
    if (ImGui::SliderFloat("Clock speed", &rate, 0.f, 240.f, "%.1fx"))
      vm->set_static("java.game.GameLogic", "timeFactor", Value::make_float(rate));
  }
  // Weather (#612): presets blend over the transition time (0 = at once,
  // the default, so a choice shows immediately); the sliders edit the target
  // directly.
  static float transition = 0.f;
  static int preset = int(WeatherPreset::Scattered);
  const auto& now = weather_current();
  ImGui::Text("Weather: cover %.2f | haze %.2f | fog %.2f | wind %.1f m/s %.0f deg",
              now.cloud_cover, now.haze, now.fog, now.wind_speed, now.wind_heading);
  if (weather_changing())
    ImGui::Text("Changing to cover %.2f, haze %.2f", weather_target().cloud_cover,
                weather_target().haze);
  const char* names[int(WeatherPreset::Count)];
  for (int i = 0; i < int(WeatherPreset::Count); ++i)
    names[i] = weather_preset_name(WeatherPreset(i));
  if (ImGui::Combo("Weather", &preset, names, int(WeatherPreset::Count)))
    weather_set_preset(WeatherPreset(preset), transition);
  ImGui::SliderFloat("Weather transition", &transition, 0.f, 120.f, "%.0f s");
  WeatherState target = weather_target();
  bool changed = ImGui::SliderFloat("Cloud cover", &target.cloud_cover, 0.f, 1.f, "%.2f");
  changed |= ImGui::SliderFloat("Haze", &target.haze, 0.f, 1.f, "%.2f");
  changed |= ImGui::SliderFloat("Fog", &target.fog, 0.f, 1.f, "%.2f");
  changed |= ImGui::SliderFloat("Cirrus", &target.cirrus, 0.f, 1.f, "%.2f");
  changed |= ImGui::SliderFloat("Wind speed", &target.wind_speed, 0.f, 20.f, "%.1f m/s");
  changed |= ImGui::SliderFloat("Wind heading", &target.wind_heading, 0.f, 360.f, "%.0f deg");
  if (changed) weather_set_target(target, 0.f);
}

// Rolling window for the renderer timings (#243): 120 frames.
struct Rolling {
  std::array<float, 120> values{};
  int count = 0, head = 0;
  void add(float value) {
    values[size_t(head)] = value;
    head = (head + 1) % int(values.size());
    count = std::min(count + 1, int(values.size()));
  }
  float average() const {
    float sum = 0.f;
    for (int i = 0; i < count; ++i) sum += values[size_t(i)];
    return count ? sum / float(count) : 0.f;
  }
  float minimum() const {
    float out = count ? values[0] : 0.f;
    for (int i = 1; i < count; ++i) out = std::min(out, values[size_t(i)]);
    return out;
  }
  float maximum() const {
    float out = count ? values[0] : 0.f;
    for (int i = 1; i < count; ++i) out = std::max(out, values[size_t(i)]);
    return out;
  }
};

struct RenderTimings {
  bool frozen = false;
  Rolling frame, gpu, render_thread, draws, triangles;
  struct View {
    std::string name;
    Rolling gpu, cpu;
    uint32_t last_frame = 0;
  };
  std::map<uint16_t, View> views;
  uint32_t frames = 0;
  int64_t texture_memory = -1, target_memory = -1;
  uint32_t textures = 0, frame_buffers = 0;
};

RenderTimings& render_timings() {
  static RenderTimings timings;
  return timings;
}

void sample_render_timings() {
  auto& t = render_timings();
  const auto* stats = render_frame_stats().get();
  if (!stats || t.frozen) return;
  const auto ms = [](int64_t ticks, int64_t frequency) {
    return frequency > 0 ? float(double(ticks) * 1000. / double(frequency)) : 0.f;
  };
  ++t.frames;
  t.frame.add(ms(stats->cpuTimeFrame, stats->cpuTimerFreq));
  t.gpu.add(ms(stats->gpuTimeEnd - stats->gpuTimeBegin, stats->gpuTimerFreq));
  t.render_thread.add(ms(stats->cpuTimeEnd - stats->cpuTimeBegin, stats->cpuTimerFreq));
  t.draws.add(float(stats->numDraw));
  uint64_t prims = 0;
  for (const auto count : stats->numPrims) prims += count;
  t.triangles.add(float(prims));
  t.texture_memory = stats->textureMemoryUsed;
  t.target_memory = stats->rtMemoryUsed;
  t.textures = stats->numTextures;
  t.frame_buffers = stats->numFrameBuffers;
  for (uint16_t i = 0; i < stats->numViews; ++i) {
    const auto& view = stats->viewStats[i];
    auto& entry = t.views[view.view];
    entry.name = view.name[0] ? view.name : render_debug_view_name(view.view);
    entry.gpu.add(ms(view.gpuTimeEnd - view.gpuTimeBegin, stats->gpuTimerFreq));
    entry.cpu.add(ms(view.cpuTimeEnd - view.cpuTimeBegin, stats->cpuTimerFreq));
    entry.last_frame = t.frames;
  }
  // A view not submitted this frame (pass switched off) reads as 0.
  for (auto& [id, entry] : t.views)
    if (entry.last_frame != t.frames) {
      entry.gpu.add(0.f);
      entry.cpu.add(0.f);
    }
}

constexpr std::pair<perf::Zone, const char*> kRenderZones[] = {
    {perf::Zone::Collect, "Scene collection"},
    {perf::Zone::CollectBatches, "  instanced prop batches"},
    // #264: the world list is built by the first collection of the frame
    // (the batches above, in the main view); every collection copies it.
    {perf::Zone::WorldList, "    world list build"},
    {perf::Zone::CollectInstances, "  scene instances (main view)"},
    {perf::Zone::WorldCopy, "    world list copies (all collections)"},
    {perf::Zone::CollectSkins, "    walker palettes (all collections)"},
    {perf::Zone::CollectPreviews, "  viewport previews"},
    {perf::Zone::Residency, "GPU residency"},
    // #270: AO prepass, car lamp tiles and reflection faces on worker
    // encoders, beside the world submission.
    {perf::Zone::WorkerSubmit, "Worker submission (sum over workers)"},
    {perf::Zone::SubmitWait, "  host wait for workers"},
    {perf::Zone::LampSelect, "Street lamp selection"},
    {perf::Zone::Shadows, "Shadow updates (all)"},
    {perf::Zone::SunShadows, "  sun cascades / point"},
    {perf::Zone::SunCollect, "    sun caster collection"},
    {perf::Zone::CarDepth, "  vehicle depth (sun)"},
    {perf::Zone::LampShadows, "  lamp + car lamp tiles"},
    {perf::Zone::FixtureShadows, "Garage fixture shadows"},
    {perf::Zone::AmbientOcclusion, "Ambient occlusion"},
    {perf::Zone::Reflections, "Reflections"},
    {perf::Zone::World, "World submission"},
    {perf::Zone::Osd, "OSD + debug submission"},
    // #676: GPU residency and the zones from worker submission on, street
    // lamp selection aside, run on the submission thread beside the next
    // frame's game update. Its work and present wait are listed with the
    // render flush split (#742).
    {perf::Zone::Present, "Present wait (render thread, GPU, VSync)"},
    {perf::Zone::Submission, "Submission thread (all of it)"},
    // Main-thread host work outside the renderer (#260).
    {perf::Zone::Scripts, "Scripts"},
    {perf::Zone::Traffic, "Traffic"},
    {perf::Zone::Physics, "Physics on the host (prepare, wait, publish)"},
    {perf::Zone::Pedestrians, "  pedestrians"},
    {perf::Zone::Collision, "  collision"},
    {perf::Zone::Vehicles, "Physics thread (beside the host)"},
    {perf::Zone::Gc, "GC"},
    {perf::Zone::Flush, "Render flush (main thread, all of it)"},
};
// Render flush and the submission thread as work and wait (#742): the waits
// are the GPU, VSync or another thread showing through, not work.
struct WaitSplitRow {
  const char* name;
  double ms;
};
std::array<WaitSplitRow, 4> wait_split_rows(const perf::Snapshot& timing) {
  const auto ms = [&](perf::Zone z) { return timing.zones[static_cast<size_t>(z)]; };
  const double flush_wait = std::min(ms(perf::Zone::SubmissionWait), ms(perf::Zone::Flush));
  return {{{"  render flush work (collection)", ms(perf::Zone::Flush) - flush_wait},
           {"  render flush wait (previous frame)", flush_wait},
           {"  submission thread work", std::max(0., ms(perf::Zone::Submission) - ms(perf::Zone::Present))},
           {"  submission thread present wait", ms(perf::Zone::Present)}}};
}
// Frame time not covered by scripts, traffic, physics, flush and GC.
double other_main_thread(const perf::Snapshot& timing) {
  const auto ms = [&](perf::Zone z) { return timing.zones[static_cast<size_t>(z)]; };
  return std::max(0., timing.frame_ms - ms(perf::Zone::Scripts) - ms(perf::Zone::Traffic) -
                          ms(perf::Zone::Physics) - ms(perf::Zone::Flush) - ms(perf::Zone::Gc));
}

// Session state the snapshot header reports (set by draw_render).
struct DumpContext {
  const DebugOverlay::RenderOptions* options = nullptr;
  uint16_t width = 0, height = 0;
};
DumpContext& dump_context() {
  static DumpContext context;
  return context;
}

std::string render_timing_dump() {
  auto& t = render_timings();
  const auto& s = render_debug_stats();
  std::string out;
  char line[512];
  // Header: what was overridden, so a snapshot can be compared later.
  {
    const auto& context = dump_context();
    const DebugOverlay::RenderOptions defaults;
    const auto* options = context.options ? context.options : &defaults;
    std::snprintf(line, sizeof(line),
                  "resolution %u x %u | VSync %s | frame cap none (VSync only)\noverrides:\n",
                  unsigned(context.width), unsigned(context.height), options->vsync ? "on" : "off");
    out += line;
    {
      // The saved Enhanced options (#270), so two snapshots compare settings too.
      const auto& g = host_enhanced_graphics();
      static const char* const ao_names[] = {"off", "HBAO", "GTAO"};
      static const char* const tiers[] = {"low", "medium", "high"};
      const auto tier = [](int v) { return tiers[std::clamp(v, 0, 2)]; };
      std::snprintf(line, sizeof(line),
                    "enhanced: MSAA %dx | AO %s %s, radius %.1f m, strength %d %% | "
                    "shadows %s, smoothing %d | dynamic lighting %s, local lights %s, "
                    "reflections %s, clouds %s, anisotropic %s\n",
                    g.msaa <= 0 ? 1 : 1 << std::clamp(g.msaa, 0, 3),
                    ao_names[std::clamp(g.ao_method, 0, 2)], tier(g.ao_quality), g.ao_radius * .01f,
                    g.ao_strength, tier(g.shadow_quality), g.shadow_smoothing,
                    g.dynamic_lighting ? "on" : "off", g.local_lights ? "on" : "off",
                    g.dynamic_reflections ? "on" : "off", g.volumetric_clouds ? "on" : "off",
                    g.anisotropic_filtering ? "on" : "off");
      out = line + out;
    }
    std::string changed = render_debug_overrides_text(render_debug());
    const auto flag = [&](const char* name, bool value, bool fallback) {
      if (value != fallback) changed += std::string("  ") + name + " = " + (value ? "on" : "off") + "\n";
    };
    flag("map shadows", options->map_shadows, defaults.map_shadows);
    flag("vehicle casters", options->shadows, defaults.shadows);
    flag("game OSD", options->game_osd, defaults.game_osd);
    flag("sun flare", options->sun_flare, defaults.sun_flare);
    if (options->reflection_faces != defaults.reflection_faces) {
      std::snprintf(line, sizeof(line), "  reflection faces per frame = %d\n", options->reflection_faces);
      changed += line;
    }
    out += changed.empty() ? "  none\n" : changed;
  }
  std::snprintf(line, sizeof(line),
                "frame %.2f ms (min %.2f max %.2f) | GPU %.2f ms | render thread %.2f ms\n"
                "draws %.0f | primitives %.0f | instances %u | batches %u (%u placements)\n"
                "lamps %u registered, %u lit, %u shadowed, %u car tiles\n",
                t.frame.average(), t.frame.minimum(), t.frame.maximum(), t.gpu.average(),
                t.render_thread.average(), t.draws.average(), t.triangles.average(), s.instances,
                s.batches, s.batch_instances, s.lamps_registered, s.lamps_lit, s.lamps_shadowed,
                s.car_tiles);
  out += line;
  {
    // The sun the renderer lights with and the street lamp factor (#271).
    const auto sun = scene_instances_sun_state();
    std::snprintf(line, sizeof(line),
                  "sun elevation %.1f deg | diffuse %.3f (noon %.3f, direct %.2f, shadows %s) | lamp night factor %.2f\n",
                  sun.elevation * 57.2958f, sun.diffuse, sun.noon, sun.direct,
                  sun.shadowing ? "on" : "off", sun.night);
  }
  out += line;
  out += "view | name | GPU avg/min/max ms | CPU avg ms | draws\n";
  for (const auto& [id, view] : t.views) {
    std::snprintf(line, sizeof(line), "%3u | %s | %.3f / %.3f / %.3f | %.3f | %u\n", unsigned(id),
                  view.name.c_str(), view.gpu.average(), view.gpu.minimum(), view.gpu.maximum(),
                  view.cpu.average(), id < s.view_draws.size() ? s.view_draws[id] : 0u);
    out += line;
  }
  const auto timing = perf::snapshot();
  if (timing.ready) {
    for (const auto& [zone, name] : kRenderZones) {
      std::snprintf(line, sizeof(line), "CPU %s: %.3f ms\n", name,
                    timing.zones[static_cast<size_t>(zone)]);
      out += line;
    }
    for (const auto& row : wait_split_rows(timing)) {
      std::snprintf(line, sizeof(line), "CPU %s: %.3f ms\n", row.name, row.ms);
      out += line;
    }
    std::snprintf(line, sizeof(line), "CPU other main thread: %.3f ms (frame %.3f ms)\n",
                  other_main_thread(timing), timing.frame_ms);
    out += line;
  }
  return out;
}

std::tm local_time(std::time_t now) {
  std::tm local{};
#ifdef _WIN32
  localtime_s(&local, &now);
#else
  localtime_r(&now, &local);
#endif
  return local;
}

// Writes the snapshot next to the executable, in perf/ (#243). Returns the
// path, or an error text.
std::string write_render_dump(const std::string& text, const char* prefix = "renderer_debug") {
  std::error_code error;
#ifdef _WIN32
  wchar_t module[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameW(nullptr, module, MAX_PATH);
  auto directory = length ? std::filesystem::path(module).parent_path() / "perf"
                          : std::filesystem::current_path(error) / "perf";
#else
  const auto* base = SDL_GetBasePath();
  const auto directory = (base ? std::filesystem::path(base) : std::filesystem::current_path(error)) / "perf";
#endif
  std::filesystem::create_directories(directory, error);
  const std::time_t now = std::time(nullptr);
  const auto local = local_time(now);
  char stamp[32], name[96];
  std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &local);
  std::snprintf(name, sizeof(name), "%s_%s.txt", prefix, stamp);
  const auto path = directory / name;
  std::ofstream out(path, std::ios::binary | std::ios::app);
  if (!out) return "cannot write " + path.string();
  out << text << "\n";
  return out ? path.string() : "cannot write " + path.string();
}

void draw_render_timings() {
  auto& t = render_timings();
  static std::string status;
  ImGui::Checkbox("Freeze", &t.frozen);
  ImGui::SameLine();
  if (ImGui::Button("Copy to clipboard"))
    status = host_clipboard_set_text(render_timing_dump()) ? "Copied to the clipboard."
                                                           : "Clipboard unavailable.";
  ImGui::SameLine();
  if (ImGui::Button("Log")) {
    const auto text = render_timing_dump();
    std::printf("[render-debug]\n%s", text.c_str());
    std::fflush(stdout);
    status = "Written to " + write_render_dump(text);
  }
  ImGui::SameLine();
  if (ImGui::Button("Clear")) t = {};
  if (!status.empty()) ImGui::TextWrapped("%s", status.c_str());
  ImGui::Text("Frame %.2f ms (min %.2f, max %.2f) | GPU %.2f ms | render thread %.2f ms",
              t.frame.average(), t.frame.minimum(), t.frame.maximum(), t.gpu.average(),
              t.render_thread.average());
  const auto& s = render_debug_stats();
  ImGui::Text("Draws %.0f | primitives %.0f | instances %u | batches %u (%u placements)",
              t.draws.average(), t.triangles.average(), s.instances, s.batches,
              s.batch_instances);
  ImGui::Text("Instanced car parts: %u batches drawing %u parts | %u parts culled", s.car_batches,
              s.car_batch_parts, s.car_culled_parts);
  // Draws by kind x pass (#613), last frame.
  if (ImGui::TreeNode("Draws by kind and pass")) {
    static const char* const kinds[] = {"Batched props", "Props", "Pedestrians", "Cars", "Other"};
    static const char* const passes[] = {"World", "Cascades", "AO", "Refl.", "Lamp tiles", "Other"};
    if (ImGui::BeginTable("draw-kinds", 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders)) {
      ImGui::TableSetupColumn("Kind");
      for (const char* pass : passes) ImGui::TableSetupColumn(pass);
      ImGui::TableSetupColumn("Total");
      ImGui::TableHeadersRow();
      for (size_t k = 0; k < std::size(kinds); ++k) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextUnformatted(kinds[k]);
        uint32_t total = 0;
        for (size_t p = 0; p < std::size(passes); ++p) {
          const uint32_t n = s.kind_draws[k * std::size(passes) + p];
          total += n;
          ImGui::TableNextColumn(); ImGui::Text("%u", n);
        }
        ImGui::TableNextColumn(); ImGui::Text("%u", total);
      }
      ImGui::EndTable();
    }
    ImGui::TreePop();
  }
  ImGui::Text("Textures %u (%.1f MB) | render targets %u (%.1f MB)", t.textures,
              t.texture_memory >= 0 ? t.texture_memory / 1048576. : 0., t.frame_buffers,
              t.target_memory >= 0 ? t.target_memory / 1048576. : 0.);
  ImGui::Text("Lamps %u registered, %u lit, %u shadowed, %u car tiles | tile redraws %llu / %llu",
              s.lamps_registered, s.lamps_lit, s.lamps_shadowed, s.car_tiles,
              static_cast<unsigned long long>(s.lamp_tile_redraws),
              static_cast<unsigned long long>(s.car_tile_redraws));
  if (ImGui::BeginTable("render-views", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                                               ImGuiTableFlags_Sortable |
                                               ImGuiTableFlags_SizingStretchProp)) {
    for (const char* name : {"View", "Pass", "GPU avg ms", "GPU min / max", "CPU ms", "Draws"})
      ImGui::TableSetupColumn(name);
    ImGui::TableHeadersRow();
    std::vector<std::pair<uint16_t, const RenderTimings::View*>> rows;
    for (const auto& [id, view] : t.views) rows.push_back({id, &view});
    // Most expensive first.
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
      return a.second->gpu.average() > b.second->gpu.average();
    });
    for (const auto& [id, view] : rows) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn(); ImGui::Text("%u", unsigned(id));
      ImGui::TableNextColumn(); ImGui::TextUnformatted(view->name.c_str());
      ImGui::TableNextColumn(); ImGui::Text("%.3f", view->gpu.average());
      ImGui::TableNextColumn(); ImGui::Text("%.3f / %.3f", view->gpu.minimum(), view->gpu.maximum());
      ImGui::TableNextColumn(); ImGui::Text("%.3f", view->cpu.average());
      ImGui::TableNextColumn(); ImGui::Text("%u", id < s.view_draws.size() ? s.view_draws[id] : 0u);
    }
    ImGui::EndTable();
  }
  const auto timing = perf::snapshot();
  if (timing.ready) {
    ImGui::SeparatorText("CPU frame phases (1 s average)");
    for (const auto& [zone, name] : kRenderZones)
      ImGui::Text("%-32s %.3f ms", name, timing.zones[static_cast<size_t>(zone)]);
    for (const auto& row : wait_split_rows(timing))
      ImGui::Text("%-32s %.3f ms", row.name, row.ms);
    ImGui::Text("%-32s %.3f ms", "Other main thread", other_main_thread(timing));
  }
}

void draw_render_passes(DebugOverlay::RenderOptions& options) {
  auto& o = render_debug();
  ImGui::TextDisabled("Debug overrides: not saved, reset on restart.");
  ImGui::Checkbox("Ambient occlusion pass", &o.ambient_occlusion);
  ImGui::Checkbox("Soft particles depth", &o.soft_particles);
  ImGui::Checkbox("HDR scene target (present pass)", &o.hdr_scene_target);
  ImGui::SameLine();
  ImGui::Checkbox("Compact RG11B10F", &o.hdr_compact_format);
  if (host_enhanced_graphics().tonemap == 3) {
    ImGui::SliderFloat("GT7 blend ratio", &o.gt7_blend, 0.f, 1.f, "%.2f");
    ImGui::SliderFloat("GT7 chroma fade start", &o.gt7_fade_start, .1f, 2.f, "%.2f");
    ImGui::SliderFloat("GT7 chroma fade end", &o.gt7_fade_end, .1f, 2.f, "%.2f");
    ImGui::SliderFloat("GT7 input scale", &o.gt7_input_scale, .5f, 5.f, "%.2f");
  }
  ImGui::SliderFloat("Shoulder knee", &o.tonemap_knee, .5f, .99f, "%.2f");
  if (host_enhanced_graphics().auto_exposure) {
    ImGui::SliderFloat("AE target (avg luminance)", &o.auto_exposure_target, .005f, .5f, "%.3f", ImGuiSliderFlags_Logarithmic);
    ImGui::SliderFloat("AE min gain", &o.auto_exposure_min, .1f, 1.f, "%.2f");
    ImGui::SliderFloat("AE max gain", &o.auto_exposure_max, 1.f, 8.f, "%.2f");
    ImGui::SliderFloat("AE speed (/s)", &o.auto_exposure_speed, .1f, 10.f, "%.2f");
  }
  ImGui::SliderFloat("Gamma", &o.grade_gamma, .5f, 2.f, "%.2f");
  ImGui::SliderFloat("Saturation", &o.grade_saturation, 0.f, 2.f, "%.2f");
  ImGui::SliderFloat("Contrast", &o.grade_contrast, .5f, 1.5f, "%.2f");
  ImGui::SliderFloat("Vignette", &o.grade_vignette, 0.f, .25f, "%.3f");
  // Values of Assetto Corsa's stock system/cfg/ppfilters default.ini and
  // natural.ini (the parts that do not depend on its light scale).
  if (ImGui::Button("Neutral")) { o.grade_gamma = 1.f; o.grade_saturation = 1.f; o.grade_contrast = 1.f; o.grade_vignette = 0.f; }
  ImGui::SameLine();
  if (ImGui::Button("AC default")) { o.grade_gamma = 1.2f; o.grade_saturation = 1.f; o.grade_contrast = 1.f; o.grade_vignette = .035f; }
  ImGui::SameLine();
  if (ImGui::Button("AC natural")) { o.grade_gamma = 1.3f; o.grade_saturation = .85f; o.grade_contrast = 1.f; o.grade_vignette = 0.f; }
  ImGui::Checkbox("Bloom", &o.bloom);
  ImGui::SliderFloat("Bloom threshold", &o.bloom_threshold, 0.f, 4.f, "%.2f");
  ImGui::SliderFloat("Bloom knee", &o.bloom_knee, 0.f, 2.f, "%.2f");
  ImGui::SliderFloat("Bloom strength", &o.bloom_strength, 0.f, 1.f, "%.3f");
  ImGui::SliderFloat("Bloom radius", &o.bloom_radius, .5f, 3.f, "%.2f");
  ImGui::SliderFloat("Emissive gain (HDR)", &o.emissive_gain, 1.f, 16.f, "%.1f");
  for (int i = 0; i < 4; ++i) {
    char label[48];
    std::snprintf(label, sizeof(label), "Sun cascade %d", i);
    if (i) ImGui::SameLine();
    ImGui::Checkbox(label, &o.sun_cascades[size_t(i)]);
  }
  ImGui::Checkbox("Shadow caching (off: redraw every frame)", &o.shadow_caching);
  ImGui::Checkbox("Far cascades on alternate frames while moving", &o.cascade_alternation);
  ImGui::Checkbox("Reuse the sun's map props across frames", &o.sun_batch_cache);
  ImGui::Checkbox("Static depth cells (cascades, AO prepass)", &o.depth_cells);
  ImGui::Checkbox("Skip casters a finer cascade covers", &o.cascade_caster_skip);
  ImGui::Checkbox("Far LOD meshes in the coarse cascades", &o.cascade_far_lod);
  ImGui::Checkbox("Map props from texture arrays (indirect)", &o.prop_arrays);
  ImGui::Checkbox("Car draw reduction (instanced parts, camera culling)", &o.car_instancing);
  ImGui::Checkbox("Instance pedestrians", &o.walker_instancing);
  ImGui::Checkbox("Worker encoders (AO prepass, car tiles, sun cascades, reflections)", &o.worker_encoders);
  ImGui::Checkbox("Headlight shadows", &o.headlight_shadows);
  ImGui::Checkbox("Map shadows", &options.map_shadows);
  ImGui::Checkbox("Vehicle shadow casters", &options.shadows);
  ImGui::Checkbox("Character shadow casters", &o.skinned_casters);
  ImGui::Checkbox("Garage fixture shadows", &o.fixture_shadows);
  ImGui::Checkbox("Street lamp lighting", &o.lamp_lighting);
  ImGui::Checkbox("Car lights (headlight beams, brake lights)", &o.car_lights);
  ImGui::Checkbox("Street lamp shadows", &o.lamp_shadows);
  ImGui::SliderFloat("Street lamp fade (s)", &o.lamp_fade, 0.f, 3.f, "%.2f");
  ImGui::Checkbox("Car lamp shadow tiles", &o.car_lamp_tiles);
  ImGui::Checkbox("Lamp shadow reference path (slow)", &o.lamp_shadow_reference);
  ImGui::Checkbox("Reflections", &o.reflections);
  ImGui::Checkbox("Sky", &o.sky);
  ImGui::SameLine();
  ImGui::Checkbox("Clouds", &o.clouds);
  ImGui::SameLine();
  ImGui::Checkbox("Fog", &o.fog);
  ImGui::Checkbox("MSAA", &o.msaa);
  ImGui::SameLine();
  ImGui::Checkbox("Anisotropic", &o.anisotropic);
  ImGui::Checkbox("Map props / foliage", &o.map_props);
  ImGui::SameLine();
  ImGui::Checkbox("Vehicles", &o.vehicles);
  ImGui::SameLine();
  ImGui::Checkbox("Characters", &o.characters);
  ImGui::Checkbox("Game OSD", &options.game_osd);
  ImGui::SameLine();
  ImGui::Checkbox("Sun flare", &options.sun_flare);
}

void draw_render_budgets(DebugOverlay::RenderOptions& options) {
  auto& o = render_debug();
  const auto budget_slider = [](const char* label, int& value, int fallback, int maximum) {
    int shown = value < 0 ? fallback : value;
    if (ImGui::SliderInt(label, &shown, 0, maximum)) value = shown;
  };
  budget_slider("Lit street lamps", o.lamp_budget, 40, 40);
  float distance = o.lamp_distance > 0.f ? o.lamp_distance : 500.f;
  if (ImGui::SliderFloat("Lamp distance (m)", &distance, 50.f, 2000.f, "%.0f"))
    o.lamp_distance = distance;
  budget_slider("Shadowed lamps", o.shadowed_lamps, 6, 6);
  budget_slider("Car lamp tiles", o.car_tiles, 16, 16);
  budget_slider("Headlight shadow tiles", o.headlight_tiles, 6, 6);
  // The combos show sizes; the overrides store the size (0 = from quality).
  const auto size_combo = [](const char* label, int& size, int base, const char* items) {
    int index = 0;
    for (int i = 1; i <= 4; ++i)
      if (size == base << (i - 1)) index = i;
    if (ImGui::Combo(label, &index, items)) size = index <= 0 ? 0 : base << (index - 1);
  };
  size_combo("Local shadow tile", o.local_shadow_tile, 128,
             "From Shadow quality\0" "128\0" "256\0" "512\0" "1024\0");
  size_combo("Sun cascade tile", o.sun_shadow_size, 512,
             "From Shadow quality\0" "512\0" "1024\0" "2048\0" "4096\0");
  ImGui::SliderFloat("Cascade radius scale", &o.cascade_scale, .25f, 4.f, "%.2fx");
  ImGui::SliderFloat("Shadow sun step (0: every frame)", &o.shadow_sun_step, 0.f, .5f, "%.3f deg");
  ImGui::SliderFloat("Shadow crossfade after a step (0: jump)", &o.shadow_crossfade, 0.f, 3.f, "%.2f s");
  ImGui::SliderFloat("AO resolution scale (2 = full res)", &o.ao_resolution_scale, .25f, 2.f, "%.2fx");
  ImGui::Checkbox("AO reference sampling (full-res depth)", &o.ao_reference);
  ImGui::Checkbox("Temporal AO (High)", &o.ao_temporal);
  ImGui::SliderInt("Reflection faces per frame (0 freezes)", &options.reflection_faces, 0, 6);
  ImGui::SliderFloat("Prop LOD bias", &o.lod_bias, .25f, 4.f, "%.2fx");
  ImGui::Checkbox("Force highest prop LOD", &o.force_highest_lod);
  ImGui::SliderFloat("Far size cull (px, beyond 40 m)", &o.far_cull_px, 0.f, 16.f, "%.1f");
  if (ImGui::Button("Reset debug overrides")) o = {};
}

void draw_render_views() {
  const auto& s = render_debug_stats();
  const float width = std::max(64.f, ImGui::GetContentRegionAvail().x);
  if (bgfx::isValid(s.fixture_atlas_texture) && s.fixture_atlas) {
    ImGui::Text("Fixture / lamp atlas (tile %u px; row 3 = car lamp tiles)", s.fixture_tile);
    ImGui::Image(s.fixture_atlas_texture, ImVec2(width, width * .75f));
  } else {
    ImGui::TextDisabled("Fixture / lamp atlas inactive.");
  }
  if (bgfx::isValid(s.sun_atlas_texture) && s.sun_cascades) {
    ImGui::Text("Sun cascade atlas (%u px)", s.sun_atlas_size);
    ImGui::Image(s.sun_atlas_texture, ImVec2(width * .5f, width * .5f));
  } else {
    ImGui::TextDisabled("Sun cascades inactive.");
  }
  if (bgfx::isValid(s.ao_texture) && s.ao) {
    ImGui::Text("AO buffer (%u x %u)", s.ao_width, s.ao_height);
    const float aspect = s.ao_width ? float(s.ao_height) / float(s.ao_width) : .5625f;
    ImGui::Image(s.ao_texture, ImVec2(width, width * aspect));
  } else {
    ImGui::TextDisabled("AO inactive.");
  }
}

void draw_render_options(DebugOverlay::RenderOptions& options, const char* reflection_status) {
  auto& enhanced = host_enhanced_graphics();
  const auto previous_enhanced = enhanced;
  ImGui::Checkbox("VSync", &options.vsync);
  ImGui::Checkbox("Anisotropic filtering (hardware max)", &enhanced.anisotropic_filtering);
  ImGui::Checkbox("Map sunlight", &enhanced.dynamic_lighting);
  ImGui::Checkbox("Local lights", &enhanced.local_lights);
  ImGui::Combo("Ambient occlusion",&enhanced.ao_method,"Off\0HBAO\0GTAO\0");
  ImGui::Combo("AO quality",&enhanced.ao_quality,"Low\0Medium\0High\0");
  ImGui::SliderInt("AO strength (%)",&enhanced.ao_strength,0,200);
  ImGui::SliderInt("Tyre smoke density (%)",&enhanced.tyre_smoke_density,0,400);
  ImGui::SliderInt("AO radius (cm)",&enhanced.ao_radius,25,300);
  ImGui::Combo("Shadow quality",&enhanced.shadow_quality,"Low\0Medium\0High\0");
  ImGui::Combo("Shadow smoothing",&enhanced.shadow_smoothing,"Sharp\0Soft\0Very soft\0");
  ImGui::Combo("Tonemap", &enhanced.tonemap, "None\0ACES\0Shoulder\0GT7\0");
  ImGui::SliderInt("Exposure (%)", &enhanced.exposure, 25, 400);
  ImGui::Combo("Sky quality", &enhanced.sky_quality, "Low\0High\0");
  ImGui::Checkbox("Auto exposure", &enhanced.auto_exposure);
  ImGui::Checkbox("Bloom", &enhanced.bloom);
  ImGui::SameLine();
  ImGui::SliderInt("Bloom intensity (%)", &enhanced.bloom_intensity, 0, 200);
  ImGui::Checkbox("Dynamic reflections", &enhanced.dynamic_reflections);
  ImGui::Text("Reflection capture: %s", reflection_status);
  ImGui::Checkbox("Volumetric clouds", &enhanced.volumetric_clouds);
  ImGui::Combo("Anti-aliasing", &enhanced.msaa, "Off\0MSAA 2x\0MSAA 4x\0MSAA 8x\0");
  if (ImGui::Button("Reset render options")) {
    options = {};
    enhanced = {};
  }
  if (enhanced != previous_enhanced) host_save_graphics_options();
}

void draw_render_flush_tree() {
  ImGui::BeginChild("flush-tree", ImVec2(0, 260));
  debug_menu::draw_stats_tree("render-flush", "CPU/Main thread/Render flush");
  debug_menu::draw_stats_tree("submission", "CPU/Submission thread");
  ImGui::EndChild();
}

// The whole report: session, every stat, physics clock and the renderer
// snapshot. Paste it in an issue to compare two builds or settings.
std::string full_report(const SectionMachine* sections) {
  std::string out = "OpenSLRR debug report\n";
  {
    const std::time_t now = std::time(nullptr);
    const auto local = local_time(now);
    char line[256];
    std::strftime(line, sizeof line, "%Y-%m-%d %H:%M:%S", &local);
    out += std::string("time ") + line + " | section " +
           (sections ? sections->actual_name() : std::string("(none)")) + "\n";
    const auto clock = part_physics_clock_stats();
    std::snprintf(line, sizeof line,
                  "physics clock: %u Hz, %s, %.0f steps/s, thread load %.0f %%, dropped %.2f, host wait %.0f %%\n",
                  clock.hz, clock.free_running ? "free-running" : "frame-locked", clock.steps_per_second,
                  clock.thread_load * 100, clock.dropped, clock.host_wait * 100);
    out += line;
  }
  out += "\n== Stats ==\n" + debug_menu::stats_report();
  out += "\n== Renderer ==\n" + render_timing_dump();
  return out;
}

void draw_render(uint16_t width, uint16_t height, DebugOverlay::RenderOptions& options,
                 Jvm* vm, const char* reflection_status) {
  ImGui::Text("%s | %u x %u", bgfx::getRendererName(bgfx::getRendererType()), width, height);
  // Each section has its own ID scope: some labels repeat across sections.
  const auto section = [](const char* title, ImGuiTreeNodeFlags flags, const auto& body) {
    if (!ImGui::CollapsingHeader(title, flags)) return;
    ImGui::PushID(title);
    body();
    ImGui::PopID();
  };
  section("Timings", ImGuiTreeNodeFlags_DefaultOpen, [&] { draw_render_timings(); });
  section("Passes (debug overrides)", 0, [&] { draw_render_passes(options); });
  section("Budgets and quality (debug overrides)", 0, [&] { draw_render_budgets(options); });
  section("Buffers", 0, [&] { draw_render_views(); });
  section("Session and host", 0, [&] { draw_render_session(vm); });
  section("Stats tree (render flush, submission thread)", 0,
          [&] { draw_render_flush_tree(); });
  section("Options (saved)", 0, [&] { draw_render_options(options, reflection_status); });
}

void draw_tuning(Jvm* vm) {
  if (vm) {
    ImGui::SeparatorText("Driving");
    float help = host_game_options().driving.steering_help * 100.f;
    if (ImGui::SliderFloat("Steering help", &help, 0.f, 100.f, "%.0f%%",
                           ImGuiSliderFlags_NoInput))
      host_game_options_set_steering_help(*vm, help / 100.f);
    ImGui::SetItemTooltip("Saved in Game Options. Slows keyboard steering at speed "
                          "and helps countersteer during a slide.");
    ImGui::SeparatorText("Session");
    ImGui::Text("Simulation time: %.2f s", vm->sim_time());
    float warp = vm->time_warp(-1.f);
    bool changed = ImGui::SliderFloat("Time scale", &warp, 0.f, 4.f, "%.2fx",
                                      ImGuiSliderFlags_NoInput);
    if (ImGui::Button("Normal speed")) { warp = 1.f; changed = true; }
    if (changed)
      vm->natives().invoke("java.lang.System", "timeWarp", "(F)F", nullptr,
                           {Value::make_float(warp)});
  }
  ImGui::SeparatorText("Tyre model");
  // The physics thread reads the tuning during a batch: edit a copy and
  // apply it between batches.
  auto tuning = physics::tire_tuning();
  bool changed = false;
  const auto slider = [&changed](const char* label, float& value, float minimum, float maximum) {
    changed |= ImGui::SliderFloat(label, &value, minimum, maximum, "%.2fx",
                                  ImGuiSliderFlags_NoInput);
  };
  slider("Lateral grip", tuning.lateral_grip, .25f, 2.f);
  slider("Longitudinal grip", tuning.longitudinal_grip, .25f, 2.f);
  slider("Lateral response", tuning.lateral_response, .25f, 2.f);
  slider("Load sensitivity", tuning.load_sensitivity, 0.f, 2.5f);
  if (ImGui::Button("Reset tyre settings")) {
    tuning = {};
    changed = true;
  }
  if (changed) {
    part_physics_join();
    physics::tire_tuning() = tuning;
  }
}

void draw_section(Jvm* vm, const SectionMachine* sections, bool& edit_fields) {
  if (!vm || !sections) {
    ImGui::TextUnformatted("No script VM attached.");
    return;
  }
  auto* section = sections->actual();
  ImGui::Text("Classes %d | VM heap %zu objects | Last GC freed %zu",
              vm->classes_loaded(), vm->heap_size(), vm->gc_last_freed());
  if (ImGui::Button("Request garbage collection") && vm->request_gc() >= 0)
    vm->request_gc();
  if (!vm->unbound_native().empty())
    ImGui::TextWrapped("Unbound native: %s", vm->unbound_native().c_str());
  if (!section) return;
  ImGui::Checkbox("Edit numeric section fields", &edit_fields);
  if (!ImGui::BeginTable("section-fields", 2, ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY)) return;
  ImGui::TableSetupColumn("Script field");
  ImGui::TableSetupColumn("Value");
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableHeadersRow();
  std::vector<std::string_view> names;
  for (const auto& [name, value] : section->fields)
    if (!name.empty() && name.front() != '_') names.push_back(name);
  std::sort(names.begin(), names.end());
  ImGuiListClipper clipper;
  clipper.Begin(static_cast<int>(names.size()));
  while (clipper.Step()) {
    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
      const auto name = names[row];
      auto& value = section->fields.at(std::string(name));
      ImGui::PushID(name.data());
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(name.data(), name.data() + name.size());
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-1.f);
      switch (value.tag) {
        case ValueTag::Float:
          if (edit_fields && !scene_transition_active()) {
            float edited = value.v.f;
            if (ImGui::DragFloat("##value", &edited, .05f, 0, 0, "%.4g", ImGuiSliderFlags_NoInput) &&
                std::isfinite(edited))
              value = Value::make_float(edited);
          } else ImGui::Text("%.6g", value.v.f);
          break;
        case ValueTag::Int:
          if (edit_fields && !scene_transition_active())
            ImGui::DragScalar("##value", ImGuiDataType_S32, &value.v.i, .2f,
                              nullptr, nullptr, nullptr, ImGuiSliderFlags_NoInput);
          else ImGui::Text("%d", value.v.i);
          break;
        case ValueTag::Obj:
          ImGui::TextUnformatted(value.v.o ? value.v.o->class_name.c_str() : "null");
          break;
        default: ImGui::TextUnformatted("-"); break;
      }
      ImGui::PopID();
    }
  }
  ImGui::EndTable();
}

void draw_osd_inspector() {
  ImGui::Text("Loading %s | Modal %s | Hover index %d",
              osd_loading_dialog() ? "yes" : "no", osd_has_modal() ? "yes" : "no",
              osd_hover_index());
  const auto& widgets = osd_widgets();
  std::vector<size_t> visible;
  for (size_t i = 0; i < widgets.size(); ++i)
    if (!widgets[i].hidden && !widgets[i].dead) visible.push_back(i);
  ImGui::Text("%zu visible widgets / %zu registered", visible.size(), widgets.size());
  if (!ImGui::BeginTable("osd-widgets", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) return;
  for (const char* name : {"Index", "Command", "Group / layer", "Label"})
    ImGui::TableSetupColumn(name);
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableHeadersRow();
  ImGuiListClipper clipper;
  clipper.Begin(static_cast<int>(visible.size()));
  while (clipper.Step()) {
    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
      const size_t i = visible[row];
      const auto& widget = widgets[i];
      ImGui::TableNextRow();
      ImGui::TableNextColumn(); ImGui::Text("%zu", i);
      ImGui::TableNextColumn(); ImGui::Text("%d%s", widget.cmd, widget.disabled ? " (off)" : "");
      ImGui::TableNextColumn(); ImGui::Text("%d / %d", widget.group, widget.layer);
      ImGui::TableNextColumn();
      const auto length = widget.tip.find_first_of("\r\n");
      ImGui::TextUnformatted(widget.tip.data(),
          widget.tip.data() + std::min(length, widget.tip.size()));
    }
  }
  ImGui::EndTable();
}

int vehicle_id(Object* vehicle) {
  const auto* node = gameref_get(vehicle);
  return node ? node->live_id : 0;
}

std::string vehicle_label(Object* vehicle) {
  const auto* node = gameref_get(vehicle);
  const std::string& name = node && !node->alias.empty() ? node->alias : vehicle->class_name;
  return name + " #" + std::to_string(vehicle_id(vehicle));
}

// Rolling telemetry history for the Vehicle tab (#380), one sample per frame.
struct TelemetryHistory {
  static constexpr int kSize = 600;
  float speed[kSize]{}, rpm[kSize]{}, yaw[kSize]{}, slip_angle[kSize]{}, rear_slip[kSize]{};
  int next = 0;
  void push(const PartPhysicsState& state) {
    speed[next] = static_cast<float>(state.speed_kph);
    rpm[next] = static_cast<float>(state.rpm);
    yaw[next] = static_cast<float>(state.yaw_rate * kDegrees);
    const auto& rl = state.tires[2];
    const auto& rr = state.tires[3];
    const double road = std::max(1.5, std::abs((rl.wheel_speed - rl.slip_speed +
                                                rr.wheel_speed - rr.slip_speed) * .5));
    slip_angle[next] = static_cast<float>(
        std::atan2((rl.lateral_speed + rr.lateral_speed) * .5, road) * kDegrees);
    rear_slip[next] = static_cast<float>((rl.slip_speed + rr.slip_speed) * .5);
    next = (next + 1) % kSize;
  }
};

void plot(const char* label, const float* values, int offset, const char* unit) {
  char overlay[64];
  std::snprintf(overlay, sizeof overlay, "%.1f %s",
                values[(offset + TelemetryHistory::kSize - 1) % TelemetryHistory::kSize], unit);
  ImGui::PlotLines(label, values, TelemetryHistory::kSize, offset, overlay, FLT_MAX, FLT_MAX,
                   ImVec2(0, 48));
}

void draw_vehicle(const PartPhysicsState& state) {
  static TelemetryHistory history;
  history.push(state);
  const auto clock = part_physics_clock_stats();
  ImGui::Text("Solver %u Hz | %s | %.0f steps/s | thread %.1f %%", clock.hz,
              clock.free_running ? "free-running" : "frame-locked", clock.steps_per_second,
              clock.thread_load * 100.);
  if (clock.dropped > 0 || clock.host_wait > .01)
    ImGui::TextColored(ImVec4(1, .55f, .2f, 1),
                       "Behind real time: frame waits %.0f %% | %.0f ms/s dropped",
                       clock.host_wait * 100., clock.dropped * 1e3);
  ImGui::Text("Throttle %.2f | Brake %.2f | Clutch %.2f", state.throttle, state.brake,
              state.clutch);
  ImGui::Text("%.1f km/h | %.0f rpm | Gear %d", state.speed_kph, state.rpm, state.gear);
  // Brakes and driving aids (#446): rotor temperature and caliper pressure.
  ImGui::Text("ABS %s | ASR %s | Reference %.1f km/h", state.abs_active ? "ACTIVE" : "-",
              state.asr_active ? "ACTIVE" : "-", state.reference_speed * 3.6);
  ImGui::Text("Brakes FL %.0f C %.0f%% | FR %.0f C %.0f%% | RL %.0f C %.0f%% | RR %.0f C %.0f%%",
              state.brake_temperature[0], state.brake_pressure[0] * 100.,
              state.brake_temperature[1], state.brake_pressure[1] * 100.,
              state.brake_temperature[2], state.brake_pressure[2] * 100.,
              state.brake_temperature[3], state.brake_pressure[3] * 100.);
  ImGui::Text("Physics %s | Mass %.0f kg | Yaw %.1f deg/s",
              state.active ? "active" : "inactive", state.mass, state.yaw_rate * kDegrees);
  ImGui::Text("Steering %.0f%% help | %+.1f deg requested | %+.1f deg applied | %+.1f deg assist",
              state.steering_help * 100., state.steering_request * kDegrees,
              state.steering_angle * kDegrees, state.steering_correction * kDegrees);
  ImGui::Text("Ticks %llu | Backlog %llu",
              static_cast<unsigned long long>(state.ticks),
              static_cast<unsigned long long>(state.backlog));
  plot("Speed", history.speed, history.next, "km/h");
  plot("RPM", history.rpm, history.next, "rpm");
  plot("Yaw rate", history.yaw, history.next, "deg/s");
  plot("Rear slip angle", history.slip_angle, history.next, "deg");
  plot("Rear wheelspin", history.rear_slip, history.next, "m/s");
  if (!ImGui::BeginTable("wheels", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg))
    return;
  for (const char* name : {"Wheel", "Load / steer", "Wheel speed", "Slip ratio / angle",
                           "Slip X / Y", "Force X / Y"})
    ImGui::TableSetupColumn(name);
  ImGui::TableHeadersRow();
  const char* names[] = {"FL", "FR", "RL", "RR"};
  for (size_t i = 0; i < state.tires.size(); ++i) {
    const auto& tire = state.tires[i];
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::Text("%s %s | drive %.2f", names[i], state.contact[i] ? "ground" : "air",
                tire.drive);
    ImGui::TableNextColumn();
    ImGui::Text("%.0f N / %+.1f deg", state.force[i], tire.steer * kDegrees);
    ImGui::TableNextColumn();
    ImGui::Text("%.2f m/s", tire.wheel_speed);
    ImGui::TableNextColumn();
    {
      const double road = tire.wheel_speed - tire.slip_speed;
      const double reference = std::max(1.5, std::abs(road));
      ImGui::Text("%+.2f / %+.1f deg", tire.slip_speed / reference,
                  std::atan2(tire.lateral_speed, reference) * kDegrees);
    }
    ImGui::TableNextColumn();
    ImGui::Text("%+.2f / %+.2f m/s", tire.slip_speed, tire.lateral_speed);
    ImGui::TableNextColumn();
    ImGui::Text("%+.0f / %+.0f N", tire.longitudinal_force, tire.lateral_force);
  }
  ImGui::EndTable();
}

// In-game telemetry overlay (#557): the driven car's state, compact, over
// the game. One sample per frame; the g values come from the body velocity in
// its own frame (longitudinal: its change; lateral: its change plus yaw rate
// times speed), smoothed over about 0.1 s.
struct OverlayTrace {
  static constexpr int kSize = 360;
  float speed[kSize]{}, rpm[kSize]{}, throttle[kSize]{}, brake[kSize]{}, clutch[kSize]{};
  int next = 0;
  double last_long = 0, last_lat = 0, g_long = 0, g_lat = 0;
  bool primed = false;
  void push(const PartPhysicsState& s, float dt) {
    speed[next] = static_cast<float>(s.speed_kph);
    rpm[next] = static_cast<float>(s.rpm);
    throttle[next] = static_cast<float>(s.throttle);
    brake[next] = static_cast<float>(s.brake);
    clutch[next] = static_cast<float>(s.clutch);
    next = (next + 1) % kSize;
    const double forward = -s.local_velocity[2], side = s.local_velocity[0];
    if (primed && dt > 1e-4f) {
      const double a_long = (forward - last_long) / dt;
      const double a_lat = (side - last_lat) / dt + s.yaw_rate * forward;
      const double k = std::min(1.0, dt / .1);
      g_long += (a_long / 9.81 - g_long) * k;
      g_lat += (a_lat / 9.81 - g_lat) * k;
    }
    last_long = forward;
    last_lat = side;
    primed = true;
  }
};

ImVec4 heat_colour(double celsius, double cold, double hot) {
  if (celsius < cold) return ImVec4(.45f, .65f, 1.f, 1.f);
  if (celsius < hot) return ImVec4(.45f, 1.f, .5f, 1.f);
  if (celsius < hot * 1.3) return ImVec4(1.f, .85f, .3f, 1.f);
  return ImVec4(1.f, .35f, .3f, 1.f);
}

void draw_input() {
  const auto& input = host_input();
  constexpr const char* kinds[] = {"none", "keyboard", "mouse", "pad", "wheel"};
  ImGui::Text("Steering %+.3f (%s, %s)", input.drive_steer,
              input.drive_steer_analog ? "analog" : "digital",
              kinds[static_cast<int>(input.drive_steer_kind) + 1]);
  ImGui::Text("Throttle %.3f | Brake %.3f | Clutch %.3f",
              input.drive_throttle, input.drive_brake, input.drive_clutch);
  ImGui::Text("Handbrake %.3f | Reverse %s | Shift %+.2f",
              input.drive_handbrake,
              input.drive_reverse ? "on" : "off", input.drive_shift);
}
}  // namespace

void DebugOverlay::set_context(Jvm& jvm, const SectionMachine& sections) {
  jvm_ = &jvm;
  sections_ = &sections;
}

void DebugOverlay::draw_vehicle_tab(std::span<Object* const> vehicles) {
  Object* player_chassis = nullptr;
  if (vehicles.empty() && jvm_) {
    const auto player = jvm_->get_static("java.game.GameLogic", "player");
    if (player.tag == ValueTag::Obj && player.v.o) {
      const auto field = player.v.o->fields.find("car");
      if (field != player.v.o->fields.end() && field->second.tag == ValueTag::Obj)
        player_chassis = part_debug_chassis(field->second.v.o);
    }
    if (player_chassis) vehicles = std::span<Object* const>(&player_chassis, 1);
  }
  auto selected = std::find_if(vehicles.begin(), vehicles.end(),
      [&](Object* object) { return vehicle_id(object) == selected_vehicle_; });
  if (selected == vehicles.end() && !vehicles.empty()) {
    selected = vehicles.begin();
    selected_vehicle_ = vehicle_id(*selected);
    freeze_vehicle_ = false;
  }
  if (selected != vehicles.end() &&
      ImGui::BeginCombo("Vehicle", vehicle_label(*selected).c_str())) {
    for (auto candidate = vehicles.begin(); candidate != vehicles.end(); ++candidate) {
      if (ImGui::Selectable(vehicle_label(*candidate).c_str(), candidate == selected)) {
        selected = candidate;
        selected_vehicle_ = vehicle_id(*selected);
        freeze_vehicle_ = false;
      }
    }
    ImGui::EndCombo();
  }
  ImGui::Checkbox("Freeze telemetry", &freeze_vehicle_);
  ImGui::SameLine();
  ImGui::Checkbox("In-game telemetry overlay", &telemetry_);
  if (!freeze_vehicle_)
    have_vehicle_ = selected != vehicles.end() && part_physics_state(*selected, vehicle_);
  if (have_vehicle_) draw_vehicle(vehicle_);
  else ImGui::TextUnformatted("No vehicle in this section.");
}

void DebugOverlay::draw_telemetry(uint16_t width, uint16_t height) {
  static OverlayTrace trace;
  static PartPhysicsState state;
  Object* car = part_controlled_chassis();
  if (!car || !part_physics_state(car, state) || !state.active) return;
  trace.push(state, ImGui::GetIO().DeltaTime);
  ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing;
  if (!open_) flags |= ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoTitleBar;
  ImGui::SetNextWindowPos(ImVec2(width - 330.f, 60.f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowBgAlpha(.55f);
  if (!ImGui::Begin("Telemetry", &telemetry_, flags)) {
    ImGui::End();
    return;
  }
  const char* gear = state.gear < 0 ? "R" : state.gear == 0 ? "N" : nullptr;
  if (gear) ImGui::Text("%5.1f km/h  %5.0f rpm  %s", state.speed_kph, state.rpm, gear);
  else ImGui::Text("%5.1f km/h  %5.0f rpm  %d", state.speed_kph, state.rpm, state.gear);
  const auto bar = [](const char* label, double value, ImVec4 colour) {
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, colour);
    char text[32];
    std::snprintf(text, sizeof text, "%s %3.0f%%", label, value * 100.);
    ImGui::ProgressBar(static_cast<float>(std::clamp(value, 0., 1.)), ImVec2(96, 0), text);
    ImGui::PopStyleColor();
  };
  bar("Thr", state.throttle, ImVec4(.3f, .85f, .35f, 1));
  ImGui::SameLine();
  bar("Brk", state.brake, ImVec4(.9f, .25f, .2f, 1));
  ImGui::SameLine();
  bar("Clu", state.clutch, ImVec4(.3f, .55f, 1, 1));
  ImGui::Text("Steer %+5.1f deg | Lat %+.2f g | Long %+.2f g",
              state.steering_angle * kDegrees, trace.g_lat, trace.g_long);
  ImGui::Text("Boost %.2f bar", state.boost);
  if (state.cooling_model) {
    ImGui::SameLine();
    ImGui::TextUnformatted("| Water");
    ImGui::SameLine(0, 4);
    ImGui::TextColored(heat_colour(state.coolant, 70, 100), "%.0f C", state.coolant);
  }
  if (state.abs_active || state.asr_active) {
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1, .7f, .2f, 1), "%s%s", state.abs_active ? " ABS" : "",
                       state.asr_active ? " ASR" : "");
  }
  // Friction circle: the combined g, 1.5 g at the rim.
  {
    const float r = 34.f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 c(at.x + r + 2, at.y + r + 2);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddCircle(c, r, IM_COL32(200, 200, 200, 120), 32);
    draw->AddCircle(c, r * 2 / 3, IM_COL32(200, 200, 200, 60), 32);
    draw->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), IM_COL32(200, 200, 200, 50));
    draw->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r), IM_COL32(200, 200, 200, 50));
    const float x = static_cast<float>(std::clamp(trace.g_lat / 1.5, -1., 1.)) * r;
    const float y = static_cast<float>(std::clamp(-trace.g_long / 1.5, -1., 1.)) * r;
    draw->AddCircleFilled(ImVec2(c.x + x, c.y + y), 4.f, IM_COL32(255, 210, 60, 255));
    ImGui::Dummy(ImVec2(2 * r + 4, 2 * r + 4));
  }
  ImGui::SameLine();
  // One cell per wheel, laid out as on the car: load, slip ratio and angle,
  // tread and brake temperatures.
  if (ImGui::BeginTable("telemetry-wheels", 2, ImGuiTableFlags_BordersInnerV)) {
    const char* names[] = {"FL", "FR", "RL", "RR"};
    for (size_t i = 0; i < 4; ++i) {
      if (i % 2 == 0) ImGui::TableNextRow();
      ImGui::TableNextColumn();
      const auto& tire = state.tires[i];
      const double road = std::max(1.5, std::abs(tire.wheel_speed - tire.slip_speed));
      ImGui::Text("%s %4.1f kN%s", names[i], state.force[i] / 1000.,
                  state.contact[i] ? "" : " air");
      ImGui::Text("SR %+.2f SA %+5.1f", tire.slip_speed / road,
                  std::atan2(tire.lateral_speed, road) * kDegrees);
      if (state.tyre_specified[i]) {
        ImGui::TextColored(heat_colour(state.tyre_surface[i], 60, 100), "T %3.0f", state.tyre_surface[i]);
        ImGui::SameLine();
      }
      if (state.brake_specified[i])
        ImGui::TextColored(heat_colour(state.brake_temperature[i], 150, 500), "B %3.0f",
                           state.brake_temperature[i]);
      else
        ImGui::NewLine();
    }
    ImGui::EndTable();
  }
  // Traces over the last six seconds.
  const ImVec2 size(300, 34);
  char label[32];
  std::snprintf(label, sizeof label, "%.0f km/h", state.speed_kph);
  ImGui::PlotLines("##speed", trace.speed, OverlayTrace::kSize, trace.next, label, 0, FLT_MAX, size);
  std::snprintf(label, sizeof label, "%.0f rpm", state.rpm);
  ImGui::PlotLines("##rpm", trace.rpm, OverlayTrace::kSize, trace.next, label, 0, FLT_MAX, size);
  // The three pedals over each other.
  const ImVec2 at = ImGui::GetCursorPos();
  const std::pair<const float*, ImVec4> pedals[] = {
      {trace.throttle, ImVec4(.3f, .85f, .35f, 1)},
      {trace.brake, ImVec4(.9f, .25f, .2f, 1)},
      {trace.clutch, ImVec4(.3f, .55f, 1, 1)}};
  for (size_t i = 0; i < 3; ++i) {
    ImGui::SetCursorPos(at);
    ImGui::PushStyleColor(ImGuiCol_PlotLines, pedals[i].second);
    if (i) ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
    ImGui::PushID(static_cast<int>(i));
    ImGui::PlotLines("##pedal", pedals[i].first, OverlayTrace::kSize, trace.next,
                     i ? nullptr : "pedals", 0, 1, size);
    ImGui::PopID();
    ImGui::PopStyleColor(i ? 2 : 1);
  }
  ImGui::End();
}

void DebugOverlay::render() {
  // F12 can close the window while the submission runs (#676): this reads
  // only what the collection's build left.
  if (!initialized_) {
    // bgfx programs, uniforms and the font atlas: submission side (#676).
    // The next collection builds the first frame.
    imguiCreate();
    ImGui::GetIO().IniFilename = nullptr;
    // bgfx's Dear ImGui build disables the Win32 clipboard, so Ctrl+C and
    // SetClipboardText only reached an in-process buffer (#243).
    auto& platform = ImGui::GetPlatformIO();
    platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) {
      host_clipboard_set_text(text ? text : "");
    };
    platform.Platform_GetClipboardTextFn = [](ImGuiContext*) -> const char* {
      static std::string text;
      text = host_clipboard_get_text();
      return text.c_str();
    };
    initialized_.store(true);  // after the context the window procedure uses
    return;
  }
  if (!built_) return;
  built_ = false;
  bgfx::setViewName(kDebugView, "OpenSLRR debug overlay");
  // The draw lists build() rendered, to bgfx.
  imguiEndFrame();
}

void DebugOverlay::build(int mouse_x, int mouse_y, uint16_t width, uint16_t height,
                         const std::function<std::vector<Object*>()>& vehicles) {
  built_ = false;
  if (!open_ && !telemetry_) return;
  if(!perf::enabled())perf::enable("");
  if (!initialized_) return;  // render creates ImGui first
  // NewFrame only: bgfx::getCaps is its one bgfx call.
  imguiBeginFrame(mouse_x, mouse_y, mouse_buttons_, 0, width, height, -1, kDebugView);
  built_ = true;
  // ImGui::Render here, on the game thread that also feeds ImGui its input
  // (#676): render() then only hands the draw lists to bgfx, and
  // imguiEndFrame's own ImGui::Render returns at once.
  struct RenderAtEnd {
    ~RenderAtEnd() { ImGui::Render(); }
  } render_at_end;
  if (telemetry_) draw_telemetry(width, height);
  if (!open_) return;
  const char* reflection_status = render_debug_stats().reflection_status;
  // The renderer numbers feed the report too: sample them on every frame
  // the menu is open, whichever tab shows.
  sample_render_timings();
  dump_context() = {&render_options_, width, height};
  ImGui::SetNextWindowSize(ImVec2(std::min(900.f, width * .9f),
                                 std::min(680.f, height * .8f)), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos(ImVec2(20, 100), ImGuiCond_FirstUseEver);
  if (ImGui::Begin("OpenSLRR Debug", &open_)) {
    ImGui::Text("Section: %s", sections_ ? sections_->actual_name().c_str() : "(none)");
    if (ImGui::BeginTabBar("debug-tabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
      const auto tab = [](const char* name, const auto& body) {
        if (!ImGui::BeginTabItem(name)) return;
        body();
        ImGui::EndTabItem();
      };
      tab("Overview", [&] {
        debug_menu::draw_overview([&] { return full_report(sections_); },
                                  [](const std::string& text) { return write_render_dump(text, "debug_report"); });
      });
      tab("CPU", [] { debug_menu::draw_stats_tree("cpu", "CPU"); });
      tab("Physics", [] { debug_menu::draw_stats_tree("physics", "Physics"); });
      tab("Traffic", [] { debug_menu::draw_stats_tree("traffic", "Traffic"); });
      tab("Scripts", [&] {
        if (jvm_)
          ImGui::Text("%d classes | heap %zu objects | last GC freed %zu", jvm_->classes_loaded(),
                      jvm_->heap_size(), jvm_->gc_last_freed());
        debug_menu::draw_stats_tree("scripts", "Scripts");
      });
      tab("World", [&] { draw_world(jvm_); });
      if (ImGui::BeginTabItem("Vehicle")) {
        const auto list = vehicles();
        draw_vehicle_tab(list);
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Tuning")) {
        draw_tuning(jvm_);
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Section")) {
        ImGui::PushID(sections_ ? sections_->actual() : nullptr);
        draw_section(jvm_, sections_, edit_fields_);
        ImGui::PopID();
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("OSD")) {
        draw_osd_inspector();
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Renderer")) {
        draw_render(width, height, render_options_, jvm_, reflection_status);
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Input")) {
        draw_input();
        ImGui::EndTabItem();
      }
      tab("All stats", [] { debug_menu::draw_stats_tree("all", ""); });
      ImGui::EndTabBar();
    }
  }
  ImGui::End();
}

bool DebugOverlay::captures_mouse() const {
  return mouse_buttons_ || (initialized_ && open_ && ImGui::GetIO().WantCaptureMouse);
}

#ifdef _WIN32
bool DebugOverlay::handle_message(HWND hwnd, UINT message, WPARAM key,
                                  LPARAM detail, bool game_dragging) {
  if (key == VK_F12) {
    if (message == WM_KEYDOWN && (shortcut_down_ || GetKeyState(VK_CONTROL) < 0)) {
      if (!(detail & (1L << 30))) open_ = !open_;
      shortcut_down_ = true;
      return true;
    }
    if (message == WM_KEYUP && shortcut_down_) {
      shortcut_down_ = false;
      return true;
    }
  }
  if (message == WM_KILLFOCUS) shortcut_down_ = false;
  if (message == WM_KILLFOCUS || message == WM_CANCELMODE || message == WM_CAPTURECHANGED) {
    if (initialized_ && mouse_buttons_) {
      for (int button = 0; button < 3; ++button)
        ImGui::GetIO().AddMouseButtonEvent(button, false);
    }
    mouse_buttons_ = 0;
    return false;
  }
  if (!initialized_ || game_dragging) return false;
  const bool capture = captures_mouse();
  if (message == WM_SETCURSOR && capture && LOWORD(detail) == HTCLIENT) {
    SetCursor(LoadCursorA(nullptr, IDC_ARROW));
    return true;
  }
  if (message == WM_MOUSEMOVE) return capture;
  if (message == WM_MOUSEWHEEL && capture) {
    ImGui::GetIO().AddMouseWheelEvent(0.f, GET_WHEEL_DELTA_WPARAM(key) / float(WHEEL_DELTA));
    return true;
  }
  int button;
  switch (message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: button = 0; break;
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: button = 1; break;
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: button = 2; break;
    default: return false;
  }
  const auto mask = static_cast<uint8_t>(1u << button);
  const bool down = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN ||
                    message == WM_MBUTTONDOWN;
  if (down ? !capture : !(mouse_buttons_ & mask)) return false;
  ImGui::GetIO().AddMousePosEvent(static_cast<short>(LOWORD(detail)),
                                 static_cast<short>(HIWORD(detail)));
  ImGui::GetIO().AddMouseButtonEvent(button, down);
  if (down) {
    if (!mouse_buttons_) SetCapture(hwnd);
    mouse_buttons_ |= mask;
  } else {
    mouse_buttons_ &= ~mask;
    if (!mouse_buttons_ && GetCapture() == hwnd) ReleaseCapture();
  }
  return true;
}

#else
bool DebugOverlay::handle_event(const SDL_Event& event, int x, int y, bool game_dragging) {
  if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
      event.key.scancode == SDL_SCANCODE_F12 &&
      (shortcut_down_ || (event.key.mod & SDL_KMOD_CTRL))) {
    shortcut_down_ = event.key.down;
    if (event.key.down && !event.key.repeat) open_ = !open_;
    return true;
  }
  if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
    if (initialized_ && mouse_buttons_)
      for (int i = 0; i < 3; ++i) ImGui::GetIO().AddMouseButtonEvent(i, false);
    shortcut_down_ = false;
    mouse_buttons_ = 0;
    return false;
  }
  if (!initialized_ || game_dragging) return false;
  if (event.type == SDL_EVENT_MOUSE_MOTION) return captures_mouse();
  if (event.type == SDL_EVENT_MOUSE_WHEEL && captures_mouse()) {
    ImGui::GetIO().AddMouseWheelEvent(event.wheel.x, event.wheel.y);
    return true;
  }
  if (event.type != SDL_EVENT_MOUSE_BUTTON_DOWN && event.type != SDL_EVENT_MOUSE_BUTTON_UP) return false;
  const int button = event.button.button == SDL_BUTTON_LEFT ? 0 :
                     event.button.button == SDL_BUTTON_RIGHT ? 1 :
                     event.button.button == SDL_BUTTON_MIDDLE ? 2 : -1;
  if (button < 0) return false;
  const auto mask = static_cast<uint8_t>(1u << button);
  if (event.button.down ? !captures_mouse() : !(mouse_buttons_ & mask)) return false;
  ImGui::GetIO().AddMousePosEvent(static_cast<float>(x), static_cast<float>(y));
  ImGui::GetIO().AddMouseButtonEvent(button, event.button.down);
  if (event.button.down) mouse_buttons_ |= mask;
  else mouse_buttons_ &= ~mask;
  return true;
}
#endif

void DebugOverlay::shutdown() {
  if (initialized_) imguiDestroy();
  initialized_ = open_ = shortcut_down_ = built_ = false;
  freeze_vehicle_ = have_vehicle_ = false;
  edit_fields_ = false;
  selected_vehicle_ = 0;
  sections_ = nullptr;
  jvm_ = nullptr;
  render_options_ = {};
  part_physics_join();
  physics::tire_tuning() = {};
  mouse_buttons_ = 0;
}

}  // namespace slrr
