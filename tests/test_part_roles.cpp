// #535: running-gear roles by corner from the chassis cfg and the parts'
// classes, the stock slot ids only as the fallback. Synthetic cfgs only: no
// game asset is read.
#include "standalone_test.hpp"

#include "slrr/part_config.hpp"

#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace slrr;
namespace {

using Role = PartCornerRole;

std::string wheels() {
  return "type 10 sphere 0.3\nwheel -0.7 -0.5 -1.4 0 0 0 1 0 1 0\n"
         "type 10 sphere 0.3\nwheel 0.7 -0.5 -1.4 0 0 0 1 0 1 0\n"
         "type 10 sphere 0.3\nwheel -0.7 -0.5 1.3 0 0 0 0 1 1 1\n"
         "type 10 sphere 0.3\nwheel 0.7 -0.5 1.3 0 0 0 0 1 1 1\n";
}
std::string slot(int id, int type, const char *extra = "") {
  return "slot 0 0 0 0 0 0 " + std::to_string(id) + "\nslottype " + std::to_string(type) +
         "\n" + extra;
}

// A chassis laid out as the stock ones are: per corner c the rim 10c, brake
// 11c, hub 12c, hub up 13c (on the hub, slottype 20c), lower arm 35c (on the
// body, 30c), shock 30c and spring 31c (front on the hub, rear on the body).
PartConfig stock_chassis() {
  std::string cfg = "render 0x1\n" + wheels();
  for (int c = 1; c <= 4; ++c) {
    const int hub = 200 + c, body = 300 + c, strut = c <= 2 ? hub : body;
    cfg += slot(100 + c, 100 + c) + slot(110 + c, hub) + slot(120 + c, hub) + slot(130 + c, hub) +
           slot(350 + c, body) + slot(300 + c, strut) + slot(310 + c, strut);
  }
  auto config = parse_part_config(cfg);
  SLRR_REQUIRE(config.valid && config.errors.empty());
  return config;
}

// The same running gear on a mod's own ids: the brake on 2c01, the
// suspension on 2c02, a second suspension link named by slotrole on 2c03 (its
// class tells nothing), the shock and spring on 2c04 / 2c05 and the lower arm
// on 2c06, named by slotrole. Front struts on the hub, rears on the body.
PartConfig mod_chassis() {
  std::string cfg = "render 0x1\n" + wheels();
  for (int c = 1; c <= 4; ++c) {
    const int base = 2000 + 100 * c, hub = 200 + c, body = 300 + c, strut = c <= 2 ? hub : body;
    cfg += slot(100 + c, 100 + c) + slot(base + 1, hub) + slot(base + 2, hub) +
           slot(base + 3, hub, "slotrole suspension\n") + slot(base + 4, strut) +
           slot(base + 5, strut) + slot(base + 6, 0, ("slotrole arm " + std::to_string(c) + "\n").c_str());
  }
  auto config = parse_part_config(cfg);
  SLRR_REQUIRE(config.valid && config.errors.empty());
  return config;
}

// Awkward masses (kg), so a different summing order would show in the bits.
double stock_mass(int slot) {
  static const std::map<int, double> base{{11, 8.123456789}, {12, 11.7}, {13, 3.3333333},
                                          {30, 2.5000001}, {31, 2.0999999}, {35, 5.55555}};
  const auto found = base.find(slot / 10);
  return found == base.end() ? 0.0 : found->second + .0137 * (slot % 10);
}
// The mod chassis's part on 2c0k carries the stock counterpart's mass.
int stock_counterpart(int mod_slot) {
  const int c = (mod_slot - 2000) / 100, k = mod_slot % 100;
  static const int kinds[] = {0, 110, 120, 130, 300, 310, 350};
  return k >= 1 && k <= 6 ? kinds[k] + c : 0;
}

std::vector<PartCornerInput> stock_parts(bool classes) {
  std::vector<PartCornerInput> parts;
  for (int c = 1; c <= 4; ++c) {
    parts.push_back({100 + c, Role::Unknown, "rim"});
    parts.push_back({110 + c, classes ? Role::Brake : Role::Unknown, "brake"});
    parts.push_back({120 + c, classes ? Role::Suspension : Role::Unknown, "strut"});
    parts.push_back({130 + c, Role::Unknown, "hub_link"});
    parts.push_back({300 + c, classes ? Role::Damper : Role::Unknown, "shock"});
    parts.push_back({310 + c, classes ? Role::Spring : Role::Unknown, "spring"});
    parts.push_back({350 + c, Role::Unknown, "lower_arm"});
  }
  return parts;
}
std::vector<PartCornerInput> mod_parts() {
  std::vector<PartCornerInput> parts;
  for (int c = 1; c <= 4; ++c) {
    const int base = 2000 + 100 * c;
    parts.push_back({100 + c, Role::Unknown, "rim"});
    parts.push_back({base + 1, Role::Brake, "mod_brake"});
    parts.push_back({base + 2, Role::Suspension, "mod_strut"});
    parts.push_back({base + 3, Role::Unknown, "mod_link"});
    parts.push_back({base + 4, Role::Damper, "mod_shock"});
    parts.push_back({base + 5, Role::Spring, "mod_spring"});
    parts.push_back({base + 6, Role::Unknown, "mod_arm"});
  }
  return parts;
}

// #494's formula as it read before #535: fixed stock slot ids per corner.
double legacy_unsprung(size_t corner, bool live_axle, const std::function<double(int)> &mass) {
  const int c = static_cast<int>(corner);
  return mass(111 + c) + (live_axle ? 1.0 : .6) * (mass(121 + c) + mass(131 + c)) +
         .5 * (mass(301 + c) + mass(311 + c) + mass(351 + c));
}
bool same_bits(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }
bool has_note(const PartCornerLayout &layout, const std::string &text) {
  for (const auto &note : layout.notes)
    if (note.find(text) != std::string::npos) return true;
  return false;
}

} // namespace

