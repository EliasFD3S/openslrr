#include "slrr/boot.hpp"
#include "slrr/crash_dump.hpp"
#include "slrr/game_root.hpp"
#include "slrr/jvm.hpp"
#include "slrr/native_registry.hpp"
#include "slrr/render_backend.hpp"
#include "slrr/dyno_model.hpp"
#include "slrr/sl2_pacejka.hpp"
#include "slrr/natives_boot.hpp"
#include "slrr/gameref.hpp"
#include "slrr/part_runtime.hpp"
#include "slrr/vehicle_dynamics.hpp"
#include "slrr/weather.hpp"

#include <SDL3/SDL_filesystem.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {
bool bench_integer(const char* value, int32_t& result) {
  const auto end = value + std::strlen(value);
  const auto read = std::from_chars(value, end, result);
  return read.ec == std::errc{} && read.ptr == end;
}

void usage() {
  std::printf(
      "slrr_host — clean C++ host for Street Legal Racing Redline\n"
      "\n"
      "Usage:\n"
      "  slrr_host --probe [--root DIR]\n"
      "  slrr_host --probe-pacejka\n"
      "  slrr_host --version\n"
      "  slrr_host --probe-dyno\n"
      "  slrr_host --probe-gc [--root DIR]\n"
      "  slrr_host --game [--root DIR] [--window | --headless-frames N] [--no-wait] [--auto-new]\n"
      "           [--auto-cmd mainmenu|street|demo|N] [--seed N]\n"
      "           [--spawn-car cars/racers/Baiern.rpk:0x6]\n"
      "           [--vehicle-osd PATH]\n"
      "           [--perf-log CSV|-] [--debug-report FILE] [--bench-map TRACK] [--bench-drive SECONDS]\n"
      "           [--bench-map-at FRAME TRACK]...\n"
      "           [--bench-career SAVE_DIRECTORY] [--bench-realtime] [--bench-traffic 0..1]\n"
      "           [--bench-time HOUR] [--bench-shots DIR] [--bench-keys FILE]\n"
      "           [--bench-ui SECONDS [--bench-osd FRAME SECTION COMMAND]...]\n"
      "           [--weather clear|few|scattered|broken|overcast|mist|fog]\n"
      "           [--record-path FILE] [--replay-path FILE]\n"
      "           [--wind M/S[,HEADING]]\n"
      "           [--no-vsync] [--debug-overlay] [--physics-inline] [--physics-batch] [--physics-hz HZ]\n"
      "           [--physics-trace FILE]\n"
      "           [PlayerName]\n"
      "\n"
      "Default --game: FMV intros → Init(int) (Soft splash / menu).\n"
      "--auto-new skips to Garage (smoke). ESC skips boot intros.\n"
      "  --headless-frames N runs at most N game frames without a graphics device.\n"
      "No arguments: same as --game --window.\n"
      "Game data: data/game, or SLRR_GAME_ROOT / --root.\n"
      "Reference only: open-SL/repos (do not edit as product code).\n");
}

}  // namespace

