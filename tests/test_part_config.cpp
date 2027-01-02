#include "standalone_test.hpp"

#include "slrr/part_config.hpp"
#include "slrr/wheel_mount.hpp"

#include <cmath>
#include <cstring>
#include <string>

namespace {

const slrr::PartBody& body_at(const slrr::PartConfig& config, size_t index) {
  SLRR_REQUIRE(index < config.bodies.size());
  return config.bodies[index];
}

}  // namespace

SLRR_TEST(part_matrix_rounds_products_before_adding_them) {
  // The two products in the X coordinate are +/-(1 - 2^-26).
  // Each rounds to +/-1 in binary32. Contracting only the second multiply
  // with the sum leaves a residual that can alter a scene pose (#55).
  constexpr float step = 1.f / 8192;
  auto parent = slrr::part_pose_matrix({});
  auto child = slrr::part_pose_matrix({});
  parent[0] = -(1.f + step);
  parent[4] = 1.f + step;
  child[12] = child[13] = 1.f - step;
  const auto world = slrr::part_matrix_multiply(parent, child);
  SLRR_REQUIRE(world[12] == 0.f);
}

SLRR_TEST(part_pose_preserves_matrix_product_rounding) {
  // Include the two fast paths and signed zeros. Check the byte layout
  // used by mesh and shadow caches, including the translation.
  for (float yaw : {0.f, -.63f, 2.28f})
    for (float pitch : {-0.f, -.2f, 1.6f})
      for (float roll : {0.f, -.75f, 2.7f}) {
        auto y = slrr::part_pose_matrix({}), x = y, z = y;
        y[0] = y[10] = std::cos(yaw);
        y[2] = -std::sin(yaw);
        y[8] = std::sin(yaw);
        x[5] = x[10] = std::cos(pitch);
        x[6] = std::sin(pitch);
        x[9] = -std::sin(pitch);
        z[0] = z[5] = std::cos(roll);
        z[1] = std::sin(roll);
        z[4] = -std::sin(roll);
        auto expected = slrr::part_matrix_multiply(slrr::part_matrix_multiply(y, x), z);
        expected[12] = 1.f;
        expected[13] = -2.f;
        expected[14] = 3.f;
        const auto pose = slrr::part_pose_matrix({{1.f, -2.f, 3.f}, {yaw, pitch, roll}});
        SLRR_REQUIRE(std::memcmp(expected.data(), pose.data(), 16 * sizeof(float)) == 0);
      }
}

SLRR_TEST(part_config_preserves_camera_lenses_and_attachment) {
  const auto config = slrr::parse_part_config(
      "camera -0.4 1 0 0 0 0 78\ncamera 0 1 0 0 0 0\ncamera 0 1 0 0 0 0 -1\n"
      "ext_camera 110 0,1.8,0 0,1,-2 1,-2,3 6\nrender 0x123\n");
  SLRR_REQUIRE(config.cameras.size() == 3 && config.cameras[0].fov == 78.f);
  SLRR_REQUIRE(config.cameras[1].fov == 90.f && config.cameras[2].fov == 90.f);
  SLRR_REQUIRE(config.ext_camera.set && config.ext_camera.attach[1] == -2.f);
}

SLRR_TEST(part_config_reads_native_box_sphere_and_mesh_bodies) {
  const auto config = slrr::parse_part_config(
      "body 1 2 3 0.1 0.2 0.3 0 box 0.05 3 0.05\n"
      "body 0 1 0 0 0 0 2 sphere 0.75\n"
      "body 0 0 0 0 0 0 1 physics\\tree.scx\n"
      "nocollision\n"
      "render 0x123\n");
  SLRR_REQUIRE(config.errors.empty());
  SLRR_REQUIRE(config.bodies.size() == 3);

  const auto& box = body_at(config, 0);
  SLRR_REQUIRE(box.shape == slrr::PartBodyShape::Box);
  SLRR_REQUIRE(box.collision);
  SLRR_REQUIRE(std::fabs(box.pose.position[0] - 1.f) < 1e-6f);
  SLRR_REQUIRE(std::fabs(box.pose.rotation[2] - .3f) < 1e-6f);
  SLRR_REQUIRE(std::fabs(box.box_half[0] - .05f) < 1e-6f);
  SLRR_REQUIRE(std::fabs(box.box_half[1] - 3.f) < 1e-6f);
  SLRR_REQUIRE(std::fabs(box.box_half[2] - .05f) < 1e-6f);

  const auto& sphere = body_at(config, 1);
  SLRR_REQUIRE(sphere.shape == slrr::PartBodyShape::Sphere);
  SLRR_REQUIRE(sphere.collision);
  SLRR_REQUIRE(std::fabs(sphere.sphere_radius - .75f) < 1e-6f);
  SLRR_REQUIRE(std::fabs(config.mass - 3.f) < 1e-6f);

  const auto& mesh = body_at(config, 2);
  SLRR_REQUIRE(mesh.shape == slrr::PartBodyShape::Mesh);
  SLRR_REQUIRE(!mesh.collision);
  SLRR_REQUIRE(mesh.collision_mesh.empty());
}