SLRR_TEST(stock_slot_table_matches_the_stock_chassis) {
  int corner = -1;
  SLRR_REQUIRE(part_stock_slot_role(111, corner) == Role::Brake && corner == 0);
  SLRR_REQUIRE(part_stock_slot_role(124, corner) == Role::Suspension && corner == 3);
  SLRR_REQUIRE(part_stock_slot_role(132, corner) == Role::Suspension && corner == 1);
  SLRR_REQUIRE(part_stock_slot_role(303, corner) == Role::Damper && corner == 2);
  SLRR_REQUIRE(part_stock_slot_role(314, corner) == Role::Spring && corner == 3);
  SLRR_REQUIRE(part_stock_slot_role(351, corner) == Role::Arm && corner == 0);
  for (int other : {101, 115, 125, 201, 305, 341, 501, 0, -1})
    SLRR_REQUIRE(part_stock_slot_role(other, corner) == Role::Unknown && corner == -1);
  SLRR_REQUIRE(part_config_has_stock_corner_slots(stock_chassis()));
  SLRR_REQUIRE(!part_config_has_stock_corner_slots(mod_chassis()));
}

SLRR_TEST(slotrole_lines_parse_and_bad_ones_stay_unknown) {
  const auto config = parse_part_config(
      "render 0x1\nslot 0 0 0 0 0 0 7\nslotrole Damper RL\nslot 0 0 0 0 0 0 8\nslotrole none\n"
      "slot 0 0 0 0 0 0 9\nslotrole wing 1\nslot 0 0 0 0 0 0 10\nslotrole spring 5\n");
  SLRR_REQUIRE(config.valid && config.errors.empty());
  SLRR_REQUIRE(config.slots.size() == 4);
  SLRR_REQUIRE(config.slots[0].role == Role::Damper && config.slots[0].role_corner == 2);
  SLRR_REQUIRE(config.slots[1].role == Role::Ignore && config.slots[1].role_corner == -1);
  SLRR_REQUIRE(config.slots[2].role == Role::Unknown && config.slots[3].role == Role::Unknown);
  SLRR_REQUIRE(config.unknown.size() == 2);
  // Before any slot: unknown, the cfg stays valid.
  const auto early = parse_part_config("slotrole brake 1\nrender 0x1\n");
  SLRR_REQUIRE(early.valid && early.unknown.size() == 1);
}

