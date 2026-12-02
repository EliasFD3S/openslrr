// Career modding contract (#534): missing career packs and fail-soft lookups
// of career script members. Run with scripts/run_save_io_tests.ps1 -Suite
// career_packs after building slrr_host Release. Fixtures are generated here
// (a one-entry RPK, a synthetic career stream, two small script classes); no
// game asset or player save is used.
#include "standalone_test.hpp"
#include "natives_internal.hpp"
#include "save_json.hpp"
#include "slrr/natives_boot.hpp"
#include "slrr/part_runtime.hpp"
#include "slrr/save_packs.hpp"
#include "slrr/script_compiler.hpp"
#include "slrr/script_contract.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace {
namespace fs = std::filesystem;
using slrr::Value;
using slrr::ValueTag;

constexpr int32_t kCareerId = static_cast<int32_t>(0x87654321u);  // GameLogic.SAVEFILEID_MAIN
constexpr const char* kPack = "cars\\mods\\Ghost.rpk";
constexpr const char* kCareer = "save/carrer/Tester/main";

fs::path fresh_root() {
  static unsigned serial = 0;
  const fs::path base = fs::absolute("build/career-packs-fixtures");
  const fs::path root =
      base / ("test-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++serial));
  SLRR_REQUIRE(!fs::exists(root));
  fs::create_directories(root);
  return root;
}

void remove_root(const fs::path& root) {
  // Cleanup is restricted to this process's isolated fixture directory.
  if (root.parent_path().filename() == "career-packs-fixtures" &&
      root.filename().string().starts_with("test-")) {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
}

// One RPAK entry: local id 6, a native part whose cfg lies beside the pack.
void write_pack(const fs::path& root) {
  {
    std::ofstream cfg(root / "part.cfg");
    cfg << "mass 1\nslot 0 0 0 0 0 0 10\n";
  }
  const std::string payload = "native part part.cfg\r\n";
  std::vector<uint8_t> bytes(55, 0);
  auto put = [&](size_t offset, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) bytes[offset + i] = uint8_t(value >> (8 * i));
  };
  bytes[0] = 'R'; bytes[1] = 'P'; bytes[2] = 'A'; bytes[3] = 'K';
  put(4, 0x200); put(16, 23); put(20, 1); put(36, 6); bytes[40] = 8;
  put(46, 55); put(50, uint32_t(payload.size()));
  bytes.insert(bytes.end(), payload.begin(), payload.end());
  fs::create_directories(root / "cars/mods");
  std::ofstream rpk(root / "cars/mods/Ghost.rpk", std::ios::binary);
  rpk.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
  SLRR_REQUIRE(bool(rpk));
}

// One game session over a fixed root: a fresh VM and pack index, as after a
// restart of the game.
struct Session {
  slrr::NativeRegistry registry;
  slrr::Jvm vm{&registry};
  slrr::RpkIndex packs;
  slrr::SectionMachine sections{&vm};
  slrr::Object file, name;
  explicit Session(const fs::path& root) {
    vm.set_game_root(root.string());
    packs.set_root(root.string());
    slrr::register_io_natives(vm, packs, sections);
    packs.open_all();
    file.fields["name"] = Value::make_obj(&name);
  }
  ~Session() { slrr::g_host_files.erase(&file); }
  Value io(const char* method, const char* signature, const std::vector<Value>& args = {}) {
    return registry.invoke("java.io.File", method, signature, &file, args);
  }
  int open(const std::string& relative, int mode) {
    name.str = relative;
    return io("open", "(I)I", {Value::make_int(mode)}).v.i;
  }
  void close() { io("close", "()V"); }
  int write_int(int value) { return io("write", "(I)I", {Value::make_int(value)}).v.i; }
  int read_int() { return io("readInt", "()I").v.i; }
  int read_resource() { return io("readResID", "()I").v.i; }
  int write_resource(int32_t id) {
    slrr::Object resource;
    resource.fields["id"] = Value::make_int(id);
    resource.fields["typeof"] = Value::make_int(0);
    return io("write", "(Ljava.util.resource.ResourceRef;)I", {Value::make_obj(&resource)}).v.i;
  }
  int ghost_pack() const {
    const slrr::RpkPack* pack = packs.pack_by_path(kPack);
    return pack ? pack->pack_id : 0;
  }
  // The career stream this test uses: the GameLogic.load header, one car
  // resource and a trailing integer that must stay aligned.
  void save_career(int32_t car) {
    SLRR_REQUIRE(open(kCareer, 1) == 1);
    SLRR_REQUIRE(write_int(kCareerId) == 4);
    SLRR_REQUIRE(write_int(25) == 4);
    SLRR_REQUIRE(write_resource(car) == 4);
    SLRR_REQUIRE(write_int(777) == 4);
    close();
  }
  int32_t load_career() {
    SLRR_REQUIRE(open(kCareer, 0) == 1);
    SLRR_REQUIRE(read_int() == kCareerId);
    SLRR_REQUIRE(read_int() == 25);
    const int32_t car = read_resource();
    SLRR_REQUIRE(read_int() == 777);
    close();
    return car;
  }
};

bool same_path(const std::string& a, const char* b) { return _stricmp(a.c_str(), b) == 0; }

// The one resource leaf of the saved career, decoded from the JSON on disk.
slrr::save_json::Leaf saved_car(const fs::path& root) {
  std::ifstream in(root / kCareer, std::ios::binary);
  const std::string text{std::istreambuf_iterator<char>(in), {}};
  slrr::save_json::Document doc;
  std::string error;
  SLRR_REQUIRE(slrr::save_json::decode(text, doc, &error) == 1);
  const auto leaf = std::find_if(doc.leaves.begin(), doc.leaves.end(), [](const auto& l) {
    return l.type == slrr::save_json::LeafType::Resource;
  });
  SLRR_REQUIRE(leaf != doc.leaves.end());
  return *leaf;
}
}  // namespace

