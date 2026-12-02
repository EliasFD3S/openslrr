// #535 regression on the installed game (not shipped, nothing copied into the
// repository): every stock car's corner resolution by class and slottype
// equals the stock slot-id table #494 used, so its unsprung masses, brake
// rotor inertia and damper curve default are unchanged bit for bit. Run with
// the private game under ./game or ./data/game, as test_swaybars does.
#include "save_io_fixture.hpp"
#include "slrr/gameref.hpp"
#include "slrr/host_input.hpp"
#include "slrr/osd_registry.hpp"
#include "slrr/part_config.hpp"
#include "slrr/part_runtime.hpp"
#include "slrr/race_runtime.hpp"
#include "slrr/scene_instances.hpp"

#include <cstdio>
#include <set>

using namespace slrr;
namespace {
constexpr float kPad = 20000.f;
constexpr const char *kCars[] = {"Baiern", "Duhen", "Einvagen", "Enula", "Focer",
                                 "MC",     "Nonus", "Prime",    "SuperDuty"};

struct StockFixture : Fixture {
  Object world, map, floor, controller;
  std::vector<Object *> cars;
  fs::path overlay;
  static fs::path installed_game() {
    const auto game = fs::absolute(fs::is_directory("game") ? "game" : "data/game");
    SLRR_REQUIRE(fs::is_directory(game));
    return game;
  }
  // The shipped patch over a private hard-linked view of the game, as
  // test_swaybars builds it: the installed game is never written.
  fs::path patched_game() {
    const auto game = installed_game(), patch = fs::absolute("patch");
    SLRR_REQUIRE(fs::is_directory(patch));
    overlay = root.parent_path() / (root.filename().string() + "-game");
    for (const auto &entry : fs::recursive_directory_iterator(game))
      if (entry.is_regular_file()) {
        const auto out = overlay / fs::relative(entry.path(), game);
        fs::create_directories(out.parent_path());
        std::error_code error;
        fs::create_hard_link(entry.path(), out, error);
        if (error) fs::copy_file(entry.path(), out);
      }
    for (const auto &entry : fs::recursive_directory_iterator(patch))
      if (entry.is_regular_file() && entry.path().parent_path().filename() != "src") {
        const auto out = overlay / fs::relative(entry.path(), patch);
        fs::create_directories(out.parent_path());
        fs::remove(out);
        fs::copy_file(entry.path(), out);
      }
    return overlay;
  }
  explicit StockFixture(bool patched) {
    const auto game = patched ? patched_game() : installed_game();
    for (const auto &entry : fs::recursive_directory_iterator(game))
      if (entry.is_regular_file() && entry.path().extension() == ".class") {
        const auto out = root / fs::relative(entry.path(), game);
        fs::create_directories(out.parent_path());
        fs::copy_file(entry.path(), out);
      }
    packs.set_root(game.string());
    packs.open_all();
    rpk_set_active(&packs);
    SLRR_REQUIRE(vm.bootstrap_classpath());
    gameref_clear();
    osd_clear_widgets();
    host_input() = {};
    register_lang_natives(vm, packs, sections);
    register_gameref_natives(vm, packs, sections);
    register_resref_natives(vm, packs, sections);
    register_renderref_natives(vm, packs, sections);
    register_physicsref_natives(vm);
    register_part_natives(vm, packs);
    register_race_natives(vm, packs, sections);
    auto *w = gameref_upsert(&world, GameRefKind::Dummy);
    w->empty = false;
    w->flags = kWorldTreeRoot;
    map.class_name = "java.lang.GameType";
    gameref_upsert(&map, GameRefKind::GameType)->empty = false;
    gameref_set_parent(&map, &world);
    controller.class_name = "java.io.Controller";
    gameref_upsert(&controller);
    scene_instances_set_resources(&packs);
    scene_instances_select(&world, nullptr, false);
    scene_instances_enable_static_floor(false);
    physicsref_create_box(&floor, &map, 400, 2, 400, "part roles pad");
    gameref_set_matrix(&floor, kPad, -1, kPad, 0, 0, 0);
    scene_instances_prepare_physics();
  }
  ~StockFixture() {
    for (auto *car : cars) part_destroy(car);
    host_input() = {};
    osd_clear_widgets();
    scene_instances_select(nullptr, nullptr, false);
    scene_instances_set_resources(nullptr);
    scene_instances_enable_static_floor(false);
    gameref_clear();
    rpk_set_active(nullptr);
    packs.set_root(root.string());
    std::error_code error;
    if (!overlay.empty()) fs::remove_all(overlay, error);
  }
};

PartCornerRole class_role(Jvm &vm, Object *part) {
  if (vm.tree_instance_of(part, "java.game.parts.rgearpart.reciprocatingrgearpart.Brake"))
    return PartCornerRole::Brake;
  if (vm.tree_instance_of(part, "java.game.parts.rgearpart.ShockAbsorber") ||
      vm.tree_instance_of(part, "java.game.parts.rgearpart.Pneumatic_ShockAbsorber"))
    return PartCornerRole::Damper;
  if (vm.tree_instance_of(part, "java.game.parts.rgearpart.Spring")) return PartCornerRole::Spring;
  if (vm.tree_instance_of(part, "java.game.parts.rgearpart.Suspension"))
    return PartCornerRole::Suspension;
  return PartCornerRole::Unknown;
}

void check_stock_cars(bool patched) {
  StockFixture f(patched);
  int checked = 0;
  for (const char *name : kCars) {
    const auto pack = std::string("cars/racers/") + name + ".rpk";
    const auto id = RpkIndex::make_full_id(f.packs.open_lib(pack), 6);
    SLRR_REQUIRE(f.packs.resolve(id));
    const auto cfg = load_part_config(f.packs, id);
    SLRR_REQUIRE(cfg.valid && cfg.native_kind == "car" && cfg.wheels.size() == 4);
    auto *vehicle = vehicle_spawn_stock(f.vm, f.packs, &f.map, id);
    SLRR_REQUIRE(vehicle);
    auto *car = part_chassis(vehicle);
    SLRR_REQUIRE(car);
    f.cars.push_back(car);
    std::vector<PartCornerInput> inputs;
    std::set<int> present;
    for (const auto &part : part_installed_tree(car))
      if (part.parent == car) {
        present.insert(part.parent_slot);
        inputs.push_back({part.parent_slot, class_role(f.vm, part.object), part.object->class_name});
      }
    const auto layout = part_resolve_corners(cfg, inputs);
    for (const auto &note : layout.notes)
      std::printf("[%s%s] note: %s\n", name, patched ? " patched" : "", note.c_str());
    size_t counted = 0;
    for (int c = 0; c < 4; ++c) {
      const auto have = [&](std::initializer_list<int> ids) {
        std::vector<int> out;
        for (int base : ids)
          if (present.count(base + c)) out.push_back(base + c);
        return out;
      };
      const auto corner = static_cast<size_t>(c);
      SLRR_REQUIRE(layout.brakes[corner] == have({111}));
      SLRR_REQUIRE(layout.suspensions[corner] == have({121, 131}));
      SLRR_REQUIRE(layout.halves[corner] == have({301, 311, 351}));
      SLRR_REQUIRE(layout.dampers[corner] == have({301, 311}));
      counted += layout.brakes[corner].size() + layout.suspensions[corner].size() +
                 layout.halves[corner].size();
    }
    SLRR_REQUIRE(counted == layout.parts.size());
    std::printf("[%s%s] %zu corner parts, resolution equals the stock slot ids\n", name,
                patched ? " patched" : "", counted);
    SLRR_REQUIRE(counted >= 12);
    ++checked;
  }
  SLRR_REQUIRE(checked == 9);
}

void installed_stock_cars_resolve_as_the_stock_slot_ids() { check_stock_cars(false); }
void patched_stock_cars_resolve_as_the_stock_slot_ids() { check_stock_cars(true); }
} // namespace

int main() {
  const standalone::Test tests[] = {
      installed_stock_cars_resolve_as_the_stock_slot_ids,
      patched_stock_cars_resolve_as_the_stock_slot_ids,
  };
  return standalone::run("part_roles_stock", tests);
}
