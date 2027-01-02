#include "slrr/game_path.hpp"
#include <cstdlib>
#include <thread>
#include "slrr/host_clock.hpp"
#include "slrr/camera_director.hpp"
#include "slrr/boot.hpp"
#include "slrr/drive_path.hpp"
#include "slrr/frame_profiler.hpp"
#include "slrr/debug_stats.hpp"

#include "slrr/gameref.hpp"
#include "slrr/host_cursor.hpp"
#include "slrr/host_input.hpp"
#include "slrr/host_sfx.hpp"
#include "slrr/host_music.hpp"
#include "slrr/host_game_options.hpp"
#include "slrr/script_threads.hpp"
#include "slrr/mainloop.hpp"
#include "slrr/natives_boot.hpp"
#include "slrr/object.hpp"
#include "slrr/part_runtime.hpp"
#include "slrr/osd_registry.hpp"
#include "slrr/rpk_index.hpp"
#include "slrr/slrr_font.hpp"
#include "slrr/scx_mesh.hpp"
#include "slrr/scene_instances.hpp"
#include "slrr/scene_presentation.hpp"
#include "slrr/scene_sun.hpp"
#include "slrr/script_events.hpp"
#include "slrr/section_machine.hpp"
#include "slrr/video_fmv.hpp"
#include "slrr_version.h"

#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <memory>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