SLRR_TEST(part_config_keeps_the_mass_of_malformed_native_primitives) {
  // A bad extent must not drop the body: its mass still counts, as it did
  // before shapes were parsed, and the CFG stays valid.
  for (const char* line : {"body 0 0 0 0 0 0 40 box 1 0 1\n", "body 0 0 0 0 0 0 40 box 1 1\n",
                           "body 0 0 0 0 0 0 40 box 1 x 1\n", "body 0 0 0 0 0 0 40 sphere\n",
                           "body 0 0 0 0 0 0 40 sphere -2\n"}) {
    const auto config = slrr::parse_part_config(std::string(line) + "render 0x123\n");
    SLRR_REQUIRE(config.errors.empty());
    SLRR_REQUIRE(config.valid);
    SLRR_REQUIRE(config.bodies.size() == 1);
    SLRR_REQUIRE(config.bodies[0].shape == slrr::PartBodyShape::None);
    SLRR_REQUIRE(config.mass == 40.f);
    SLRR_REQUIRE(config.unknown.size() == 1);
  }
}

SLRR_TEST(part_config_keeps_unknown_body_shapes_compatible) {
  const auto config = slrr::parse_part_config(
      "body 0 0 0 0 0 0 0 capsule 1 2\n"
      "render 0x123\n");
  SLRR_REQUIRE(config.errors.empty());
  SLRR_REQUIRE(config.bodies.size() == 1);
  SLRR_REQUIRE(config.bodies[0].shape == slrr::PartBodyShape::None);
  SLRR_REQUIRE(config.bodies[0].collision);
}

SLRR_TEST(part_config_reads_wing_panels_like_the_exe) {
  std::string source =
      "wing\t4\t0.0 0.0168 -0.3309\t0.0 0.9437 -0.2005\t49.53 -0.250 0.666\n"
      "wing 4 1 2 3 0 0 0 7.5\n"
      "wing 4 x\n"
      "wing\n";
  for (int i = 0; i < 20; ++i) source += "wing 4 0 0 0 0 1 0 1 0.25 0.666\n";
  const auto config = slrr::parse_part_config(source + "render 0x123\n");
  SLRR_REQUIRE(config.errors.empty());
  SLRR_REQUIRE(config.valid);
  SLRR_REQUIRE(config.wings.size() == 16);  // the EXE's per-part capacity

  // The normal is normalised; area and suction are kept as magnitudes.
  const auto& hood = config.wings[0];
  SLRR_REQUIRE(hood.type == 4);
  SLRR_REQUIRE(std::fabs(hood.position[2] + .3309f) < 1e-6f);
  const float length = std::hypot(.9437f, .2005f);
  SLRR_REQUIRE(std::fabs(hood.normal[1] - .9437f / length) < 1e-6f);
  SLRR_REQUIRE(std::fabs(hood.normal[2] + .2005f / length) < 1e-6f);
  SLRR_REQUIRE(std::fabs(hood.area - 49.53f) < 1e-4f);
  SLRR_REQUIRE(std::fabs(hood.suction - .25f) < 1e-6f);
  SLRR_REQUIRE(std::fabs(hood.exponent - .666f) < 1e-6f);

  // sscanf defaults: a zero normal stays zero, a missing exponent is 1, and
  // a line that stops after its type is still a (forceless) panel.
  const auto& short_line = config.wings[1];
  SLRR_REQUIRE(short_line.normal == (std::array<float, 3>{0.f, 0.f, 0.f}));
  SLRR_REQUIRE(short_line.area == 7.5f && short_line.suction == 0.f);
  SLRR_REQUIRE(short_line.exponent == 1.f);
  SLRR_REQUIRE(config.wings[2].type == 4 && config.wings[2].area == 0.f);
  SLRR_REQUIRE(config.wings[3].type == 4);
}

