#include "slrr/frame_profiler.hpp"
#include "slrr/debug_stats.hpp"
#include "slrr/thread_placement.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <vector>

namespace slrr::perf {
namespace {

constexpr const char *kZoneNames[] = {
    "scripts",  "physics",     "flush",     "collect", "shadows",
    "refl",     "world",       "osd",       "present", "traffic",
    "vehicles", "pedestrians", "collision", "gc",
    "collect_batches", "sun_shadows", "car_depth", "fixture_shadows",
    "lamp_select", "lamp_shadows", "ao", "world_list", "world_copy",
    "collect_instances", "collect_skins", "collect_previews", "residency",
    "worker_submit", "submit_wait", "interpolation", "sun_collect",
    "submission", "submission_wait"};
static_assert(std::size(kZoneNames) == static_cast<size_t>(Zone::Count));

constexpr const char *kGpuPassNames[] = {
    "map_shadows", "car_depth", "interior_sun", "world", "ao_prepass", "ao", "reflections",
    "lamp_tiles", "headlight_tiles", "previews", "osd", "other"};
static_assert(std::size(kGpuPassNames) == static_cast<size_t>(GpuPass::Count));

struct State {
  bool enabled = false;
  Snapshot last;
  std::FILE *csv = nullptr;
  int64_t window_start = 0;
  int64_t last_frame = 0;
  // Added by the host and submission threads (#676).
  std::array<std::atomic<int64_t>, static_cast<size_t>(Zone::Count)> frame_zones{};
  std::array<double, static_cast<size_t>(Zone::Count)> window_zones{};
  std::vector<double> frame_ms;
  // The render samples, set by the submission thread (#676).
  std::mutex render_mu;
  double render_thread = 0., gpu = 0., wait_render = 0.;
  double draws = 0., instances = 0., batch_instances = 0.;
  std::array<double, 5> kind_draws{};
  std::array<double, 6> pass_draws{};
  std::array<double, static_cast<size_t>(GpuPass::Count)> gpu_passes{};
  uint32_t render_samples = 0;
  uint32_t second = 0;
  int frames_per_window = 0;
  bool drive = false;
};

State &state() {
  static State s;
  return s;
}

double to_ms(int64_t ticks) { return static_cast<double>(ticks) * 1e-6; }

// The zones in the debug menu's tree (#632): where each one is nested.
constexpr const char *kZonePaths[] = {
    "CPU/Main thread/Scripts",
    "CPU/Main thread/Physics sync",
    "CPU/Main thread/Render flush",
    "CPU/Main thread/Render flush/Scene collection",
    "CPU/Submission thread/Shadows",
    "CPU/Submission thread/Reflections",
    "CPU/Submission thread/World submission",
    "CPU/Submission thread/OSD + debug submission",
    "CPU/Submission thread/Present wait",
    "CPU/Main thread/Traffic",
    "CPU/Threads/Physics thread (beside the host)",
    "CPU/Main thread/Physics sync/Pedestrians",
    "CPU/Main thread/Physics sync/Collision prepare",
    "CPU/Main thread/GC",
    "CPU/Main thread/Render flush/Scene collection/Instanced prop batches",
    "CPU/Submission thread/Shadows/Sun cascades",
    "CPU/Submission thread/Shadows/Vehicle depth",
    "CPU/Submission thread/Garage fixture shadows",
    "CPU/Main thread/Render flush/Street lamp selection",
    "CPU/Submission thread/Shadows/Lamp tiles",
    "CPU/Submission thread/Ambient occlusion",
    "CPU/Main thread/Render flush/Scene collection/Instanced prop batches/World list build",
    "CPU/Main thread/Render flush/Scene collection/World list copies",
    "CPU/Main thread/Render flush/Scene collection/Scene instances",
    "CPU/Main thread/Render flush/Scene collection/Scene instances/Walker palettes",
    "CPU/Main thread/Render flush/Scene collection/Viewport previews",
    "CPU/Submission thread/GPU residency",
    "CPU/Threads/Render workers (sum)",
    "CPU/Submission thread/Wait for render workers",
    "CPU/Main thread/Physics sync/Render poses",
    "CPU/Submission thread/Shadows/Sun cascades/Caster collection",
    "CPU/Submission thread",
    "CPU/Main thread/Render flush/Wait for submission"};
static_assert(std::size(kZonePaths) == static_cast<size_t>(Zone::Count));

dbg::Stat &zone_stat(Zone zone) {
  static const auto stats = [] {
    std::array<dbg::Stat *, static_cast<size_t>(Zone::Count)> out{};
    for (size_t i = 0; i < out.size(); ++i)
      out[i] = &dbg::stat(kZonePaths[i], dbg::Kind::Time);
    return out;
  }();
  return *stats[static_cast<size_t>(zone)];
}

} // namespace

const char *gpu_pass_name(GpuPass pass) {
  const auto index = static_cast<size_t>(pass);
  return index < std::size(kGpuPassNames) ? kGpuPassNames[index] : "other";
}

bool &worker_thread() {
  static thread_local bool worker = false;
  return worker;
}

int64_t now_ticks() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void enable(const std::string &csv_path) {
  auto &s = state();
  s.enabled = true;
  if (!csv_path.empty() && !s.csv) {
    s.csv = std::fopen(csv_path.c_str(), "w");
    if (s.csv) {
      std::fprintf(s.csv,
                   "second,frames,fps,frame_avg_ms,frame_p95_ms,frame_max_ms");
      for (const char *name : kZoneNames)
        std::fprintf(s.csv, ",%s_ms", name);
      std::fprintf(s.csv, ",render_thread_ms,gpu_ms,wait_render_ms,draws,"
                          "instances,batch_instances");
      for (const char *name : kGpuPassNames)
        std::fprintf(s.csv, ",gpu_%s_ms", name);
      for (const char *name : {"batched", "prop", "ped", "car", "other"})
        std::fprintf(s.csv, ",draws_%s", name);
      for (const char *name : {"world", "cascades", "ao", "reflections", "lamp_tiles", "other_pass"})
        std::fprintf(s.csv, ",draws_%s", name);
      std::fprintf(s.csv, ",phase\n");
      std::fflush(s.csv);
    } else {
      std::fprintf(stderr, "[perf] cannot open %s\n", csv_path.c_str());
    }
  }
}

bool enabled() { return state().enabled; }
Snapshot snapshot() { return state().last; }

Scope::Scope(Zone zone) {
  if (enabled() && !worker_thread())
    timer_.emplace(zone_stat(zone), &state().frame_zones[static_cast<size_t>(zone)]);
}

void FrameIntervals::begin() {
  last_ = now_ticks();
  dbg::begin_intervals(last_);
  for (auto& zone : state().frame_zones) zone.store(0, std::memory_order_relaxed);
}

void FrameIntervals::finish(dbg::FrameSource source) {
  if (!last_) return;  // Intro and setup, before the main loop starts.
  sample_thread(ThreadRole::Host);
  const int64_t now = now_ticks();
  const double ms = to_ms(now - last_);
  last_ = now;
  dbg::Timer::split(now);
  end_frame();
  dbg::end_frame(ms, source);
}

void restart(int frames_per_window) {
  auto &s = state();
  s.drive = false;
  s.frames_per_window = std::max(0, frames_per_window);
  s.last_frame = s.window_start = 0;
  for (auto& zone : s.frame_zones) zone.store(0, std::memory_order_relaxed);
  s.window_zones.fill(0.);
  s.frame_ms.clear();
  std::lock_guard lock(s.render_mu);
  s.render_thread = s.gpu = s.wait_render = 0.;
  s.draws = s.instances = s.batch_instances = 0.;
  s.kind_draws.fill(0.);
  s.pass_draws.fill(0.);
  s.gpu_passes.fill(0.);
  s.render_samples = 0;
  s.second = 0;
  s.last = {};
}

void begin_drive(int frames_per_window) {
  restart(frames_per_window);
  auto &s = state();
  s.drive = true;
  s.last_frame = s.window_start = now_ticks();
}

void add(Zone zone, int64_t ticks) {
  state().frame_zones[static_cast<size_t>(zone)].fetch_add(ticks, std::memory_order_relaxed);
  zone_stat(zone).add(to_ms(ticks));
}

void set_render_sample(const RenderSample &sample) {
  auto &s = state();
  if (!s.enabled)
    return;
  std::lock_guard lock(s.render_mu);
  s.render_thread += sample.render_thread_ms;
  s.gpu += sample.gpu_ms;
  s.wait_render += sample.wait_render_ms;
  s.draws += sample.draws;
  s.instances += sample.instances;
  s.batch_instances += sample.batch_instances;
  for (size_t i = 0; i < s.kind_draws.size(); ++i) s.kind_draws[i] += sample.kind_draws[i];
  for (size_t i = 0; i < s.pass_draws.size(); ++i) s.pass_draws[i] += sample.pass_draws[i];
  for (size_t i = 0; i < s.gpu_passes.size(); ++i)
    s.gpu_passes[i] += sample.gpu_pass_ms[i];
  ++s.render_samples;
}

void end_frame() {
  auto &s = state();
  if (!s.enabled)
    return;
  const int64_t now = now_ticks();
  if (!s.last_frame) {
    s.last_frame = s.window_start = now;
    for (auto& zone : s.frame_zones) zone.store(0, std::memory_order_relaxed);
    return;
  }
  s.frame_ms.push_back(to_ms(now - s.last_frame));
  s.last_frame = now;
  for (size_t i = 0; i < s.frame_zones.size(); ++i)
    s.window_zones[i] += to_ms(s.frame_zones[i].exchange(0, std::memory_order_relaxed));
  const double window = to_ms(now - s.window_start);
  if (s.frames_per_window > 0
          ? static_cast<int>(s.frame_ms.size()) < s.frames_per_window
          : window < 1000.)
    return;

  const size_t frames = s.frame_ms.size();
  double total = 0.;
  for (const double ms : s.frame_ms)
    total += ms;
  std::vector<double> sorted = s.frame_ms;
  std::sort(sorted.begin(), sorted.end());
  const double p95 = sorted[std::min(frames - 1, frames * 95 / 100)];
  const double worst = sorted.back();
  const double avg = total / static_cast<double>(frames);
  std::lock_guard render_lock(s.render_mu);
  const double samples =
      s.render_samples ? static_cast<double>(s.render_samples) : 1.;
  s.last.ready = true;
  s.last.frame_ms = avg;
  s.last.worst_ms = worst;
  for (size_t i = 0; i < s.window_zones.size(); ++i)
    s.last.zones[i] = s.window_zones[i] / double(frames);
  ++s.second;
  const char *phase = s.drive ? "drive" : "session";
  std::printf("[perf] t=%us fps=%.1f frame avg=%.2f p95=%.2f max=%.2f ms |",
              s.second, 1000. * static_cast<double>(frames) / window, avg, p95,
              worst);
  for (size_t i = 0; i < s.window_zones.size(); ++i)
    std::printf(" %s=%.2f", kZoneNames[i],
                s.window_zones[i] / static_cast<double>(frames));
  std::printf(" | render_thread=%.2f gpu=%.2f wait_render=%.2f ms draws=%.0f "
              "inst=%.0f batched=%.0f phase=%s\n",
              s.render_thread / samples, s.gpu / samples,
              s.wait_render / samples, s.draws / samples, s.instances / samples,
              s.batch_instances / samples, phase);
  std::fflush(stdout);
  if (s.csv) {
    std::fprintf(s.csv, "%u,%zu,%.2f,%.3f,%.3f,%.3f", s.second, frames,
                 1000. * static_cast<double>(frames) / window, avg, p95, worst);
    for (const double zone : s.window_zones)
      std::fprintf(s.csv, ",%.3f", zone / static_cast<double>(frames));
    std::fprintf(s.csv, ",%.3f,%.3f,%.3f,%.0f,%.0f,%.0f",
                 s.render_thread / samples, s.gpu / samples,
                 s.wait_render / samples, s.draws / samples,
                 s.instances / samples, s.batch_instances / samples);
    for (const double pass : s.gpu_passes)
      std::fprintf(s.csv, ",%.3f", pass / samples);
    for (const double kind : s.kind_draws)
      std::fprintf(s.csv, ",%.0f", kind / samples);
    for (const double pass : s.pass_draws)
      std::fprintf(s.csv, ",%.0f", pass / samples);
    std::fprintf(s.csv, ",%s\n", phase);
    std::fflush(s.csv);
  }
  s.frame_ms.clear();
  s.window_zones.fill(0.);
  s.render_thread = s.gpu = s.wait_render = 0.;
  s.draws = s.instances = s.batch_instances = 0.;
  s.kind_draws.fill(0.);
  s.pass_draws.fill(0.);
  s.gpu_passes.fill(0.);
  s.render_samples = 0;
  s.window_start = now;
}

} // namespace slrr::perf