namespace slrr {

const char* boot_version() { return SLRR_VERSION; }

bool start_init(Jvm& jvm);

namespace {

Object* object_field(Object* owner, const char* name) {
  if (!owner) return nullptr;
  const auto it = owner->fields.find(name);
  return it != owner->fields.end() && it->second.tag == ValueTag::Obj ? it->second.v.o : nullptr;
}

int run_tree_smokes(Jvm& jvm, SectionMachine& sections) {
  if (!jvm.load_class("java.lang.System")) return 4;
  if (!jvm.load_class("java.lang.Object")) return 4;
  if (!jvm.load_class("java.lang.Integer")) return 4;

  const Value bn =
      jvm.invoke("java.lang.System", "buildNumber", "()I", {}, true);
  if (bn.tag != ValueTag::Int || bn.v.i != 606) {
    std::fprintf(stderr, "[boot] FAIL buildNumber\n");
    return 5;
  }

  Object* a = jvm.new_object("java.lang.Object");
  Object* b = jvm.new_object("java.lang.Object");
  Value eq_self = jvm.invoke(
      "java.lang.Object", "equals", "(Ljava.lang.Object;)I",
      {Value::make_obj(a), Value::make_obj(a)}, false);
  Value eq_other = jvm.invoke(
      "java.lang.Object", "equals", "(Ljava.lang.Object;)I",
      {Value::make_obj(a), Value::make_obj(b)}, false);
  Value eq_null = jvm.invoke(
      "java.lang.Object", "equals", "(Ljava.lang.Object;)I",
      {Value::make_obj(a), Value::make_obj(nullptr)}, false);

  const bool eq_ok = eq_self.tag == ValueTag::Int && eq_self.v.i == 1 &&
                     eq_other.tag == ValueTag::Int && eq_other.v.i == 0 &&
                     eq_null.tag == ValueTag::Int && eq_null.v.i == 0;
  std::printf("[boot] Object.equals self=%d other=%d null=%d %s\n",
              eq_self.tag == ValueTag::Int ? eq_self.v.i : -1,
              eq_other.tag == ValueTag::Int ? eq_other.v.i : -1,
              eq_null.tag == ValueTag::Int ? eq_null.v.i : -1,
              eq_ok ? "ok=1" : "ok=0");
  if (!eq_ok) return 6;

  Object* iv = jvm.new_object("java.lang.Integer");
  iv->fields["number"] = Value::make_int(42);
  Value ivv = jvm.invoke("java.lang.Integer", "intValue", "()I",
                         {Value::make_obj(iv)}, false);
  const bool iv_ok = ivv.tag == ValueTag::Int && ivv.v.i == 42;
  std::printf("[boot] Integer.intValue %d %s\n",
              ivv.tag == ValueTag::Int ? ivv.v.i : -1, iv_ok ? "ok=1" : "ok=0");
  if (!iv_ok) return 7;

  if (!jvm.load_class("java.game.SplashScreen")) return 4;
  if (!jvm.load_class("java.game.MainMenu")) return 4;
  if (!jvm.load_class("java.game.GameLogic")) return 4;
  if (!jvm.load_class("java.util.resource.ResourceRef")) return 4;

  // OptionsDialog/MainMenuDialog ctor needs GameLogic.player.controller.
  sections.seed_player("Player");

  // Splash.enter TREE via SectionMachine — ctor runs GameType.createNativeInstance.
  Object* pic = jvm.new_object("java.util.resource.ResourceRef");
  pic->fields["id"] = Value::make_int(0x0005);
  Object* splash = jvm.new_object("java.game.SplashScreen");
  jvm.invoke("java.game.SplashScreen", "<init>",
             "(Ljava.util.resource.ResourceRef;)V",
             {Value::make_obj(splash), Value::make_obj(pic)}, false);
  sections.change_active_section(splash);
  const bool enter_ok =
      sections.actual() == splash && splash->fields.count("osd");
  std::printf("[boot] SplashScreen.enter TREE osd=%d %s\n",
              splash->fields.count("osd") ? 1 : 0, enter_ok ? "ok=1" : "ok=0");
  if (!enter_ok) return 8;

  // osdCommand → MainMenu: Splash.exit TREE + MainMenu.enter TREE (mmd.show TREE).
  jvm.invoke("java.game.SplashScreen", "osdCommand", "(I)V",
             {Value::make_obj(splash), Value::make_int(35)}, false);
  Object* actual = jvm.get_static("java.game.GameLogic", "actualState").v.o;
  Object* mmd = nullptr;
  if (actual) {
    auto mit = actual->fields.find("mmd");
    if (mit != actual->fields.end() && mit->second.tag == ValueTag::Obj)
      mmd = mit->second.v.o;
  }
  const int32_t n_widgets = osd_widget_count();
  const bool menu_ok =
      actual && actual->class_name.find("MainMenu") != std::string::npos && mmd &&
      mmd->fields.count("osd") && n_widgets > 0;
  std::printf("[boot] Splash→MainMenu mmd=%d osd=%d widgets=%d texts=%zu "
              "section=%s %s\n",
              mmd ? 1 : 0, mmd && mmd->fields.count("osd") ? 1 : 0, n_widgets,
              slrr_osd_texts().size(),
              actual ? actual->class_name.c_str() : "(null)",
              menu_ok ? "ok=1" : "ok=0");
  std::fflush(stdout);
  if (!menu_ok) return 9;

  std::printf("[boot] MainMenu.enter ok=1\n");
  if (!start_init(jvm)) return 4;
  std::printf("[boot] probe ok classes=%d buildNumber=%d tree=1\n",
              jvm.classes_loaded(), bn.v.i);
  std::fflush(stdout);
  return 0;
}

}  // namespace

// Stock entry: Init(int) → Sound, Frontend, controllers, GameLogic.
// The first native with no host binding aborts this chain.
bool start_init(Jvm& jvm) {
  if (!jvm.load_class("java.game.Init")) {
    std::fprintf(stderr, "[boot] Init class missing. Check sl/Scripts and the matching patch in %s\n",
                 jvm.game_root().c_str());
    return false;
  }
  Object* init = jvm.new_object("java.game.Init");
  jvm.clear_unbound();
  jvm.set_halt_on_unbound(true);
  bool aborted = false;
  try {
    jvm.invoke("java.game.Init", "<init>", "(I)V",
               {Value::make_obj(init), Value::make_int(0)}, false);
  } catch (const std::exception& e) {
    aborted = true;
    std::fprintf(stderr, "[boot] Init aborted: %s\n", e.what());
  }
  jvm.set_halt_on_unbound(false);
  if (!jvm.unbound_native().empty())
    std::printf("[boot] Init stopped: unbound %s\n",
                jvm.unbound_native().c_str());
  else if (!aborted)
    std::printf("[boot] Init.<init> returned\n");
  {
    Value av = jvm.get_static("java.game.GameLogic", "actualState");
    const char* name = "(none)";
    if (av.tag == ValueTag::Obj && av.v.o) name = av.v.o->class_name.c_str();
    std::printf("[boot] Init actualState=%s\n", name);
    std::fflush(stdout);
    // Keep an already established script section usable for mods with a
    // missing optional binding. A failed constructor with no section would
    // leave the player in an empty window with no way forward.
    return (!aborted && jvm.unbound_native().empty()) || (av.tag == ValueTag::Obj && av.v.o);
  }
}

int boot_probe(Jvm& jvm, const BootOptions& opt) {
  jvm.set_game_root(opt.game_root);
  slrr_font_set_game_root(opt.game_root);
  render_set_glass_crack_texture((std::filesystem::path(opt.game_root) / "parts" / "textures" / "glass_crack.png").string());
  video_fmv_set_game_root(opt.game_root);
  if (!jvm.bootstrap_classpath()) return 2;

  RpkIndex rpk;
  rpk.set_root(opt.game_root);
  SectionMachine sections(&jvm);
  register_boot_natives(jvm, rpk, sections);

  const int32_t opened = rpk.open_all();
  const RpkPack* fe_pack = rpk.pack_by_path("frontend.rpk");
  const RpkPack* garage_pack = rpk.pack_by_path("misc\\garage.rpk");
  const RpkPack* mwm_pack = rpk.pack_by_path("MW_Mod.rpk");
  const int32_t fe = fe_pack ? fe_pack->pack_id : 0;
  std::printf("[boot] rpk open_all=%d packs=%d entries=%d frontend=%d "
              "garage=%d MW_Mod=%d\n",
              opened, rpk.pack_count(), rpk.total_entries(), fe,
              garage_pack ? garage_pack->pack_id : 0,
              mwm_pack ? mwm_pack->pack_id : 0);

  // ResourceRef.resolve smoke: frontend local 0x011D (street button).
  Object* rr = jvm.new_object("java.util.resource.ResourceRef");
  rr->fields["id"] = Value::make_int(
      static_cast<int32_t>(RpkIndex::make_full_id(fe, 0x011D)));
  jvm.invoke("java.util.resource.ResourceRef", "load", "()V",
             {Value::make_obj(rr)}, false);
  const int loaded =
      (rr->fields.count("loaded") && rr->fields["loaded"].tag == ValueTag::Int)
          ? rr->fields["loaded"].v.i
          : 0;
  std::string tex;
  if (rr->fields.count("texture") && rr->fields["texture"].tag == ValueTag::Obj &&
      rr->fields["texture"].v.o)
    tex = rr->fields["texture"].v.o->str;
  std::printf("[boot] ResourceRef frontend:0x011D loaded=%d alias=%s tex=%s\n",
              loaded, rr->str.c_str(), tex.c_str());

  const ScxMeshInfo scx =
      parse_scx_file(opt.game_root + "/misc/garage/g1/garazs_01.scx");
  std::printf("[boot] SCX garazs_01 v=%u groups=%d verts=%d tris=%d ok=%d %s\n",
              scx.version, scx.groups, scx.vertices, scx.triangles,
              scx.ok ? 1 : 0, scx.error.c_str());

  return run_tree_smokes(jvm, sections);
}

int boot_game(Jvm& jvm, IRenderBackend& render, const BootOptions& opt) {
  const bool headless = opt.render == RenderBackendKind::Null && opt.max_frames > 0;
  jvm.set_game_root(opt.game_root);
  if (!jvm.bootstrap_classpath()) {
#ifdef _WIN32
    // No console for a player: name the duplicate script classes (#763).
    if (!headless && !std::getenv("SLRR_NO_DIALOGS") && !jvm.classpath_error().empty())
      MessageBoxA(nullptr, jvm.classpath_error().c_str(), "OpenSLRR", MB_OK | MB_ICONERROR);
#endif
    return 2;
  }
  // Validate the replay before starting a career or opening the recording
  // for writing. A failed load must never fall back to a straight drive.
  DrivePath replay;
  const bool ui_bench = opt.bench_ui_seconds > 0.f;
  float bench_seconds = ui_bench ? opt.bench_ui_seconds : opt.bench_drive_seconds;
  constexpr int kBenchRate = 60;
  if (!opt.bench_map_changes.empty() &&
      (opt.bench_map.empty() || opt.bench_realtime || opt.auto_demo || !opt.replay_path.empty() ||
       !opt.bench_crash.empty() || !(opt.bench_drive_seconds > 0.f) ||
       opt.bench_map_changes.back().frame >= bench_seconds * kBenchRate)) {
    std::fprintf(stderr, "[bench] --bench-map-at requires a fixed --bench-map drive without a path or crash\n");
    return 13;
  }
  if (ui_bench && (opt.bench_drive_seconds > 0.f || opt.bench_realtime || opt.auto_demo ||
                   !opt.bench_map.empty() || !opt.replay_path.empty() ||
                   !opt.bench_crash.empty() || !opt.record_path.empty())) {
    std::fprintf(stderr, "[bench] --bench-ui cannot be combined with driving or realtime options\n");
    return 13;
  }
  if (!opt.bench_osd.empty() &&
      (!ui_bench || opt.bench_osd.back().frame >= bench_seconds * kBenchRate)) {
    std::fprintf(stderr, "[bench] --bench-osd must be inside a --bench-ui run\n");
    return 13;
  }
  struct BenchKey { int frame, scan, down; };
  std::vector<BenchKey> key_events;
  size_t next_key = 0;
  if (!opt.bench_keys.empty()) {
    std::ifstream file(opt.bench_keys);
    if (!file || opt.bench_realtime || bench_seconds <= 0.f) {
      std::fprintf(stderr, "[bench] --bench-keys requires a readable file and a fixed --bench-drive or --bench-ui\n");
      return 13;
    }
    int line = 0;
    for (std::string text; std::getline(file, text);) {
      ++line;
      std::istringstream fields(text.substr(0, text.find('#')));
      fields >> std::ws;
      if (fields.eof()) continue;
      BenchKey event{};
      std::string extra;
      if (!(fields >> event.frame >> event.scan >> event.down) || fields >> extra ||
          event.frame < 0 || (!key_events.empty() && event.frame < key_events.back().frame) ||
          event.scan < 1 || event.scan > 255 || (event.down != 0 && event.down != 1)) {
        std::fprintf(stderr, "[bench] invalid key event on line %d (frame scan down)\n", line);
        return 13;
      }
      key_events.push_back(event);
    }
    if (file.bad() || key_events.empty()) {
      std::fprintf(stderr, "[bench] missing or unreadable key events\n");
      return 13;
    }
  }
  if (!opt.replay_path.empty()) {
    std::string error;
    if (!replay.load(opt.replay_path, &error)) {
      std::fprintf(stderr, "[path] %s\n", error.c_str());
      return 13;
    }
    std::error_code ec;
    if (!opt.record_path.empty() && std::filesystem::equivalent(opt.record_path, opt.replay_path, ec)) {
      std::fprintf(stderr, "[path] cannot record and replay the same file: %s\n", opt.replay_path.c_str());
      return 13;
    }
    if (bench_seconds <= 0.f) bench_seconds = static_cast<float>(replay.duration());
    std::printf("[path] replay %s: %zu samples, %.1f s\n", opt.replay_path.c_str(),
                replay.samples().size(), replay.duration());
  }
  natives_fix_random_seed(opt.random_seed);
  // Free-running physics thread (#380), except for the benchmark, which
  // steps fixed 1/60 s frames: there the frame-locked batches keep its
  // results independent of the wall clock. --physics-batch also turns it off.
  // Its clock (#772) is locked to those frames from the first script on, so
  // script sleeps and timers fall on the same frames in every run.
  if (!opt.bench_realtime && (bench_seconds > 0.f || !opt.bench_map.empty() || opt.auto_demo))
    host_clock_lock_to_frames();
  // A bounded menu boot can also request the frame clock directly.
  const bool fixed_step = host_clock_frame_locked();
  if (fixed_step) {
    const auto physics = part_physics_clock_stats();
    std::printf("[bench] physics=%s hz=%u\n",
                physics.threaded ? "threaded" : "inline", physics.hz);
  }

  host_sfx_set_game_root(opt.game_root);
  camera_director_set_root(opt.game_root);
  host_music_set_root(opt.game_root);
  host_cursor_set_search_roots(opt.game_root);
  slrr_font_set_game_root(opt.game_root);
  render_set_glass_crack_texture((std::filesystem::path(opt.game_root) / "parts" / "textures" / "glass_crack.png").string());
  video_fmv_set_game_root(opt.game_root);

  RpkIndex rpk;
  rpk.set_root(opt.game_root);
  SectionMachine sections(&jvm);
  register_boot_natives(jvm, rpk, sections);

  host_game_options_load(jvm);

  const int32_t opened = rpk.open_all();
  if (!opt.vehicle_osd.empty()) part_set_hud_preview(opt.vehicle_osd);
  part_set_wind(opt.wind_speed, opt.wind_heading);
  std::printf("[phys] wind %.1f m/s at 10 m towards %.0f deg\n", opt.wind_speed,
              opt.wind_heading);
  const RpkPack* fe_found = rpk.pack_by_path("frontend.rpk");
  const RpkPack* garage_found = rpk.pack_by_path("misc\\garage.rpk");
  const RpkPack* mwm_found = rpk.pack_by_path("MW_Mod.rpk");
  const int32_t garage_pack = garage_found ? garage_found->pack_id : 0;
  std::printf("[boot] rpk open_all=%d packs=%d entries=%d frontend=%d "
              "garage=%d MW_Mod=%d\n",
              opened, rpk.pack_count(), rpk.total_entries(),
              fe_found ? fe_found->pack_id : 0, garage_pack,
              mwm_found ? mwm_found->pack_id : 0);

  // Gadget.HIGHLIGHT_NORMAL = frontend:0x012B (icon_highlite).
  {
    std::string hl = rpk.texture_path_for_id(0x012B);
    if (hl.empty())
      hl = game_path(std::filesystem::path(opt.game_root) / "frontend/textures/buttons/Info_holder.ptx").string();
    osd_set_highlight_path(std::move(hl));
    osd_set_disabled_highlight_path(rpk.texture_path_for_id(0x013c));
  }

  if (!jvm.load_class("java.lang.System")) return 4;
  const Value bn =
      jvm.invoke("java.lang.System", "buildNumber", "()I", {}, true);
  if (bn.tag != ValueTag::Int || bn.v.i != 606) {
    std::fprintf(stderr, "[boot] FAIL buildNumber\n");
    return 5;
  }

  // These callbacks capture the current VM, renderer and section machine.
  // Disarm them on every return path, including an incomplete installation.
  const auto close_game = [&](bool save_options) {
    host_input().bench_keys.reset();
    host_set_script_pump(nullptr);
    // Free-running physics continues after part_physics_end(), even in
    // an empty scene. Finish the active step before tearing down the VM,
    // the renderer or the solver's worker team.
    part_physics_join();
    script_threads_shutdown(jvm);
    video_fmv_close();
    host_set_loading_present({});
    osd_set_framebuffer_listener({});
    osd_set_click_handler({});
    if (save_options) host_game_options_update(jvm, true);
    host_music_stop();
    if (render.ready()) render.close();
    host_set_render_callbacks({}, {});
  };

  perf::FrameIntervals intervals;
  const bool want_window = !headless &&
      (opt.window || opt.render == RenderBackendKind::Bgfx || opt.auto_new);
  if (want_window || headless) {
    const auto mode = host_game_options().video.mode;
    if (!render.open(mode.width, mode.height, "OpenSLRR - " SLRR_VERSION)) {
      std::fprintf(stderr, "[boot] render.open failed (%s)\n", render.name());
      return 3;
    }
    bgfx_set_debug_context(render, jvm, sections);
    bgfx_set_debug_startup(render, opt.vsync, opt.debug_overlay);
    osd_set_framebuffer(render.width(), render.height());
    host_set_render_callbacks([&render, &intervals]() {
      if (!render.ready() || !bgfx_osd_draw_enabled(render)) return;
      // One swap presents the plate before the synchronous load continues.
      const int passes = scene_transition_active() || osd_loading_dialog() ||
                         !osd_loading_overlay().empty() ? 1 : 7;
      for (int i = 0; i < passes; ++i) {
        render.flush();
        intervals.finish(passes == 1 ? dbg::FrameSource::Loading : dbg::FrameSource::Present);
      }
    }, [&render](const std::string& path) { return render.request_screenshot(path) != nullptr; });
    // Click → LoadingScreen.show presents this plate before the rest of the
    // handler (garage enter, track load). Skipped until the splash is up,
    // so Init's own show() cannot flash the clear color.
    host_set_loading_present([&jvm, &render, &intervals]() {
      if (!render.ready() || !bgfx_osd_draw_enabled(render)) return;
      const auto pic = game_path(std::filesystem::path(jvm.game_root()) / "frontend/textures/Loading.dds").string();
      osd_set_loading_overlay(pic);
      // The pump below delivers clicks before the Java modal exists. With
      // the plate set they are not produced; drop what was already latched.
      host_input_cancel_pointer_gestures();
      render.pump(0);
      render.flush();
      intervals.finish(dbg::FrameSource::Loading);
    });
    // HUD text positions assume Frontend.setFonts for this resolution —
    // SLII17 at 800×600 overflows the garage header (stock uses SLII11).
    frontend_set_fonts(jvm, render.width(), render.height());
    // Live resize: stock Frontend.rebuild() — bump SLII11↔17↔24 with video_y.
    osd_set_framebuffer_listener([&jvm](int32_t w, int32_t h) {
      frontend_set_fonts(jvm, w, h);
    });
    // Stock Engine_boot FMV intros (Activision → Invictus). ESC skips.
    // --no-wait / smoke: cap a few frames so CI does not block on AVI.
    {
      // Probe already built the menu OSD. Drop it so intros are just the movie.
      osd_clear_widgets();
      slrr_text_clear_all();
      const int32_t cap = (opt.max_frames > 0) ? 2 : 0;
      if (!headless && !(ui_bench && opt.auto_new) && opt.spawn_car.empty() &&
          opt.bench_career.empty()) video_fmv_play_boot_intros(cap, [&render]() {
        render.pump(0);
        if (render.quit_requested()) return false;
        render.flush();
        return !render.quit_requested();
      });
      if (render.quit_requested()) {
        close_game(false);
        if (bench_seconds > 0.f) {
          std::fprintf(stderr, "[bench] window closed before the drive finished\n");
          return 13;
        }
        return 0;
      }
    }
  }

  // Stock entry is Init(int), which ends in changeActiveSection(SplashScreen).
  // Do not build a host splash on top of that.
  {
    const std::string pname =
        opt.player_name.empty() ? "Player" : opt.player_name;
    sections.seed_player(pname);
    if (!start_init(jvm)) {
      close_game(false);
      return 4;
    }
    Value gv = jvm.get_static("java.game.GameLogic", "garage");
    if (gv.tag == ValueTag::Obj && gv.v.o) {
      sections.set_garage(gv.v.o);
    } else {
      Object* garage = jvm.new_object("java.game.Garage");
      jvm.invoke("java.game.Garage", "<init>", "()V",
                 {Value::make_obj(garage)}, false);
      sections.set_garage(garage);
    }
    // Init's Java transition has already run enter and built the OSD/timer.
    // Adopt its result exactly as the frame loop does; do not replay enter.
    mainloop_adopt_section(jvm, sections);
    std::printf("[boot] after Init section=%s\n",
                sections.actual_name().c_str());
    if (want_window) {
      bgfx_set_osd_overlay(render, true);
      mainloop_sync_section_render(render, sections);
      if (render.ready()) {
        render.pump(0);
        render.flush();
      }
    }
  }

  // A career can legitimately start in an empty garage. Direct map
  // entry bypasses its driving checks and can autosave on the way out.
  const auto can_start_map = [&] {
    if (opt.bench_map.empty()) return true;
    const auto player = jvm.get_static("java.game.GameLogic", "player");
    if (player.tag == ValueTag::Obj && object_field(player.v.o, "car")) return true;
    std::fprintf(stderr, "[bench] career has no active car for --bench-map\n");
    return false;
  };
  if (!opt.bench_career.empty()) {
    std::string path = opt.bench_career;
    if (path.back() != '/' && path.back() != '\\')
      path += '/';
    auto result =
        jvm.invoke("java.game.GameLogic", "load", "(Ljava.lang.String;)I",
                   {Value::make_obj(jvm.new_string(path))}, true);
    if (result.tag != ValueTag::Int || result.v.i != 0) {
      std::fprintf(stderr, "[bench] career load failed\n");
      close_game(false);
      return 12;
    }
    if (!can_start_map()) {
      close_game(false);
      return 12;
    }
    jvm.set_static("java.game.GameLogic", "carrerInProgress",
                   Value::make_int(1));
    jvm.set_static("java.game.GameLogic", "gameMode", Value::make_int(1));
    sections.change_active_section(sections.garage());
    std::printf("[bench] career loaded\n");
  } else if (!opt.spawn_car.empty()) {
    auto colon = opt.spawn_car.find_last_of(':');
    const RpkPack *pack =
        colon == std::string::npos
            ? nullptr
            : rpk.pack_by_name(opt.spawn_car.substr(0, colon));
    uint32_t local = 0;
    try {size_t used=0;std::string value=opt.spawn_car.substr(colon+1);unsigned long id=std::stoul(value,&used,0);if(used==value.size()&&id>0&&id<=0xffff)local=static_cast<uint32_t>(id);}catch(const std::exception&){}
    Object* player=sections.seed_player(opt.player_name);
    Object* car=pack&&local?vehicle_spawn_stock(jvm,rpk,player,RpkIndex::make_full_id(pack->pack_id,local)):nullptr;
    if (!car) {
      std::fprintf(stderr, "[boot] cannot spawn car %s\n", opt.spawn_car.c_str());
      close_game(false);
      return 11;
    }
    player->fields["car"]=Value::make_obj(car);
    // A development session enters the garage directly; it never submits
    // the NEW CAREER dialog or writes a save as a side effect of spawning.
    sections.change_active_section(sections.garage());
    std::printf("[boot] spawned %s parts=%zu\n",opt.spawn_car.c_str(),part_installed_tree(car).size());
  } else if (opt.auto_new) {
    std::printf("[boot] auto-new using the default character\n");
    if (!sections.auto_new_career(opt.player_name)) {
      std::fprintf(stderr, "[boot] FAIL auto-new → Garage\n");
      close_game(false);
      return 10;
    }
    if (!can_start_map()) {
      close_game(false);
      return 12;
    }
  }

  // Garage.java creates the selected GroundRef and its RenderRef children.
  // Their meshes and collisions belong to that world, including G2/G3/ROC.
  // Do not install a permanent G1 copy in the renderer or static floor cache.
  bgfx_clear_scene(render);
  int32_t scx_verts = 0;
  int32_t scx_tris = 0;

  // Garage preload can eat the Splash 3s timer — restart it so MainLoop
  // actually shows the plate for ~3s (stock: splash after intros, then menu).
  if (want_window && !opt.auto_new && sections.actual() &&
      sections.actual()->class_name.find("Splash") != std::string::npos) {
    Object* splash = sections.actual();
    jvm.invoke("java.game.SplashScreen", "removeAllTimers", "()V",
               {Value::make_obj(splash)}, false);
    jvm.invoke("java.game.SplashScreen", "addTimer", "(FI)V",
               {Value::make_obj(splash), Value::make_float(3.f),
                Value::make_int(1)},
               false);
    std::printf("[boot] SplashScreen timer re-armed after garage preload\n");
  }

  if (ui_bench && opt.bench_hour >= 0.f) {
    // A dealer checks its opening hours when the garage command runs.
    const float seconds = std::fmod(opt.bench_hour, 24.f) * 3600.f;
    jvm.invoke("java.game.GameLogic", "setTime", "(F)V", {Value::make_float(seconds)}, true);
    scene_sun_set_time(seconds);
  }
  if (opt.auto_cmd != 0 && sections.actual() &&
      sections.actual()->class_name.find("Garage") != std::string::npos) {
    std::printf("[boot] auto-cmd Garage.osdCommand(%d)\n", opt.auto_cmd);
    jvm.invoke("java.game.Garage", "osdCommand", "(I)V",
               {Value::make_obj(sections.actual()),
                Value::make_int(opt.auto_cmd)},
               false);
  }

  int32_t osd_n = osd_widget_count();
  Object* garage_obj = sections.garage();
  if (!garage_obj) garage_obj = sections.actual();
  if (garage_obj) {
    auto it = garage_obj->fields.find("osdButtonCount");
    if (it != garage_obj->fields.end() && it->second.tag == ValueTag::Int)
      osd_n = it->second.v.i;
    if (osd_n <= 0) osd_n = osd_widget_count();
  }
  const bool in_garage =
      sections.actual() &&
      sections.actual()->class_name.find("Garage") != std::string::npos;
  bgfx_set_garage_viewport(render, in_garage, osd_n);
  if (!in_garage) bgfx_set_osd_overlay(render, true);

  // LBUTTON → the handler stored on the button. osdCommand is the TREE.
  // Object.wait (Dialog.display) pumps the same frame until notify.
  using Clock = std::chrono::steady_clock;
  auto last_frame = Clock::now();
  auto elapsed = [&last_frame]() {
    const auto now = Clock::now();
    const double seconds = std::chrono::duration<double>(now - last_frame).count();
    last_frame = now;
    return seconds;
  };
  // A frame-locked benchmark steps every frame 1/60 s, the script pumps' too.
  const auto frame_step = [&elapsed, fixed_step] {
    const double real = elapsed();
    return fixed_step ? 1.0 / 60 : real;
  };
  int32_t frames = 0;
  bool entering_timed_map = false;
  int ui_pumps = 0;
  bool ui_timeout = false;
  host_set_script_pump([&jvm, &render, &sections, &frame_step, &frames, &opt,
                        &entering_timed_map, &intervals, headless,
                        ui_bench, &ui_pumps, &ui_timeout]() -> bool {
    // Dialogs pump frames inside the command, outside the replay clock.
    // Leave choices unanswered. Bound an unsupported wait on this tick.
    if (ui_bench && ++ui_pumps > 15 * kBenchRate) {
      if (!ui_timeout)
        std::fprintf(stderr, "[bench] UI command still waiting after 15 simulated seconds\n");
      ui_timeout = true;
      return false;
    }
    // A modal script can pump another frame recursively. Without a display
    // nobody can click to end the wait, so reserve each frame before dispatch.
    if (headless) {
      if (frames >= opt.max_frames) return false;
      ++frames;
    }
    {
      static auto& t_pump = dbg::stat("CPU/Main thread/Frame blocks/Window pump and section render sync",
                                      dbg::Kind::Time);
      dbg::Timer timer(t_pump);
      render.pump(16);
      if (render.quit_requested()) {
        std::printf("[boot] script pump stop window\n");
        return false;
      }
      if ((entering_timed_map || ui_bench) && sections.acknowledge_drive_notice())
        std::puts(ui_bench ? "[bench] acknowledged UI notice" : "[bench] acknowledged map notice");
      mainloop_sync_section_render(render, sections);
    }
    const MainLoopFrameResult fr =
        mainloop_frame(jvm, render, sections, frame_step());
    intervals.finish(dbg::FrameSource::Pump);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (fr.quit || render.quit_requested()) {
      std::printf("[boot] script pump stop quit=%d window=%d section=%s\n",
                  fr.quit ? 1 : 0, render.quit_requested() ? 1 : 0,
                  sections.actual_name().c_str());
      return false;
    }
    return true;
  });
  osd_set_click_handler([&jvm, &sections, &render](const OsdWidget& w) {
    if (video_fmv_block_osd()) return;
    if (w.button && jvm.tree_instance_of(w.button, "java.render.osd.MultiChoice"))
      jvm.invoke(w.button->class_name, "click", "()V", {Value::make_obj(w.button)}, false);
    else if (w.event_source) {
      // Osd.event_handler reads only EC_LCLICK (5) and matches the icon's id.
      const std::string click = "5 0 " + std::to_string(gameref_make_live(w.event_source));
      std::printf("[osd] icon click delivered=%d\n",
                  script_event_emit(jvm, w.event_source, nullptr, 0x00010000,
                                    Value::make_obj(jvm.new_string(click))));
    } else
      sections.dispatch_osd_command(w.handler, w.cmd);
    mainloop_adopt_section(jvm, sections);
    mainloop_sync_section_render(render, sections);
  });

  std::printf(
      "[boot] render=%s window=%d auto_new=%d auto_cmd=%d section=%s osd=%d "
      "scx_verts=%d\n",
      render.name(), want_window ? 1 : 0, opt.auto_new ? 1 : 0, opt.auto_cmd,
      sections.actual_name().c_str(), osd_n, scx_verts);
      (void)scx_tris;

  int exit_code = 0;
  if (render.ready()) {
#ifdef _WIN32
    // Keep the loop's short yield from becoming a whole Windows timer tick.
    const bool precise_sleep = timeBeginPeriod(1) == TIMERR_NOERROR;
#endif
    const bool until_quit = opt.max_frames <= 0;
    if (until_quit)
      std::printf("[boot] Soft MainLoop until window close\n");
    if (opt.perf_log) perf::enable(opt.perf_log_path);
    if (!fixed_step && !opt.physics_batch) part_physics_set_free_running(true);
    if (!opt.physics_trace.empty()) part_physics_trace(opt.physics_trace);
    // Development benchmark: a straight full-throttle run from the spot
    // where the player first drives an outdoor world.
    bool bench_running = ui_bench;
    bool bench_complete = false;
    size_t next_osd = 0;
    double bench_wall=0;bool bench_profile_started=false;
    // The car settles on its wheels, at the fixed step, before the throttle.
    constexpr int kBenchSettle = 2 * kBenchRate;
    int bench_frames = ui_bench ? -kBenchSettle : 0;
    bool bench_map_started = opt.bench_map.empty();
    size_t next_map = 0;
    int bench_shot = 0;
    std::vector<std::shared_ptr<const Screenshot>> captures;
    // A track without ground props (Test Track, drag strip) never reports
    // them; there the car resting on all its wheels for 5 s is the cue.
    int bench_supported_frames = 0;
    // --auto-cmd demo: MainMenuDialog.CMD_DEMO once the main menu is up; the race
    // is then measured like the benchmark drive (#358).
    constexpr int kMainMenuDemo = 59;
    bool demo_requested = false;
    // Record the player car's pose every frame of normal play (#358).
    DrivePathWriter path_writer;
    if (!opt.record_path.empty()) {
      if (path_writer.open(opt.record_path))
        std::printf("[path] recording to %s\n", opt.record_path.c_str());
      else {
        std::fprintf(stderr, "[path] cannot write %s\n", opt.record_path.c_str());
        exit_code = 13;
      }
    }
    intervals.begin();
    while (!exit_code && (until_quit || frames < opt.max_frames)) {
      ui_pumps = 0;
      // The window pump latches the keyboard before the drive advances
      // its frame number. Key replays run on the fixed clock only.
      while (bench_running && next_key < key_events.size() &&
             key_events[next_key].frame <= bench_frames + 1) {
        const auto& event = key_events[next_key++];
        host_input().bench_keys.set(size_t(event.scan), event.down != 0);
      }
      // Soft PollWindowQuit adjacency — pump before Input/sim like stock
      // neighbors (Input_tick still inside mainloop_frame).
      {
        // Outside every profiler zone (#638).
        static auto& t_pump = dbg::stat("CPU/Main thread/Frame blocks/Window pump and section render sync",
                                        dbg::Kind::Time);
        dbg::Timer timer(t_pump);
        render.pump(16);
        mainloop_sync_section_render(render, sections);
      }
      const double real_dt = elapsed();
      const double frame_dt = fixed_step ? 1.0 / kBenchRate : real_dt;
      const int previous_bench_frame = bench_frames;
      if (bench_running) {
        if (opt.bench_realtime) {
          bench_wall += real_dt;
          bench_frames = int((bench_wall - 2) * kBenchRate);
        } else
          ++bench_frames;

        if (ui_bench && bench_frames == 0 && opt.perf_log)
          perf::begin_drive(kBenchRate);
        while (next_osd < opt.bench_osd.size() && opt.bench_osd[next_osd].frame == bench_frames) {
          const auto& event = opt.bench_osd[next_osd++];
          Object* handler = sections.actual();
          if (!handler || handler->class_name != event.section) {
            std::fprintf(stderr, "[bench] frame %d expected %s, active %s\n", bench_frames,
                         event.section.c_str(), sections.actual_name().c_str());
            exit_code = 13;
            break;
          }
          std::printf("[bench] frame %d %s.osdCommand(%d)\n", bench_frames,
                      event.section.c_str(), event.command);
          sections.dispatch_osd_command(handler, event.command);
          if (ui_timeout) {
            exit_code = 13;
            break;
          }
          mainloop_adopt_section(jvm, sections);
          mainloop_sync_section_render(render, sections);
        }
        if (exit_code) break;
        // Queue the capture before mainloop_frame submits this frame.
        // The last drive sample has no later flush to service it.
        if (!opt.bench_shots.empty() && bench_frames >= 0 &&
            bench_frames >= opt.bench_shot_every * kBenchRate * bench_shot) {
          char name[32];
          if (opt.bench_shot_every == 10.f)
            std::snprintf(name, sizeof(name), "t%02d", bench_shot * 10);
          else
            std::snprintf(name, sizeof(name), "t%03d", bench_shot);
          const std::filesystem::path folder(opt.bench_shots);
          std::error_code error;
          if (!bench_shot) std::filesystem::create_directories(folder, error);
          auto shot = error ? nullptr : render.request_screenshot((folder / name).string());
          if (!shot) {
            std::fprintf(stderr, "[bench] cannot capture in %s: %s\n", opt.bench_shots.c_str(),
                         error ? error.message().c_str() : "renderer unavailable");
            exit_code = 13;
            break;
          }
          captures.push_back(shot);
          ++bench_shot;
        }
      }
      ++frames;
      MainLoopFrameResult fr = mainloop_frame(jvm, render, sections, frame_dt);
      if (!key_events.empty() && bench_running && bench_frames >= 0 && bench_frames % 15 == 0) {
        float eye[3], at[3], fov;
        if (gameref_world_camera(eye, at, &fov, nullptr, nullptr)) {
          float shake;
          const char* view = camera_director_view(&shake);
          std::printf("[camera] frame=%d view=%s sim=%.5f eye=%.3f,%.3f,%.3f fov=%.2f hold=%d shake_deg=%.4f\n",
                      bench_frames, view, jvm.sim_time(), eye[0], eye[1], eye[2], fov,
                      int(camera_director_pauses_simulation()), shake);
        }
      }
      if (path_writer.is_open() && !bench_running) {
        float local[16];
        if (Object* car = part_controlled_chassis(); car && part_published_local(car, local))
          path_writer.write(frame_dt, local);
      }
      {
        perf::Scope scope(perf::Zone::Gc);
        jvm.gc_safe_point();
      }
      intervals.finish(dbg::FrameSource::Host);
      if (ui_timeout) {
        exit_code = 13;
        break;
      }
      if (fr.quit) break;
      const bool from_garage = !bench_map_started && sections.actual() &&
                               sections.actual()->class_name.find("Garage") != std::string::npos;
      const bool change_map = bench_map_started && bench_running &&
                              next_map < opt.bench_map_changes.size() &&
                              bench_frames == opt.bench_map_changes[next_map].frame;
      if (from_garage || change_map) {
        const auto& requested = change_map ? opt.bench_map_changes[next_map++].map : opt.bench_map;
        if (change_map && !can_start_map()) {
          exit_code = 12;
          break;
        }
        // --bench-traffic: the city traffic density, without the options menu.
        if (opt.bench_traffic >= 0.f)
          jvm.set_static("java.util.Config", "trafficDensity",
                         Value::make_float(opt.bench_traffic));
        // The path every map takes (#765), through MapRegistry.enter: the
        // track selector's path without the menu and without the map's
        // options (StartMap). The name matches the scene class or the map
        // name, case ignored.
        bench_map_started = true;
        const Value maps = jvm.get_static("java.game.MapRegistry", "maps");
        Object* box = maps.tag == ValueTag::Obj ? maps.v.o : nullptr;
        Object* entries = nullptr;
        int count = 0;
        if (box) {
          const auto data = box->fields.find("elementData");
          const auto size = box->fields.find("elementCount");
          if (data != box->fields.end() && data->second.tag == ValueTag::Obj)
            entries = data->second.v.o;
          if (size != box->fields.end() && size->second.tag == ValueTag::Int)
            count = size->second.v.i;
        }
        const auto lower = [](std::string text) {
          for (char& c : text)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
          return text;
        };
        const auto text_field = [](Object* o, const char* name) {
          const auto it = o->fields.find(name);
          return it != o->fields.end() && it->second.tag == ValueTag::Obj && it->second.v.o
                     ? it->second.v.o->str
                     : std::string{};
        };
        const std::string wanted = lower(requested);
        Object* map = nullptr;
        for (int i = 0; entries && i < count && i < static_cast<int>(entries->slots.size()); ++i) {
          const Value& entry = entries->slots[static_cast<size_t>(i)];
          if (entry.tag != ValueTag::Obj || !entry.v.o) continue;
          if (lower(text_field(entry.v.o, "sceneClass")).find(wanted) != std::string::npos ||
              lower(text_field(entry.v.o, "MapName")).find(wanted) != std::string::npos) {
            map = entry.v.o;
            break;
          }
        }
        if (map) {
          std::printf("[bench] start map %s\n", text_field(map, "sceneClass").c_str());
          // A scripted introduction can pump many seconds of physics on
          // a slope. Hold the car until the benchmark loop has control.
          entering_timed_map = bench_seconds > 0.f;
          host_input().bench_hold_brake = entering_timed_map;
          {
            static auto& enter = dbg::stat("CPU/Main thread/Benchmark map entry", dbg::Kind::Time);
            dbg::Timer timer(enter);
            jvm.invoke("java.game.MapRegistry", "enter", "(Ljava.game.MapInfo;)V",
                       {Value::make_obj(map)}, true);
          }
          entering_timed_map = false;
          mainloop_adopt_section(jvm, sections);
          mainloop_sync_section_render(render, sections);
          host_input().bench_hold_brake = false;
        } else {
          std::fprintf(stderr, "[bench] no map matches %s\n", requested.c_str());
          exit_code = 13;
          break;
        }
      }
      if (opt.auto_demo && !demo_requested && sections.actual() &&
          sections.actual()->class_name.find("MainMenu") != std::string::npos) {
        demo_requested = true;
        // MainMenu.enter creates the dialog that owns the buttons. A menu
        // without a separate dialog can still handle the command directly.
        auto* handler = object_field(sections.actual(), "mmd");
        if (!handler) handler = sections.actual();
        std::printf("[demo] %s.osdCommand(%d)\n", handler->class_name.c_str(), kMainMenuDemo);
        sections.dispatch_osd_command(handler, kMainMenuDemo);
        mainloop_adopt_section(jvm, sections);
        mainloop_sync_section_render(render, sections);
      }
      if (demo_requested && !bench_running && bench_seconds > 0.f && sections.actual() &&
          sections.actual()->class_name.find("Valocity") != std::string::npos &&
          !scene_transition_active() && !osd_loading_dialog() &&
          osd_loading_overlay().empty()) {
        // The demo picks a random hour; --bench-time replaces it.
        bench_running = true;
        bench_frames = -kBenchSettle;
        if (opt.bench_hour >= 0.f) {
          const float seconds = std::fmod(opt.bench_hour, 24.f) * 3600.f;
          jvm.invoke("java.game.GameLogic", "setTime", "(F)V",
                     {Value::make_float(seconds)}, true);
          scene_sun_set_time(seconds);
        }
        std::printf("[demo] measuring %.1f s\n", bench_seconds);
      }
      if (ui_bench && bench_frames >= bench_seconds * kBenchRate) {
        bench_complete = true;
        std::printf("[bench] UI done\n");
        break;
      }
      if (!ui_bench && bench_seconds > 0.f) {
        auto& input = host_input();
        Object* bench_car = part_controlled_chassis();
        PartPhysicsState resting;
        bool supported = !bench_running && bench_car &&
                         part_physics_state(bench_car, resting) && resting.active;
        for (bool contact : resting.contact) supported = supported && contact;
        bench_supported_frames = supported ? bench_supported_frames + 1 : 0;
        if (!bench_running && bench_car &&
            (scene_instances_has_ground_props() || bench_supported_frames >= 5 * kBenchRate) &&
            !scene_transition_active() && !osd_loading_dialog() &&
            osd_loading_overlay().empty()) {
          bench_running = true;
          bench_frames = -kBenchSettle;
          if (opt.bench_hour >= 0.f) {
            // The debug panel's time-of-day slider makes the same two calls.
            const float seconds = std::fmod(opt.bench_hour, 24.f) * 3600.f;
            jvm.invoke("java.game.GameLogic", "setTime", "(F)V",
                       {Value::make_float(seconds)}, true);
            scene_sun_set_time(seconds);
          }
          // The frame clock (#772): two runs to compare start at the same time.
          std::printf("[bench] drive start: %.1f s full throttle, clock %.3f s\n",
                      bench_seconds, host_clock_seconds());
        }
        if (bench_running && bench_frames >= 0 && !bench_profile_started && opt.perf_log) {
          perf::begin_drive(opt.bench_realtime ? 0 : kBenchRate);
          bench_profile_started = true;
        }
        input.bench_throttle = !bench_running ? -1.f : bench_frames >= 0 ? 1.f : 0.f;
        // Crash bench (#570): at the drive's first frame a second car is
        // put on the map relative to the player's, and the moving ones are
        // launched at --crash-kph (GameRef.setState's path: the matrix, then
        // the velocity); nobody drives, so the throttle stays shut.
        static Object* crash_other = nullptr;
        static std::array<float, 6> crash_launch{};
        static std::array<float, 3> crash_spin{};  // roll mode (#583): its angular velocity
        static bool crash_ready = false;
        if (!opt.bench_crash.empty() && bench_running) {
          input.bench_throttle = 0.f;
          // Both cars every 0.1 s for the first 5 s: speed, wheels on the
          // ground and parts still installed (a detached panel or wheel
          // leaves the tree).
          // Half a second after the other car is parked (it settles on its
          // springs), both are launched.
          if (crash_ready && bench_frames == kBenchRate / 2) {
            if (const char* glass = std::getenv("SLRR_GLASS_TEST"))
              part_debug_crack_glass(bench_car, static_cast<float>(std::atof(glass)));
            part_launch(bench_car, crash_launch.data());
            if (crash_spin[0] != 0.f || crash_spin[1] != 0.f || crash_spin[2] != 0.f)
              part_apply_state(bench_car, crash_launch.data(), crash_spin.data());
            if (crash_other) part_launch(crash_other, crash_launch.data() + 3);
          }
          if (crash_ready && bench_frames > kBenchRate / 2 && bench_frames <= 5 * kBenchRate && bench_frames % (kBenchRate / 10) == 0) {
            PartPhysicsState a, b;
            const bool ha = part_physics_state(bench_car, a), hb = crash_other && part_physics_state(crash_other, b);
            const auto wheels = [](const PartPhysicsState& s) { int n = 0; for (bool c : s.contact) n += c; return n; };
            std::printf("[crash] t=%.1f me %.1f km/h wheels %d parts %zu | other %.1f km/h wheels %d parts %zu\n",
                        bench_frames / double(kBenchRate), ha ? a.speed_kph : -1.0, ha ? wheels(a) : -1,
                        part_installed_tree(bench_car).size(), hb ? b.speed_kph : -1.0, hb ? wheels(b) : -1,
                        crash_other ? part_installed_tree(crash_other).size() : size_t(0));
          }
          if (bench_frames == 0 && bench_car) {
            const std::string& mode = opt.bench_crash;
            const std::string& spec = opt.bench_crash_car.empty() ? opt.spawn_car : opt.bench_crash_car;
            const auto colon = spec.find_last_of(':');
            const RpkPack* other_pack = colon == std::string::npos ? nullptr : rpk.pack_by_name(spec.substr(0, colon));
            uint32_t other_local = 0;
            if (colon != std::string::npos) other_local = static_cast<uint32_t>(std::strtoul(spec.c_str() + colon + 1, nullptr, 0));
            const GameRefState* me = gameref_get(bench_car);
            Object* section = sections.actual();
            const auto map_field = section ? section->fields.find("map") : decltype(section->fields.end()){};
            Object* map = section && map_field != section->fields.end() && map_field->second.tag == ValueTag::Obj
                              ? map_field->second.v.o : nullptr;
            float local[16];
            // A wall (#574): the player alone into Flat Test's container
            // wall, from --crash-at (x,z; else 25 m before its east end).
            if (mode == "wall" && me && part_published_local(bench_car, local)) {
              float x = 11.f, z = -575.f;
              if (!opt.bench_crash_at.empty()) std::sscanf(opt.bench_crash_at.c_str(), "%f,%f", &x, &z);
              float ground_y = me->pos[1];
              if (const auto start = section ? section->fields.find("posStart") : decltype(section->fields.end()){};
                  section && start != section->fields.end() && start->second.tag == ValueTag::Obj && start->second.v.o) {
                const auto y = start->second.v.o->fields.find("y");
                if (y != start->second.v.o->fields.end() && y->second.tag == ValueTag::Float) ground_y = y->second.v.f;
              }
              gameref_set_matrix(bench_car, x, ground_y, z, me->ypr[0], 0.f, 0.f);
              part_park_chassis(bench_car);
              float fx = -local[8], fz = -local[10];
              const float flat = std::sqrt(fx * fx + fz * fz);
              fx /= flat > 1e-4f ? flat : 1.f;
              fz /= flat > 1e-4f ? flat : 1.f;
              const float v = opt.bench_crash_kph / 3.6f;
              crash_launch = {fx * v, 0.f, fz * v, 0.f, 0.f, 0.f};
              crash_ready = true;
              std::printf("[crash] wall at %.0f km/h from %.1f, %.1f\n", opt.bench_crash_kph, x, z);
            }
            // A rollover (#583): the player thrown up and sideways at
            // --crash-kph, turning about its length, onto the flat ground
            // where it stands.
            if (mode == "roll" && me && part_published_local(bench_car, local)) {
              float fx = -local[8], fz = -local[10];
              const float flat = std::sqrt(fx * fx + fz * fz);
              fx /= flat > 1e-4f ? flat : 1.f;
              fz /= flat > 1e-4f ? flat : 1.f;
              const float v = opt.bench_crash_kph / 3.6f;
              // Sideways and up; the spin about the car's length rolls it
              // over that side.
              crash_launch = {-fz * v, 4.f + v * .1f, fx * v, 0.f, 0.f, 0.f};
              crash_spin = {fx * (5.f + v * .2f), 0.f, fz * (5.f + v * .2f)};
              crash_ready = true;
              std::printf("[crash] roll at %.0f km/h\n", opt.bench_crash_kph);
            }
            Object* other = mode != "wall" && mode != "roll" && other_pack && other_local && me && map && part_published_local(bench_car, local)
                                ? vehicle_spawn_stock(jvm, rpk, sections.seed_player(opt.player_name),
                                                      RpkIndex::make_full_id(other_pack->pack_id, other_local))
                                : nullptr;
            const auto chassis_field = other ? other->fields.find("chassis") : decltype(other->fields.end()){};
            Object* chassis = other && chassis_field != other->fields.end() && chassis_field->second.tag == ValueTag::Obj
                                  ? chassis_field->second.v.o : nullptr;
            if (!chassis) {
              // wall and roll need no other car: they are set up above.
              if (!crash_ready)
                std::fprintf(stderr, "[crash] cannot set up %s with %s\n", mode.c_str(), spec.c_str());
            } else {
              // The player's heading on the ground (its local -Z) and its side.
              float fx = -local[8], fz = -local[10];
              const float flat = std::sqrt(fx * fx + fz * fz);
              fx /= flat > 1e-4f ? flat : 1.f;
              fz /= flat > 1e-4f ? flat : 1.f;
              const float sx = -fz, sz = fx;
              const float v = opt.bench_crash_kph / 3.6f;
              const float yaw = me->ypr[0];
              float ahead = 30.f, aside = 0.f, turn = 3.14159265f;
              bool other_moves = true;
              if (mode == "offset") { ahead = 40.f; aside = opt.bench_crash_aside >= 0 ? opt.bench_crash_aside : .9f; }
              else if (mode == "head") ahead = 40.f;
              else if (mode == "tbone") {
                turn = 1.5707963f;
                other_moves = false;
                aside = (std::max)(0.f, opt.bench_crash_aside);
              }
              else if (mode == "rear") { turn = 0.f; other_moves = false; }
              const float x = me->pos[0] + fx * ahead + sx * aside, z = me->pos[2] + fz * ahead + sz * aside;
              gameref_set_parent(chassis, map);
              part_set_free_rolling(chassis, true);
              // setMatrix takes the tyres' contact height (part_park_chassis
              // lifts the body onto its wheels): the track's start height.
              float ground_y = me->pos[1];
              const auto start = section->fields.find("posStart");
              if (start != section->fields.end() && start->second.tag == ValueTag::Obj && start->second.v.o) {
                const auto y = start->second.v.o->fields.find("y");
                if (y != start->second.v.o->fields.end())
                  ground_y = y->second.tag == ValueTag::Float ? y->second.v.f
                             : y->second.tag == ValueTag::Int ? float(y->second.v.i) : ground_y;
              }
              gameref_set_matrix(chassis, x, ground_y, z, yaw + turn, 0.f, 0.f);
              part_park_chassis(chassis);
              const float still[3] = {0, 0, 0};
              const float go[3] = {fx * v, 0, fz * v}, back[3] = {-fx * v, 0, -fz * v};
              // The player's car is settled; the other one settles where it
              // was parked over the next frames, then both are launched.
              crash_launch = {go[0], go[1], go[2], other_moves ? back[0] : still[0], 0.f,
                              other_moves ? back[2] : still[2]};
              crash_other = chassis;
              crash_ready = true;
              std::printf("[crash] %s at %.0f km/h: other %s %.1f m ahead, %.1f m aside\n", mode.c_str(),
                          opt.bench_crash_kph, spec.c_str(), ahead, aside);
            }
          }
        }
        // A 10 Hz trace, the interval of the original-game telemetry
        // (EXTERNAL_RESEARCH §4), to compare straight-line acceleration.
        PartPhysicsState trace;
        const int tenth = drive_sample_index(previous_bench_frame, bench_frames, kBenchRate / 10);
        if (bench_running && tenth >= 0 && bench_car && part_physics_state(bench_car, trace))
          std::printf("[bench] t=%.1f speed=%.2f km/h rpm=%.0f gear=%d\n",
                      tenth / 10., trace.speed_kph, trace.rpm, trace.gear);
        // Once a second, the scene's fingerprint (#772): with --replay-path
        // the bench car is kinematic and its speed reads 0, so the [bench]
        // lines alone prove only the frame count.
        const int second = drive_sample_index(previous_bench_frame, bench_frames, kBenchRate);
        if (bench_running && second >= 0) {
          const auto print = part_scene_fingerprint();
          std::printf("[fingerprint] t=%.1f cars=%zu hidden=%zu impacts=%llu hash=%016llx\n",
                      double(second), print.cars, print.hidden,
                      static_cast<unsigned long long>(print.impacts),
                      static_cast<unsigned long long>(print.hash));
        }
        if (bench_running && !replay.empty()) {
          // From the settle on, the car follows the recording: held at its
          // first pose while the drive settles, then at the fixed step.
          if (bench_car && bench_frames == -kBenchSettle) part_set_external_motion(bench_car, true);
          const double t = (bench_frames > 0 ? bench_frames : 0) / double(kBenchRate);
          const auto pose = replay.at(t);
          if (!bench_car || !part_set_external_pose(bench_car, pose.data(), 1.0 / kBenchRate)) {
            std::fprintf(stderr, "[path] cannot apply replay pose at %.3f s\n", t);
            exit_code = 13;
            break;
          }
        }
        if (bench_running && bench_frames >= bench_seconds * kBenchRate) {
          bench_complete = true;
          std::printf("[bench] drive done\n");
          break;
        }
      }
      if (until_quit) {
#ifdef _WIN32
        // Yield the rest of the time slice only. Sleep(1) cost 1.5 ms per
        // frame even at 1 ms timer resolution, a quarter of a 160 FPS frame.
        // With VSync on, presentation still paces the loop.
        SwitchToThread();
#else
        std::this_thread::yield();
#endif
      }
    }
    if (!path_writer.close()) {
      std::fprintf(stderr, "[path] cannot write %s\n", opt.record_path.c_str());
      exit_code = 13;
    }
    if (!exit_code && bench_seconds > 0.f && !bench_complete) {
      std::fprintf(stderr, "[bench] %s run ended before the %s finished (%d frames)\n",
                   headless ? "headless" : "windowed", ui_bench ? "UI replay" : "drive", frames);
      exit_code = 13;
    }
    if (!opt.debug_report_path.empty()) {
      if (std::FILE* file = std::fopen(opt.debug_report_path.c_str(), "wb")) {
        const std::string text = dbg::report_text();
        std::fwrite(text.data(), 1, text.size(), file);
        std::fclose(file);
      }
    }
    close_game(true);
    // A submitted readback can still fail during encoding or file I/O.
    // Shutdown has joined the renderer, including the last drive frame.
    for (const auto& shot : captures) {
      if (!shot->saved) {
        std::fprintf(stderr, "[bench] screenshot not saved: %s\n", shot->path.c_str());
        if (!exit_code) exit_code = 13;
        break;
      }
    }
#ifdef _WIN32
    if (precise_sleep) timeEndPeriod(1);
#endif
  }
  std::printf("[boot] game exit=%d frames=%d section=%s\n", exit_code, frames,
              sections.actual_name().c_str());
  std::fflush(stdout);  // publish the result before renderer and VM teardown
  return exit_code;
}

}  // namespace slrr
