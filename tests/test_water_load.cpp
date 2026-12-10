// Standalone check of the map water's buoyancy and drag on a body (#748).
// Build by hand from the repository root, like test_vehicle_dynamics:
//   cl /std:c++20 /EHsc /O2 /Iinclude /Itests tests/test_water_load.cpp
//      src/physics/vehicle_dynamics.cpp src/physics/tire_model.cpp
//      src/physics/brake_system.cpp src/physics/tyre_thermal.cpp
//      src/physics/suspension_geometry.cpp
#include "standalone_test.hpp"

#include "slrr/vehicle_dynamics.hpp"

#include <cmath>
#include <cstdio>

using namespace slrr::physics;

int main() {
  RigidBody body;
  body.configure(500, {-.5, -.5, -.5}, {.5, .5, .5}, {0, 0, 0});
  Water water;
  water.present = true;
  water.point = {0, 0, 0};
  water.normal = {0, 1, 0};
  water.density = 300;
  water.viscosity = 50;
  // Half under the surface: half the box's volume floats it.
  auto load = water_load(water, body);
  SLRR_REQUIRE(std::abs(load.force.y - 300 * 9.81 * .5) < 1e-6 && std::abs(load.force.x) < 1e-9);
  // The submerged half's centre is below the body's: no torque upright.
  SLRR_REQUIRE(load.torque.length() < 1e-6);
  // Wholly above: nothing.
  body.position = {0, 2, 0};
  SLRR_REQUIRE(water_load(water, body).force.length() == 0);
  // Wholly under and moving: full buoyancy and a drag against the motion.
  body.position = {0, -3, 0};
  body.velocity = {2, 0, 0};
  load = water_load(water, body);
  SLRR_REQUIRE(std::abs(load.force.y - 300 * 9.81) < 1e-6 && std::abs(load.force.x + 50 * 2) < 1e-6);
  // A limit takes the water away on the side its normal points to.
  water.limits.push_back({Vec3{0, 0, -1}, Vec3{0, 0, 1}});
  SLRR_REQUIRE(water_load(water, body).force.length() == 0);
  body.position = {0, -3, -5};
  SLRR_REQUIRE(water_load(water, body).force.y > 0);
  // A tilted body floats off-centre: the torque rights it.
  body.position = {.3, 0, -5};
  body.velocity = {};
  body.orientation = Quaternion{0, 0, std::sin(.2), std::cos(.2)};
  load = water_load(water, body);
  SLRR_REQUIRE(load.force.y > 0 && std::isfinite(load.torque.z));
  std::puts("PASS water buoyancy by submerged volume, viscous drag, limits");
}