SLRR_TEST(missing_pack_is_listed_kept_on_resave_and_restored) {
  const fs::path root = fresh_root();
  write_pack(root);
  slrr::save_missing_packs_clear();
  {
    // Session 1: the mod is installed; the career saves the car.
    Session s(root);
    SLRR_REQUIRE(s.ghost_pack() > 0);
    s.save_career(int32_t(slrr::RpkIndex::make_full_id(s.ghost_pack(), 6)));
    const auto car = saved_car(root);
    SLRR_REQUIRE(car.res == slrr::save_json::ResKind::Pack && same_path(car.pack, kPack) &&
                 car.local == 6);
  }
  // The mod is removed: the file no longer ends in .rpk, so no scan finds it.
  fs::rename(root / "cars/mods/Ghost.rpk", root / "cars/mods/Ghost.removed");
  {
    // Session 2: loading lists the pack; the car loads unresolved.
    Session s(root);
    const int32_t car = s.load_career();
    SLRR_REQUIRE(car != 0);
    SLRR_REQUIRE(s.packs.resolve(uint32_t(car)) == nullptr);
    SLRR_REQUIRE(slrr::RpkIndex::local_from_full(uint32_t(car)) == 6);
    const auto missing = slrr::save_missing_packs();
    SLRR_REQUIRE(missing.size() == 1 && same_path(missing[0], kPack));
    // The script view, through the native registry and through the shipped
    // CareerPacks declaration.
    SLRR_REQUIRE(s.registry.invoke("java.io.CareerPacks", "missingCount", "()I", nullptr, {}).v.i == 1);
    const Value first = s.registry.invoke("java.io.CareerPacks", "missing", "(I)Ljava.lang.String;",
                                          nullptr, {Value::make_int(0)});
    SLRR_REQUIRE(first.tag == ValueTag::Obj && first.v.o && same_path(first.v.o->str, kPack));
    SLRR_REQUIRE(s.registry.invoke("java.io.CareerPacks", "missing", "(I)Ljava.lang.String;",
                                   nullptr, {Value::make_int(1)}).v.o == nullptr);
    fs::create_directories(root / "system/Scripts/io");
    fs::copy_file("patch/system/Scripts/io/CareerPacks.class",
                  root / "system/Scripts/io/CareerPacks.class");
    SLRR_REQUIRE(s.vm.load_class_file((root / "system/Scripts/io/CareerPacks.class").string()));
    SLRR_REQUIRE(s.vm.invoke("java.io.CareerPacks", "missingCount", "()I", {}, true).v.i == 1);
    // A header-only read (GameLogic.fileCheck) does not start a new list.
    SLRR_REQUIRE(s.open(kCareer, 0) == 1);
    SLRR_REQUIRE(s.read_int() == kCareerId);
    s.close();
    SLRR_REQUIRE(slrr::save_missing_packs().size() == 1);
    // Saving writes the original pack path and id back, not a null.
    s.save_career(car);
    const auto saved = saved_car(root);
    SLRR_REQUIRE(saved.res == slrr::save_json::ResKind::Pack && same_path(saved.pack, kPack) &&
                 saved.local == 6);
  }
  // The mod is installed again.
  fs::rename(root / "cars/mods/Ghost.removed", root / "cars/mods/Ghost.rpk");
  {
    // Session 3: the car resolves to the pack's entry and builds its part.
    Session s(root);
    slrr::register_part_natives(s.vm, s.packs);
    const int32_t car = s.load_career();
    SLRR_REQUIRE(s.ghost_pack() > 0);
    SLRR_REQUIRE(car == int32_t(slrr::RpkIndex::make_full_id(s.ghost_pack(), 6)));
    SLRR_REQUIRE(s.packs.resolve(uint32_t(car)) != nullptr);
    SLRR_REQUIRE(slrr::save_missing_packs().empty());
    slrr::Object* part = slrr::part_create(s.vm, s.packs, nullptr, uint32_t(car), "restored car");
    SLRR_REQUIRE(part != nullptr);
    slrr::part_destroy(part);
  }
  remove_root(root);
}

