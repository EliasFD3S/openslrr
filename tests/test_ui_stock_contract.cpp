// UI script contract (#533) against the stock scripts: every class member the
// host checks with ui_require_* (docs/ui/script-contract.md) must be declared
// by the stock SLRR 2.2.1 MWM classes, with patch/ overriding them as the
// installed game does, so stock play logs no missing-member warning. Run with
// scripts/run_save_io_tests.ps1 -Suite ui_stock_contract after building
// slrr_host Release. game/ (a read-only copy or junction) is only read; the
// test works on a temporary copy of the script folders and skips without it.
#include "../src/ui/ui_contract.hpp"
#include "standalone_test.hpp"
#include "slrr/jvm.hpp"
#include "slrr/native_registry.hpp"

#include <filesystem>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using slrr::UiMemberKind;

SLRR_TEST(stock_scripts_declare_every_ui_contract_member) {
  const fs::path game = "game";
  if (!fs::exists(game / "sl/Scripts/game/CarSelect.class")) {
    std::puts("SKIP stock UI contract check: no game/ copy");
    return;
  }
  const fs::path root = fs::absolute("build/ui-stock-contract-root");
  std::error_code ec;
  fs::remove_all(root, ec);
  const auto copy = fs::copy_options::recursive | fs::copy_options::overwrite_existing;
  fs::create_directories(root / "sl/Scripts", ec);
  fs::create_directories(root / "system", ec);
  fs::copy(game / "sl/Scripts/game", root / "sl/Scripts/game", copy);
  fs::copy(game / "system/Scripts", root / "system/Scripts", copy);
  // The installed game is stock plus patch/.
  fs::copy("patch/sl/Scripts/game", root / "sl/Scripts/game", copy);
  fs::copy("patch/system/Scripts", root / "system/Scripts", copy);

  slrr::NativeRegistry registry;
  slrr::Jvm vm{&registry};
  vm.set_game_root(root.string());
  SLRR_REQUIRE(vm.bootstrap_classpath());
  std::vector<std::string> missing;
  auto require = [&](const char* cls, std::initializer_list<const char*> members,
                     UiMemberKind kind) {
    vm.load_class(cls);
    // A class that does not load would pass vacuously.
    if (!vm.find_class(cls)) {
      missing.push_back(std::string(cls) + " (class not found)");
      return;
    }
    for (const char* member : members)
      if (!slrr::ui_class_declares(vm, cls, member, kind))
        missing.push_back(std::string(cls) + "." + member);
  };
  require("java.game.CarSelect", {"Mode", "player", "TakeButton"}, UiMemberKind::Field);
  require("java.game.MainMenu", {"mmd"}, UiMemberKind::Field);
  require("java.game.OptionsDialog",
          {"CMD_VIDEO_OPTIONS_DONE", "aspectX", "aspectY", "color_depth", "windowed",
           "optionsGroup", "actGroup", "videoGroup", "loading_primary", "tmp_lp"},
          UiMemberKind::Field);
  require("java.game.OptionsDialog", {"changeMode", "osdCommand"}, UiMemberKind::Method);
  require("java.render.osd.Slider",
          {"a", "b", "x0", "x1", "value", "osd", "handler", "cmd"}, UiMemberKind::Field);
  require("java.render.osd.Slider", {"setValue"}, UiMemberKind::Method);
  fs::remove_all(root, ec);
  if (!missing.empty()) {
    std::string list;
    for (const auto& name : missing) list += " " + name;
    throw std::runtime_error("stock UI classes lack:" + list);
  }
  std::puts("PASS stock UI classes declare every ui_require member");
}
}  // namespace

int main() {
  const slrr::standalone::Test tests[] = {stock_scripts_declare_every_ui_contract_member};
  return slrr::standalone::run("ui_stock_contract", tests);
}
