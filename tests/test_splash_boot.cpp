#include "standalone_test.hpp"
#include "slrr/boot.hpp"
#include "slrr/gameref.hpp"
#include "slrr/native_registry.hpp"
#include "slrr/osd_registry.hpp"
#include "slrr/section_machine.hpp"
#include <algorithm>
#include <cstdio>
#include <string_view>
using namespace slrr;
void boot_adopts_one_splash() {
 NativeRegistry natives; Jvm vm(&natives);
 BootOptions options; options.game_root="game"; options.render=RenderBackendKind::Null;
 auto render=create_render_backend(options.render);
 SLRR_REQUIRE(boot_game(vm,*render,options)==0);
 const Value actual=vm.get_static("java.game.GameLogic","actualState");
 SLRR_REQUIRE(actual.tag==ValueTag::Obj && actual.v.o);
 auto* splash=actual.v.o;
 SLRR_REQUIRE(splash->class_name=="java.game.SplashScreen");
 const auto osd=splash->fields.at("osd");
 SLRR_REQUIRE(osd.tag==ValueTag::Obj && osd.v.o);
 auto* node=gameref_get(splash); SLRR_REQUIRE(node);
 std::printf("Splash pending timers=%zu\n",node->timers.size());
 SLRR_REQUIRE(node->timers.size()==1 && node->timers[0].timer_id==1);
 // Repeated host synchronization must preserve the existing presentation/timer.
 SectionMachine sections(&vm); sections.adopt_actual(splash); sections.adopt_actual(splash);
 SLRR_REQUIRE(sections.actual()==splash && splash->fields.at("osd").v.o==osd.v.o);
 SLRR_REQUIRE(node->timers.size()==1);
 std::puts("PASS real Init boot creates one splash timer; repeated adoption preserves its OSD");
}

// Run separately from the null-renderer check. Both start a fresh game
// and the windowed test needs a writable game copy and a graphics driver.
void boot_renders_splash_and_menu() {
  NativeRegistry natives;
  Jvm vm(&natives);
  BootOptions options;
  options.game_root = "game";
  options.render = RenderBackendKind::Bgfx;
  options.window = true;
  // A bounded boot samples the intros. Use the benchmark's 60 Hz clock so
  // the three-second splash expires on fast and slow GPUs alike. Without
  // a car or a map the drive never starts and the normal Init path runs.
  options.bench_drive_seconds = 1.f;
  options.max_frames = 240;
  auto render = create_render_backend(options.render);
  SLRR_REQUIRE(boot_game(vm, *render, options) == 0);
  // Closing during an intro returns success before Init. Do not let
  // get_static load a class after boot_game has destroyed its RPK index.
  SLRR_REQUIRE(vm.find_class("java.game.GameLogic"));
  const auto actual = vm.get_static("java.game.GameLogic", "actualState");
  SLRR_REQUIRE(actual.tag == ValueTag::Obj && actual.v.o);
  SLRR_REQUIRE(actual.v.o->class_name == "java.game.MainMenu");
  const auto dialog = actual.v.o->fields.at("mmd");
  SLRR_REQUIRE(dialog.tag == ValueTag::Obj && dialog.v.o);
  SLRR_REQUIRE(dialog.v.o->class_name == "java.game.MainMenuDialog");
  // MainMenu.enter assigns mmd before show() activates the menu's OSD.
  // Require its textured background, since hit boxes alone draw nothing.
  const auto osd = dialog.v.o->fields.at("osd");
  SLRR_REQUIRE(osd.tag == ValueTag::Obj && osd.v.o);
  const bool visible_menu_background = std::ranges::any_of(
      osd_widgets(), [owner = osd.v.o](const OsdWidget& w) {
        return w.owner == owner && w.background && !w.dead && !w.hidden &&
               !w.disabled && !w.icon_path.empty();
      });
  SLRR_REQUIRE(visible_menu_background);
  SLRR_REQUIRE(!osd_loading_dialog());
  SLRR_REQUIRE(osd_loading_overlay().empty());
  std::puts("PASS windowed Init reached a visible main menu OSD after the splash");
}

int main(int argc, char** argv) {
  const bool window = argc == 2 && std::string_view(argv[1]) == "--window";
  if (argc != 1 && !window) {
    std::fprintf(stderr, "Usage: splash_boot [--window]\n");
    return 2;
  }
  const standalone::Test tests[] = {window ? boot_renders_splash_and_menu : boot_adopts_one_splash};
  return standalone::run("splash_boot", tests);
}