SLRR_TEST(career_members_missing_from_scripts_log_once_and_the_host_continues) {
  const fs::path root = fresh_root();
  slrr::NativeRegistry registry;
  slrr::Jvm vm{&registry};
  vm.set_game_root(root.string());
  // A replaced GameLogic without player, timeFactor, carrerInProgress or
  // load(String), and a Player without the Racer fields.
  fs::create_directories(root / "probe/src");
  std::ofstream(root / "probe/src/GameLogic.java") << R"JAVA(package java.game;
public class GameLogic {
 static int day;
 static float time;
 public static void setTime(float t){time=t;}
}
)JAVA";
  std::ofstream(root / "probe/src/Player.java") << R"JAVA(package java.game;
public class Player {
 int money;
}
)JAVA";
  const auto report = slrr::script_compile_all(root.string(), "probe");
  SLRR_REQUIRE(report.failed == 0 && report.succeeded == 2);
  SLRR_REQUIRE(vm.load_class_file((root / "probe/GameLogic.class").string()));
  SLRR_REQUIRE(vm.load_class_file((root / "probe/Player.class").string()));
  namespace contract = slrr::script_contract;
  contract::reset();
  using Kind = contract::Member;
  SLRR_REQUIRE(contract::declares(vm, "java.game.GameLogic", "day", Kind::StaticField));
  SLRR_REQUIRE(!contract::declares(vm, "java.game.GameLogic", "player", Kind::StaticField));
  SLRR_REQUIRE(contract::declares(vm, "java.game.GameLogic", "setTime", Kind::Method));
  SLRR_REQUIRE(contract::declares(vm, "java.game.Player", "money", Kind::InstanceField));

  // Declared members are not reported.
  contract::read_static(vm, "java.game.GameLogic", "day");
  SLRR_REQUIRE(contract::missing_members().empty());
  // A missing static reads as Void and is reported once.
  SLRR_REQUIRE(contract::read_static(vm, "java.game.GameLogic", "timeFactor").tag == ValueTag::Void);
  SLRR_REQUIRE(contract::read_static(vm, "java.game.GameLogic", "timeFactor").tag == ValueTag::Void);
  SLRR_REQUIRE(contract::missing_members() ==
               std::vector<std::string>{"java.game.GameLogic.timeFactor"});
  SLRR_REQUIRE(!contract::report_missing("java.game.GameLogic", "timeFactor", "again"));
  // A declared static method runs; a missing one returns Void without running.
  contract::call_static(vm, "java.game.GameLogic", "setTime", "(F)V", {Value::make_float(3600.f)});
  const Value time = vm.get_static("java.game.GameLogic", "time");
  SLRR_REQUIRE(time.tag == ValueTag::Float && time.v.f == 3600.f);
  SLRR_REQUIRE(contract::call_static(vm, "java.game.GameLogic", "load", "(Ljava.lang.String;)I",
                                     {Value::make_obj(vm.new_string("save/x/"))})
                   .tag == ValueTag::Void);
  // A write to a missing static is reported and still stored for the host.
  contract::write_static(vm, "java.game.GameLogic", "carrerInProgress", Value::make_int(1));
  SLRR_REQUIRE(vm.get_static("java.game.GameLogic", "carrerInProgress").v.i == 1);
  // Host-private slots are never reported.
  contract::write_static(vm, "java.game.GameLogic", "_autoNewPlayerName", Value::make_int(0));
  // The host's career player seeding continues with the replaced classes.
  slrr::SectionMachine sections{&vm};
  slrr::Object* player = sections.seed_player("Tester");
  SLRR_REQUIRE(player && player->class_name == "java.game.Player");
  SLRR_REQUIRE(contract::read_static_object(vm, "java.game.GameLogic", "player") == player);
  SLRR_REQUIRE(contract::read_field(vm, player, "money").v.i == 20000);
  SLRR_REQUIRE(contract::read_field_object(vm, player, "controller") != nullptr);
  // A class that does not exist names the member too.
  SLRR_REQUIRE(contract::read_static(vm, "java.game.NoSuchCareer", "player").tag == ValueTag::Void);
  const auto missing = contract::missing_members();
  const std::vector<std::string> expected = {
      "java.game.GameLogic.timeFactor", "java.game.GameLogic.load",
      "java.game.GameLogic.carrerInProgress", "java.game.GameLogic.player",
      "java.game.Player.name", "java.game.Player.prestige", "java.game.Player.club",
      "java.game.Player.controller", "java.game.NoSuchCareer.player"};
  SLRR_REQUIRE(missing == expected);
  contract::reset();
  remove_root(root);
}

