// Structured crash (#576): the load path and the saved dent cage.
#include "standalone_test.hpp"

#include "slrr/crash_structure.hpp"
#include "slrr/deformation_cage.hpp"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

using slrr::physics::crash_load_path;
using slrr::physics::CrashMember;
using slrr::physics::DeformationCage;
using slrr::physics::Vec3;

CrashMember member(CrashMember::Kind kind, Vec3 lo, Vec3 hi, double force, double travel, const char* name) {
  CrashMember m;
  m.kind = kind;
  m.minimum = lo;
  m.maximum = hi;
  m.force = force;
  m.travel = travel;
  m.name = name;
  return m;
}

// A car's nose seen along +z: bumper, crush zone, engine, cabin.
std::vector<CrashMember> nose() {
  return {
      member(CrashMember::Kind::Panel, {-.8, -.6, -2.0}, {.8, -.1, -1.9}, 60e3, .1, "bumper"),
      member(CrashMember::Kind::Rail, {-.7, -.6, -1.9}, {.7, .1, -1.2}, 300e3, .55, "rails"),
      member(CrashMember::Kind::Hard, {-.3, -.6, -1.6}, {.3, -.2, -1.3}, 0, .35, "engine"),
      member(CrashMember::Kind::Cabin, {-.5, -.6, -1.2}, {.5, .6, 1.0}, 2e6, 0, "cabin"),
  };
}

SLRR_TEST(a_small_hit_dents_the_bumper_and_rails_only) {
  auto members = nose();
  const auto result = crash_load_path(members, {0, -.3, -2.0}, {0, 0, 1}, 10e3);
  SLRR_REQUIRE(result.depth > .01 && result.depth < .15);
  SLRR_REQUIRE(result.cabin < 1);
  for (const auto& share : result.shares) SLRR_REQUIRE(members[share.member].name != std::string("engine"));
}

SLRR_TEST(the_engine_stops_the_dent_and_the_cabin_takes_the_rest) {
  auto members = nose();
  const auto result = crash_load_path(members, {0, -.3, -2.0}, {0, 0, 1}, 400e3);
  // Engine face 0.4 m in, pushed back 0.35 m: the dent stops at 0.75 m.
  SLRR_REQUIRE(std::abs(result.depth - .75) < .02);
  SLRR_REQUIRE(result.cabin > 0);
  bool engine = false;
  for (const auto& share : result.shares) engine |= members[share.member].name == std::string("engine");
  SLRR_REQUIRE(engine);
}

SLRR_TEST(a_dented_member_has_less_left_for_the_next_hit) {
  auto members = nose();
  const auto first = crash_load_path(members, {0, -.3, -2.0}, {0, 0, 1}, 30e3);
  const auto second = crash_load_path(members, {0, -.3, -2.0}, {0, 0, 1}, 30e3);
  SLRR_REQUIRE(members[0].crushed > 0);
  SLRR_REQUIRE(second.depth > 0 && first.depth > 0);
}

SLRR_TEST(air_before_the_first_member_is_not_a_dent) {
  auto members = nose();
  // From 0.5 m in front of the bumper: the same dent as from its face.
  auto again = nose();
  const auto at_face = crash_load_path(members, {0, -.3, -2.0}, {0, 0, 1}, 10e3);
  const auto ahead = crash_load_path(again, {0, -.3, -2.5}, {0, 0, 1}, 10e3);
  SLRR_REQUIRE(std::abs(at_face.depth - ahead.depth) < 1e-6);
}

SLRR_TEST(a_saved_cage_restores_its_dent) {
  DeformationCage cage({-.8, -.6, -2}, {.8, .6, 2}, 1200);
  cage.crush({0, 0, -2}, {0, 0, 1}, .3, .8);
  for (int k = 0; k < 120; ++k) cage.advance(1);
  const Vec3 probe{0, 0, -1.9};
  const Vec3 before = cage.displacement(probe);
  std::printf("dent %.4f\n", before.length());
  SLRR_REQUIRE(before.length() > .005);
  const auto copy = DeformationCage::restore(cage.serialize());
  SLRR_REQUIRE(copy != nullptr);
  const Vec3 after = copy->displacement(probe);
  SLRR_REQUIRE((after - before).length() < 1e-3);
  SLRR_REQUIRE(!copy->active());
  SLRR_REQUIRE(DeformationCage::restore("nonsense") == nullptr);
}

SLRR_TEST(a_saved_panel_cage_keeps_its_form) {
  DeformationCage panel({-.7, -.1, -1.8}, {.7, .2, -.8}, 12, {0, 0, -.9}, true);
  panel.crush({0, .2, -1.7}, {0, -1, 0}, .1, .4);
  for (int k = 0; k < 60; ++k) panel.advance(1);
  const auto text = panel.serialize();
  const auto copy = DeformationCage::restore(text);
  SLRR_REQUIRE(copy != nullptr);
  SLRR_REQUIRE(copy->serialize().substr(0, 12) == text.substr(0, 12));
}

}  // namespace

int main() {
  const slrr::standalone::Test tests[] = {
      a_small_hit_dents_the_bumper_and_rails_only,
      the_engine_stops_the_dent_and_the_cabin_takes_the_rest,
      a_dented_member_has_less_left_for_the_next_hit,
      air_before_the_first_member_is_not_a_dent,
      a_saved_cage_restores_its_dent,
      a_saved_panel_cage_keeps_its_form,
  };
  return slrr::standalone::run("crash_structure", tests);
}