// The acceptance check for stock cars: the resolution reproduces the slot-id
// formula bit for bit, with and without the parts' classes (no VM).
SLRR_TEST(stock_layout_resolution_equals_the_slot_id_formula) {
  const auto config = stock_chassis();
  for (bool classes : {true, false}) {
    const auto layout = part_resolve_corners(config, stock_parts(classes));
    SLRR_REQUIRE(layout.notes.empty());
    for (size_t c = 0; c < 4; ++c) {
      const int id = static_cast<int>(c) + 1;
      for (bool live : {false, true})
        SLRR_REQUIRE(same_bits(part_corner_unsprung_parts(layout, c, live, stock_mass),
                               legacy_unsprung(c, live, stock_mass)));
      SLRR_REQUIRE(same_bits(part_corner_brake_mass(layout, c, stock_mass), stock_mass(110 + id)));
      SLRR_REQUIRE((layout.dampers[c] == std::vector<int>{300 + id, 310 + id}));
      SLRR_REQUIRE((layout.halves[c] == std::vector<int>{300 + id, 310 + id, 350 + id}));
      SLRR_REQUIRE((layout.suspensions[c] == std::vector<int>{120 + id, 130 + id}));
    }
    for (const auto &part : layout.parts) {
      SLRR_REQUIRE(part.corner_source == PartRoleSource::SlotType);
      SLRR_REQUIRE(part.role_source == (classes && part.part != "hub_link" && part.part != "lower_arm"
                                            ? PartRoleSource::PartClass
                                            : PartRoleSource::StockSlot));
    }
  }
}

SLRR_TEST(stock_layout_with_missing_parts_still_equals_the_formula) {
  const auto config = stock_chassis();
  auto parts = stock_parts(true);
  // The garage took the FL hub part, the FR shock and the RR brake off.
  std::erase_if(parts, [](const PartCornerInput &p) { return p.slot == 121 || p.slot == 302 || p.slot == 114; });
  std::map<int, bool> present;
  for (const auto &p : parts) present[p.slot] = true;
  const auto mass = [&](int s) { return present.count(s) ? stock_mass(s) : 0.0; };
  const auto layout = part_resolve_corners(config, parts);
  for (size_t c = 0; c < 4; ++c)
    for (bool live : {false, true})
      SLRR_REQUIRE(same_bits(part_corner_unsprung_parts(layout, c, live, mass),
                             legacy_unsprung(c, live, mass)));
  SLRR_REQUIRE((layout.dampers[1] == std::vector<int>{312}));
  SLRR_REQUIRE(part_corner_brake_mass(layout, 3, mass) == 0.0);
}

// A chassis whose stock slots carry no slottype still resolves by slot id.
SLRR_TEST(stock_ids_without_slottypes_fall_back_to_the_slot_id) {
  std::string cfg = "render 0x1\n" + wheels();
  for (int c = 1; c <= 4; ++c)
    for (int base : {110, 120, 130, 300, 310, 350}) cfg += slot(base + c, 0);
  const auto config = parse_part_config(cfg);
  SLRR_REQUIRE(config.valid);
  const auto layout = part_resolve_corners(config, stock_parts(false));
  SLRR_REQUIRE(layout.notes.empty());
  for (size_t c = 0; c < 4; ++c)
    SLRR_REQUIRE(same_bits(part_corner_unsprung_parts(layout, c, false, stock_mass),
                           legacy_unsprung(c, false, stock_mass)));
  for (const auto &part : layout.parts)
    SLRR_REQUIRE(part.corner_source == PartRoleSource::StockSlot);
}

// The acceptance check for mods: other slot ids, the same suspension model.
SLRR_TEST(non_stock_layout_gets_the_stock_layouts_suspension_model) {
  const auto stock = part_resolve_corners(stock_chassis(), stock_parts(true));
  const auto mod = part_resolve_corners(mod_chassis(), mod_parts());
  SLRR_REQUIRE(mod.notes.empty());
  const auto mod_mass = [](int s) { return s >= 2000 ? stock_mass(stock_counterpart(s)) : 0.0; };
  for (size_t c = 0; c < 4; ++c) {
    for (bool live : {false, true}) {
      const double a = part_corner_unsprung_parts(stock, c, live, stock_mass);
      const double b = part_corner_unsprung_parts(mod, c, live, mod_mass);
      SLRR_REQUIRE(a > 20 && same_bits(a, b));
    }
    SLRR_REQUIRE(same_bits(part_corner_brake_mass(stock, c, stock_mass),
                           part_corner_brake_mass(mod, c, mod_mass)));
    // The damper curve reads the corner's shock first, as on the stock car.
    const int base = 2000 + 100 * (static_cast<int>(c) + 1);
    SLRR_REQUIRE((mod.dampers[c] == std::vector<int>{base + 4, base + 5}));
    SLRR_REQUIRE(mod.brakes[c].size() == 1 && mod.suspensions[c].size() == 2 && mod.halves[c].size() == 3);
  }
  // Without the stock slots' corner fallback, it is the cfg that places them.
  for (const auto &part : mod.parts) {
    SLRR_REQUIRE(part.corner_source == (part.part == "mod_arm" ? PartRoleSource::Cfg
                                                               : PartRoleSource::SlotType));
    SLRR_REQUIRE(part.role_source != PartRoleSource::StockSlot);
  }
}