SLRR_TEST(part_config_recovers_wing_faces_and_areas_like_the_calculator) {
  const auto config = slrr::parse_part_config(
      "wing 4 0 0 0 0 1 0 15.0 -0.250 0.666\n"   // SLRR surface: 30 × m²
      "wing 4 0 0 0 0 1 0 18.0 0.250 0.667\n"    // SLRR wing: 90 × m²
      "wing 4 0 0 0 0 1 0 1.27 -0.3 2.0\n"       // CRC surface: 1.27 × m²
      "wing 5 0 0 0 0 1 0 2.54 -2.54 1.5\n"      // CRC wing
      "render 0x123\n");
  SLRR_REQUIRE(config.wings.size() == 4);
  const bool airfoil[] = {false, true, false, true};
  const float area[] = {.5f, .2f, 1.f, 2.f};
  for (size_t i = 0; i < 4; ++i) {
    SLRR_REQUIRE(slrr::part_wing_is_airfoil(config.wings[i]) == airfoil[i]);
    SLRR_REQUIRE(std::fabs(slrr::part_wing_area(config.wings[i]) - area[i]) < 1e-5f);
  }
}

SLRR_TEST(part_config_reads_the_damage_strength) {
  // #793: `damage <strength>` (EXE handler 0x46CF50); 0 when absent or not
  // a positive number, and a bad value does not lose the part.
  const auto mirror = slrr::parse_part_config("category 2\ndamage\t\t0.20\nrender 0x1\n");
  SLRR_REQUIRE(mirror.errors.empty());
  SLRR_REQUIRE(std::fabs(mirror.damage - .2f) < 1e-6f);
  SLRR_REQUIRE(mirror.damage_scale(.1f) == .5);
  SLRR_REQUIRE(slrr::parse_part_config("damage 0.10\n").damage_scale(.1f) == 1.);
  for (const char* line : {"", "damage", "damage x", "damage 2x", "damage 0",
                           "damage -1", "damage nan", "damage inf", "damage 1e60"}) {
    const auto bad = slrr::parse_part_config(std::string("category 2\n") + line + "\nrender 0x1\n");
    SLRR_REQUIRE(bad.valid && bad.errors.empty() && bad.category == 2);
    SLRR_REQUIRE(bad.damage == 0.f && bad.damage_scale(10.f) == 1.);
  }
}

SLRR_TEST(part_config_scales_mount_loss_relative_to_stock) {
  const auto stock = slrr::parse_part_config("damage 10\n");
  const auto weak = slrr::parse_part_config("damage 5\n");
  const auto strong = slrr::parse_part_config("damage 20\n");
  for (const auto& tuning : {slrr::physics::WheelMountTuning{}, slrr::physics::kEngineMountTuning}) {
    const auto hit = [&](const slrr::PartConfig& part, float health = 1.f) {
      return slrr::physics::wheel_mount_condition(
          health, 0, tuning.energy * .5 * part.damage_scale(10.f), 0, tuning);
    };
    SLRR_REQUIRE(hit(weak) == 0.f);
    SLRR_REQUIRE(hit(stock) == .5f);
    SLRR_REQUIRE(hit(strong) == .75f);
    SLRR_REQUIRE(hit(strong, hit(strong)) == hit(stock));
  }
}

int main() {
  const slrr::standalone::Test tests[] = {
      part_matrix_rounds_products_before_adding_them,
      part_pose_preserves_matrix_product_rounding,
      part_config_preserves_camera_lenses_and_attachment,
      part_config_reads_native_box_sphere_and_mesh_bodies,
      part_config_keeps_the_mass_of_malformed_native_primitives,
      part_config_keeps_unknown_body_shapes_compatible,
      part_config_reads_wing_panels_like_the_exe,
      part_config_recovers_wing_faces_and_areas_like_the_calculator,
      part_config_reads_the_damage_strength,
      part_config_scales_mount_loss_relative_to_stock,
  };
  return slrr::standalone::run("part_config", tests);
}