int main(int argc, char** argv) {
  using namespace slrr;
  // Line-buffered stdout stalls a dialog on every log line. Keep a block
  // buffer; real failures still go to stderr.
  std::setvbuf(stdout, nullptr, _IOFBF, 1 << 16);
  crash_dump_install_from_env();

  bool want_probe = false;
  bool want_pacejka = false;
  bool want_dyno = false;
  bool want_game = false;
  bool want_gc = false;
  BootOptions opt;
  const char* root_arg = nullptr;
  int32_t headless_frames = 0;

  for (int i = 1; i < argc; ++i) {
    const char* a = argv[i];
    if (!a) continue;
    if (std::strcmp(a, "--version") == 0) {
      std::printf("OpenSLRR %s\n", boot_version());
      return 0;
    }
    if (std::strcmp(a, "--help") == 0 || std::strcmp(a, "-h") == 0) {
      usage();
      return 0;
    }
    if (std::strcmp(a, "--probe") == 0) {
      want_probe = true;
      continue;
    }
    if (std::strcmp(a, "--probe-pacejka") == 0) {
      want_pacejka = true;
      continue;
    }
    if (std::strcmp(a, "--probe-dyno") == 0) {
      want_dyno = true;
      continue;
    }
    if (std::strcmp(a, "--probe-gc") == 0) {
      want_gc = true;
      continue;
    }
    if (std::strcmp(a, "--game") == 0) {
      want_game = true;
      continue;
    }
    if (std::strcmp(a, "--headless-frames") == 0) {
      const auto* count = i + 1 < argc ? argv[++i] : "";
      const auto* end = count + std::strlen(count);
      const auto parsed = std::from_chars(count, end, headless_frames);
      if (parsed.ec != std::errc{} || parsed.ptr != end || headless_frames <= 0) {
        std::fprintf(stderr, "--headless-frames requires a positive integer\n");
        return 1;
      }
      continue;
    }
    if (std::strcmp(a, "--window") == 0) {
      opt.window = true;
      continue;
    }
    if (std::strcmp(a, "--no-wait") == 0) {
      opt.auto_new = true;
      opt.max_frames = 3;
      continue;
    }
    if (std::strcmp(a, "--auto-new") == 0) {
      opt.auto_new = true;
      continue;
    }
    if(std::strcmp(a,"--spawn-car")==0&&i+1<argc){
      opt.spawn_car=argv[++i];opt.auto_new=true;continue;
    }
    if (std::strcmp(a, "--vehicle-osd") == 0 && i + 1 < argc) {
      opt.vehicle_osd = argv[++i];
      continue;
    }
    if (std::strcmp(a, "--auto-cmd") == 0 && i + 1 < argc) {
      const char* c = argv[++i];
      if (std::strcmp(c, "mainmenu") == 0)
        opt.auto_cmd = 101;
      else if (std::strcmp(c, "street") == 0)
        opt.auto_cmd = 109;
      else if (std::strcmp(c, "escape") == 0)
        opt.auto_cmd = 119;
      else if (std::strcmp(c, "demo") == 0) {
        opt.auto_cmd = 101;  // to the main menu, then MainMenuDialog.CMD_DEMO
        opt.auto_demo = true;
      } else
        opt.auto_cmd = static_cast<int32_t>(std::atoi(c));
      continue;
    }
    if (std::strcmp(a, "--perf-log") == 0 && i + 1 < argc) {
      opt.perf_log = true;
      const char* path = argv[++i];
      if (std::strcmp(path, "-") != 0) opt.perf_log_path = path;
      continue;
    }
    if (std::strcmp(a, "--debug-report") == 0 && i + 1 < argc) {
      opt.debug_report_path = argv[++i];
      continue;
    }
    if (std::strcmp(a, "--no-vsync") == 0) {
      opt.vsync = false;
      continue;
    }
    if (std::strcmp(a, "--physics-hz") == 0 && i + 1 < argc) {
      // Vehicle solver rate (#380): 60-4000 Hz; 120 by default.
      slrr::physics::VehicleDynamics::set_frequency(
          static_cast<unsigned>(std::atoi(argv[++i])));
      continue;
    }
    if (std::strcmp(a, "--physics-batch") == 0) {
      // Frame-locked batches instead of the free-running thread (#380).
      opt.physics_batch = true;
      continue;
    }
    if (std::strcmp(a, "--physics-inline") == 0) {
      // Step physics on the host thread instead of the physics thread.
      part_physics_set_threaded(false);
      continue;
    }
    if (std::strcmp(a, "--debug-overlay") == 0) {
      opt.debug_overlay = true;
      continue;
    }
    if (std::strcmp(a, "--bench-time") == 0 && i + 1 < argc) {
      opt.bench_hour = static_cast<float>(std::atof(argv[++i]));
      continue;
    }
    if (std::strcmp(a, "--weather") == 0 && i + 1 < argc) {
      // Starting weather (#612), set at once.
      const std::string name = argv[++i];
      static constexpr const char* kNames[] = {"clear", "few", "scattered", "broken", "overcast",
                                               "mist", "fog"};
      bool known = false;
      for (int p = 0; p < int(std::size(kNames)); ++p)
        if (name == kNames[p]) {
          weather_set_preset(WeatherPreset(p), 0.f);
          known = true;
        }
      if (!known) std::fprintf(stderr, "Unknown --weather %s\n", name.c_str());
      continue;
    }
    if (std::strcmp(a, "--bench-keys") == 0 && i + 1 < argc) {
      opt.bench_keys = argv[++i];
      continue;
    }
    if (std::strcmp(a, "--bench-shots") == 0 && i + 1 < argc) {
      opt.bench_shots = argv[++i];
      continue;
    }
    if (std::strcmp(a, "--seed") == 0 && i + 1 < argc) {
      opt.random_seed = std::atoll(argv[++i]);
      continue;
    }
    if (std::strcmp(a, "--record-path") == 0 || std::strcmp(a, "--replay-path") == 0) {
      if (i + 1 == argc || !*argv[i + 1]) {
        std::fprintf(stderr, "%s requires a file name\n", a);
        return 1;
      }
      auto& path = std::strcmp(a, "--record-path") == 0 ? opt.record_path : opt.replay_path;
      path = argv[++i];
      continue;
    }
    if(std::strcmp(a,"--bench-realtime")==0){opt.bench_realtime=true;continue;}
    if(std::strcmp(a,"--bench-crash")==0&&i+1<argc){opt.bench_crash=argv[++i];continue;}
    if(std::strcmp(a,"--crash-kph")==0&&i+1<argc){opt.bench_crash_kph=static_cast<float>(std::atof(argv[++i]));continue;}
    if(std::strcmp(a,"--crash-aside")==0&&i+1<argc){opt.bench_crash_aside=static_cast<float>(std::atof(argv[++i]));continue;}
    if(std::strcmp(a,"--crash-car")==0&&i+1<argc){opt.bench_crash_car=argv[++i];continue;}
    if(std::strcmp(a,"--crash-at")==0&&i+1<argc){opt.bench_crash_at=argv[++i];continue;}
    if(std::strcmp(a,"--bench-shot-every")==0&&i+1<argc){opt.bench_shot_every=static_cast<float>(std::max(0.05,std::atof(argv[++i])));continue;}
    if (std::strcmp(a, "--physics-trace") == 0 && i + 1 < argc) {
      opt.physics_trace = argv[++i];
      continue;
    }
    if (std::strcmp(a, "--bench-traffic") == 0 && i + 1 < argc) {
      opt.bench_traffic = std::clamp(static_cast<float>(std::atof(argv[++i])), 0.f, 1.f);
      continue;
    }
    if(std::strcmp(a,"--bench-career")==0&&i+1<argc){opt.bench_career=argv[++i];opt.auto_new=true;continue;}
    if (std::strcmp(a, "--bench-map") == 0 && i + 1 < argc) {
      opt.bench_map = argv[++i];
      continue;
    }
    if (std::strcmp(a, "--bench-map-at") == 0) {
      slrr::BootOptions::BenchMapChange event{};
      if (i + 2 >= argc || !bench_integer(argv[i + 1], event.frame) || event.frame < 0 ||
          (!opt.bench_map_changes.empty() && event.frame <= opt.bench_map_changes.back().frame) ||
          !*argv[i + 2]) {
        std::fprintf(stderr, "--bench-map-at requires increasing FRAME TRACK events\n");
        return 1;
      }
      event.map = argv[i + 2];
      opt.bench_map_changes.push_back(event);
      i += 2;
      continue;
    }
    if (std::strcmp(a, "--bench-drive") == 0 && i + 1 < argc) {
      opt.bench_drive_seconds = static_cast<float>(std::atof(argv[++i]));
      continue;
    }
    if (std::strcmp(a, "--bench-ui") == 0 && i + 1 < argc) {
      const char* value = argv[++i];
      char* end = nullptr;
      opt.bench_ui_seconds = std::strtof(value, &end);
      if (*end || !std::isfinite(opt.bench_ui_seconds) || opt.bench_ui_seconds <= 0.f) {
        std::fprintf(stderr, "--bench-ui requires a positive duration\n");
        return 1;
      }
      continue;
    }
    if (std::strcmp(a, "--bench-osd") == 0 && i + 3 < argc) {
      slrr::BootOptions::BenchOsdCommand event{};
      event.section = argv[i + 2];
      if (!bench_integer(argv[i + 1], event.frame) || event.frame < 0 ||
          (!opt.bench_osd.empty() && event.frame < opt.bench_osd.back().frame) ||
          event.section.empty() || !bench_integer(argv[i + 3], event.command)) {
        std::fprintf(stderr, "--bench-osd requires ordered FRAME SECTION COMMAND events\n");
        return 1;
      }
      opt.bench_osd.push_back(event);
      i += 3;
      continue;
    }
    if (std::strcmp(a, "--wind") == 0 && i + 1 < argc) {
      char* rest = nullptr;
      opt.wind_speed = std::strtof(argv[++i], &rest);
      if (!(opt.wind_speed >= 0)) opt.wind_speed = 0;
      if (rest && *rest == ',') opt.wind_heading = std::strtof(rest + 1, nullptr);
      continue;
    }
    if (std::strcmp(a, "--root") == 0 && i + 1 < argc) {
      root_arg = argv[++i];
      continue;
    }
    if (a[0] != '-') {
      opt.player_name = a;
      continue;
    }
    std::fprintf(stderr, "unknown arg: %s\n", a);
    usage();
    return 1;
  }

  // No arguments (a double-click in Explorer or a plain shortcut): start the
  // game, as `--game --window` would.
  if (argc <= 1) {
    want_game = true;
    opt.window = true;
  }

  if (headless_frames) {
    if (!want_game || opt.window || opt.max_frames || want_gc) {
      std::fprintf(stderr, "Use --headless-frames with --game, without --window, --no-wait or --probe-gc\n");
      return 1;
    }
    opt.render = RenderBackendKind::Null;
    opt.max_frames = headless_frames;
  }

  if (!want_probe && !want_game && !want_pacejka && !want_dyno && !want_gc) {
    usage();
    return 1;
  }

  if (want_pacejka) {
    char msg[256];
    const bool ok = sl2_pacejka_self_check(msg, sizeof(msg));
    std::printf("[phys] %s\n", msg);
    if (!ok) return 3;
    if (!want_probe && !want_game && !want_dyno) return 0;
  }

  if (want_dyno) {
    char msg[256];
    const bool ok = dyno_self_check(msg, sizeof(msg));
    std::printf("[phys] %s\n", msg);
    if (!ok) return 3;
    if (!want_probe && !want_game) return 0;
  }

  if (const char* env = std::getenv("SLRR_GAME_ROOT")) {
    if (!root_arg) root_arg = env;
  }

  // Keep the launcher directory for symlinks. SDL also locates the actual
  // executable when the shell passes only a command name through PATH.
  opt.game_root = find_game_root(root_arg, argc > 0 ? argv[0] : nullptr, SDL_GetBasePath());
  if (opt.game_root.empty()) {
    std::fprintf(stderr,
                 "FAIL: game root not found (need system/Scripts/lang/System.class)\n"
                 "  try: --root data/game   or set SLRR_GAME_ROOT\n");
    return 1;
  }
  std::printf("[host] game_root=%s\n", opt.game_root.c_str());

  NativeRegistry natives;
  Jvm jvm(&natives);
  if (want_gc) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    jvm.set_game_root(opt.game_root);
    if (!jvm.bootstrap_classpath()) return 3;
    // Isolated, headless diagnostic. Never starts Init, a game or a renderer.
    Object* host_root = nullptr;
    jvm.add_gc_roots([&](const GcRootVisitor& visit) { visit(host_root); });
    jvm.collect_garbage();
    const size_t baseline = jvm.heap_size();
    Object* a = jvm.new_object("java.lang.Object");
    Object* b = jvm.new_object("java.lang.Object");
    a->fields["peer"] = Value::make_obj(b);
    b->fields["peer"] = Value::make_obj(a);
    host_root = a;
    jvm.collect_garbage();
    if (jvm.heap_size() != baseline + 2) return 11;
    a->gc_disabled = true;
    host_root = nullptr;
    jvm.collect_garbage();
    if (jvm.heap_size() != baseline + 2) return 12;
    a->gc_disabled = false;
    jvm.collect_garbage();
    if (jvm.heap_size() != baseline) return 13;
    Object* array = jvm.new_object("java.lang.Object");
    array->is_array = true;
    array->slots.push_back(Value::make_obj(jvm.new_string("gc retained string")));
    jvm.set_static("java.lang.Object", "_gcProbe", Value::make_obj(array));
    jvm.collect_garbage();
    if (jvm.heap_size() != baseline + 2) return 14;
    jvm.set_static("java.lang.Object", "_gcProbe", Value::make_obj(nullptr));
    jvm.collect_garbage();
    if (jvm.heap_size() != baseline) return 15;
    Object* resurrect = jvm.new_object("java.lang.Object");
    int finalized = 0;
    bool deferred = false;
    bool can_resurrect = true;
    natives.register_method("java.lang.Object", "finalize", "()V",
        [&](Object* o, const std::vector<Value>&) {
          if (can_resurrect && o == resurrect) {
            ++finalized;
            jvm.set_static("java.lang.Object", "_gcProbe", Value::make_obj(o));
            jvm.new_string("allocated by finalizer");
            deferred = jvm.collect_garbage() == -1;
          }
          return Value::make_void();
        });
    jvm.collect_garbage();
    if (finalized != 1 || !deferred || !resurrect->gc_finalized) return 16;
    jvm.set_static("java.lang.Object", "_gcProbe", Value::make_obj(nullptr));
    jvm.collect_garbage();
    if (finalized != 1 || jvm.heap_size() != baseline) return 17;
    can_resurrect = false;
    for (int i = 0; i < 20000; ++i) jvm.new_string("temporary");
    jvm.gc_safe_point();
    if (jvm.heap_size() != baseline) return 18;
    register_gc_natives(jvm);
    Object* pinned = jvm.new_object("java.lang.Object");
    natives.invoke("java.lang.Object", "disableGC", "()V", pinned, {});
    natives.invoke("java.lang.Object", "disableGC", "()V", pinned, {});
    if (!pinned->gc_disabled) return 19;
    const auto code = natives.invoke("java.lang.Object", "hashCode", "()I", pinned, {});
    if (code.tag != ValueTag::Int || !code.v.i) return 20;
    natives.invoke("java.lang.Object", "enableGC", "()V", pinned, {});
    if (pinned->gc_disabled) return 21; // Idempotent flags, not nested counters.
    // Object has a finalizer here: a finalized object is freed by the next
    // collection (#740).
    jvm.collect_garbage();
    if (jvm.heap_size() != baseline + 1 || !pinned->gc_finalized) return 22;
    jvm.collect_garbage();
    if (jvm.heap_size() != baseline) return 22;
    Object* native_root = jvm.new_object("java.lang.Object");
    native_root->fields["payload"] = Value::make_obj(jvm.new_string("native-owned"));
    gameref_upsert(native_root);
    jvm.add_gc_roots(gameref_visit_gc_roots);
    jvm.collect_garbage();
    if (jvm.heap_size() != baseline + 2) return 23;
    gameref_remove(native_root);
    jvm.collect_garbage();
    jvm.collect_garbage();
    if (jvm.heap_size() != baseline) return 24;
    for (int i = 0; i < 16; ++i) jvm.new_string("requested cycle");
    Value pending = jvm.invoke("java.lang.System", "gc", "()I", {}, true);
    if (pending.tag != ValueTag::Int) return 25;
    if (pending.v.i >= 0) pending = jvm.invoke("java.lang.System", "gc", "()I", {}, true);
    if (pending.v.i != -1) return 26;
    jvm.gc_safe_point();
    const Value finished = jvm.invoke("java.lang.System", "gc", "()I", {}, true);
    if (finished.tag != ValueTag::Int || finished.v.i < 16) return 27;
    std::printf("[gc] probe: roots, cycles, arrays, pinning, resurrection, deferred collection and allocation pressure OK\n");
    return 0;
  }

  if (want_probe && !want_game) return boot_probe(jvm, opt);

  auto render = create_render_backend(opt.render);
  return boot_game(jvm, *render, opt);
}