// With a stock SLRR 2.2.1 MWM copy at game/ (as test_inventory_transition
// expects), every member docs/scripting/career-contract.md lists must be
// declared by the stock classes, so the stock game logs no contract warning.
// Class files are only read. Skipped without game/.
SLRR_TEST(stock_classes_declare_every_contract_member) {
  const fs::path game = "game";
  if (!fs::exists(game / "sl/Scripts/game/GameLogic.class")) {
    std::puts("SKIP stock contract check: no game/ copy");
    return;
  }
  slrr::NativeRegistry registry;
  slrr::Jvm vm{&registry};
  for (const char* file : {"sl/Scripts/game/GameLogic.class", "sl/Scripts/game/Racer.class",
                           "sl/Scripts/game/Player.class", "sl/Scripts/game/Vehicle.class",
                           "system/Scripts/util/Config.class"})
    SLRR_REQUIRE(vm.load_class_file((game / file).string()));
  namespace contract = slrr::script_contract;
  using Kind = contract::Member;
  auto require = [&](const char* cls, std::initializer_list<const char*> members, Kind kind) {
    for (const char* member : members)
      if (!contract::declares(vm, cls, member, kind, false))
        throw std::runtime_error(std::string("stock ") + cls + " lacks " + member);
  };
  require("java.game.GameLogic",
          {"actualState", "garage", "player", "carrerInProgress", "gameMode", "MapBox", "time",
           "timeFactor", "timeRefresher", "dayTxt", "timeTxt", "day", "CLUBMEMBERS", "CARCOLORS"},
          Kind::StaticField);
  require("java.game.GameLogic", {"load", "setTime", "changeActiveSection", "kismajomCheck"},
          Kind::Method);
  require("java.game.Player",
          {"car", "controller", "osd", "render", "name", "money", "prestige", "club"},
          Kind::InstanceField);
  require("java.game.Vehicle", {"chassis"}, Kind::InstanceField);
  require("java.util.Config",
          {"video_x", "video_y", "video_depth", "video_windowed", "camera_ext_viewrange",
           "shadow_detail", "shadow_size", "shadows", "flares", "player_transmission",
           "player_steeringhelp", "player_abs", "player_asr", "gpsMode", "metricSystem",
           "deformation", "internal_damage", "player_damage_multiplier", "head_move_steer",
           "head_move_vel", "head_move_acc", "trafficDensity", "pedestrianDensity",
           "ForceFeedBack", "FFB_strength", "ground_friction"},
          Kind::StaticField);
  std::puts("PASS stock MWM classes declare every career contract member");
}

int main() {
  const slrr::standalone::Test tests[] = {
      missing_pack_is_listed_kept_on_resave_and_restored,
      career_members_missing_from_scripts_log_once_and_the_host_continues,
      stock_classes_declare_every_contract_member,
  };
  return slrr::standalone::run("career_packs", tests);
}