// An unsupported layout: running gear on slots that name no corner, and a
// part of no running-gear class on a corner slot. They are left out and the
// once-per-car log names each part and why.
SLRR_TEST(unsupported_layout_is_left_out_and_logged) {
  std::string cfg = "render 0x1\n" + wheels() + slot(101, 101) + slot(4001, 0) + slot(4002, 0) +
                    slot(4003, 201) + slot(4004, 0, "slotrole spring\n") + slot(311, 0, "slotrole none\n");
  const auto config = parse_part_config(cfg);
  SLRR_REQUIRE(config.valid && config.errors.empty());
  const auto layout = part_resolve_corners(
      config, {{101, Role::Unknown, "rim"}, {4001, Role::Brake, "brake_Mod_front"},
               {4002, Role::Damper, "shock_Mod_front"}, {4003, Role::Unknown, "Mod_trim"},
               {4004, Role::Unknown, "spring_Mod"}, {311, Role::Spring, "spring_Stock"}});
  SLRR_REQUIRE(layout.parts.empty());
  for (size_t c = 0; c < 4; ++c)
    SLRR_REQUIRE(part_corner_unsprung_parts(layout, c, false, stock_mass) == 0.0);
  SLRR_REQUIRE(layout.notes.size() == 5);
  SLRR_REQUIRE(has_note(layout, "part brake_Mod_front on slot 4001: ignored: a brake by its part class, "
                                "but the slot names no corner (slottype 0)"));
  SLRR_REQUIRE(has_note(layout, "part shock_Mod_front on slot 4002: ignored: a damper"));
  SLRR_REQUIRE(has_note(layout, "part Mod_trim on slot 4003 on corner 1 (FL): ignored: no running-gear class"));
  SLRR_REQUIRE(has_note(layout, "part spring_Mod on slot 4004: ignored: a spring by its slotrole"));
  SLRR_REQUIRE(has_note(layout, "part spring_Stock on slot 311: ignored (slotrole none)"));
  // The rim on its wheel slot is not running gear to report.
  SLRR_REQUIRE(!has_note(layout, "part rim "));
  const auto lines = part_corner_log_lines("ModCar", layout);
  SLRR_REQUIRE(lines.size() == layout.notes.size());
  SLRR_REQUIRE(lines[0].rfind("[parts] ModCar: part ", 0) == 0);
}

SLRR_TEST(slotrole_and_class_win_over_the_stock_slot_id) {
  // A mod reusing the stock ids differently: its brake on 121 (class), its
  // spring declared on 111 by slotrole, a locator chain for the corner.
  std::string cfg = "render 0x1\n" + wheels() + slot(121, 202) + slot(111, 0, "slotrole spring 2\n") +
                    slot(502, 203) + slot(5000, 502);
  const auto config = parse_part_config(cfg);
  SLRR_REQUIRE(config.valid);
  const auto layout = part_resolve_corners(
      config, {{121, Role::Brake, "brake_on_hub"}, {111, Role::Unknown, "spring_x"},
               {5000, Role::Damper, "shock_on_locator"}});
  SLRR_REQUIRE(layout.parts.size() == 3);
  SLRR_REQUIRE((layout.brakes[1] == std::vector<int>{121}));
  SLRR_REQUIRE((layout.halves[1] == std::vector<int>{111}) && (layout.dampers[1] == std::vector<int>{111}));
  SLRR_REQUIRE((layout.dampers[2] == std::vector<int>{5000}));
  // 121's slottype puts it on corner 2 while its stock id says corner 1: noted.
  SLRR_REQUIRE(has_note(layout, "part brake_on_hub on slot 121: its slottype puts it on corner 2 (FR)"));
}

int main() {
  const slrr::standalone::Test tests[] = {
      stock_slot_table_matches_the_stock_chassis,
      slotrole_lines_parse_and_bad_ones_stay_unknown,
      stock_layout_resolution_equals_the_slot_id_formula,
      stock_layout_with_missing_parts_still_equals_the_formula,
      stock_ids_without_slottypes_fall_back_to_the_slot_id,
      non_stock_layout_gets_the_stock_layouts_suspension_model,
      unsupported_layout_is_left_out_and_logged,
      slotrole_and_class_win_over_the_stock_slot_id,
  };
  return slrr::standalone::run("part_roles", tests);
}
