// Standalone checks for the tyre model and the car solver on flat ground.
// Build by hand like the other standalone tests, from the repository root:
//   g++ -std=c++20 -O2 -Iinclude -Itests tests/test_vehicle_dynamics.cpp
//       src/physics/vehicle_dynamics.cpp src/physics/tire_model.cpp
//       src/physics/brake_system.cpp src/physics/tyre_thermal.cpp
//       src/physics/suspension_geometry.cpp
//       -o test_vehicle_dynamics
#include "standalone_test.hpp"

#include "slrr/brake_balance.hpp"
#include "slrr/steering_feedback.hpp"
#include "slrr/suspension_geometry.hpp"
#include "slrr/tire_model.hpp"
#include "slrr/vehicle_dynamics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace {
using namespace slrr::physics;

// Tyre.java for a W-mm tyre of the given compound friction (street 1.495,
// sport 1.559, supersport 1.687): the width scales the script friction.
TireParameters tyre(double width, double compound = 1.559) {
  TireParameters t;
  t.friction = compound * (.5 + .5 * width / 275) * 1.3;
  t.maximum_load = 6500;
  t.load_smoothing = .4;
  return t;
}

double peak_lateral(const TireParameters& t, double load) {
  double best = 0;
  for (double angle = .005; angle < .5; angle += .005)
    best = std::max(best, std::abs(tire_forces(load, 1, 20, 20, 20 * std::tan(angle), t).lateral));
  return best;
}

// A 1300 kg saloon: four sprung wheels, rear drive, Baiern-like geometry.
struct Car {
  VehicleDynamics dynamics;
  explicit Car(bool instant_centers = true, double friction_scale = 1,
               double side_rise = .1, double side_run = 1.5) {
    dynamics.body.configure(1300, {-.85, .15, -2.2}, {.85, 1.4, 2.2}, {0, .45, .1},
                            {550, 2300, 2200});
    const double x[] = {-.75, .75, -.75, .75}, z[] = {-1.3, -1.3, 1.35, 1.35};
    for (int i = 0; i < 4; ++i) {
      auto& w = dynamics.wheels[i];
      w.enabled = true;
      w.center = {x[i], .31, z[i]};
      w.radius = .31;
      w.anchor = .35;
      w.rest = .478;
      w.minimum = .25;
      w.maximum = .45;
      w.spring = 25000;
      w.bump_damping = w.rebound_damping = 1500;
      w.unsprung = 25;
      const double side = i % 2 ? -1 : 1;
      w.front_instant_center = w.side_instant_center = instant_centers;
      w.front_center_offset = {side * 1.446, -.025, 0};
      w.side_center_offset = {0, side_rise, i < 2 ? side_run : -side_run};
      auto& d = dynamics.drive.wheels[i];
      d.weight = i < 2 ? 0 : 1;
      d.brake = 2000;
      d.handbrake = i < 2 ? 0 : 2000;
      d.tyre = tyre(205);
      d.tyre.friction *= friction_scale;
    }
    auto& drive = dynamics.drive;
    drive.gears = 5;
    const double ratios[] = {0, 12.9, 7.9, 5.6, 4.4, 3.6, 0, -12};
    std::copy(std::begin(ratios), std::end(ratios), drive.ratios.begin());
    drive.idle = 800;
    drive.limit = 7000;
    drive.inertia = .38;
    drive.brake_scale = drive.handbrake_scale = 1;
    drive.engaged = drive.automatic_shift = drive.auto_clutch = true;
    drive.torque = [](double rpm) { return std::clamp(150 + rpm * .02, 0., 235.); };
    dynamics.engine_running = true;
    dynamics.engine_omega = 800 / 9.549;
    Matrix frame{};
    frame[0] = frame[5] = frame[10] = frame[15] = 1;
    frame[13] = .05f;
    dynamics.body.set_frame(frame);
  }
  void run(double seconds, double throttle, double brake, double steer) {
    const Terrain flat = [](double, double, double, GroundHit& hit) {
      hit = {};
      return true;
    };
    auto& drive = dynamics.drive;
    drive.throttle = throttle;
    drive.brake = brake;
    for (int i = 0; i < 2; ++i) drive.wheels[i].steer = steer;
    for (double t = 0; t < seconds; t += 1. / 60) dynamics.advance(1. / 60, flat);
  }
  double up() const { return dynamics.body.orientation.rotate({0, 1, 0}).y; }
  double roll() const {
    const auto& o = dynamics.body.orientation;
    return std::atan2(o.rotate({1, 0, 0}).y, o.rotate({0, 1, 0}).y);
  }
  double speed() const { return dynamics.body.velocity.length(); }
};

const Terrain flat_ground = [](double, double, double, GroundHit& hit) {
  hit = {};
  return true;
};

// Extended, contacting massless suspensions with no current spring load. The
// chassis and bump stops stay clear of the floor, isolating a bar from tyre
// and rest friction and from the existing spring and support solvers.
VehicleDynamics anti_roll_fixture() {
  VehicleDynamics car;
  car.body.configure(1200, {-.85, .4, -1.5}, {.85, 1.4, 1.5}, {0, .75, 0},
                     {1000, 1500, 1800});
  car.body.position = {0, .75, 0};
  for (size_t i = 0; i < car.wheels.size(); ++i) {
    auto& w = car.wheels[i];
    w.enabled = true;
    w.center = {i % 2 ? .75 : -.75, .4, i < 2 ? -1.0 : 1.0};
    w.radius = .3;
    w.anchor = .3;
    w.rest = .25;
    w.minimum = .1;
    w.maximum = .8;
    w.spring = 10000;
  }
  return car;
}

void set_roll(VehicleDynamics& car, double angle) {
  car.body.orientation = {0, 0, std::sin(angle * .5), std::cos(angle * .5)};
}

void one_step(VehicleDynamics& car, const Terrain& terrain = flat_ground) {
  SLRR_REQUIRE(car.advance(VehicleDynamics::timestep, terrain) == 1);
}

Vec3 anti_roll_hardpoint(const VehicleDynamics& car, size_t corner) {
  const auto& w = car.wheels[corner];
  const Vec3 local = w.center - w.down.normalized() * w.anchor_length();
  return car.body.position + car.body.orientation.rotate(local - car.body.center);
}

Vec3 couple_momentum(const VehicleDynamics& before, size_t axle, double force) {
  const Vec3 span = anti_roll_hardpoint(before, 2 * axle) -
                    anti_roll_hardpoint(before, 2 * axle + 1);
  return span.cross({0, force, 0}) *
         (VehicleDynamics::timestep * std::exp(-.015 * VehicleDynamics::timestep));
}

void require_same_body(const RigidBody& a, const RigidBody& b) {
  SLRR_REQUIRE((a.position - b.position).length() == 0);
  SLRR_REQUIRE((a.velocity - b.velocity).length() == 0);
  SLRR_REQUIRE((a.momentum - b.momentum).length() == 0);
  SLRR_REQUIRE(a.orientation.x == b.orientation.x);
  SLRR_REQUIRE(a.orientation.y == b.orientation.y);
  SLRR_REQUIRE(a.orientation.z == b.orientation.z);
  SLRR_REQUIRE(a.orientation.w == b.orientation.w);
}

// Frictionless flat ground: a corner's load acts only along the normal, with
// no tyre or rest friction, so a bar's effect on the body is isolated.
const Terrain slick_ground = [](double, double, double, GroundHit& hit) {
  hit = {};
  hit.surface.friction = 0;
  return true;
};

// The anti_roll_fixture with its springs carrying the body: every corner is
// compressed 5 cm (3 kN of a 11.8 kN car), so a bar can move load either way
// between an axle's two tyres without lifting one. unsprung > 0 selects the
// linked wheel (#469/#494) that player cars use, whose travel rate the bar's
// damping reads.
VehicleDynamics loaded_anti_roll_fixture(double unsprung = 0) {
  auto car = anti_roll_fixture();
  for (auto& w : car.wheels) {
    w.rest = .45;
    w.spring = 60000;
    w.unsprung = unsprung;
  }
  return car;
}

// A linked fixture at rest: two seconds on the ground with dampers, so
// every tyre carries its static load and every corner its contact.
VehicleDynamics settled(VehicleDynamics car) {
  for (auto& w : car.wheels) w.bump_damping = w.rebound_damping = 3000;
  for (int i = 0; i < 2000; ++i) one_step(car);
  for (const auto& s : car.state) SLRR_REQUIRE(s.contact && s.force > 1000 && std::abs(s.speed) < 1e-3);
  SLRR_REQUIRE(car.body.velocity.length() < 1e-3 && car.body.omega().length() < 1e-3);
  return car;
}

// The bar acts from the last step's travel (#564). A fresh state has no
// contact, so the first step is identical with or without a bar; a settled
// car is seeded with its bar still off. Either way the seed step leaves the
// travel of the motion just imposed, and the next one is the step under test.
void seed_anti_roll(VehicleDynamics& car, VehicleDynamics& baseline,
                    const Terrain& terrain = flat_ground) {
  one_step(baseline, terrain);
  one_step(car, terrain);
  require_same_body(car.body, baseline.body);
}

// The force update_jacking adds to the axle's left corner and takes off its
// right one, from the state the last step left: stiffness on the right corner's
// extension past its rest length minus the left's, damping on their travel
// rates, capped at half the car's weight.
double anti_roll_force(const VehicleDynamics& car, size_t axle) {
  const size_t left = axle * 2, right = left + 1;
  const double stiffness = car.anti_roll[axle].stiffness, damping = car.anti_roll[axle].damping;
  const double deflection = (car.state[right].length - car.wheels[right].rest) -
                            (car.state[left].length - car.wheels[left].rest);
  const double rate = car.state[right].speed - car.state[left].speed;
  const double limit = .5 * car.body.mass * 9.81;
  return std::clamp(stiffness * deflection + damping * rate, -limit, limit);
}

void require_bar_jacking(const VehicleDynamics& car, const VehicleDynamics& baseline,
                         size_t axle, double force) {
  for (size_t i = 0; i < car.state.size(); ++i) {
    const double expected = i / 2 != axle ? 0 : i % 2 ? -force : force;
    SLRR_REQUIRE(std::abs(car.state[i].jacking - baseline.state[i].jacking - expected) < 1e-9);
  }
}

}  // namespace

SLRR_TEST(tyre_grip_follows_the_tyre_script) {
  // A wider tyre of the same compound grips more; a softer compound too.
  SLRR_REQUIRE(peak_lateral(tyre(245), 3500) > peak_lateral(tyre(195), 3500) * 1.08);
  SLRR_REQUIRE(peak_lateral(tyre(205, 1.687), 3500) > peak_lateral(tyre(205, 1.495), 3500) * 1.08);
  // Pin a sample of the Magic Formula lateral curve (#418): stock tyre,
  // 3500 N, 5.7 degrees of slip angle.
  const auto reference = tire_forces(3500, 1, 20, 20, 2, TireParameters{});
  SLRR_REQUIRE(reference.longitudinal == 0);
  SLRR_REQUIRE(std::abs(reference.lateral + 3936.641786) < 1e-5);  // #510 slide share
}

SLRR_TEST(tyre_stiffness_and_sliction_shape_the_curve) {
  auto soft = tyre(205), stiff = tyre(205);
  soft.stiffness = 10;
  stiff.stiffness = 30;
  const auto small = [](const TireParameters& t) {
    return std::abs(tire_forces(3000, 1, 60, 60, 60 * std::tan(.01), t).lateral);
  };
  // Above the stock 17.68 the slope grows with the square root (#418): 30
  // acts as 23.
  SLRR_REQUIRE(small(stiff) > small(soft) * 2.2);
  auto capped = stiff, above_cap = stiff;
  capped.stiffness = 60;  // the clamp
  above_cap.stiffness = 600;
  SLRR_REQUIRE(std::abs(small(capped) - small(above_cap)) < 1e-9);
  // sliction is the slide/grip ratio (#383): a low one loses most of the
  // peak in a full slide, 1 or more keeps it.
  auto low = tyre(205), high = low;
  low.sliction = .4;
  high.sliction = 1.2;
  const auto sliding = [](const TireParameters& t) {
    return std::abs(tire_forces(3000, 1, 20, 20, 20 * std::tan(1.4), t).lateral);
  };
  // Only 60 % of the script's drop applies (#510): sliction 0.4 keeps 0.64.
  SLRR_REQUIRE(sliding(low) < sliding(high) * .75);
  // The slide is 116 m/s fast: the full sliding-speed loss applies (#522).
  SLRR_REQUIRE(sliding(high) > peak_lateral(high, 3000) * .97 * .88);
  SLRR_REQUIRE(sliding(low) < peak_lateral(low, 3000) * .75);
}

SLRR_TEST(tyre_load_capacity_has_progressive_efficiency) {
  auto t = tyre(205);
  const double low = peak_lateral(t, 2000), high = peak_lateral(t, 13000);
  SLRR_REQUIRE(high > peak_lateral(t, 9000));
  SLRR_REQUIRE(high / 13000 < low / 2000);
  // Without setMaxLoad the nominal load is 4000 N (#418): the friction still
  // falls with load, as for a tyre rated at 8000 N.
  auto unrated = t, rated = t;
  unrated.maximum_load = 0;
  rated.maximum_load = 8000;
  SLRR_REQUIRE(std::abs(peak_lateral(unrated, 13000) - peak_lateral(rated, 13000)) < 1e-9);
  SLRR_REQUIRE(peak_lateral(unrated, 13000) / peak_lateral(unrated, 2000) < 6.5);
}

SLRR_TEST(wheelspin_uses_up_cornering_grip) {
  const auto t = tyre(205);
  const double cornering = std::abs(tire_forces(3000, 1, 20, 20, 20 * std::tan(.08), t).lateral);
  const double spinning = std::abs(tire_forces(3000, 1, 30, 20, 20 * std::tan(.08), t).lateral);
  // The intended reference curve reduces lateral response before the
  // ellipse limit; it does not promise the old curve's 60% ratio.
  SLRR_REQUIRE(spinning < cornering * .8);
}

SLRR_TEST(camber_leaning_into_the_force_adds_grip) {
  // Lateral speed to +side, force to -side (#418). A tyre whose top leans
  // to -side (negative camber on the outside of the turn) adds camber
  // thrust; leaning the other way takes it off, and either loses peak grip
  // when it leans far.
  const auto t = tyre(205);
  constexpr double degree = std::numbers::pi / 180;
  const auto lateral = [&](double camber) {
    return -tire_forces(3500, 1, 20, 20, 20 * std::tan(4 * degree), t, camber).lateral;
  };
  SLRR_REQUIRE(lateral(-3 * degree) > lateral(0) * 1.02);
  SLRR_REQUIRE(lateral(3 * degree) < lateral(0) * .98);
  // Camber thrust at zero slip angle, towards the side the top leans to.
  SLRR_REQUIRE(tire_forces(3500, 1, 20, 20, 0, t, 3 * degree).lateral > 100);
  SLRR_REQUIRE(tire_forces(3500, 1, 20, 20, 0, t, -3 * degree).lateral < -100);
  // A parked or barely rolling tyre is not pushed sideways by its camber.
  SLRR_REQUIRE(tire_forces(3500, 1, 0, 0, 0, t, 3 * degree).lateral == 0);
  // Far over (a wheel lying down) keeps a quarter of its grip at most.
  const auto limits = tire_friction_limits(3500, 1, t, 1.2);
  SLRR_REQUIRE(limits.lateral <= tire_friction_limits(3500, 1, t).lateral * .25 + 1e-9);
}

SLRR_TEST(aligning_torque_turns_the_tyre_towards_its_travel) {
  // Mz (#458): lateral speed to +side, force to -side, and the moment turns
  // the heading towards +side (negative): it has the lateral force's sign.
  const auto t = tyre(205);
  constexpr double degree = std::numbers::pi / 180;
  const auto at = [&](double angle, double load = 3500, double wheel = 20) {
    return tire_forces(load, 1, wheel, 20, 20 * std::tan(angle * degree), t);
  };
  SLRR_REQUIRE(at(0).aligning == 0);
  SLRR_REQUIRE(at(2).aligning < 0 && at(-2).aligning > 0);
  SLRR_REQUIRE(std::abs(at(2).aligning + at(-2).aligning) < 1e-9);
  // Its lever at small slip: 0.09 R0 at the nominal load (6500 / 2 N).
  const auto small = tire_forces(3250, 1, 20, 20, 20 * std::tan(.2 * degree), t);
  SLRR_REQUIRE(std::abs(small.aligning / small.lateral - .09 * .31) < 1e-3);
  // It peaks before the lateral force does, then the wheel goes light and
  // past the full slide the trail turns negative, less than half as strong.
  const double peak = SteeringFeedback::peak_slip_angle(3500, t) / degree;
  double strongest = 0, strongest_at = 0;
  for (double a = .1; a < 30; a += .1)
    if (-at(a).aligning > strongest) strongest = -at(a).aligning, strongest_at = a;
  SLRR_REQUIRE(strongest_at < .75 * peak && strongest > 40 && strongest < 200);
  SLRR_REQUIRE(-at(peak).aligning < .5 * strongest);
  SLRR_REQUIRE(at(25).aligning > 0 && at(25).aligning < .5 * strongest);
  // More load, a longer patch: more torque at the same slip angle.
  SLRR_REQUIRE(-at(2, 5000).aligning > -at(2).aligning * 1.3);
  // Braking or wheelspin at the same slip angle uses up the patch: lighter.
  SLRR_REQUIRE(-at(2, 3500, 16).aligning < -at(2).aligning * .7);
  SLRR_REQUIRE(-at(2, 3500, 24).aligning < -at(2).aligning * .7);
  // A larger wheel has a longer patch.
  auto big = t;
  big.radius = .36;
  SLRR_REQUIRE(tire_forces(3500, 1, 20, 20, 20 * std::tan(2 * degree), big).aligning <
               at(2).aligning * 1.1);
  // The patch moves with the lateral force, about 2 cm at 4 kN on a tyre
  // of about 200 kN/m, and the longitudinal force acting there turns the
  // wheel: braking towards the turn (lighter), traction away (heavier).
  const auto braking = at(2, 3500, 19.4), driving = at(2, 3500, 20.6);
  SLRR_REQUIRE(at(6).offset < -.01 && at(6).offset > -.03);
  SLRR_REQUIRE(-driving.aligning > -braking.aligning + 10);
  // A softer, longer patch (under-inflated: a longer relaxation length) has
  // a longer trail; the scale is capped.
  auto soft = t;
  soft.relaxation_length = .42;
  const auto soft_small = tire_forces(3250, 1, 20, 20, 20 * std::tan(.2 * degree), soft);
  SLRR_REQUIRE(std::abs(soft_small.aligning / soft_small.lateral - 1.4 * .09 * .31) < 2e-3);
  // Parked: no moment.
  SLRR_REQUIRE(tire_forces(3500, 1, 0, 0, 0, t).aligning == 0);
}

SLRR_TEST(caster_trail_reads_the_strut_axis) {
  // The stock Baiern CoupeSport front left strut (#450): its axis has no
  // side-view inclination, so no caster is authored.
  WheelConfig w;
  w.enabled = true;
  w.center = {-.709, -.590, -1.480};
  w.radius = .31;
  w.rest = w.maximum = .265;
  w.minimum = .178;
  w.anchor = .390;
  w.arm_length = .296;
  w.arm_pivot = w.center + Vec3{.3116, .1365, 0};
  w.arm_axis = {0, 0, 1};
  w.has_hub = true;
  w.hub = {0, -.077f, -.043f, -.004f, .071f, .407f, 0, .1207f, .7043f, 0};
  SLRR_REQUIRE(std::isnan(caster_trail(w, .25)));
  // The strut top moved 5 cm back (+z) for about 5 degrees of caster:
  // the axis meets the ground ahead of the patch.
  w.hub[9] = .05f;
  const double trail = caster_trail(w, .25);
  SLRR_REQUIRE(trail > .01 && trail < .08);
  // Leaning forward, it meets the ground behind.
  w.hub[9] = -.05f;
  SLRR_REQUIRE(caster_trail(w, .25) < 0);
  // A trailing arm (no strut) has none.
  w.hub[0] = -1;
  SLRR_REQUIRE(std::isnan(caster_trail(w, .25)));
}

// The patched Nonus GT II front left strut (#458): 7 degrees of caster.
WheelConfig caster_strut() {
  WheelConfig w;
  w.enabled = true;
  w.center = {-.705, -.596, -1.351};
  w.radius = .33;
  w.rest = w.maximum = .26;
  w.minimum = .12;
  w.anchor = .390;
  w.arm_length = .296;
  w.arm_pivot = w.center + Vec3{.3212, .1945, -.0009};
  w.arm_axis = {0, 0, 1};
  w.has_hub = true;
  w.hub = {0, -.077f, -.043f, -.004f, .071f, .4049f, .0409f, .1572f, .7311f, .0688f};
  return w;
}

SLRR_TEST(a_strut_with_caster_steers_about_its_kingpin) {
  const auto w = caster_strut();
  constexpr double degree = std::numbers::pi / 180;
  bool fitted = false;
  const auto pose = wheel_pose(w, .175, &fitted);
  SLRR_REQUIRE(fitted);
  // The kingpin leans back by the caster and in by about 16 degrees (ball
  // joint to strut top).
  const Vec3 kingpin = pose.hub_rotation.rotate(pose.steer_axis);
  SLRR_REQUIRE(std::abs(std::atan2(kingpin.z, kingpin.y) - 7 * degree) < .2 * degree);
  SLRR_REQUIRE(kingpin.x > .2 && kingpin.x < .4);
  // Its trail: R tan(caster) and the ball joint's offset, a few cm ahead.
  const double trail = caster_trail(w, .175);
  SLRR_REQUIRE(trail > .03 && trail < .06);
  // The static camber (-3 degrees: the top leans inboard, +x) is the fit's.
  // Camber against the wheel's own heading: the tilt of its top towards
  // its inboard side (+x when straight).
  const auto camber = [&](double steer) {
    const auto turn = pose.hub_rotation * wheel_steering(pose.steer_axis, steer);
    const Vec3 up = turn.rotate({0, 1, 0}), forward = turn.rotate({0, 0, -1});
    const Vec3 inboard = Vec3{-forward.z, 0, forward.x}.normalized();
    return -std::asin(up.dot(inboard)) / degree;
  };
  SLRR_REQUIRE(std::abs(camber(0) + 3) < .1);
  // At 20 degrees the caster leans the outer wheel's top into the turn by
  // about 2.4 degrees and stands the inner one up; the kingpin's inclination
  // adds about 1.1 degrees of positive camber to both.
  SLRR_REQUIRE(camber(-20 * degree) < camber(0) - 1);
  SLRR_REQUIRE(camber(20 * degree) > camber(0) + 3);
  // The heading turns by the steering angle.
  const Vec3 forward = (pose.hub_rotation * wheel_steering(pose.steer_axis, 20 * degree)).rotate({0, 0, -1});
  SLRR_REQUIRE(std::abs(std::atan2(-forward.x, -forward.z) - 20 * degree) < .3 * degree);
  // Jacking: steered either way the inclination lifts the car, so the
  // rate's even part centres the wheel; caster's part, odd, lifts one side
  // and lowers the other (it cancels between the two wheels).
  const double left = kingpin_lift_rate(w, .175, 20 * degree);
  const double right = kingpin_lift_rate(w, .175, -20 * degree);
  SLRR_REQUIRE(left - right > .005);
  // At 3500 N and 20 degrees, about 40 N m per wheel against the lock.
  SLRR_REQUIRE(3500 * (left - right) / 2 > 20 && 3500 * (left - right) / 2 < 60);
  SLRR_REQUIRE(std::isnan(kingpin_lift_rate(WheelConfig{}, .2, 0)));
  // The hub itself swings about the kingpin: steered either way, its centre
  // drops (the car rises on its spring) and moves along the arc.
  const auto at = [&](double steer) { return wheel_pose(w, .175, nullptr, steer).hub_origin; };
  const Vec3 straight = at(0), turned_left = at(20 * degree), turned_right = at(-20 * degree);
  SLRR_REQUIRE(straight.y - turned_left.y + straight.y - turned_right.y > .002);
  SLRR_REQUIRE(std::abs(turned_left.z - turned_right.z) > .02);
  SLRR_REQUIRE((wheel_pose(w, .175).hub_origin - straight).length() == 0);
}

SLRR_TEST(parked_car_settles_without_vibration) {
  Car car;
  car.run(3, 0, 0, 0);
  double worst = 0;
  for (int i = 0; i < 120; ++i) {
    const auto before = car.dynamics.body.velocity;
    car.run(1. / 60, 0, 0, 0);
    worst = std::max(worst, (car.dynamics.body.velocity - before).length() * 60);
  }
  SLRR_REQUIRE(worst < .05);
  SLRR_REQUIRE(car.speed() < .01);
  for (const auto& wheel : car.dynamics.state) SLRR_REQUIRE(wheel.contact);
}

// A car sliding sideways comes to rest without swinging back: the relaxed
// slip angle lags the sliding, and bounding the low-speed force by it pushed
// the stopped car the other way, left and right like a spring.
SLRR_TEST(a_sideways_slide_stops_without_swinging_back) {
  Car car;
  car.run(2, 0, 1, 0);
  car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({4, 0, 0});
  double back = 0;
  for (int i = 0; i < 240; ++i) {
    car.run(1. / 60, 0, 1, 0);
    // At the contact patches: the body's roll on its springs is not a slide.
    double patch = 0;
    for (const auto& wheel : car.dynamics.state)
      patch += car.dynamics.body.orientation.inverse_rotate(
                   car.dynamics.body.point_velocity(wheel.patch)).x / 4;
    back = std::min(back, patch);
  }
  std::printf("SLIDE stop: largest swing back %.3f m/s\n", -back);
  SLRR_REQUIRE(back > -.05);
  SLRR_REQUIRE(car.speed() < .05);
}

SLRR_TEST(full_lock_at_speed_slides_instead_of_rolling_over) {
  Car car;
  car.run(1, 0, 0, 0);
  car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -30});
  for (auto& wheel : car.dynamics.state) wheel.spin = 30 / .31;
  car.run(4, .3, 0, .6);
  SLRR_REQUIRE(car.up() > .9);
}

SLRR_TEST(stored_instant_centres_do_not_change_the_intended_solver) {
  double roll[2];
  for (int with = 0; with < 2; ++with) {
    Car car(with != 0);
    car.run(1, 0, 0, 0);
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -15});
    for (auto& wheel : car.dynamics.state) wheel.spin = 15 / .31;
    car.run(3, .35, 0, .12);
    roll[with] = std::abs(car.roll());
  }
  SLRR_REQUIRE(std::abs(roll[1] - roll[0]) < 1e-12);
}

SLRR_TEST(more_grip_corners_harder) {
  double lateral[2];
  for (int i = 0; i < 2; ++i) {
    Car car(true, i ? 1.25 : 1);
    car.run(1, 0, 0, 0);
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -20});
    for (auto& wheel : car.dynamics.state) wheel.spin = 20 / .31;
    // Coasting, clutch open: launched at 72 km/h, the box would pick first and
    // the engine braking would lock the rear wheels, which with the combined
    // slip tyre (#383) spins the car instead of measuring its grip.
    car.dynamics.drive.engaged = false;
    car.run(2, 0, 0, .1);
    // The tyres' lateral force, not yaw rate x speed: after 2 s at 0.1 rad
    // of steer the car slides at 0.2-0.3 rad of slip, where the yaw rate
    // swings with any small moment (the tyres' aligning torque, #458).
    double force = 0;
    for (const auto& wheel : car.dynamics.state) force += wheel.tire_force.lateral;
    lateral[i] = std::abs(force) / car.dynamics.body.mass;
  }
  SLRR_REQUIRE(lateral[1] > lateral[0] * 1.08);
}

SLRR_TEST(high_grip_braking_remains_finite_with_legacy_centre_fields) {
  // Legacy centre fields remain inert even with extreme values. Hard
  // braking with a grippy tyre must leave the support state finite.
  Car car(true, 1.6, .3, .4);
  car.run(1, 0, 0, 0);
  car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -25});
  for (auto& wheel : car.dynamics.state) wheel.spin = 25 / .31;
  double worst_vertical = 0, worst_lift = 0;
  // At about 2.4 g of braking the load transfer and the pitch of the dive
  // can lift the rear wheels for an instant at the 1000 Hz solver rate (#380);
  // the 120 Hz solver damped that peak. The support must stay finite and the
  // car must not hop: no wheel stays off for more than three samples.
  int off_run[4] = {}, longest_off = 0;
  for (int i = 0; i < 120; ++i) {
    const auto before = car.dynamics.body.velocity;
    car.run(1. / 60, 0, 1, 0);
    worst_vertical = std::max(worst_vertical, std::abs(car.dynamics.body.velocity.y - before.y) * 60);
    for (int w = 0; w < 4; ++w) {
      const auto& s = car.dynamics.state[w];
      off_run[w] = s.contact ? 0 : off_run[w] + 1;
      longest_off = std::max(longest_off, off_run[w]);
      worst_lift = std::max(worst_lift, std::abs(s.jacking));
    }
  }
  SLRR_REQUIRE(longest_off <= 3);
  SLRR_REQUIRE(worst_lift <= 1e-6);
  SLRR_REQUIRE(worst_vertical < 3);
}

SLRR_TEST(a_brake_stronger_than_the_drive_holds_its_wheels) {
  // Full throttle against a full service brake: the brakes beat the engine,
  // so the wheels stay locked and the car does not creep away. Brake torque
  // as the stock Baiern scripts give it (about 2.9 kN m front, 2.3 rear).
  Car car;
  for (int i = 0; i < 4; ++i) car.dynamics.drive.wheels[i].brake = i < 2 ? 2900 : 2300;
  car.run(1, 0, 0, 0);
  car.run(3, 1, 1, 0);
  SLRR_REQUIRE(car.speed() < .3);
  for (int i = 2; i < 4; ++i)
    SLRR_REQUIRE(std::abs(car.dynamics.state[i].spin) * .31 < .5);
}

SLRR_TEST(the_engine_beating_weak_rear_brakes_spins_the_driven_wheels) {
  // A burnout: throttle with only the front brakes holding the car. The rear
  // wheels spin far faster than the car moves. Use an explicit 470 Nm net
  // engine here: the default 235 Nm curve no longer has a hidden x2 gain.
  Car car;
  car.dynamics.drive.torque = [](double rpm) {
    return std::clamp(300 + rpm * .04, 0., 470.);
  };
  for (int i = 0; i < 2; ++i) car.dynamics.drive.wheels[i].brake = 6000;
  for (int i = 2; i < 4; ++i) car.dynamics.drive.wheels[i].brake = 150;
  car.run(1, 0, 0, 0);
  car.run(3, 1, .6, 0);
  const double wheel = car.dynamics.state[2].spin * .31;
  SLRR_REQUIRE(wheel > 5);
  SLRR_REQUIRE(wheel - car.speed() > 5);
}

SLRR_TEST(a_car_without_an_engine_coasts_and_still_brakes) {
  // The drive configure_drive gives a car whose engine was torn off: a
  // zero-torque engine that never starts and no gears.
  const auto engineless = [](Car& car) {
    auto& drive = car.dynamics.drive;
    drive.torque = [](double) { return 0.0; };
    drive.gears = 0;
    drive.ratios = {};
    drive.starter = 0;
    car.dynamics.engine_running = false;
    car.dynamics.engine_omega = 0;
  };
  Car coasting, braking;
  for (Car* car : {&coasting, &braking}) {
    engineless(*car);
    car->run(1, 0, 0, 0);
    car->dynamics.body.velocity = car->dynamics.body.orientation.rotate({0, 0, -20});
    for (auto& wheel : car->dynamics.state) wheel.spin = 20 / .31;
  }
  coasting.run(2, 1, 0, 0);
  braking.run(2, 0, 1, 0);
  SLRR_REQUIRE(coasting.speed() > 18);  // rolls on, no parked-tyre friction
  SLRR_REQUIRE(braking.speed() < 8);    // the brakes still stop it
  SLRR_REQUIRE(!coasting.dynamics.engine_running);
}

SLRR_TEST(preapplied_brakes_hold_against_drive_in_both_directions) {
  for (bool reverse : {false, true}) {
    for (double abs : {0., 1.}) {
      for (double torque : {6000., 1000000.}) {
        Car car;
        car.dynamics.drive.reverse = reverse;
        car.dynamics.drive.abs_strength = abs;
        for (auto& wheel : car.dynamics.drive.wheels) wheel.brake = torque;
        car.run(1, 0, 1, 0);
        const auto start = car.dynamics.body.position;
        car.run(3, 1, 1, 0);
        SLRR_REQUIRE((car.dynamics.body.position - start).length() < .01);
        SLRR_REQUIRE(car.speed() < .005);
        for (const auto& wheel : car.dynamics.state)
          SLRR_REQUIRE(std::abs(wheel.spin) * .31 < .01);
      }
    }
  }
}

SLRR_TEST(abs_releases_a_locked_wheel_while_the_road_moves) {
  Car cars[2];
  for (int i = 0; i < 2; ++i) {
    auto& car = cars[i];
    car.dynamics.drive.torque = [](double) { return 0.; };
    car.dynamics.drive.gears = 0;
    car.dynamics.drive.starter = 0;
    car.dynamics.engine_running = false;
    car.dynamics.drive.abs_strength = i;
    for (auto& wheel : car.dynamics.drive.wheels) wheel.brake = 10000;
    car.run(1, 0, 0, 0);
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -20});
    for (auto& wheel : car.dynamics.state) wheel.spin = 20 / .31;
    // Braking from 72 km/h, the wheels suddenly locked (#446: the ABS
    // estimates the car's speed from the wheels it has seen rolling): ABS
    // must let the tyre reaction spin them back up.
    car.run(.05, 0, 1, 0);
    for (auto& wheel : car.dynamics.state) wheel.spin = 0;
    car.run(.3, 0, 1, 0);
  }
  SLRR_REQUIRE(std::abs(cars[0].dynamics.state[0].spin) < 1e-6);
  SLRR_REQUIRE(cars[1].dynamics.state[0].spin * .31 > 5);
  SLRR_REQUIRE(cars[1].speed() < 20);
}

SLRR_TEST(sliding_backwards_in_a_forward_gear_keeps_the_wheels_rolling) {
  // A spun car travels backwards in first gear: nothing may brake the
  // wheels, with or without the accelerator, so the slide stays catchable.
  for (double throttle : {0., 1.}) {
    Car car;
    car.run(1, 0, 0, 0);
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, 15});
    for (auto& wheel : car.dynamics.state) wheel.spin = -15 / .31;
    car.dynamics.gear = 1;
    car.run(.5, throttle, 0, 0);
    SLRR_REQUIRE(car.dynamics.gear == 1);
    for (int i = 0; i < 2; ++i)  // the undriven front wheels roll freely
      SLRR_REQUIRE(car.dynamics.state[i].spin * .31 < -8);
    if (throttle == 0)
      for (int i = 2; i < 4; ++i) SLRR_REQUIRE(car.dynamics.state[i].spin * .31 < -8);
    else  // the drive turns the rear wheels forwards against the motion
      for (int i = 2; i < 4; ++i)
        SLRR_REQUIRE(car.dynamics.state[i].spin > car.dynamics.state[0].spin + 3);
  }
}

SLRR_TEST(reverse_while_rolling_forwards_drives_the_wheels_backwards) {
  Car car;
  car.run(1, 0, 0, 0);
  car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -8});
  for (auto& wheel : car.dynamics.state) wheel.spin = 8 / .31;
  car.dynamics.drive.reverse = true;
  // The auto clutch takes up once the engine reaches its launch rpm, then
  // the drive turns the rear wheels backwards; the brakes stay off.
  car.run(.5, 1, 0, 0);
  SLRR_REQUIRE(car.dynamics.gear == 7);
  SLRR_REQUIRE(car.dynamics.state[0].spin * .31 > 4);  // fronts unbraked
  for (int i = 2; i < 4; ++i)
    SLRR_REQUIRE(car.dynamics.state[i].spin < car.dynamics.state[0].spin - 5);
  car.run(4, 1, 0, 0);
  SLRR_REQUIRE(car.dynamics.body.velocity.dot(
                   car.dynamics.body.orientation.rotate({0, 0, -1})) < -1);
}

SLRR_TEST(nitrous_blends_the_wet_bank_without_changing_dry_drive) {
  Car dry, wet, unavailable;
  for (Car* car : {&dry, &wet, &unavailable}) {
    car->run(1, 0, 0, 0);
    car->dynamics.drive.nitro_torque = [](double) { return 350.; };
  }
  wet.dynamics.drive.nitro = 1;
  unavailable.dynamics.drive.nitro = 1;
  unavailable.dynamics.drive.nitro_torque = {};
  dry.run(4, 1, 0, 0);
  wet.run(4, 1, 0, 0);
  unavailable.run(4, 1, 0, 0);
  std::printf("NITRO matched 4s drive dry=%.3f wet=%.3f unavailable=%.3f m/s\n",
              dry.speed(), wet.speed(), unavailable.speed());
  SLRR_REQUIRE(wet.speed() > dry.speed());
  SLRR_REQUIRE(unavailable.speed() == dry.speed());
  // Original injection is not subject to the accelerator's visual threshold.
  Car released, injected;
  for (Car* car : {&released, &injected}) {
    car->dynamics.engine_omega = 2500 / 9.54929658551372;
    car->dynamics.drive.clutch = 0;
    car->dynamics.drive.nitro_torque = [](double) { return 350.; };
  }
  injected.dynamics.drive.nitro = 1;
  released.run(.1, 0, 0, 0);
  injected.run(.1, 0, 0, 0);
  SLRR_REQUIRE(injected.dynamics.engine_omega > released.dynamics.engine_omega);
}

namespace {
// The Car test body (1.7 × 1.25 × 4.4 m bounds), alone in the air.
VehicleDynamics aero_body(Vec3 velocity) {
  VehicleDynamics car;
  car.body.configure(1300, {-.85, .15, -2.2}, {.85, 1.4, 2.2}, {0, .45, .1},
                     {550, 2300, 2200});
  Matrix frame{};
  frame[0] = frame[5] = frame[10] = frame[15] = 1;
  car.body.set_frame(frame);
  car.body.velocity = velocity;
  car.aero.body = true;
  return car;
}
constexpr double half_rho = .5 * 1.225;
}  // namespace

SLRR_TEST(body_drag_and_lift_follow_half_rho_v_squared) {
  const double frontal = .85 * 1.7 * 1.25;
  for (double speed : {20.0, 40.0}) {
    const auto car = aero_body({0, 0, -speed});  // forward is -Z
    const auto load = aero_load(car.aero, car.body, VehicleDynamics::timestep);
    SLRR_REQUIRE(std::abs(load.force.z - half_rho * .32 * frontal * speed * speed) < 1e-6);
    SLRR_REQUIRE(std::abs(load.force.y - half_rho * .25 * frontal * speed * speed) < 1e-6);
    SLRR_REQUIRE(std::abs(load.force.x) < 1e-9);
  }
  // Without the body flag (native traffic) only C_drag remains.
  auto bare = aero_body({0, 0, -30});
  bare.aero.body = false;
  SLRR_REQUIRE(aero_load(bare.aero, bare.body, VehicleDynamics::timestep).force.length() == 0);
}

SLRR_TEST(sliding_sideways_meets_the_side_area_without_lift) {
  const auto ahead = aero_body({0, 0, -30}), sideways = aero_body({30, 0, 0});
  const auto front = aero_load(ahead.aero, ahead.body, VehicleDynamics::timestep);
  const auto side = aero_load(sideways.aero, sideways.body, VehicleDynamics::timestep);
  SLRR_REQUIRE(std::abs(side.force.x + half_rho * 1.0 * .85 * 4.4 * 1.25 * 900) < 1e-6);
  SLRR_REQUIRE(std::abs(side.force.x) > 5 * std::abs(front.force.z));
  SLRR_REQUIRE(std::abs(side.force.y) < 1e-9);
}

SLRR_TEST(a_yawed_car_gets_a_side_force_ahead_without_extra_axial_drag) {
  // 30 m/s along the car with 5 m/s across: 9.5 degrees of yaw.
  const auto car = aero_body({-5, 0, -30});
  const auto load = aero_load(car.aero, car.body, VehicleDynamics::timestep);
  const double frontal = .85 * 1.7 * 1.25, side = .85 * 4.4 * 1.25;
  const double slope = 3.14159265358979 * 1.25 / 4.4;  // πH/L
  // Frontal drag from the flow along the car only.
  SLRR_REQUIRE(std::abs(load.force.z - half_rho * .32 * frontal * 900) < 1e-6);
  // Slender-body side force plus crossflow drag on the side area.
  SLRR_REQUIRE(std::abs(load.force.x - half_rho * side * (slope * 150 + 25)) < 1e-6);
  // About 0.04 per degree of yaw on the frontal area, as road cars measure.
  const double per_degree = (load.force.x / (half_rho * 925) - side * 25 / 925) / frontal /
                            (std::atan(5. / 30) * 180 / 3.14159265358979);
  std::printf("AERO side force slope %.4f per degree\n", per_degree);
  SLRR_REQUIRE(per_degree > .03 && per_degree < .05);
  // The quarter-chord side force acts ahead of the centre of mass and turns
  // the nose downwind (towards +X here), as a road car's does.
  SLRR_REQUIRE(load.torque.y < 0);
}

SLRR_TEST(a_wing_face_meeting_the_air_makes_downforce_until_it_stalls) {
  const Vec3 tilted = Vec3{0, .94, -.34}.normalized();  // up, towards the front
  const auto wing_force = [&](Vec3 normal, double speed) {
    auto car = aero_body({0, 0, -speed});
    const auto body = aero_load(car.aero, car.body, VehicleDynamics::timestep);
    car.aero.wings = {{{0, .45, .1}, normal, .3}};
    const auto both = aero_load(car.aero, car.body, VehicleDynamics::timestep);
    return both.force - body.force;
  };
  // sin α = 0.34: normal coefficient 4.2 · 0.34, along -normal, plus 0.05
  // profile drag along the flow.
  const Vec3 at30 = wing_force(tilted, 30);
  const double normal = half_rho * .3 * 900 * 4.2 * tilted.dot({0, 0, 1}) * -1;
  SLRR_REQUIRE(std::abs(at30.y - (-normal * tilted.y)) < 1e-6);
  SLRR_REQUIRE(std::abs(at30.z - (-normal * tilted.z + half_rho * .3 * 900 * .05)) < 1e-6);
  SLRR_REQUIRE(at30.y < -150 && at30.z > 0);  // downforce and drag
  // It scales with speed squared.
  SLRR_REQUIRE(std::abs(wing_force(tilted, 60).y - 4 * at30.y) < 1e-6);
  // The face turned away from the air carries nothing (the other face of
  // the same element does).
  SLRR_REQUIRE(wing_force(-tilted, 30).length() < 1e-9);
  // A steep face is stalled at a normal coefficient of 1.5.
  const Vec3 steep = Vec3{0, .5, -.866}.normalized();
  SLRR_REQUIRE(std::abs(wing_force(steep, 30).y + half_rho * .3 * 900 * 1.5 * steep.y) < 1e-6);
}

SLRR_TEST(a_rear_wing_moves_load_to_the_rear_axle) {
  const auto loads = [](bool wing) {
    Car car;
    auto& drive = car.dynamics.drive;
    drive.torque = [](double) { return 0.0; };
    drive.gears = 0;
    drive.ratios = {};
    drive.starter = 0;
    car.dynamics.engine_running = false;
    car.dynamics.engine_omega = 0;
    car.dynamics.aero.body = true;
    if (wing)  // behind the rear axle (z = 1.35)
      car.dynamics.aero.wings = {{{0, 1.3, 2.0}, Vec3{0, .94, -.34}.normalized(), .4}};
    car.run(1, 0, 0, 0);
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -40});
    for (auto& wheel : car.dynamics.state) wheel.spin = 40 / .31;
    car.run(1.5, 0, 0, 0);
    const auto& s = car.dynamics.state;
    return std::pair{s[0].force + s[1].force, s[2].force + s[3].force};
  };
  const auto [front_plain, rear_plain] = loads(false);
  const auto [front_wing, rear_wing] = loads(true);
  // About 0.6 kN of downforce at the wing: more than all of it on the rear
  // axle, and the front lifted by the pitch moment.
  SLRR_REQUIRE(rear_wing - rear_plain > 500);
  SLRR_REQUIRE(front_wing < front_plain);
  SLRR_REQUIRE((front_wing + rear_wing) - (front_plain + rear_plain) > 300);
}

SLRR_TEST(chassis_drag_slows_a_coasting_car) {
  const auto coast = [](double drag) {
    Car car;
    auto& drive = car.dynamics.drive;
    drive.torque = [](double) { return 0.0; };
    drive.gears = 0;
    drive.ratios = {};
    drive.starter = 0;
    car.dynamics.engine_running = false;
    car.dynamics.engine_omega = 0;
    car.dynamics.aero.drag = drag;
    car.run(1, 0, 0, 0);
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -40});
    for (auto& wheel : car.dynamics.state) wheel.spin = 40 / .31;
    car.run(2, 0, 0, 0);
    return car.speed();
  };
  // C v^2 / m = 0.4 * 40^2 / 1300 ~ 0.49 m/s^2 at the start of the coast.
  const double lost = coast(0) - coast(.4);
  SLRR_REQUIRE(lost > .75 && lost < 1.05);
}

SLRR_TEST(chassis_drag_never_reverses_the_motion) {
  const Terrain air = [](double, double, double, GroundHit&) { return false; };
  VehicleDynamics light;
  light.body.configure(1, {-1, -1, -1}, {1, 1, 1}, {0, 0, 0}, {1, 1, 1});
  Matrix frame{};
  frame[0] = frame[5] = frame[10] = frame[15] = 1;
  light.body.set_frame(frame);
  light.body.velocity = {2, 0, 0};
  light.aero.drag = 1e6;
  light.advance(VehicleDynamics::timestep, air);
  SLRR_REQUIRE(light.body.velocity.x > -1e-9 && light.body.velocity.x < 1e-6);
}

SLRR_TEST(wind_follows_the_log_profile_with_gusts_it_carries) {
  SLRR_REQUIRE(wind_velocity({}, {12, 0, -40}, 30).length() == 0);  // calm
  const Wind breeze{10, 90};  // towards +X
  // The 10 m report at car height: ln(1/0.03) / ln(10/0.03) of it.
  const double mean = 10 * std::log(1 / .03) / std::log(10 / .03);
  const Vec3 here{3, 1, 7};
  const int samples = 400000;
  double along = 0, across = 0, along2 = 0, across2 = 0, vertical = 0;
  for (int i = 0; i < samples; ++i) {
    const Vec3 air = wind_velocity(breeze, here, i * .25);
    along += air.x;
    across += air.z;
    along2 += air.x * air.x;
    across2 += air.z * air.z;
    vertical = std::max(vertical, std::abs(air.y));
  }
  along /= samples;
  across /= samples;
  const double sigma_along = std::sqrt(along2 / samples - along * along);
  const double sigma_across = std::sqrt(across2 / samples - across * across);
  std::printf("WIND mean %.3f (expected %.3f) across %.4f sigma %.3f/%.3f m/s\n", along,
              mean, across, sigma_along, sigma_across);
  SLRR_REQUIRE(std::abs(along - mean) < .01 * mean);
  SLRR_REQUIRE(std::abs(across) < .01 * mean);
  // Turbulence intensity 1/ln(z/z0) along the wind, three quarters across.
  SLRR_REQUIRE(std::abs(sigma_along - mean / std::log(1 / .03)) < .03 * sigma_along);
  SLRR_REQUIRE(std::abs(sigma_across - .75 * sigma_along) < .03 * sigma_across);
  SLRR_REQUIRE(vertical == 0);
  // Frozen gusts: the air here now is the air 2 s downwind of here later.
  const Vec3 now = wind_velocity(breeze, here, 100);
  const Vec3 later = wind_velocity(breeze, here + Vec3{mean * 2, 0, 0}, 102);
  SLRR_REQUIRE((now - later).length() < 1e-9);
  SLRR_REQUIRE((now - wind_velocity(breeze, here, 101)).length() > 1e-3);
}

SLRR_TEST(wind_changes_the_air_speed_the_car_meets) {
  const double frontal = .85 * 1.7 * 1.25;
  // Forward (-Z) at 30 m/s into a 5 m/s headwind meets 35 m/s of air; with
  // the same wind behind, 25 m/s.
  for (double wind : {5.0, -5.0}) {
    auto car = aero_body({0, 0, -30});
    car.aero.wind = {0, 0, wind};
    const double air = 30 + wind;
    const auto load = aero_load(car.aero, car.body, VehicleDynamics::timestep);
    SLRR_REQUIRE(std::abs(load.force.z - half_rho * .32 * frontal * air * air) < 1e-6);
    SLRR_REQUIRE(std::abs(load.force.y - half_rho * .25 * frontal * air * air) < 1e-6);
  }
  // A crosswind on a standing car meets its side area, without lift. It acts
  // at the centre of the bounds, ahead of the centre of mass, so it turns
  // the nose downwind.
  auto standing = aero_body({});
  standing.aero.wind = {10, 0, 0};
  const auto side = aero_load(standing.aero, standing.body, VehicleDynamics::timestep);
  SLRR_REQUIRE(std::abs(side.force.x - half_rho * 1.0 * .85 * 4.4 * 1.25 * 100) < 1e-6);
  SLRR_REQUIRE(std::abs(side.force.y) < 1e-9);
  SLRR_REQUIRE(side.torque.y < 0);
}

SLRR_TEST(a_braked_car_holds_against_a_strong_crosswind) {
  Car car;
  car.dynamics.aero.body = true;
  car.run(1, 0, 1, 0);
  const Vec3 start = car.dynamics.body.position;
  car.dynamics.aero.wind = {15, 0, 0};  // a gale at car height
  car.run(3, 0, 1, 0);
  const double moved = (car.dynamics.body.position - start).length();
  std::printf("WIND braked car moved %.4f m in a 15 m/s crosswind\n", moved);
  SLRR_REQUIRE(moved < .02);
}

SLRR_TEST(default_anti_roll_is_identical_to_the_unforced_body) {
  auto car = anti_roll_fixture();
  for (const auto& axle : car.anti_roll) {
    SLRR_REQUIRE(axle.stiffness == 0);
    SLRR_REQUIRE(axle.damping == 0);
  }
  set_roll(car, .04);
  car.body.velocity = {3, .2, -12};
  car.body.set_omega({0, 0, .2});
  auto expected = car.body;
  expected.integrate(VehicleDynamics::timestep);
  one_step(car);
  require_same_body(car.body, expected);
  for (const auto& s : car.state) {
    SLRR_REQUIRE(s.contact);
    SLRR_REQUIRE(s.force == 0);
  }
}

SLRR_TEST(anti_roll_has_no_symmetric_heave_force) {
  const auto rest = settled(loaded_anti_roll_fixture(25));
  for (bool linked : {false, true}) {
    for (double heave : {-.2, 0.0, .2}) {
      auto car = linked ? rest : loaded_anti_roll_fixture(), baseline = car;
      car.body.velocity = baseline.body.velocity = {3, heave, -12};
      const std::array<AntiRollConfig, 2> bars{{{20000, 1500}, {35000, 2200}}};
      if (!linked) car.anti_roll = bars;
      seed_anti_roll(car, baseline);
      car.anti_roll = bars;
      for (const auto& s : car.state) SLRR_REQUIRE(s.contact);
      for (size_t axle : {size_t{0}, size_t{1}}) SLRR_REQUIRE(anti_roll_force(car, axle) == 0);
      one_step(baseline);
      one_step(car);
      require_same_body(car.body, baseline.body);
      for (size_t i = 0; i < car.state.size(); ++i)
        SLRR_REQUIRE(car.state[i].force == baseline.state[i].force);
    }
  }
}

SLRR_TEST(anti_roll_neutral_rest_offsets_do_not_preload_the_chassis) {
  for (bool linked : {false, true}) {
    auto offset = loaded_anti_roll_fixture(linked ? 25 : 0);
    for (size_t corner : {size_t{1}, size_t{3}}) {
      offset.wheels[corner].center.y += .125;
      offset.wheels[corner].rest += .125;
    }
    auto car = linked ? settled(offset) : offset, baseline = car;
    car.body.velocity.y = baseline.body.velocity.y = -.2;
    const std::array<AntiRollConfig, 2> bars{{{20000, 1500}, {35000, 2200}}};
    if (!linked) car.anti_roll = bars;
    seed_anti_roll(car, baseline);
    car.anti_roll = bars;
    for (const auto& s : car.state) SLRR_REQUIRE(s.contact);
    for (size_t axle : {size_t{0}, size_t{1}}) SLRR_REQUIRE(std::abs(anti_roll_force(car, axle)) < 1e-6);
    one_step(baseline);
    one_step(car);
    SLRR_REQUIRE((car.body.momentum - baseline.body.momentum).length() < 1e-9);
    SLRR_REQUIRE((car.body.velocity - baseline.body.velocity).length() < 1e-12);
    for (size_t i = 0; i < car.state.size(); ++i)
      SLRR_REQUIRE(std::abs(car.state[i].force - baseline.state[i].force) < 1e-6);
  }
}

SLRR_TEST(anti_roll_moves_load_to_the_compressed_tyre_with_mirrored_equal_opposite_forces) {
  // #564: the bar acts in each corner's suspension, not as a body couple
  // after the tyres. A rolled car's bar puts its force on the compressed
  // corner's tyre and takes the same off the extended one: the axle's load is
  // unchanged (no lift), the body gets the couple of the two loads, and
  // nothing changes on the other axle.
  for (size_t axle : {size_t{0}, size_t{1}}) {
    Vec3 mirror_sum;
    for (double angle : {-.04, .04}) {
      auto car = loaded_anti_roll_fixture();
      set_roll(car, angle);
      auto baseline = car;
      car.anti_roll[axle].stiffness = 12000;
      seed_anti_roll(car, baseline, slick_ground);
      const auto before = car;
      const size_t left = axle * 2, right = left + 1;
      const double force = anti_roll_force(car, axle);
      // Rolled 0.04 rad on a 1.5 m track: 6 cm of deflection, 720 N.
      SLRR_REQUIRE(std::abs(std::abs(force) - 720) < 20);
      SLRR_REQUIRE((force > 0) == (before.state[left].length < before.state[right].length));
      one_step(baseline, slick_ground);
      one_step(car, slick_ground);
      require_bar_jacking(car, baseline, axle, force);
      for (size_t i = 0; i < car.state.size(); ++i) {
        SLRR_REQUIRE(car.state[i].contact && baseline.state[i].contact);
        SLRR_REQUIRE(car.state[i].length == baseline.state[i].length);
        const double moved = i == left ? force : i == right ? -force : 0;
        SLRR_REQUIRE(std::abs(car.state[i].force - baseline.state[i].force - moved) < 1e-6);
      }
      SLRR_REQUIRE(std::abs(car.state[left].force + car.state[right].force -
                            baseline.state[left].force - baseline.state[right].force) < 1e-6);
      const Vec3 delta = car.body.momentum - baseline.body.momentum;
      SLRR_REQUIRE((delta - couple_momentum(before, axle, force)).length() < 1e-9);
      SLRR_REQUIRE(delta.z * angle < 0);
      SLRR_REQUIRE(std::abs(delta.x) < 1e-12 && std::abs(delta.y) < 1e-12);
      SLRR_REQUIRE((car.body.velocity - baseline.body.velocity).length() < 1e-12);
      mirror_sum += delta;
    }
    SLRR_REQUIRE(mirror_sum.length() < 1e-9);
  }
}

SLRR_TEST(anti_roll_damping_resists_the_roll_rate_through_the_tyres) {
  // The damping reads the corners' travel rates from the last step, which
  // the linked (unsprung) wheels of player cars carry, and since #770 the
  // massless wheels of traffic too: it loads the compressing corner's tyre,
  // unloads the extending one, and takes roll momentum out of the body
  // without lifting it.
  for (double unsprung : {25.0, 0.0})
  for (double roll_speed : {-.3, .3}) {
    auto car = settled(loaded_anti_roll_fixture(unsprung));
    car.body.set_omega({0, 0, roll_speed});
    car.body.velocity = {3, 0, -12};
    auto baseline = car;
    // The tyres give at first: the wheels' travel takes a few steps to follow.
    for (int i = 0; i < 10; ++i) seed_anti_roll(car, baseline, slick_ground);
    car.anti_roll[0].damping = 2000;
    const auto before = car;
    const double force = anti_roll_force(car, 0);
    const double closing = before.state[1].speed - before.state[0].speed;
    std::printf("ANTI-ROLL closing %.4f m/s%c", closing, 10);
    // Up to the hard points' relative speed, 1.5 m x 0.3 rad/s.
    SLRR_REQUIRE(closing * roll_speed > 0 && std::abs(closing) > .1 && std::abs(closing) < .46);
    SLRR_REQUIRE(force == 2000 * closing);
    one_step(baseline, slick_ground);
    one_step(car, slick_ground);
    require_bar_jacking(car, baseline, 0, force);
    // The left corner compresses when the right one extends (closing > 0).
    const double left_load = car.state[0].force - baseline.state[0].force;
    const double right_load = car.state[1].force - baseline.state[1].force;
    std::printf("ANTI-ROLL damping %.1f N: tyre loads %+.3f / %+.3f N, vy %.3g%c", force,
                left_load, right_load, car.body.velocity.y - baseline.body.velocity.y, 10);
    SLRR_REQUIRE(left_load * force > 0 && right_load * force < 0);
    for (size_t i : {size_t{2}, size_t{3}})
      SLRR_REQUIRE(car.state[i].force == baseline.state[i].force);
    const Vec3 delta = car.body.momentum - baseline.body.momentum;
    SLRR_REQUIRE(delta.dot(before.body.omega()) < 0);
    SLRR_REQUIRE(car.body.momentum.length() < baseline.body.momentum.length());
    SLRR_REQUIRE(std::abs(car.body.velocity.y - baseline.body.velocity.y) <
                 .01 * std::abs(force) * VehicleDynamics::timestep / car.body.mass);
  }
}

SLRR_TEST(front_and_rear_anti_roll_configs_are_independent) {
  auto baseline = loaded_anti_roll_fixture();
  baseline.wheels[1].center.y += .04;
  baseline.wheels[3].center.y -= .02;
  auto front = baseline, rear = baseline, both = baseline;
  front.anti_roll[0].stiffness = both.anti_roll[0].stiffness = 10000;
  rear.anti_roll[1].stiffness = both.anti_roll[1].stiffness = 30000;
  for (auto* car : {&front, &rear}) {
    auto seed = baseline;
    seed_anti_roll(*car, seed, slick_ground);
  }
  seed_anti_roll(both, baseline, slick_ground);
  const auto before = baseline;
  const double front_force = anti_roll_force(front, 0), rear_force = anti_roll_force(rear, 1);
  // The front right corner sits 4 cm longer, the rear right 2 cm shorter.
  SLRR_REQUIRE(std::abs(front_force - 400) < 1e-6 && std::abs(rear_force + 600) < 1e-6);
  SLRR_REQUIRE(anti_roll_force(both, 0) == front_force && anti_roll_force(both, 1) == rear_force);
  one_step(baseline, slick_ground);
  one_step(front, slick_ground);
  one_step(rear, slick_ground);
  one_step(both, slick_ground);
  require_bar_jacking(front, baseline, 0, front_force);
  require_bar_jacking(rear, baseline, 1, rear_force);
  for (size_t i = 0; i < 4; ++i) {
    // Each corner's load comes from its own axle's bar alone.
    SLRR_REQUIRE(both.state[i].force == (i < 2 ? front : rear).state[i].force);
    SLRR_REQUIRE((i < 2 ? rear : front).state[i].force == baseline.state[i].force);
  }
  const Vec3 front_delta = front.body.momentum - baseline.body.momentum;
  const Vec3 rear_delta = rear.body.momentum - baseline.body.momentum;
  SLRR_REQUIRE(front_delta.z < 0 && rear_delta.z > 0);
  SLRR_REQUIRE((front_delta - couple_momentum(before, 0, front_force)).length() < 1e-9);
  SLRR_REQUIRE((rear_delta - couple_momentum(before, 1, rear_force)).length() < 1e-9);
  SLRR_REQUIRE((both.body.momentum - baseline.body.momentum - front_delta - rear_delta).length() < 1e-9);
  SLRR_REQUIRE((both.body.velocity - baseline.body.velocity).length() < 1e-12);
}

SLRR_TEST(anti_roll_requires_two_enabled_contacting_nonrigid_corners) {
  for (size_t corner : {size_t{0}, size_t{1}}) {
    // policy 3 is the control: both corners qualify and the bar acts.
    for (int policy = 0; policy < 4; ++policy) {
      auto baseline = loaded_anti_roll_fixture();
      if (policy == 3) set_roll(baseline, .04);
      baseline.body.set_omega({0, 0, .2});
      Terrain terrain = flat_ground;
      if (policy == 0) {
        terrain = [corner](double x, double, double, GroundHit& hit) {
          hit = {};
          return corner == 0 ? x > 0 : x < 0;
        };
      } else if (policy == 1) {
        baseline.wheels[corner].enabled = false;
      } else if (policy == 2) {
        auto& w = baseline.wheels[corner];
        w.rigid_contact = true;
        w.minimum = w.maximum = w.rest = .41;
        w.spring = 0;
      }
      auto car = baseline;
      car.anti_roll[0] = {20000, 2000};
      seed_anti_roll(car, baseline, terrain);
      // A stale contact flag cannot keep a disabled corner's bar alive.
      if (policy == 1) car.state[corner].contact = baseline.state[corner].contact = true;
      const double force = anti_roll_force(car, 0);
      SLRR_REQUIRE(std::abs(force) > 100); // the bar would act if allowed
      one_step(baseline, terrain);
      one_step(car, terrain);
      if (policy == 3) {
        require_bar_jacking(car, baseline, 0, force);
        SLRR_REQUIRE((car.body.momentum - baseline.body.momentum).length() > 1e-3);
        continue;
      }
      require_same_body(car.body, baseline.body);
      for (size_t i = 0; i < car.state.size(); ++i) {
        SLRR_REQUIRE(car.state[i].jacking == baseline.state[i].jacking);
        SLRR_REQUIRE(car.state[i].force == baseline.state[i].force);
      }
      if (policy == 2) {
        SLRR_REQUIRE(car.state[0].contact && car.state[1].contact);
      } else {
        SLRR_REQUIRE(!car.state[corner].contact);
      }
    }
  }
}

SLRR_TEST(invalid_anti_roll_coefficients_individually_act_as_zero) {
  const double invalid[] = {-1, -std::numeric_limits<double>::max(),
      std::numeric_limits<double>::infinity(),
      -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()};
  for (double value : invalid) {
    for (int component = 0; component < 3; ++component) {
      static const auto rest = settled(loaded_anti_roll_fixture(25));
      auto baseline = rest;
      set_roll(baseline, .04);
      baseline.body.set_omega({0, 0, .2});
      auto car = baseline;
      for (int i = 0; i < 10; ++i) seed_anti_roll(car, baseline);
      if (component == 0) {
        car.anti_roll[0] = {value, value};
      } else if (component == 1) {
        baseline.anti_roll[0] = {0, 2000};
        car.anti_roll[0] = {value, 2000};
      } else {
        baseline.anti_roll[0] = {12000, 0};
        car.anti_roll[0] = {12000, value};
      }
      // The valid half of the pair still acts.
      if (component) SLRR_REQUIRE(std::abs(anti_roll_force(baseline, 0)) > 50);
      one_step(baseline);
      one_step(car);
      require_same_body(car.body, baseline.body);
      for (size_t i = 0; i < car.state.size(); ++i) {
        SLRR_REQUIRE(car.state[i].jacking == baseline.state[i].jacking);
        SLRR_REQUIRE(car.state[i].force == baseline.state[i].force);
      }
    }
  }
}

SLRR_TEST(extreme_anti_roll_coefficients_stay_finite_at_the_paired_weight_cap) {
  const double limit = .5 * 1200 * 9.81;
  for (double coefficient : {1e12, std::numeric_limits<double>::max()}) {
    for (double rate : {-3.0, 3.0}) {
      auto car = loaded_anti_roll_fixture();
      // A right corner 2 m longer than the left against travel rates of -/+6 m/s makes both
      // DBL_MAX products overflow; opposing spring and damper terms must not
      // become NaN. The rates are injected as the last step's travel.
      car.wheels[1].center.y += 2;
      car.wheels[1].maximum = 5;
      auto baseline = car;
      car.anti_roll[0] = {coefficient, coefficient};
      seed_anti_roll(car, baseline);
      SLRR_REQUIRE(car.state[0].contact && car.state[1].contact);
      for (auto* v : {&car, &baseline}) {
        v->state[0].speed = -rate;
        v->state[1].speed = rate;
      }
      const double deflection = car.state[1].length - car.state[0].length;
      SLRR_REQUIRE(deflection > 1.9);
      const double force = std::copysign(limit, deflection + 2 * rate);
      one_step(baseline);
      one_step(car);
      require_bar_jacking(car, baseline, 0, force);
      for (size_t i = 0; i < car.state.size(); ++i) {
        // The tyre cannot pull: an unloaded corner's share is lost.
        const double moved = i == 0 ? force : i == 1 ? -force : 0;
        const double expected = std::clamp(baseline.state[i].force + moved, 0.0, 3 * 1200 * 9.81);
        SLRR_REQUIRE(std::isfinite(car.state[i].force));
        SLRR_REQUIRE(std::abs(car.state[i].force - expected) < 1e-6);
      }
      SLRR_REQUIRE(car.body.position.finite() && car.body.velocity.finite());
      SLRR_REQUIRE(car.body.momentum.finite() && car.body.omega().finite());
    }
  }
}

SLRR_TEST(anti_roll_on_an_engineless_coasting_car_moves_load_between_its_tyres) {
  // Bars work without an engine or drive (passive and parked cars), through
  // the same corner suspensions: the rolled car's compressed side gains tyre
  // load on both axles.
  Car coasting;
  auto& before = coasting.dynamics;
  before.drive.torque = [](double) { return 0.0; };
  before.drive.gears = 0;
  before.drive.ratios = {};
  before.drive.starter = 0;
  before.engine_running = false;
  before.engine_omega = 0;
  set_roll(before, .04);
  before.body.velocity = {2, 0, -12};
  for (auto& s : before.state) s.spin = 12 / .31;
  auto baseline = before, car = before;
  car.anti_roll = {{{20000, 500}, {30000, 800}}};
  seed_anti_roll(car, baseline);
  const double front = anti_roll_force(car, 0), rear = anti_roll_force(car, 1);
  SLRR_REQUIRE(std::abs(front) > 100 && std::abs(rear) > 100);
  one_step(baseline);
  one_step(car);
  SLRR_REQUIRE(!car.engine_running && car.engine_omega == 0 && car.gear == 0);
  for (size_t i = 0; i < car.state.size(); ++i) {
    const double force = i < 2 ? front : rear;
    const double expected = i % 2 ? -force : force;
    SLRR_REQUIRE(std::abs(car.state[i].jacking - baseline.state[i].jacking - expected) < 1e-9);
    SLRR_REQUIRE(car.state[i].contact && baseline.state[i].contact && car.state[i].force > 0);
    SLRR_REQUIRE((car.state[i].force - baseline.state[i].force) * expected > 0);
  }
  // Rolled right side up (+0.04): the left corners are the compressed ones.
  SLRR_REQUIRE(front > 0 && rear > 0);
  SLRR_REQUIRE((car.body.momentum - baseline.body.momentum).length() > 1e-5);
}

// Force feedback (steering_feedback.cpp). One front tyre at slip angle a
// (rad), the solver's sign: lateral speed to the right, force to the left.
SteeringFeedbackWheel front_tyre(double a, double load = 3500) {
  const double t = std::tan(a);
  const auto f = tire_forces(load, 1, 20, 20, 20 * t, tyre(205));
  return {true, load, t, f.lateral, tyre(205), 0, f.aligning};
}
float settled_torque(double a, double speed = 20, double load = 3500) {
  SteeringFeedback feedback;
  float torque = 0;
  for (int i = 0; i < 120; ++i)
    torque = feedback.update({front_tyre(a, load), front_tyre(a, load)}, speed, 1. / 60).torque;
  return torque;
}

SLRR_TEST(steering_feedback_pulls_back_and_goes_light_past_the_peak) {
  const double peak = SteeringFeedback::peak_slip_angle(3500, tyre(205));
  SLRR_REQUIRE(peak > 6 * std::numbers::pi / 180 && peak < 10 * std::numbers::pi / 180);
  // Heading left of the travel (lateral speed to the right): turn back right.
  SLRR_REQUIRE(settled_torque(.03) < -.2f);
  SLRR_REQUIRE(settled_torque(-.03) > .2f);
  SLRR_REQUIRE(std::abs(settled_torque(.03) + settled_torque(-.03)) < 1e-6f);
  // The aligning torque peaks before the grip, then the wheel goes light.
  const float building = std::abs(settled_torque(.4 * peak));
  const float sliding = std::abs(settled_torque(2 * peak));
  SLRR_REQUIRE(sliding < building * .6f);
  // Its scale is the front tyres' peak torque: never past full range.
  float strongest = 0;
  for (double a = .005; a < .5; a += .005) strongest = std::max(strongest, std::abs(settled_torque(a)));
  SLRR_REQUIRE(strongest > .9f && strongest <= 1.f);
  // A heavier car pulls about the same share of the range at the same slip;
  // the cornering stiffness per newton falls with load (#418).
  SLRR_REQUIRE(std::abs(settled_torque(.03, 20, 5000) - settled_torque(.03)) < .1f);
}

SLRR_TEST(steering_feedback_fades_when_parked_or_airborne) {
  SLRR_REQUIRE(settled_torque(.05, 0) == 0.f);
  SteeringFeedback feedback;
  const auto parked = feedback.update({front_tyre(0), front_tyre(0)}, 0, 1. / 60);
  const auto moving = feedback.update({front_tyre(0), front_tyre(0)}, 30, 1. / 60);
  SLRR_REQUIRE(parked.damper > moving.damper * 2);
  for (int i = 0; i < 60; ++i) feedback.update({front_tyre(.05), front_tyre(.05)}, 20, 1. / 60);
  SteeringFeedbackOutput out;
  for (int i = 0; i < 30; ++i) out = feedback.update({SteeringFeedbackWheel{}, SteeringFeedbackWheel{}}, 20, 1. / 60);
  SLRR_REQUIRE(std::abs(out.torque) < 1e-3f);
}

SLRR_TEST(steering_feedback_kicks_on_bumps_and_jolts_on_impacts) {
  SteeringFeedback feedback;
  for (int i = 0; i < 30; ++i) feedback.update({front_tyre(0), front_tyre(0)}, 20, 1. / 60);
  // A bump under the left wheel (its suspension shortening) turns it left.
  auto left = front_tyre(0), right = front_tyre(0);
  SteeringFeedbackOutput out;
  left.suspension_speed = -.4;
  for (int i = 0; i < 4; ++i) out = feedback.update({left, right}, 20, 1. / 60);
  SLRR_REQUIRE(out.detail > .1f && out.detail <= SteeringFeedback::kBumpLimit + 1e-6);
  left.suspension_speed = 0;
  right.suspension_speed = -.4;
  for (int i = 0; i < 6; ++i) out = feedback.update({left, right}, 20, 1. / 60);
  SLRR_REQUIRE(out.detail < -.1f);
  // Both wheels together (a dip across the road): no kick, no vibration (a
  // rough road no longer plays a sine, #405).
  left.suspension_speed = right.suspension_speed = -.4;
  for (int i = 0; i < 20; ++i) out = feedback.update({left, right}, 20, 1. / 60);
  SLRR_REQUIRE(std::abs(out.detail) < 1e-3f && out.vibration == 0.f);
  // The solver's step-to-step chatter (small rates flipping every frame)
  // stays below the dead band: no rattle.
  float chatter = 0;
  for (int i = 0; i < 60; ++i) {
    left.suspension_speed = i % 2 ? .08 : -.08;
    right.suspension_speed = -left.suspension_speed;
    chatter = std::max(chatter, std::abs(feedback.update({left, right}, 20, 1. / 60).detail));
  }
  SLRR_REQUIRE(chatter < .03f);
  // An impact knocks the wheel once, then dies out within a few tenths,
  // without changing sign (no ring).
  left.suspension_speed = right.suspension_speed = 0;
  for (int i = 0; i < 60; ++i) feedback.update({left, right}, 20, 1. / 60);
  out = feedback.update({left, right}, 20, 1. / 60, .8);
  SLRR_REQUIRE(out.impact > .4f && out.impact <= SteeringFeedback::kImpactLimit + 1e-6);
  for (int i = 0; i < 30; ++i) {
    out = feedback.update({left, right}, 20, 1. / 60);
    SLRR_REQUIRE(out.impact >= 0.f);
  }
  SLRR_REQUIRE(out.impact < .01f);
}

SLRR_TEST(steering_feedback_vibrates_when_the_front_tyres_scrub) {
  const double peak = SteeringFeedback::peak_slip_angle(3500, tyre(205));
  SteeringFeedback grip, scrub;
  SteeringFeedbackOutput a, b;
  for (int i = 0; i < 60; ++i) {
    a = grip.update({front_tyre(.5 * peak), front_tyre(.5 * peak)}, 20, 1. / 60);
    b = scrub.update({front_tyre(2 * peak), front_tyre(2 * peak)}, 20, 1. / 60);
  }
  SLRR_REQUIRE(a.vibration < .01f);
  // Light and low: a scrub texture, not a rumble motor.
  SLRR_REQUIRE(b.vibration > .1f && b.vibration <= .15f);
  SLRR_REQUIRE(b.vibration_hz >= 18 && b.vibration_hz <= 26);
}

SLRR_TEST(steering_feedback_centres_a_car_in_a_turn) {
  for (double steer : {.05, -.05}) {
    Car car;
    car.run(1, 0, 0, 0);
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -20});
    for (auto& wheel : car.dynamics.state) wheel.spin = 20 / .31;
    car.dynamics.drive.engaged = false;
    SteeringFeedback feedback;
    float torque = 0;
    for (int i = 0; i < 90; ++i) {
      car.run(1. / 60, 0, 0, steer);
      std::array<SteeringFeedbackWheel, 2> front;
      for (int w = 0; w < 2; ++w) {
        const auto& st = car.dynamics.state[w];
        auto t = car.dynamics.drive.wheels[w].tyre;
        t.radius = car.dynamics.wheels[w].radius;
        front[w] = {st.contact, st.force, st.slip_angle, st.tire_force.lateral, t, st.speed,
                    st.tire_force.aligning, caster_trail(car.dynamics.wheels[w], st.length)};
      }
      torque = feedback.update(front, car.speed(), 1. / 60).torque;
    }
    // Steered left (positive), the tyres turn the wheel back right.
    SLRR_REQUIRE(steer > 0 ? torque < -.1f : torque > .1f);
  }
}

SLRR_TEST(steering_feedback_centres_a_rolling_wheel_from_its_kingpin) {
  // Barely rolling, the tyres' torque has faded; the kingpin's still centres.
  auto left = front_tyre(0), right = front_tyre(0);
  left.jacking = right.jacking = -20;  // steered left: pushes right
  SteeringFeedback feedback;
  float rolling = 0, parked = 0;
  for (int i = 0; i < 30; ++i) rolling = feedback.update({left, right}, 1, 1. / 60).torque;
  SteeringFeedback stopped;
  for (int i = 0; i < 30; ++i) parked = stopped.update({left, right}, 0, 1. / 60).torque;
  SLRR_REQUIRE(rolling < -.02f);
  SLRR_REQUIRE(parked == 0.f);
}

// Brake distribution (brake_balance.hpp): the stock Baiern CoupeSport discs,
// 3718 Nm front and 2928 Nm rear before Brake.java's split.
std::array<double, 4> stock_split(double balance) {
  return {3718 * (1 - balance), 3718 * (1 - balance), 2928 * balance, 2928 * balance};
}
double front_share(const std::array<double, 4>& b) {
  return (b[0] + b[1]) / (b[0] + b[1] + b[2] + b[3]);
}

SLRR_TEST(stock_brake_balance_puts_seventy_percent_on_the_front) {
  auto b = stock_split(.5);
  const double before = b[0] + b[1] + b[2] + b[3];
  SLRR_REQUIRE(std::abs(front_share(b) - .559) < .001);
  slrr::distribute_brakes(b, 2, .5);
  SLRR_REQUIRE(std::abs(front_share(b) - .7) < 1e-9);
  SLRR_REQUIRE(std::abs(b[0] + b[1] + b[2] + b[3] - before) < 1e-6);
  SLRR_REQUIRE(b[0] == b[1] && b[2] == b[3]);
}

SLRR_TEST(the_brake_adjuster_moves_the_front_share) {
  double previous = 2;
  for (double balance : {0.0, .2, .35, .5, .65, .8, 1.0}) {
    auto b = stock_split(balance);
    slrr::distribute_brakes(b, 2, balance);
    const double share = front_share(b);
    SLRR_REQUIRE(share < previous && share >= .4 - 1e-9 && share <= 1 + 1e-9);
    // At an end of the adjuster the empty axle is rebuilt from the other one.
    if (balance > 0 && balance < 1)
      SLRR_REQUIRE(std::abs(b[0] + b[1] + b[2] + b[3] - .5 * 2 * (3718 + 2928)) < 1e-6);
    previous = share;
  }
  // A car with no rear brakes keeps what the scripts gave.
  std::array<double, 4> front_only{1000, 1000, 0, 0};
  slrr::distribute_brakes(front_only, 2, .5);
  SLRR_REQUIRE(front_only[0] == 1000 && front_only[2] == 0);
}

SLRR_TEST(hard_braking_declutches_so_the_engine_never_pushes_the_rear_wheels) {
  // #448: a 100-0 stop with the automatic box and the auto clutch. The box
  // downshifts to first near 44 km/h; with the clutch closed the engine's
  // reflected inertia (0.38 x 12.9^2 kg m^2) pushed the rear wheels and
  // their braking force fell from about 1.8 to 0.5 kN below 37 km/h.
  // Rear brakes too weak to lock the wheels stand in for the ABS, which
  // keeps them rolling: a locked wheel hides the engine's push.
  Car car;
  for (int i = 2; i < 4; ++i) car.dynamics.drive.wheels[i].brake = 700;
  while (car.speed() * 3.6 < 100) car.run(1. / 60, 1, 0, 0);
  double high = 0, low = 0;
  int high_n = 0, low_n = 0;
  while (car.speed() > .5) {
    car.run(1. / 60, 0, 1, 0);
    const double kph = car.speed() * 3.6;
    const double rear = std::abs(car.dynamics.state[2].tire_force.longitudinal) +
                        std::abs(car.dynamics.state[3].tire_force.longitudinal);
    if (kph < 70 && kph > 50) high += rear, ++high_n;
    if (kph < 37 && kph > 10) low += rear, ++low_n;
  }
  SLRR_REQUIRE(high_n > 0 && low_n > 0);
  high /= high_n;
  low /= low_n;
  std::printf("BRAKE rear force 50-70 km/h %.0f N, 10-37 km/h %.0f N, gear %d\n", high, low,
              car.dynamics.gear);
  SLRR_REQUIRE(low > high * .85);
  SLRR_REQUIRE(car.dynamics.gear == 1);  // stopped in first, ready to launch
}

SLRR_TEST(coasting_engine_braking_fades_with_the_speed) {
  // #448: lifting off at 100 km/h. The automatic box downshifted at 2940 rpm
  // back up to 4000-4650 rpm, so the engine braking grew as the car slowed
  // (0.06 g in third, 0.16 g in first at 43 km/h). It now holds its gear and
  // downshifts near idle.
  Car car;
  while (car.speed() * 3.6 < 100) car.run(1. / 60, 1, 0, 0);
  const int lifted_gear = car.dynamics.gear;
  double decel_90 = 0, decel_40 = 0, worst_rpm = 0;
  while (car.speed() * 3.6 > 15) {
    const double before = car.speed();
    car.run(1. / 60, 0, 0, 0);
    const double decel = (before - car.speed()) * 60 / 9.81;
    const double kph = car.speed() * 3.6;
    if (std::abs(kph - 90) < 1) decel_90 = decel;
    if (std::abs(kph - 40) < 1) decel_40 = decel;
    if (car.dynamics.gear < lifted_gear)
      worst_rpm = std::max(worst_rpm, car.dynamics.engine_omega * 9.549);
  }
  std::printf("COAST %.3f g at 90 km/h, %.3f g at 40 km/h, %.0f rpm after downshifts\n",
              decel_90, decel_40, worst_rpm);
  SLRR_REQUIRE(decel_90 > 0 && decel_40 > 0);
  SLRR_REQUIRE(decel_40 < decel_90);
  SLRR_REQUIRE(worst_rpm < 7000 * .42);
}

SLRR_TEST(releasing_a_hard_brake_at_speed_takes_up_without_a_jolt) {
  // #448: the auto clutch opens for a hard stop. Released at 50 km/h, it
  // takes up again with the engine already at the road speed's rpm.
  Car car;
  for (int i = 2; i < 4; ++i) car.dynamics.drive.wheels[i].brake = 700;
  while (car.speed() * 3.6 < 100) car.run(1. / 60, 1, 0, 0);
  while (car.speed() * 3.6 > 50) car.run(1. / 60, 0, 1, 0);
  double worst = 0;
  for (int i = 0; i < 60; ++i) {
    const double before = car.speed();
    car.run(1. / 60, 0, 0, 0);
    if (i >= 18) worst = std::max(worst, (before - car.speed()) * 60 / 9.81);
  }
  std::printf("TAKE-UP worst deceleration %.3f g, gear %d, %.0f rpm\n", worst,
              car.dynamics.gear, car.dynamics.engine_omega * 9.549);
  SLRR_REQUIRE(worst < .08);
}

// Brakes as hardware and the ABS/ASR driving aids (#446).

// A straight stop from `kph` at full pedal; returns the distance and the
// time any wheel spent below 30 % of the car's speed.
struct Stop {
  double distance = 0, locked = 0;
};
Stop full_stop(Car& car, double kph) {
  car.run(1, 0, 0, 0);
  car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -kph / 3.6});
  for (auto& wheel : car.dynamics.state) wheel.spin = kph / 3.6 / .31;
  car.dynamics.gear = 0;
  const Vec3 start = car.dynamics.body.position;
  Stop out;
  for (int tick = 0; tick < 60 * 15 && car.speed() > .1; ++tick) {
    car.run(1. / 60, 0, 1, 0);
    for (const auto& w : car.dynamics.state)
      if (car.speed() > 3 && std::abs(w.spin) * .31 < .3 * car.speed()) out.locked += 1. / 60 / 4;
  }
  const Vec3 d = car.dynamics.body.position - start;
  out.distance = std::hypot(d.x, d.z);
  return out;
}

SLRR_TEST(abs_keeps_the_wheels_turning_and_stops_shorter_than_locked) {
  Stop result[2];
  for (int abs = 0; abs < 2; ++abs) {
    Car car;
    for (auto& wheel : car.dynamics.drive.wheels) wheel.brake = 5000;  // locks at once
    car.dynamics.drive.abs_strength = abs;
    result[abs] = full_stop(car, 100);
  }
  SLRR_REQUIRE(result[0].locked > 1);
  SLRR_REQUIRE(result[1].locked < .05);
  // A wheel locked at speed keeps about 0.8 of its peak (#510's slide
  // share, #522's sliding-speed loss): ABS 37.89 m against 42.07 m locked.
  SLRR_REQUIRE(result[1].distance < result[0].distance - 2);
  SLRR_REQUIRE(result[1].distance > 25);  // still bounded by the tyres
}

SLRR_TEST(abs_cycles_one_wheel_holds_the_rear_axle_together_and_delays_the_yaw) {
  AbsModulator abs;
  const std::array<bool, 4> all{true, true, true, true};
  std::array<double, 4> wheels{30, 30, 30, 30}, rates{};
  // Front left and rear left on ice: their wheels drop towards a lock.
  double minimum_left = 1, high_side = 0;
  for (int step = 0; step < 400; ++step) {
    const bool locking = abs.pressure(0) > .3;
    wheels[0] = wheels[2] = locking ? 18 : 29;
    rates[0] = rates[2] = locking ? -60 : 40;
    abs.update(.001, 1, 1, 30, 9, wheels, rates, all, all, 2);
    minimum_left = std::min(minimum_left, abs.pressure(0));
    if (step == 100) high_side = abs.pressure(1);
    SLRR_REQUIRE(abs.pressure(2) == abs.pressure(3));  // select-low rear
    SLRR_REQUIRE(abs.pressure(0) <= 1 && abs.pressure(1) <= 1);
  }
  SLRR_REQUIRE(minimum_left < .3);
  SLRR_REQUIRE(abs.active());
  // #474: each cycle on the icy wheels counts one release (the feedback's
  // knocks); the grippy front never released its wheel.
  SLRR_REQUIRE(abs.releases(0) >= 2 && abs.releases(0) < 20);
  SLRR_REQUIRE(abs.releases(1) == 0);
  // The grippy front wheel may not take the full pedal at once.
  SLRR_REQUIRE(high_side < .9);
  SLRR_REQUIRE(abs.pressure(1) > high_side);
}

SLRR_TEST(abs_lets_the_wheels_lock_below_walking_pace) {
  AbsModulator abs;
  const std::array<bool, 4> all{true, true, true, true};
  abs.update(.001, .8, 1, 1.5, 9, {0, 0, 0, 0}, {-50, -50, -50, -50}, all, all, 2);
  for (size_t i = 0; i < 4; ++i) SLRR_REQUIRE(abs.pressure(i) == .8);
  SLRR_REQUIRE(!abs.active());
}

SLRR_TEST(the_reference_speed_follows_the_accelerometer_while_every_wheel_locks) {
  ReferenceSpeed reference;
  reference.reset(30);
  const std::array<bool, 4> all{true, true, true, true}, none{};
  for (int step = 0; step < 350; ++step)
    reference.update(.001, -9, true, {0, 0, 0, 0}, all, none);
  SLRR_REQUIRE(std::abs(reference.speed() - (30 - 9 * .35)) < .1);
  // Released wheels that never spin back up: the car has stopped. An impact
  // spike on the accelerometer does not hold the estimate up either.
  ReferenceSpeed stopped;
  stopped.reset(2);
  stopped.update(.001, 5000, true, {0, 0, 0, 0}, all, none);
  SLRR_REQUIRE(stopped.speed() < 2.1);
  for (int step = 0; step < 450; ++step)
    stopped.update(.001, 0, true, {0, 0, 0, 0}, all, none);
  SLRR_REQUIRE(stopped.speed() == 0);
  // A wheel spinning back up on ice keeps the estimate.
  ReferenceSpeed ice;
  ice.reset(20);
  for (int step = 0; step < 800; ++step)
    ice.update(.001, -1, true, {step * .015, 0, 0, 0}, all, none);
  SLRR_REQUIRE(ice.speed() > 18);
  // Driving: the undriven wheels give the speed, not the spinning ones.
  ReferenceSpeed driving;
  driving.reset(10);
  const std::array<bool, 4> front{true, true, false, false};
  for (int step = 0; step < 200; ++step)
    driving.update(.001, 3, false, {10.3, 10.3, 16, 16}, all, front);
  SLRR_REQUIRE(std::abs(driving.speed() - 10.3) < .05);
}

SLRR_TEST(asr_limits_wheelspin_in_second_gear_at_speed) {
  double slip[2];
  for (int asr = 0; asr < 2; ++asr) {
    Car car;
    car.dynamics.drive.torque = [](double rpm) { return std::clamp(300 + rpm * .06, 0., 650.); };
    for (auto& wheel : car.dynamics.drive.wheels) wheel.tyre.friction *= .5;  // wet road
    car.dynamics.drive.asr_strength = asr;
    car.run(1, 0, 0, 0);
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -14});
    for (auto& wheel : car.dynamics.state) wheel.spin = 14 / .31;
    car.dynamics.gear = 2;
    car.dynamics.engine_omega = 14 / .31 * car.dynamics.drive.ratios[2];
    slip[asr] = 0;
    for (int tick = 0; tick < 120; ++tick) {
      car.run(1. / 60, 1, 0, 0);
      if (tick > 30)
        slip[asr] = std::max(slip[asr], car.dynamics.state[2].spin * .31 - car.speed());
    }
  }
  SLRR_REQUIRE(slip[0] > 5);
  SLRR_REQUIRE(slip[1] < 2.5);
}

SLRR_TEST(asr_brakes_the_one_spinning_wheel_of_an_open_axle) {
  TractionControl asr;
  const std::array<bool, 4> all{true, true, true, true}, rear{false, false, true, true};
  for (int step = 0; step < 300; ++step)
    asr.update(.001, 1, true, 5, {5, 5, 11, 5.2}, rear, all);
  SLRR_REQUIRE(asr.brake(2) > .05);
  SLRR_REQUIRE(asr.brake(3) < 1e-6 && asr.brake(0) < 1e-6);
  SLRR_REQUIRE(asr.torque_factor() < .9);
  SLRR_REQUIRE(asr.active());
  // The driver lifting or braking hands everything back.
  for (int step = 0; step < 500; ++step)
    asr.update(.001, 1, false, 5, {5, 5, 11, 5.2}, rear, all);
  SLRR_REQUIRE(asr.brake(2) < .01 && asr.torque_factor() > .98);
}

SLRR_TEST(pad_friction_has_a_cold_bite_a_working_window_and_fades) {
  const auto street = brake_hardware(0, 2, .286), race = brake_hardware(2, 2, .286),
             carbon = brake_hardware(0, 3, .286);
  SLRR_REQUIRE(pad_friction_factor(street, 25) > .85 && pad_friction_factor(street, 25) < 1);
  SLRR_REQUIRE(pad_friction_factor(street, 200) == 1);
  SLRR_REQUIRE(pad_friction_factor(street, 600) < .65);
  SLRR_REQUIRE(pad_friction_factor(race, 25) < pad_friction_factor(street, 25));
  SLRR_REQUIRE(pad_friction_factor(race, 600) == 1);
  SLRR_REQUIRE(pad_friction_factor(carbon, 600) > pad_friction_factor(street, 600));
  SLRR_REQUIRE(pad_friction_factor(BrakeHardware{}, 900) == 1);  // stock scripts
  // A vented rotor stores more heat and sheds it faster than a solid one.
  const auto solid = brake_hardware(0, 0, .286);
  SLRR_REQUIRE(rotor_heat_capacity(street) > rotor_heat_capacity(solid));
  SLRR_REQUIRE(rotor_cooling(street, 25, 300) > rotor_cooling(solid, 25, 300));
  SLRR_REQUIRE(rotor_cooling(street, 40, 300) > rotor_cooling(street, 5, 300));
}

SLRR_TEST(a_stop_heats_the_rotors_and_unspecified_brakes_stay_cold) {
  Car hot, cold;
  for (int i = 0; i < 4; ++i) {
    hot.dynamics.drive.wheels[i].brake = i < 2 ? 2400 : 1100;
    hot.dynamics.drive.wheels[i].hardware = brake_hardware(0, i < 2 ? 2 : 0, i < 2 ? .286 : .276);
  }
  hot.dynamics.drive.abs_strength = 1;
  full_stop(hot, 100);
  full_stop(cold, 100);
  // 1300 kg from 100 km/h is 500 kJ: about 40 deg C on each disc (the
  // fronts take two thirds of it, but the solid rears store half as much).
  const double front = hot.dynamics.state[0].brake_temperature;
  SLRR_REQUIRE(front > 50 && front < 150);
  SLRR_REQUIRE(hot.dynamics.state[2].brake_temperature > kAmbientTemperature + 20);
  for (const auto& wheel : cold.dynamics.state)
    SLRR_REQUIRE(wheel.brake_temperature == kAmbientTemperature);
  // Coasting on, the rotor cools.
  hot.run(1, 0, 0, 0);  // the pedal released first
  hot.dynamics.body.velocity = hot.dynamics.body.orientation.rotate({0, 0, -25});
  for (auto& wheel : hot.dynamics.state) wheel.spin = 25 / .31;
  hot.run(20, 0, 0, 0);
  SLRR_REQUIRE(hot.dynamics.state[0].brake_temperature < front - 5);
}

SLRR_TEST(tyres_warm_up_rolling_and_sliding_and_set_the_grip) {
  const auto street = tyre_thermal_spec(0, .31, .205), race = tyre_thermal_spec(2, .31, .205);
  // Ten minutes at 100 km/h on 3500 N: the hysteresis warms the carcass to a
  // road tyre's 40-70 deg C, the tread a little less.
  TyreTemperature cruise;
  for (int step = 0; step < 600000; ++step)
    cruise = step_tyre_temperature(street, cruise, 0, 3500 * .012 * 27.8, kAmbientTemperature,
                                   27.8, .001);
  SLRR_REQUIRE(cruise.carcass > 40 && cruise.carcass < 70);
  SLRR_REQUIRE(cruise.surface > 30 && cruise.surface < cruise.carcass);
  // A burnout (20 kW of sliding) heats the tread within seconds.
  TyreTemperature burnout;
  for (int step = 0; step < 4000; ++step)
    burnout = step_tyre_temperature(street, burnout, 20000, 0, kAmbientTemperature, 0, .001);
  SLRR_REQUIRE(burnout.surface > 60);
  SLRR_REQUIRE(burnout.carcass < burnout.surface);
  // #472: a slide's flash heat leaves the skin within seconds. A 4 s, 40 kW
  // wheelspin on a 275/40R19 sport tyre, then 4 s rolling at 15 m/s: the
  // rubber that sets the grip sheds most of its rise, the bulk keeps some.
  const auto rear = tyre_thermal_spec(1, .351, .275);
  TyreTemperature spin;
  for (int step = 0; step < 4000; ++step)
    spin = step_tyre_temperature(rear, spin, 40000, 0, kAmbientTemperature, 3, .001);
  const double flash = tyre_grip_temperature(spin) - kAmbientTemperature;
  SLRR_REQUIRE(flash > 40);
  for (int step = 0; step < 4000; ++step)
    spin = step_tyre_temperature(rear, spin, 0, 4500 * .012 * 15, kAmbientTemperature, 15, .001);
  SLRR_REQUIRE(tyre_grip_temperature(spin) - kAmbientTemperature < .6 * flash);
  SLRR_REQUIRE(spin.tread > kAmbientTemperature + 10);
  // Grip: cold below the window, full in it, falling past it; a racing
  // compound is weaker cold than a street one. A tenth of each curve's
  // loss applies (#510): a street tyre at 180 deg C keeps 98 %.
  SLRR_REQUIRE(tyre_grip_factor(street, 25) < 1 && tyre_grip_factor(street, 25) > .99);
  SLRR_REQUIRE(tyre_grip_factor(street, 70) == 1);
  SLRR_REQUIRE(std::abs(tyre_grip_factor(street, 180) - .98) < 1e-9);
  SLRR_REQUIRE(tyre_grip_factor(race, 25) < tyre_grip_factor(street, 25));
  SLRR_REQUIRE(tyre_grip_factor(race, 100) == 1);
  // Without the patched Tyre: ambient and the scripted grip.
  const TyreThermalSpec none;
  SLRR_REQUIRE(tyre_grip_factor(none, 300) == 1);
  SLRR_REQUIRE(step_tyre_temperature(none, {200, 200}, 1e5, 1e4, 600, 30, 1).surface ==
               kAmbientTemperature);
  // A hot brake warms the carcass through the rim.
  TyreTemperature rim;
  for (int step = 0; step < 60000; ++step)
    rim = step_tyre_temperature(street, rim, 0, 0, 500, 0, .001);
  SLRR_REQUIRE(rim.carcass > kAmbientTemperature + 2);
}

SLRR_TEST(hot_tyres_gain_pressure_and_soften) {
  // #461: 2.0 bar set cold at ambient; the air follows the carcass.
  SLRR_REQUIRE(std::abs(tyre_hot_pressure(2, kAmbientTemperature) - 2) < 1e-9);
  SLRR_REQUIRE(tyre_hot_pressure(2, 80) > 2.5 && tyre_hot_pressure(2, 80) < 2.65);
  const auto sport = tyre_thermal_spec(1, .31, .205), race = tyre_thermal_spec(2, .31, .205);
  // At the working carcass temperature the scripted tyre is unchanged.
  const auto working = tyre_pressure_effect(sport, 2, {tyre_working_tread(sport), tyre_working_carcass(sport), tyre_working_tread(sport)});
  SLRR_REQUIRE(std::abs(working.ratio - 1) < 1e-9 && std::abs(working.stiffness - 1) < 1e-9);
  SLRR_REQUIRE(working.relaxation == 1 && working.rolling == 1 && working.nominal_load == 1);
  // Cold: under its working pressure, so a lazier, softer, draggier tyre.
  const auto cold = tyre_pressure_effect(sport, 2, {});
  SLRR_REQUIRE(cold.ratio < .95 && cold.ratio > .8);
  SLRR_REQUIRE(cold.relaxation > 1 && cold.rolling > 1 && cold.nominal_load < 1);
  // The low pressure softens the carcass; cold rubber is stiffer itself, so
  // a cold tyre's stiffness stays about as scripted.
  SLRR_REQUIRE(tyre_pressure_effect(sport, 2, {tyre_working_tread(sport), 25, tyre_working_tread(sport)}).stiffness < .97);
  SLRR_REQUIRE(std::abs(cold.stiffness - 1) < .05);
  // A cold racing tyre is further from its window than a sport one.
  SLRR_REQUIRE(tyre_pressure_effect(race, 2, {}).ratio < cold.ratio);
  // Hot: over-pressured, quicker; an overheated tread loses stiffness.
  const auto hot = tyre_pressure_effect(sport, 2, {tyre_working_tread(sport), 110, tyre_working_tread(sport)});
  SLRR_REQUIRE(hot.ratio > 1.05 && hot.relaxation < 1 && hot.stiffness > 1);
  const auto cooked = tyre_pressure_effect(sport, 2, {200, 110, 200});
  SLRR_REQUIRE(cooked.stiffness < hot.stiffness * .9);
  // Without the patched Tyre or a known pressure: nothing changes.
  SLRR_REQUIRE(tyre_pressure_effect(TyreThermalSpec{}, 2, {100, 100}).stiffness == 1);
  SLRR_REQUIRE(tyre_pressure_effect(sport, 0, {100, 100}).pressure == 0);
}

SLRR_TEST(the_tread_wears_with_hot_sliding) {
  // #461: each sliding joule counts once up to 100 deg C, about 30 times at
  // 300 (a burnout tears the tread off).
  SLRR_REQUIRE(tyre_wear_weight(80) == 1);
  SLRR_REQUIRE(tyre_wear_weight(300) > 25 && tyre_wear_weight(300) < 35);
  // A ten-second burnout at 50 kW on a hot sport tyre takes about a tenth.
  const double sport_life = .708 * 2755359744.0 * kWearJoulesPerUnit;  // the script's value
  const double burnout = 10 * 50000 * tyre_wear_weight(300) / sport_life;
  SLRR_REQUIRE(burnout > .07 && burnout < .14);
  // Worn: stiffer; down to the cords, less grip.
  SLRR_REQUIRE(tyre_wear_grip(1) == 1 && tyre_wear_grip(.2) == 1);
  SLRR_REQUIRE(tyre_wear_grip(0) == .6 && tyre_wear_grip(.075) > .6);
  SLRR_REQUIRE(tyre_wear_stiffness(0) > tyre_wear_stiffness(1));
  // The solver counts the work: a spinning wheel's grows, a worn-out tyre
  // corners less.
  double lateral[2];
  for (int worn = 0; worn < 2; ++worn) {
    Car car;
    car.run(1, 0, 0, 0);
    for (auto& w : car.dynamics.drive.wheels) w.tread_wear = worn ? 0 : 1;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -20});
    for (auto& wheel : car.dynamics.state) wheel.spin = 20 / .31;
    car.dynamics.drive.engaged = false;
    const double before = car.dynamics.state[0].wear_work;
    car.run(2, 0, 0, .1);
    SLRR_REQUIRE(car.dynamics.state[0].wear_work > before);
    double force = 0;
    for (const auto& wheel : car.dynamics.state) force += wheel.tire_force.lateral;
    lateral[worn] = std::abs(force);
  }
  SLRR_REQUIRE(lateral[1] < lateral[0] * .8);
}

SLRR_TEST(a_punctured_tyre_deflates_and_the_corner_sinks) {
  // #461: a blowout empties the tyre in a fraction of a second, a pinch over
  // a few; flat, the corner drops on the folded sidewall.
  Car car;
  car.run(3, 0, 0, 0);
  const double height = car.dynamics.body.position.y;
  const auto& front = car.dynamics.state[0];
  const double loaded = front.force;
  car.dynamics.drive.wheels[0].puncture = 1;
  car.run(1, 0, 0, 0);
  SLRR_REQUIRE(front.deflation > .1 && front.deflation < .3);
  car.dynamics.drive.wheels[0].puncture = 2;
  car.run(1, 0, 0, 0);
  SLRR_REQUIRE(front.deflation > .99);
  SLRR_REQUIRE(front.tyre_rate < .3 * 250000);
  SLRR_REQUIRE(car.dynamics.body.position.y < height - .005);
  SLRR_REQUIRE(front.force > .5 * loaded);  // it still carries its corner
  // Repaired (or a new tyre): full again at once.
  car.dynamics.drive.wheels[0].puncture = 0;
  car.run(.1, 0, 0, 0);
  SLRR_REQUIRE(front.deflation == 0);
}

SLRR_TEST(a_locked_stop_grinds_a_flat_spot_that_thumps_once_a_turn) {
  // #461: a locked stop from 100 km/h leaves about a millimetre where each
  // front tyre slid; rolling again, the spot lifts the support once a turn.
  Car car;
  for (auto& w : car.dynamics.drive.wheels) w.tyre_id = 1;
  car.run(1, 0, 0, 0);
  car.dynamics.drive.engaged = false;
  car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -27.8});
  for (auto& wheel : car.dynamics.state) wheel.spin = 27.8 / .31;
  car.run(6, 0, 1, 0);
  const auto& front = car.dynamics.state[0];
  SLRR_REQUIRE(car.speed() < .5);
  SLRR_REQUIRE(front.flat_spot > .0003 && front.flat_spot < .004);
  const double spot = front.flat_spot;
  std::printf("FLAT SPOT after a locked stop from 100 km/h: %.2f mm front, %.2f mm rear\n",
              spot * 1000, car.dynamics.state[2].flat_spot * 1000);
  // Rolling at 60 km/h: the support dips once a turn, by up to the depth.
  car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -16.7});
  for (auto& wheel : car.dynamics.state) wheel.spin = 16.7 / .31;
  double deepest = 0, shallowest = 1;
  int dips = 0;
  bool in_dip = false;
  for (int i = 0; i < 60; ++i) {
    car.run(1. / 60, 0, 0, 0);
    deepest = std::max(deepest, front.flat_drop);
    shallowest = std::min(shallowest, front.flat_drop);
    const bool dip = front.flat_drop > .5 * spot;
    dips += dip && !in_dip;
    in_dip = dip;
  }
  SLRR_REQUIRE(deepest > .5 * spot && shallowest == 0);
  SLRR_REQUIRE(front.flat_spot == spot);  // rolling does not grind it
  // A new tyre has none.
  auto& fitted = car.dynamics.drive.wheels[0];
  fitted.tyre_id = 2;
  car.run(1. / 60, 0, 0, 0);
  SLRR_REQUIRE(front.flat_spot == 0);
  // A tyre loaded from a save brings its spot; a repair (the Tyre clears it
  // and the host bumps the serial) takes it away.
  fitted.tyre_id = 3;
  fitted.flat_spot = .002;
  fitted.flat_spot_angle = 1;
  car.run(1. / 60, 0, 0, 0);
  SLRR_REQUIRE(front.flat_spot == .002 && front.flat_spot_angle == 1);
  fitted.flat_spot = 0;
  ++fitted.flat_serial;
  car.run(1. / 60, 0, 0, 0);
  SLRR_REQUIRE(front.flat_spot == 0);
}

SLRR_TEST(a_kerb_taller_than_the_sidewall_stops_the_tyre_sideways) {
  // #467: drifting at 1.5 m/s into a 13 cm kerb beside the right wheels
  // (the test body's box hangs 15 cm up, wider than the tyres). Above the
  // sidewall bulge it bears on the sidewall: the car is pushed back, not
  // thrown up by the kerb's excess over the bulge.
  for (double kerb : {.13, .08}) {
    Car car;
    for (auto& w : car.dynamics.wheels) w.half_width = .1025;
    car.run(2, 0, 0, 0);
    auto& d = car.dynamics;
    double right = -1e9;
    for (size_t i = 1; i < 4; i += 2) right = std::max(right, d.state[i].center.x);
    const double edge = right + .1025 + .02 + .05;
    const Terrain ground = [&](double x, double, double, GroundHit& hit) {
      hit = {};
      hit.height = x > edge ? kerb : 0;
      return true;
    };
    d.drive.engaged = false;
    d.body.velocity = d.body.orientation.rotate({0, 0, -8}) + Vec3{1.5, 0, 0};
    for (auto& w : d.state) w.spin = 8 / .31;
    double rise = 0, lowest_side = 1e9;
    const double y0 = d.body.position.y;
    for (int i = 0; i < 90; ++i) {
      d.advance(1. / 60, ground);
      rise = std::max(rise, d.body.position.y - y0);
      lowest_side = std::min(lowest_side, d.body.velocity.x);
    }
    std::printf("KERB %.2f m beside: body rise %.1f mm, lateral speed down to %.2f m/s%c",
                kerb, rise * 1000, lowest_side, 10);
    if (kerb > .12) {
      // The wall: pushed back out; the body only rolls on the impact (main:
      // 76 mm, the wheel jumping onto the kerb).
      SLRR_REQUIRE(lowest_side < .3);
      SLRR_REQUIRE(rise < .035);
    } else {
      // Below the bulge the tyre rolls onto it: the car climbs.
      SLRR_REQUIRE(rise > .035);
    }
  }
}

SLRR_TEST(an_angled_kerb_beside_the_tyre_pushes_square_to_itself) {
  // #467: the same 13 cm kerb, parallel or closing in at 20 degrees ahead of
  // the right wheels. Its face pushes square to itself, so the angled one
  // also slows the car (pushing across the wheel only, it did not); met at
  // 2.5 m/s across, the tyre then climbs it, as a real one would.
  double slowed[2], rise[2];
  for (int angled = 0; angled < 2; ++angled) {
    Car car;
    for (auto& w : car.dynamics.wheels) w.half_width = .1025;
    car.run(2, 0, 0, 0);
    auto& d = car.dynamics;
    double right = -1e9;
    for (size_t i = 1; i < 4; i += 2) right = std::max(right, d.state[i].center.x);
    const double edge = right + .1025 + .02 + .02;
    const double z0 = d.body.position.z, slope = angled ? std::tan(20 * std::numbers::pi / 180) : 0;
    // Ahead (z below z0) the angled kerb comes in by tan(20 deg) per metre.
    const Terrain ground = [&](double x, double z, double, GroundHit& hit) {
      hit = {};
      hit.height = x > edge - slope * std::max(0.0, z0 - 1.3 - z) ? .13 : 0;
      return true;
    };
    d.drive.engaged = false;
    d.body.velocity = d.body.orientation.rotate({0, 0, -6}) + Vec3{.3, 0, 0};
    for (auto& w : d.state) w.spin = 6 / .31;
    const double y0 = d.body.position.y;
    rise[angled] = 0;
    for (int i = 0; i < 60; ++i) {
      d.advance(1. / 60, ground);
      rise[angled] = std::max(rise[angled], d.body.position.y - y0);
    }
    slowed[angled] = 6 + d.body.velocity.z;  // forward is -z
  }
  std::printf("ANGLED KERB: speed lost %.2f m/s parallel, %.2f m/s at 20 deg; rise %.1f / %.1f mm%c",
              slowed[0], slowed[1], rise[0] * 1000, rise[1] * 1000, 10);
  SLRR_REQUIRE(slowed[1] > slowed[0] + .3);
  SLRR_REQUIRE(rise[0] < .035);
}

SLRR_TEST(an_exhaust_scrapes_over_a_hump_instead_of_passing_through) {
  // #467: an exhaust 2 cm clear of the road at rest, a 7 cm hump between
  // the wheels. Without a scrape point the pipe passes 5 cm through it; with
  // one it gives 3 cm on its hangers, then the pipe hits and the car is
  // lifted on its suspension; it drags too.
  double speed[2], deepest[2];
  for (int scraping = 0; scraping < 2; ++scraping) {
    Car car;
    car.run(2, 0, 0, 0);
    auto& d = car.dynamics;
    const auto body_point = [&](const RigidBody& b, Vec3 p) {
      return b.position + b.orientation.rotate(p - b.center);
    };
    // A point under the floor, 2 cm above the road where the car rests.
    const Vec3 local{0, 0, 0};
    const double clearance = body_point(d.body, local).y;
    const Vec3 pipe = local + Vec3{0, .02 - clearance, 0};
    if (scraping) {
      d.scrape_points[0] = pipe;
      d.scrape_count = 1;
    }
    const double z0 = d.body.position.z;
    const Terrain hump = [&](double x, double z, double, GroundHit& hit) {
      hit = {};
      // Ramped up over a metre, flat for 4 m, down over a metre.
      const double along = z0 - 2 - z;
      hit.height = std::abs(x) < .3 ? .07 * std::clamp(std::min(along, 6 - along), 0.0, 1.0) : 0;
      return true;
    };
    d.drive.engaged = false;
    d.body.velocity = d.body.orientation.rotate({0, 0, -5});
    for (auto& w : d.state) w.spin = 5 / .31;
    deepest[scraping] = 0;
    for (int i = 0; i < 120; ++i) {
      d.advance(1. / 60, hump);
      const Vec3 at = body_point(d.body, pipe);
      GroundHit hit;
      hump(at.x, at.z, 0, hit);
      deepest[scraping] = std::max(deepest[scraping], hit.height - at.y);
    }
    speed[scraping] = car.speed();
  }
  std::printf("SCRAPE over a 7 cm hump: %.2f m/s (pipe %.1f cm into it) without, %.2f m/s (%.1f cm) with%c",
              speed[0], deepest[0] * 100, speed[1], deepest[1] * 100, 10);
  SLRR_REQUIRE(deepest[0] > .045);  // passed through
  // The hangers' 3 cm, then the pipe stops and the suspension lifts the car.
  SLRR_REQUIRE(deepest[1] < .045 && deepest[1] < deepest[0] - .007);
  SLRR_REQUIRE(speed[1] < speed[0] - .05);  // and dragged
}

SLRR_TEST(an_exhaust_in_the_road_at_rest_is_raised_clear) {
  // #467: a mesh the static ride height puts 1 cm into level ground. The host
  // raises it to 5 mm clear (scrape_lift, from the parked car): a straight is
  // then not slowed, while the same point left in the road drags.
  double speed[3];
  for (int scraping = 0; scraping < 3; ++scraping) {
    Car car;
    car.run(2, 0, 0, 0);
    auto& d = car.dynamics;
    const Vec3 local{0, 0, 0};
    const double clearance = (d.body.position + d.body.orientation.rotate(local - d.body.center)).y;
    if (scraping) {
      d.scrape_points[0] = local + Vec3{0, -.01 - clearance, 0};
      d.scrape_count = 1;
      d.scrape_lift[0] = scraping == 2 ? .015 : 0;
    }
    d.drive.engaged = false;
    d.body.velocity = d.body.orientation.rotate({0, 0, -10});
    for (auto& w : d.state) w.spin = 10 / .31;
    car.run(2, 0, 0, 0);
    speed[scraping] = car.speed();
  }
  SLRR_REQUIRE(speed[1] < speed[0] - .05);           // left in the road: drags
  SLRR_REQUIRE(std::abs(speed[2] - speed[0]) < .01);  // raised clear: does not
}

SLRR_TEST(anti_dive_and_anti_squat_carry_part_of_the_load_transfer) {
  // #469: braking from 20 m/s and launching, with no anti geometry and with
  // the typical strut / independent arm shares. The arms take part of the
  // load transfer: the car dives and squats less, and stops about as short.
  const auto pitch = [](const Car& car) {
    const Vec3 forward = car.dynamics.body.orientation.rotate({0, 0, -1});
    return std::asin(std::clamp(forward.y, -1.0, 1.0));  // nose up positive
  };
  double dive[2], squat[2], stop[2];
  for (int anti = 0; anti < 2; ++anti) {
    const auto set = [&](Car& car) {
      for (size_t i = 0; i < 4; ++i) {
        car.dynamics.wheels[i].anti_brake = anti ? (i < 2 ? .15 : .30) : 0;
        car.dynamics.wheels[i].anti_drive = anti ? (i < 2 ? .10 : .40) : 0;
      }
    };
    Car braking;
    set(braking);
    braking.run(2, 0, 0, 0);
    const double level = pitch(braking);
    braking.dynamics.drive.engaged = false;
    braking.dynamics.body.velocity = braking.dynamics.body.orientation.rotate({0, 0, -20});
    for (auto& w : braking.dynamics.state) w.spin = 20 / .31;
    const Vec3 start = braking.dynamics.body.position;
    dive[anti] = 0;
    for (int i = 0; i < 240 && braking.speed() > .1; ++i) {
      braking.run(1. / 60, 0, 1, 0);
      dive[anti] = std::max(dive[anti], level - pitch(braking));
    }
    stop[anti] = (braking.dynamics.body.position - start).length();
    Car launching;
    set(launching);
    launching.run(2, 0, 0, 0);
    squat[anti] = 0;
    for (int i = 0; i < 120; ++i) {
      launching.run(1. / 60, 1, 0, 0);
      squat[anti] = std::max(squat[anti], pitch(launching) - level);
    }
  }
  std::printf("ANTI dive %.2f -> %.2f deg, squat %.2f -> %.2f deg, stop %.1f -> %.1f m%c",
              dive[0] * 57.3, dive[1] * 57.3, squat[0] * 57.3, squat[1] * 57.3, stop[0], stop[1], 10);
  // About 15 % front and 30 % rear of the dive; the rear's 40 % of the squat
  // (the undriven front still rises).
  SLRR_REQUIRE(dive[1] < dive[0] * .85 && dive[1] > dive[0] * .6);
  SLRR_REQUIRE(squat[1] < squat[0] * .9);
  SLRR_REQUIRE(std::abs(stop[1] - stop[0]) < .05 * stop[0]);
}

SLRR_TEST(camber_gain_follows_the_curve_about_the_static_height) {
  // #481: the patched Nonus GT II strut, its camber curve set like a
  // short-long arm's: -1 degree per 25 mm of bump at the static height,
  // growing by 0.15 per 25 mm. The static camber stays the geometry's.
  constexpr double degree = std::numbers::pi / 180, per_25mm = degree / .025;
  auto w = caster_strut();
  w.spring = 30000;
  const double load = 3500, level = w.rest - load / w.spring;
  const auto camber = [&](double length) {
    // Left wheel: the axle rises towards its inboard end (+x).
    const Vec3 axle = wheel_pose(w, length).hub_rotation.rotate({1, 0, 0});
    return std::asin(axle.y) / degree;
  };
  const double geometry[] = {camber(level), camber(level - .025), camber(level - .05),
                             camber(level + .025)};
  // The strut alone: about -0.4 degrees for the first 25 mm, fading.
  SLRR_REQUIRE(std::abs(geometry[0] - geometry_camber(w, level) / degree) < 1e-9);
  SLRR_REQUIRE(geometry[1] - geometry[0] < -.2 && geometry[1] - geometry[0] > -.7);
  SLRR_REQUIRE(geometry[2] - geometry[1] > geometry[1] - geometry[0]);
  w.camber_curve = true;
  w.camber_gain = -1 * per_25mm;
  w.camber_progression = -.15 * per_25mm / .025;
  // No reference yet (no weight): the geometry alone.
  SLRR_REQUIRE(std::abs(camber(level - .025) - geometry[1]) < 1e-9);
  update_static_reference(w, load);
  SLRR_REQUIRE(std::abs(w.static_length - level) < 1e-9);
  SLRR_REQUIRE(std::abs(camber(level) - geometry[0]) < 1e-6);
  SLRR_REQUIRE(std::abs(camber(level - .025) - geometry[0] - (-1 - .075)) < .01);
  SLRR_REQUIRE(std::abs(camber(level - .05) - geometry[0] - (-2 - .3)) < .01);
  SLRR_REQUIRE(std::abs(camber(level + .025) - geometry[0] - (1 - .075)) < .01);
  // Progressive: the second 25 mm gains more than the first.
  SLRR_REQUIRE(camber(level - .05) - camber(level - .025) < camber(level - .025) - camber(level));
  // The right wheel mirrors it.
  auto right = w;
  right.center.x = -w.center.x;
  right.arm_pivot.x = -w.arm_pivot.x;
  right.hub[1] = -w.hub[1];
  right.hub[4] = -w.hub[4];
  right.hub[7] = -w.hub[7];
  update_static_reference(right, load);
  const auto right_camber = [&](double length) {
    const Vec3 axle = wheel_pose(right, length).hub_rotation.rotate({1, 0, 0});
    return -std::asin(axle.y) / degree;
  };
  SLRR_REQUIRE(std::abs(right_camber(level - .05) - camber(level - .05)) < .05);
  // Without a gain of its own the curve takes the geometry's at rest.
  w.camber_gain = std::numeric_limits<double>::quiet_NaN();
  w.camber_progression = 0;
  update_static_reference(w, load);
  SLRR_REQUIRE(std::abs(w.reference_gain * .025 / degree - (geometry[1] - geometry[3]) / 2) < .05);
  // No spring, no curve.
  w.spring = 0;
  update_static_reference(w, load);
  SLRR_REQUIRE(w.static_length == 0);
}

SLRR_TEST(camber_gain_keeps_the_outer_wheel_leaning_into_a_turn) {
  // #481: the test saloon on 1.6 m swing arms, in a steady left turn. With
  // no gain the outer (right) front wheel leans out with the body; a
  // short-long arm's curve keeps it leaning into the turn against the road.
  constexpr double degree = std::numbers::pi / 180, per_25mm = degree / .025;
  double outer[2], roll[2];
  for (int gain = 0; gain < 2; ++gain) {
    Car car;
    for (size_t i = 0; i < 4; ++i) {
      auto& w = car.dynamics.wheels[i];
      const double side = i % 2 ? -1 : 1;
      w.arm_length = 1.6;
      w.arm_pivot = w.center + Vec3{side * 1.6, 0, 0};
      w.arm_axis = {0, 0, 1};
      w.camber_curve = true;
      w.camber_gain = gain ? (i < 2 ? -1 : -.7) * per_25mm : 0;
      w.camber_progression = gain && i < 2 ? -.15 * per_25mm / .025 : 0;
    }
    car.run(2, 0, 0, 0);
    car.dynamics.drive.engaged = false;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -16});
    for (auto& s : car.dynamics.state) s.spin = 16 / .31;
    car.run(2.5, 0, 0, .09);
    const auto& body = car.dynamics.body;
    const Vec3 up = body.orientation.rotate(car.dynamics.state[1].hub_rotation.rotate({0, 1, 0}));
    const Vec3 right = body.orientation.rotate({1, 0, 0});
    // Against the road: the top towards -right (inboard) is negative camber.
    outer[gain] = std::asin(std::clamp(up.dot(Vec3{right.x, 0, right.z}.normalized()), -1.0, 1.0)) / degree;
    roll[gain] = car.roll() / degree;
  }
  std::printf("CAMBER outer front %.2f -> %.2f deg against the road, roll %.2f / %.2f deg%c",
              outer[0], outer[1], roll[0], roll[1], 10);
  SLRR_REQUIRE(std::abs(roll[0]) > 1);
  SLRR_REQUIRE(outer[0] > .5);
  SLRR_REQUIRE(outer[1] < outer[0] - 1);
}

SLRR_TEST(bump_steer_follows_the_toe_curve_about_the_static_height) {
  // #484: the patched Nonus GT II strut with 0.2 degrees of toe-in per
  // 25 mm of bump, growing by 0.1 per 25 mm. The static toe stays the
  // geometry's, and the camber does not move.
  constexpr double degree = std::numbers::pi / 180, per_25mm = degree / .025;
  auto w = caster_strut();
  w.spring = 30000;
  const double load = 3500, level = w.rest - load / w.spring;
  // From the axle (the hub's pitch for its caster leaves it alone): toe its
  // sweep back, camber its rise towards the inboard end.
  const auto toe = [](const WheelConfig& wheel, double length) {
    const Vec3 axle = wheel_pose(wheel, length).hub_rotation.rotate({1, 0, 0});
    return std::asin(axle.z * (wheel.center.x < 0 ? 1 : -1)) / degree;
  };
  const auto camber = [](const WheelConfig& wheel, double length) {
    const Vec3 axle = wheel_pose(wheel, length).hub_rotation.rotate({1, 0, 0});
    return std::asin(axle.y * (wheel.center.x < 0 ? 1 : -1)) / degree;
  };
  const double geometry = toe(w, level), bumped_camber = camber(w, level - .05);
  SLRR_REQUIRE(std::abs(geometry - geometry_toe(w, level) / degree) < 1e-9);
  w.toe_curve = true;
  w.bump_steer = .2 * per_25mm;
  w.bump_steer_progression = .1 * per_25mm / .025;
  update_static_reference(w, load);
  SLRR_REQUIRE(std::abs(w.static_length - level) < 1e-9);
  SLRR_REQUIRE(std::abs(toe(w, level) - geometry) < 1e-6);
  SLRR_REQUIRE(std::abs(toe(w, level - .025) - geometry - (.2 + .05)) < .005);
  SLRR_REQUIRE(std::abs(toe(w, level - .05) - geometry - (.4 + .2)) < .005);
  SLRR_REQUIRE(std::abs(toe(w, level + .025) - geometry - (-.2 + .05)) < .005);
  SLRR_REQUIRE(std::abs(camber(w, level - .05) - bumped_camber) < .01);
  // The right wheel mirrors it.
  auto right = w;
  right.center.x = -w.center.x;
  right.arm_pivot.x = -w.arm_pivot.x;
  right.hub[1] = -w.hub[1];
  right.hub[4] = -w.hub[4];
  right.hub[7] = -w.hub[7];
  update_static_reference(right, load);
  SLRR_REQUIRE(std::abs(toe(right, level - .05) - toe(w, level - .05)) < .01);
}

SLRR_TEST(rear_toe_in_under_bump_steers_a_rolling_car_out_of_its_turn) {
  // #484: the test saloon on 1.6 m swing arms in a steady left turn. Rear
  // wheels that toe in as they compress steer the loaded outer one out of
  // the turn: the car yaws less than with rears that toe out.
  constexpr double degree = std::numbers::pi / 180, per_25mm = degree / .025;
  double yaw[2], outer_toe[2];
  for (int in = 0; in < 2; ++in) {
    Car car;
    for (size_t i = 0; i < 4; ++i) {
      auto& w = car.dynamics.wheels[i];
      const double side = i % 2 ? -1 : 1;
      w.arm_length = 1.6;
      w.arm_pivot = w.center + Vec3{side * 1.6, 0, 0};
      w.arm_axis = {0, 0, 1};
      w.toe_curve = true;
      w.bump_steer = i < 2 ? 0 : (in ? .3 : -.3) * per_25mm;
    }
    car.run(2, 0, 0, 0);
    car.dynamics.drive.engaged = false;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -16});
    for (auto& s : car.dynamics.state) s.spin = 16 / .31;
    car.run(2.5, 0, 0, .09);
    yaw[in] = car.dynamics.body.omega().y;
    const Vec3 forward = car.dynamics.state[3].hub_rotation.rotate({0, 0, -1});
    outer_toe[in] = std::atan2(-forward.x, -forward.z) / degree;  // right wheel: inboard is -x
  }
  std::printf("BUMPSTEER yaw %.3f (toe-out) / %.3f (toe-in) rad/s, outer rear toe %.2f / %.2f deg%c",
              yaw[0], yaw[1], outer_toe[0], outer_toe[1], 10);
  SLRR_REQUIRE(yaw[0] > .1);
  SLRR_REQUIRE(outer_toe[1] > .3 && outer_toe[0] < -.3);
  SLRR_REQUIRE(yaw[1] < yaw[0] * .97);
}

SLRR_TEST(a_strut_keeps_its_scripts_static_toe) {
  // #484: the strut fit replaces the hub's alignment, but the script's toe
  // (setYpr's yaw, here a degree of toe-in on the left) still turns it.
  constexpr double degree = std::numbers::pi / 180;
  auto w = caster_strut();
  const double camber = geometry_camber(w, .175), toe = geometry_toe(w, .175);
  SLRR_REQUIRE(std::abs(toe) < .2 * degree);
  w.hub_alignment = wheel_steering(-1 * degree);
  SLRR_REQUIRE(std::abs(geometry_toe(w, .175) - toe - 1 * degree) < .01 * degree);
  SLRR_REQUIRE(std::abs(geometry_camber(w, .175) - camber) < .01 * degree);
}

SLRR_TEST(compliance_steer_toes_the_loaded_wheels_by_their_forces) {
  // #484: the test saloon in a steady left turn, its fronts toeing out by
  // 0.15 deg per kN of cornering force: the outer front steers out of the
  // turn and the car yaws less than with rigid bushings. Braking straight
  // with rears toeing in by 0.1 deg per kN of braking, both rears toe in
  // alike and the car runs straight.
  constexpr double degree = std::numbers::pi / 180, per_kn = degree / 1000;
  double yaw[2], outer[2], give = 0;
  for (int soft = 0; soft < 2; ++soft) {
    Car car;
    for (size_t i = 0; i < 2; ++i) {
      car.dynamics.wheels[i].compliance_lateral = soft ? -.15 * per_kn : 0;
      car.dynamics.wheels[i].bushing_lateral = soft ? .3e-6 : 0;  // 0.3 mm per kN
    }
    car.run(2, 0, 0, 0);
    car.dynamics.drive.engaged = false;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -16});
    for (auto& s : car.dynamics.state) s.spin = 16 / .31;
    car.run(2.5, 0, 0, .09);
    yaw[soft] = car.dynamics.body.omega().y;
    outer[soft] = car.dynamics.state[1].compliance_steer / degree;
    if (soft) {
      // The give follows the steered wheel's side: square to its heading.
      const auto& s = car.dynamics.state[1];
      give = s.compliance_offset.x;
      const Vec3 heading = (s.hub_rotation * wheel_steering(s.steer_axis, .09 + s.compliance_steer)).rotate({0, 0, -1});
      SLRR_REQUIRE(std::abs(s.compliance_offset.dot(heading)) < 1e-6);
      SLRR_REQUIRE(std::abs(s.compliance_offset.z) > 1e-5);
    }
  }
  Car braking;
  for (size_t i = 0; i < 4; ++i) {
    braking.dynamics.wheels[i].compliance_braking = i < 2 ? 0 : .1 * per_kn;
    braking.dynamics.wheels[i].bushing_longitudinal = 1e-6;  // 1 mm per kN
  }
  braking.run(2, 0, 0, 0);
  braking.dynamics.drive.engaged = false;
  braking.dynamics.body.velocity = braking.dynamics.body.orientation.rotate({0, 0, -20});
  for (auto& s : braking.dynamics.state) s.spin = 20 / .31;
  braking.run(.5, 0, .6, 0);
  const double rear_left = braking.dynamics.state[2].compliance_steer / degree,
               rear_right = braking.dynamics.state[3].compliance_steer / degree;
  const double back = braking.dynamics.state[0].compliance_offset.z;
  std::printf("COMPLIANCE yaw %.3f -> %.3f rad/s, outer front %.2f deg %.2f mm; braking rears %.3f / %.3f deg, front back %.2f mm%c",
              yaw[0], yaw[1], outer[1], give * 1000, rear_left, rear_right, back * 1000, 10);
  // The bushings give: the outer (right) front inboard (-x), a braked front
  // back (+z), a few millimetres.
  SLRR_REQUIRE(give < -.0005 && give > -.005);
  SLRR_REQUIRE(back > .001 && back < .01);
  SLRR_REQUIRE(outer[0] == 0);
  SLRR_REQUIRE(outer[1] < -.2);  // the outer (right) front turns right: out of the turn
  SLRR_REQUIRE(yaw[1] < yaw[0] * .97);
  // Toe-in: the left rear turns right, the right rear left, alike.
  SLRR_REQUIRE(rear_left < -.05 && rear_right > .05);
  SLRR_REQUIRE(std::abs(rear_left + rear_right) < .02);
  SLRR_REQUIRE(std::abs(braking.dynamics.body.omega().y) < .02);
}

SLRR_TEST(a_live_axle_keeps_its_wheels_square_to_the_beam_and_steers_in_roll) {
  // #490: the test saloon in a steady left turn, its rear wheels
  // independent, then on a live axle, then on one with 0.15 deg of roll
  // understeer per degree. On the beam the outer rear wheel stays near
  // upright on the road instead of leaning out with the body; the roll
  // steer turns the axle towards the turn and the car yaws less.
  constexpr double degree = std::numbers::pi / 180;
  double outer[3], yaw[3], steer[3];
  for (int mode = 0; mode < 3; ++mode) {
    Car car;
    for (size_t i = 2; i < 4; ++i) {
      car.dynamics.wheels[i].live_axle = mode > 0;
      car.dynamics.wheels[i].roll_steer = mode == 2 ? .15 : 0;
    }
    car.run(2, 0, 0, 0);
    car.dynamics.drive.engaged = false;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -16});
    for (auto& s : car.dynamics.state) s.spin = 16 / .31;
    car.run(2.5, 0, 0, .09);
    const auto& body = car.dynamics.body;
    const auto& s = car.dynamics.state[3];  // the outer (right) rear
    const Vec3 axle = body.orientation.rotate(s.hub_rotation.rotate({1, 0, 0}));
    outer[mode] = -std::asin(std::clamp(axle.y, -1.0, 1.0)) / degree;  // right wheel: top inboard negative
    yaw[mode] = body.omega().y;
    steer[mode] = s.axle_steer / degree;
    SLRR_REQUIRE(std::abs(car.dynamics.state[2].axle_steer - s.axle_steer) < 1e-12);
    SLRR_REQUIRE(std::abs(car.dynamics.state[2].axle_camber + s.axle_camber) < 1e-12);
  }
  std::printf("LIVEAXLE outer rear %.2f / %.2f / %.2f deg against the road, axle steer %.2f deg, yaw %.3f / %.3f / %.3f%c",
              outer[0], outer[1], outer[2], steer[2], yaw[0], yaw[1], yaw[2], 10);
  SLRR_REQUIRE(outer[0] > 2);
  SLRR_REQUIRE(std::abs(outer[1]) < .5);
  SLRR_REQUIRE(steer[1] == 0 && steer[2] > .2);  // towards the turn (left)
  SLRR_REQUIRE(yaw[2] < yaw[1] * .97);
}

SLRR_TEST(a_raised_roll_centre_takes_roll_moment_off_the_springs) {
  // #490: the test saloon in a steady left turn with its roll centres at
  // the ground, at a road car's 7 / 10 cm, and with a live axle's 38 cm at
  // the rear. The arms carry h_rc / h_cg of the moment, so the body rolls
  // less for the same cornering force.
  double roll[3], lateral[3];
  const double heights[3][2] = {{0, 0}, {.07, .10}, {.07, .38}};
  for (int mode = 0; mode < 3; ++mode) {
    Car car;
    for (size_t i = 0; i < 4; ++i) car.dynamics.wheels[i].roll_center_height = heights[mode][i < 2 ? 0 : 1];
    car.run(2, 0, 0, 0);
    car.dynamics.drive.engaged = false;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -16});
    for (auto& s : car.dynamics.state) s.spin = 16 / .31;
    car.run(2.5, 0, 0, .09);
    roll[mode] = std::abs(car.roll());
    double side = 0;
    for (const auto& s : car.dynamics.state) side += s.tire_force.lateral;
    lateral[mode] = std::abs(side);
  }
  std::printf("ROLLCENTRE roll %.2f / %.2f / %.2f deg, lateral force %.0f / %.0f / %.0f N%c",
              roll[0] * 57.3, roll[1] * 57.3, roll[2] * 57.3, lateral[0], lateral[1], lateral[2], 10);
  // Roll per newton of cornering force: about 17 % less at 7 / 10 cm (the
  // CoM stands about 0.5 m up), much less with the live axle's 38 cm, whose
  // rear also takes more of the load transfer, so the car turns tighter.
  const auto per_force = [&](int mode) { return roll[mode] / lateral[mode]; };
  SLRR_REQUIRE(per_force(1) < per_force(0) * .92 && per_force(1) > per_force(0) * .7);
  SLRR_REQUIRE(per_force(2) < per_force(1) * .85);
  SLRR_REQUIRE(std::abs(lateral[1] - lateral[0]) < .1 * lateral[0]);
  SLRR_REQUIRE(lateral[2] > lateral[1]);
}

SLRR_TEST(a_live_axle_beam_shares_its_mass_and_winds_up_under_a_launch) {
  // #494: the test saloon's rear wheels on a live axle. A bump under the
  // left rear alone shakes the right rear through the beam's shared mass;
  // independent ends do not feel each other. On a launch the beam winds up
  // fore and aft on its springs and swings about its wound-up position.
  const auto bump_run = [](double beam) {
    Car car;
    for (size_t i = 2; i < 4; ++i) {
      car.dynamics.wheels[i].live_axle = beam >= 0;
      car.dynamics.wheels[i].axle_mass = std::max(beam, 0.0);
    }
    car.run(2, 0, 0, 0);
    car.dynamics.drive.engaged = false;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -10});
    for (auto& s : car.dynamics.state) s.spin = 10 / .31;
    // A 4 cm, 30 cm long bump under the left track only, 3 m ahead of the rear.
    const double start = car.dynamics.body.position.z - 3 + 1.35;
    const Terrain bump = [start](double x, double z, double, GroundHit& hit) {
      hit = {};
      if (x < 0 && z < start && z > start - .3) hit.height = .04;
      return true;
    };
    double shake = 0;
    for (int k = 0; k < 120; ++k) {
      car.dynamics.advance(1. / 120, bump);
      shake = std::max(shake, std::abs(car.dynamics.state[3].travel_acceleration));
    }
    return shake;
  };
  const double alone = bump_run(-1), coupled = bump_run(60);
  Car launch;
  for (size_t i = 2; i < 4; ++i) {
    auto& w = launch.dynamics.wheels[i];
    w.live_axle = true;
    w.axle_mass = 60;
    w.axle_wrap_rate = .3e6;
    w.axle_wrap_damping = .05;
  }
  launch.run(2, 0, 0, 0);
  double most = 0, swing_low = 1, swing_high = -1;
  for (int k = 0; k < 120; ++k) {
    launch.run(1. / 60, 1, 0, 0);
    const double wrap = launch.dynamics.state[2].wrap;
    most = std::max(most, std::abs(wrap));
    if (k > 30) {
      swing_low = std::min(swing_low, wrap);
      swing_high = std::max(swing_high, wrap);
    }
  }
  std::printf("AXLE right rear shake %.2f -> %.2f m/s2 from a left bump, launch wrap %.1f mm, swing %.1f..%.1f mm, %.1f m/s%c",
              alone, coupled, most * 1000, swing_low * 1000, swing_high * 1000, launch.speed(), 10);
  SLRR_REQUIRE(coupled > alone * 1.2);
  SLRR_REQUIRE(most > .004 && most < .04);
  SLRR_REQUIRE(swing_high - swing_low > .0005);
  SLRR_REQUIRE(launch.speed() > 3 && std::isfinite(launch.speed()));
}

SLRR_TEST(a_digressive_damper_absorbs_a_kerb_and_still_holds_the_body) {
  // #502: the test saloon on firm 4000 N s/m dampers, linear or bending to
  // 0.45 of the slope past 0.1 m/s in bump (0.55 past 0.13 m/s in rebound).
  // The curve itself is continuous at the knee and digressive past it. At
  // 15 m/s over a 5 cm, 20 cm long kerb under the left track the digressive
  // damper passes less of the strike into the body; a slow steering ramp
  // rolls the body the same with both, its travel mostly below the knees.
  WheelConfig curve;
  curve.bump_damping = curve.rebound_damping = 4000;
  curve.bump_knee = .1, curve.bump_high = .45, curve.rebound_knee = .13, curve.rebound_high = .55;
  SLRR_REQUIRE(std::abs(damper_force(curve, -.05) - 200) < 1e-9);
  SLRR_REQUIRE(std::abs(damper_force(curve, -.1) - damper_force(curve, -.1 - 1e-9)) < 1e-3);
  SLRR_REQUIRE(std::abs(damper_force(curve, -.5) - (400 + .45 * 4000 * .4)) < 1e-9);
  SLRR_REQUIRE(std::abs(damper_force(curve, .5) + (520 + .55 * 4000 * .37)) < 1e-9);
  const auto setup = [](Car& car, bool digressive) {
    for (auto& w : car.dynamics.wheels) {
      w.bump_damping = w.rebound_damping = 4000;
      if (digressive)
        w.bump_knee = .1, w.bump_high = .45, w.rebound_knee = .13, w.rebound_high = .55;
    }
  };
  const auto kerb_run = [&](bool digressive) {
    Car car;
    setup(car, digressive);
    car.run(2, 0, 0, 0);
    car.dynamics.drive.engaged = false;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -15});
    for (auto& s : car.dynamics.state) s.spin = 15 / .31;
    const double start = car.dynamics.body.position.z - 3 - 1.3;
    const Terrain kerb = [start](double x, double z, double, GroundHit& hit) {
      hit = {};
      if (x < 0 && z < start && z > start - .2) hit.height = .05;
      return true;
    };
    double jolt = 0, fastest = 0, last = car.dynamics.body.velocity.y;
    for (int k = 0; k < 240; ++k) {
      car.dynamics.advance(1. / 240, kerb);
      const double vy = car.dynamics.body.velocity.y;
      jolt = std::max(jolt, std::abs(vy - last) * 240);
      last = vy;
      fastest = std::max(fastest, std::abs(car.dynamics.state[0].speed));
    }
    SLRR_REQUIRE(std::isfinite(jolt) && car.up() > .99);
    return std::pair{jolt, fastest};
  };
  const auto roll_run = [&](bool digressive) {
    Car car;
    setup(car, digressive);
    car.run(2, 0, 0, 0);
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -12});
    for (auto& s : car.dynamics.state) s.spin = 12 / .31;
    double most = 0, fastest = 0;
    for (int k = 0; k < 120; ++k) {
      car.run(1. / 60, .2, 0, .06 * std::min(1.0, k / 60.0));
      most = std::max(most, std::abs(car.roll()));
      for (const auto& s : car.dynamics.state) fastest = std::max(fastest, std::abs(s.speed));
    }
    return std::pair{most, fastest};
  };
  const auto [linear_jolt, linear_strike] = kerb_run(false);
  const auto [soft_jolt, soft_strike] = kerb_run(true);
  const auto [linear_roll, linear_rate] = roll_run(false);
  const auto [soft_roll, soft_rate] = roll_run(true);
  std::printf("DAMPER kerb jolt %.2f -> %.2f m/s2 (travel %.2f / %.2f m/s), roll %.3f -> %.3f deg (travel %.3f / %.3f m/s)%c",
              linear_jolt, soft_jolt, linear_strike, soft_strike, linear_roll * 180 / std::numbers::pi,
              soft_roll * 180 / std::numbers::pi, linear_rate, soft_rate, 10);
  SLRR_REQUIRE(linear_strike > .2);
  SLRR_REQUIRE(soft_jolt < linear_jolt * .85);
  SLRR_REQUIRE(linear_rate < linear_strike * .2);
  SLRR_REQUIRE(std::abs(soft_roll - linear_roll) < .03 * linear_roll);
}

SLRR_TEST(a_bump_stop_cushions_a_bottoming_wheel) {
  // #502: the test saloon with 2 cm of bump travel left at every corner
  // lands flat at 1 m/s (a 5 cm drop). Without a stop the wheels hit the
  // limit and the tyres take the rest; a 2 cm stop of 150 N/mm (450 at full
  // squash) catches them first: fewer steps at the limit and a smaller peak
  // tyre load. The stop's force and rate follow k x (1 + x / L).
  WheelConfig stop;
  stop.minimum = .3, stop.bump_stop_length = .02, stop.bump_stop_rate = 80000;
  SLRR_REQUIRE(bump_stop(stop, .33).force == 0 && bump_stop(stop, .32).force == 0);
  SLRR_REQUIRE(std::abs(bump_stop(stop, .31).force - 80000 * .01 * 1.5) < 1e-6);
  SLRR_REQUIRE(std::abs(bump_stop(stop, .30).rate - 240000) < 1e-6);
  const auto run = [](bool cushioned) {
    Car car;
    for (auto& w : car.dynamics.wheels) {
      w.minimum = .337;
      if (cushioned) w.bump_stop_length = .02, w.bump_stop_rate = 150000;
    }
    car.run(2, 0, 0, 0);
    car.dynamics.body.velocity.y = -1;
    int bottomed = 0;
    double peak = 0;
    for (int k = 0; k < 240; ++k) {
      car.dynamics.advance(1. / 240, flat_ground);
      if (car.dynamics.state[0].length <= .337 + 1e-4) ++bottomed;
      peak = std::max(peak, car.dynamics.state[0].force);
    }
    SLRR_REQUIRE(std::isfinite(peak) && car.up() > .99);
    return std::pair{bottomed, peak};
  };
  const auto [hard_steps, hard_peak] = run(false);
  const auto [soft_steps, soft_peak] = run(true);
  std::printf("BUMPSTOP steps at the limit %d -> %d, peak tyre load %.0f -> %.0f N%c", hard_steps,
              soft_steps, hard_peak, soft_peak, 10);
  SLRR_REQUIRE(hard_steps > 0);
  SLRR_REQUIRE(soft_steps < hard_steps);
  SLRR_REQUIRE(soft_peak < hard_peak);
}

SLRR_TEST(a_migrating_roll_centre_drops_on_the_loaded_wheel) {
  // #496: the test saloon on swing arms in a steady left turn, its roll
  // centres 10 cm up, fixed or dropping 2 m per metre of bump (an instant
  // centre 0.375 m inboard of each patch). The outer wheels compress and
  // the body rolls, so the outer centres (which carry the larger force)
  // drop and the inner ones rise: the arms take less of the moment and the
  // body rolls more per newton.
  double per_force[2], outer_centre = 0, inner_centre = 0;
  for (int moving = 0; moving < 2; ++moving) {
    Car car;
    for (size_t i = 0; i < 4; ++i) {
      auto& w = car.dynamics.wheels[i];
      const double side = i % 2 ? -1 : 1;
      w.arm_length = 1.6;
      w.arm_pivot = w.center + Vec3{side * 1.6, 0, 0};
      w.arm_axis = {0, 0, 1};
      w.roll_center_height = .10;
      w.roll_center_migration = moving ? -2 : 0;
    }
    car.run(2, 0, 0, 0);
    car.dynamics.drive.engaged = false;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -16});
    for (auto& s : car.dynamics.state) s.spin = 16 / .31;
    car.run(2.5, 0, 0, .09);
    double side = 0;
    for (const auto& s : car.dynamics.state) side += s.tire_force.lateral;
    per_force[moving] = std::abs(car.roll()) / std::abs(side);
    if (moving) {
      SLRR_REQUIRE(car.dynamics.wheels[1].static_length > 0);
      // The centre each front wheel's push stands for: jacking per inboard
      // newton times the half track (0.75 m). Right is outer, left inner.
      const auto centre_of = [&](size_t i) {
        const auto& s = car.dynamics.state[i];
        const double inboard = s.tire_force.lateral * (i % 2 ? -1 : 1);
        return s.jacking / inboard * .75;
      };
      outer_centre = centre_of(1);
      inner_centre = centre_of(0);
    }
  }
  std::printf("RCMIGRATION roll per kN %.3f -> %.3f deg, front centres outer %.3f inner %.3f m%c",
              per_force[0] * 57.3e3, per_force[1] * 57.3e3, outer_centre, inner_centre, 10);
  SLRR_REQUIRE(per_force[1] > per_force[0] * 1.02);
  SLRR_REQUIRE(outer_centre < .10 && inner_centre > .10);
}

SLRR_TEST(a_panhard_rod_pulls_the_axle_towards_its_body_end) {
  // #496: a live rear axle on a 0.95 m Panhard rod whose body end is on the
  // left. Pushed 4 cm into bump (or out into droop) from its static height,
  // the axle moves left by 0.04^2 / (2 x 0.95) = 0.84 mm, both wheels alike.
  for (int droop = 0; droop < 2; ++droop) {
    Car car;
    for (size_t i = 2; i < 4; ++i) {
      auto& w = car.dynamics.wheels[i];
      const double side = i % 2 ? -1 : 1;
      w.arm_length = 25;
      w.arm_pivot = w.center + Vec3{side * 25, 0, 0};
      w.arm_axis = {0, 0, 1};
      w.live_axle = true;
      w.panhard_length = .95;
      w.panhard_side = -1;
    }
    car.run(1, 0, 0, 0);
    const double level = car.dynamics.wheels[2].static_length;
    SLRR_REQUIRE(level > 0);
    for (size_t i = 2; i < 4; ++i) car.dynamics.state[i].length = level + (droop ? .04 : -.04);
    SLRR_REQUIRE(car.dynamics.advance(VehicleDynamics::timestep, flat_ground) == 1);
    const double left = car.dynamics.state[2].axle_shift.x, right = car.dynamics.state[3].axle_shift.x;
    std::printf("PANHARD %s shift %.3f / %.3f mm%c", droop ? "droop" : "bump", left * 1000, right * 1000, 10);
    SLRR_REQUIRE(left == right);
    SLRR_REQUIRE(left < -.0006 && left > -.0011);
  }
}

SLRR_TEST(a_lighter_wheel_spins_down_faster_under_the_same_brake) {
  // #497: in the air, one step of the same brake torque slows a 0.9 kg m^2
  // wheel (a road car's rim, tyre and rotor) 1.6 / 0.9 times as much as the
  // generic 1.6.
  double drop[2];
  for (int light = 0; light < 2; ++light) {
    Car car;
    for (auto& w : car.dynamics.wheels) w.spin_inertia = light ? .9 : 0;
    car.dynamics.body.position.y += 2;
    for (auto& s : car.dynamics.state) s.spin = 50;
    car.dynamics.drive.engaged = false;
    car.dynamics.drive.brake = .3;
    SLRR_REQUIRE(car.dynamics.advance(VehicleDynamics::timestep, flat_ground) == 1);
    drop[light] = 50 - car.dynamics.state[0].spin;
  }
  std::printf("INERTIA spin drop %.3f -> %.3f rad/s%c", drop[0], drop[1], 10);
  SLRR_REQUIRE(drop[0] > 0);
  SLRR_REQUIRE(std::abs(drop[1] / drop[0] - 1.6 / .9) < .05);
}

SLRR_TEST(the_braking_force_builds_over_the_longitudinal_relaxation_length) {
  // #498: braking hard at 25 m/s with a short and a long tyre (0.1 and
  // 0.8 m of lateral relaxation, so 0.05 and 0.4 m fore and aft), then with
  // the short lateral length and a scripted 0.4 m longitudinal one. The long
  // ones' braking force lags: lower in the first steps, the same once
  // built; the cars stop alike. At walking pace there is no lag at all.
  double early[3], settled[3], stop[3];
  for (int lazy = 0; lazy < 3; ++lazy) {
    Car car;
    for (auto& d : car.dynamics.drive.wheels) {
      d.tyre.relaxation_length = lazy == 1 ? .8 : .1;
      d.tyre.longitudinal_relaxation = lazy == 2 ? .4 : 0;
    }
    car.run(2, 0, 0, 0);
    car.dynamics.drive.engaged = false;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -25});
    for (auto& s : car.dynamics.state) s.spin = 25 / .31;
    const Vec3 start = car.dynamics.body.position;
    car.run(1. / 60, 0, 0, 0);
    car.run(1. / 60, 0, 1, 0);
    early[lazy] = std::abs(car.dynamics.state[0].tire_force.longitudinal);
    car.run(.3, 0, 1, 0);
    settled[lazy] = std::abs(car.dynamics.state[0].tire_force.longitudinal);
    for (int k = 0; k < 600 && car.speed() > .1; ++k) car.run(1. / 60, 0, 1, 0);
    stop[lazy] = (car.dynamics.body.position - start).length();
    if (lazy == 1) {
      const auto& s = car.dynamics.state[0];
      SLRR_REQUIRE(car.speed() < 1);
      SLRR_REQUIRE(std::abs(s.slip_ratio * 1.5 - s.slip_speed) < 1e-9);
    }
  }
  std::printf("RELAXATION early braking force %.0f / %.0f / %.0f N, settled %.0f / %.0f / %.0f N, stop %.1f / %.1f / %.1f m%c",
              early[0], early[1], early[2], settled[0], settled[1], settled[2], stop[0], stop[1], stop[2], 10);
  for (int lazy = 1; lazy < 3; ++lazy) {
    SLRR_REQUIRE(early[lazy] < early[0] * .9);
    SLRR_REQUIRE(std::abs(settled[lazy] - settled[0]) < .1 * settled[0]);
    SLRR_REQUIRE(std::abs(stop[lazy] - stop[0]) < .05 * stop[0]);
  }
  // Both lengths follow the load as the cornering stiffness does: shorter
  // on a light wheel, longer on a loaded one, 1 at the nominal load.
  const auto t205 = tyre(205);
  const double fz0 = t205.maximum_load > 0 ? t205.maximum_load / 2 : 4000;
  SLRR_REQUIRE(std::abs(relaxation_load_factor(fz0, t205) - 1) < 1e-9);
  SLRR_REQUIRE(relaxation_load_factor(.5 * fz0, t205) < .8);
  SLRR_REQUIRE(relaxation_load_factor(1.5 * fz0, t205) > 1.05);
  SLRR_REQUIRE(relaxation_load_factor(0, t205) == .3);
  // The patch's offset under a lateral force (the aligning torque's lever
  // for Fx, #458) is the carcass' compliance: per newton the same at half
  // the nominal load as at the nominal load.
  const auto offset_per_newton = [&](double load) {
    const auto f = tire_forces(load, 1, 20, 20, 20 * std::tan(.5 * std::numbers::pi / 180), t205);
    return f.offset / f.lateral;
  };
  SLRR_REQUIRE(std::abs(offset_per_newton(.5 * fz0) / offset_per_newton(fz0) - 1) < .02);
}

SLRR_TEST(hot_brake_fluid_boils_and_the_pressure_falls) {
  const auto brake = brake_hardware(0, 2, .286);
  double fluid = kAmbientTemperature;
  SLRR_REQUIRE(fluid_pressure_factor(brake, fluid) == 1);
  for (int step = 0; step < 120000; ++step) fluid = step_fluid_temperature(brake, fluid, 700, .001);
  SLRR_REQUIRE(fluid > 230);
  SLRR_REQUIRE(fluid_pressure_factor(brake, fluid) < 1 && fluid_pressure_factor(brake, fluid) >= .4);
  for (int step = 0; step < 300000; ++step) fluid = step_fluid_temperature(brake, fluid, 100, .001);
  SLRR_REQUIRE(fluid_pressure_factor(brake, fluid) == 1);
  SLRR_REQUIRE(fluid_pressure_factor(BrakeHardware{}, 400) == 1);
}

SLRR_TEST(the_engine_fires_only_with_the_ignition_on_while_the_starter_cranks) {
  // The player's car (#504): no auto start, the ignition off, parked.
  Car car;
  auto& drive = car.dynamics.drive;
  drive.starter = 25;
  drive.crank_rpm = 250;
  drive.crank_time = .9;
  drive.auto_start = drive.ignition = false;
  car.dynamics.engine_running = false;
  car.dynamics.engine_omega = 0;
  const auto rpm = [&] { return car.dynamics.engine_omega * 9.549; };
  car.run(1, 0, 1, 0);
  // The accelerator alone no longer cranks.
  car.run(1, 1, 1, 0);
  SLRR_REQUIRE(!car.dynamics.engine_running && rpm() < 1);
  // The starter turns the engine, which never fires without the ignition.
  drive.cranking = true;
  car.run(2, 0, 1, 0);
  // It turns at the starter's speed, below the firing rpm.
  SLRR_REQUIRE(!car.dynamics.engine_running && rpm() > 120 && rpm() < 250);
  // With the ignition on it catches after crank_time of cranking, then
  // idles once the starter is released.
  drive.ignition = true;
  car.run(.6, 0, 1, 0);
  SLRR_REQUIRE(!car.dynamics.engine_running && rpm() < 250);
  car.run(.6, 0, 1, 0);
  SLRR_REQUIRE(car.dynamics.engine_running);
  drive.cranking = false;
  car.run(2, 0, 1, 0);
  SLRR_REQUIRE(car.dynamics.engine_running && rpm() > 600);
  // Switching the ignition off stops it, accelerator or not.
  drive.ignition = false;
  car.run(4, 1, 1, 0);
  SLRR_REQUIRE(!car.dynamics.engine_running && rpm() < 50);
  // The old drivers (auto start) still crank on the accelerator.
  drive.ignition = drive.auto_start = true;
  car.run(.1, 0, 1, 0);
  car.run(2, 1, 1, 0);
  SLRR_REQUIRE(car.dynamics.engine_running);
}

SLRR_TEST(each_differential_moves_at_most_its_locking_torque) {
  const double dt = .001, inertia = .8, delta = 10, input = 400 * dt;  // 400 Nm in
  const double even = delta * inertia;
  const auto moved = [&](Differential d, bool power, double in = 400 * .001) {
    return differential_transfer(d, delta, inertia, in, power, dt);
  };
  Differential d;
  SLRR_REQUIRE(moved(d, true) == 0);
  d.type = Differential::Type::Locked;
  SLRR_REQUIRE(moved(d, true) == even);
  // A 1.5-way clutch pack: 40 % under power, 20 % on the coast, 50 Nm preload.
  d = {Differential::Type::ClutchPack, 50, .4, .2, 0};
  SLRR_REQUIRE(std::abs(moved(d, true) - (50 + .4 * 400) * dt / 2) < 1e-12);
  SLRR_REQUIRE(std::abs(moved(d, false) - (50 + .2 * 400) * dt / 2) < 1e-12);
  // 1-way: the preload alone on the coast; never more than evens the sides.
  d.coast = 0;
  SLRR_REQUIRE(std::abs(moved(d, false) - 50 * dt / 2) < 1e-12);
  d.preload = 1e6;
  SLRR_REQUIRE(moved(d, false) == even);
  // A Torsen with a bias ratio of 3 lets the sides' torques differ by half
  // the input: 300 / 100 Nm of 400.
  d = {Differential::Type::Torsen, 0, 3, 3, 0};
  SLRR_REQUIRE(std::abs(moved(d, true) - 200 * dt / 2) < 1e-12);
  SLRR_REQUIRE(moved(d, true, 0) == 0);  // no input torque, no bias
  // A viscous unit: grows with the speed difference, never overshoots.
  d = {Differential::Type::Viscous, 0, 0, 0, 20};
  const double viscous = moved(d, true);
  SLRR_REQUIRE(viscous > 0 && viscous < even);
  SLRR_REQUIRE(std::abs(viscous - 20 * delta * dt) / (20 * delta * dt) < .03);
  d.viscous = 1e7;
  SLRR_REQUIRE(moved(d, true) <= even && moved(d, true) > .99 * even);
  SLRR_REQUIRE(differential_transfer(d, -delta, inertia, input, true, dt) >= -even);
  // Ramp angles.
  SLRR_REQUIRE(std::abs(clutch_pack_lock(45) - .5) < 1e-9);
  SLRR_REQUIRE(clutch_pack_lock(90) == 0 && clutch_pack_lock(30) > .85);
}

SLRR_TEST(a_limited_slip_differential_drives_off_a_split_surface) {
  // Full throttle from rest with the left rear tyre on ice (#506): the open
  // differential spins it and the car barely moves; locking helps.
  const auto launch = [](Differential diff, double& spin_gap) {
    Car car;
    car.dynamics.drive.wheels[2].tyre.friction *= .1;
    car.dynamics.drive.axle_differential[1] = diff;
    car.run(.5, 0, 1, 0);
    car.run(2, 1, 0, 0);
    spin_gap = std::abs(car.dynamics.state[2].spin - car.dynamics.state[3].spin);
    return car.speed();
  };
  double open_gap, lsd_gap, torsen_gap, viscous_gap, locked_gap;
  const double open = launch({}, open_gap);
  const double lsd = launch({Differential::Type::ClutchPack, 60, .5, .25, 0}, lsd_gap);
  const double torsen = launch({Differential::Type::Torsen, 0, 3, 3, 0}, torsen_gap);
  const double viscous = launch({Differential::Type::Viscous, 0, 0, 0, 30}, viscous_gap);
  const double locked = launch({Differential::Type::Locked, 0, 0, 0, 0}, locked_gap);
  std::printf("DIFF split-mu 2 s: open %.2f lsd %.2f torsen %.2f viscous %.2f locked %.2f m/s;"
              " wheel gap %.1f %.1f %.1f %.1f %.1f rad/s\n",
              open, lsd, torsen, viscous, locked, open_gap, lsd_gap, torsen_gap, viscous_gap,
              locked_gap);
  SLRR_REQUIRE(open_gap > 20);
  SLRR_REQUIRE(lsd > open * 1.3 && torsen > open && viscous > open);
  SLRR_REQUIRE(locked >= lsd * .95 && locked_gap < 2);
  SLRR_REQUIRE(lsd_gap < open_gap && viscous_gap < open_gap);
}

SLRR_TEST(a_clutch_slips_past_its_capacity) {
  // Rolling at 40 km/h in second, full throttle (#508): a clutch good for
  // 150 Nm cannot pass the 235 Nm engine, which flares; one good for 400 Nm
  // holds and the engine stays tied to the road.
  const auto run = [](double capacity, double& flare) {
    Car car;
    auto& drive = car.dynamics.drive;
    drive.clutch_capacity = capacity;
    drive.driveline_stiffness = 10000;
    drive.automatic_shift = false;
    car.dynamics.gear = 2;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -11.1});
    for (auto& wheel : car.dynamics.state) wheel.spin = 11.1 / .31;
    car.dynamics.engine_omega = 11.1 / .31 * 7.9;
    car.run(.5, .3, 0, 0);
    car.run(1, 1, 0, 0);
    double shaft = (car.dynamics.state[2].spin + car.dynamics.state[3].spin) / 2;
    flare = (car.dynamics.engine_omega - shaft * 7.9) * 9.549;
    return car.dynamics.clutch_slipping;
  };
  double weak_flare, strong_flare;
  const bool weak = run(150, weak_flare), strong = run(400, strong_flare);
  std::printf("CLUTCH flare over the road rpm: 150 Nm %.0f rpm, 400 Nm %.0f rpm%c", weak_flare,
              strong_flare, 10);
  SLRR_REQUIRE(weak && weak_flare > 800);
  SLRR_REQUIRE(!strong && std::abs(strong_flare) < 150);
}

SLRR_TEST(the_driveline_shunts_and_settles_on_a_throttle_step) {
  // Cruising in second, then full throttle (#508): with a compliant
  // driveline the car's surge overshoots and rings at a few hertz, then
  // settles; it stays finite at 120 Hz too.
  const auto step = [](unsigned hz, double stiffness, double& overshoot, double& late,
                       double& period) {
    const unsigned old = VehicleDynamics::frequency;
    VehicleDynamics::set_frequency(hz);
    Car car;
    auto& drive = car.dynamics.drive;
    drive.clutch_capacity = 1000;
    drive.driveline_stiffness = stiffness;
    drive.automatic_shift = false;
    car.dynamics.gear = 2;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -11.1});
    for (auto& wheel : car.dynamics.state) wheel.spin = 11.1 / .31;
    car.dynamics.engine_omega = 11.1 / .31 * 7.9;
    car.run(1.5, .15, 0, 0);
    std::vector<double> acceleration;
    double speed = car.speed();
    for (int i = 0; i < 90; ++i) {  // 1.5 s at 60 Hz
      car.run(1. / 60, 1, 0, 0);
      acceleration.push_back((car.speed() - speed) * 60);
      speed = car.speed();
    }
    VehicleDynamics::set_frequency(old);
    const double settled = (acceleration[80] + acceleration[85] + acceleration[89]) / 3;
    const double peak = *std::max_element(acceleration.begin(), acceleration.begin() + 30);
    overshoot = peak / settled;
    late = 0;
    for (int i = 60; i < 90; ++i) late = std::max(late, std::abs(acceleration[i] - settled));
    late /= settled;
    // Half a period: from the surge's peak to the trough after it.
    const auto top = std::max_element(acceleration.begin(), acceleration.begin() + 30);
    const auto bottom = std::min_element(top, top + 30);
    period = (bottom - top) / 60.;
    for (double a : acceleration) SLRR_REQUIRE(std::isfinite(a));
  };
  double rigid_over, rigid_late, rigid_period, over, late, period, slow_over, slow_late,
      slow_period;
  step(1000, 0, rigid_over, rigid_late, rigid_period);
  step(1000, 10000, over, late, period);
  step(120, 10000, slow_over, slow_late, slow_period);
  std::printf("SHUNT overshoot rigid %.2f, compliant %.2f (half period %.3f s, late %.2f), 120 Hz"
              " %.2f (half period %.3f s, late %.2f)%c",
              rigid_over, over, period, late, slow_over, slow_period, slow_late, 10);
  // At 1000 Hz a surge about a third above the settled pull, half a
  // period of 0.1 to 0.3 s (a 2-5 Hz shuffle), settled within a second.
  // At 120 Hz the tyres' longitudinal response alone is slow (the rigid
  // driveline rises over 0.3 s there too), so the shunt is small; it must
  // stay finite and settle.
  SLRR_REQUIRE(over > rigid_over + .1);
  SLRR_REQUIRE(period > .08 && period < .3);
  SLRR_REQUIRE(late < .15 && slow_late < .2);
  SLRR_REQUIRE(slow_over > .95 && slow_over < over * 1.5);
}

SLRR_TEST(a_live_axles_roll_centre_moves_load_without_lifting_the_body) {
  // #524: the test saloon in a steady left turn on soft rear springs with a
  // 0.36 m rear roll centre (the MC GT's). As independent arms the outer
  // wheel's larger force jacks the rear up; on a live axle the centre moves
  // load from the inner wheel to the outer one with the same anti-roll
  // moment but no net lift, so the body rolls and the rear stays down.
  double lift[2], roll[2], transfer[2];
  for (int live = 0; live < 2; ++live) {
    Car straight, turning;
    for (Car* car : {&straight, &turning}) {
      for (size_t i = 2; i < 4; ++i) {
        auto& w = car->dynamics.wheels[i];
        w.live_axle = live;
        w.roll_center_height = .36;
        w.spring = 18000;
      }
      car->run(2, 0, 0, 0);
      car->dynamics.drive.engaged = false;
      car->dynamics.body.velocity = car->dynamics.body.orientation.rotate({0, 0, -16});
      for (auto& s : car->dynamics.state) s.spin = 16 / .31;
    }
    straight.run(2.5, 0, 0, 0);
    turning.run(2.5, 0, 0, .09);
    const auto rear_height = [](const Car& car) {
      const auto& body = car.dynamics.body;
      return (body.position + body.orientation.rotate(Vec3{0, 0, 1.35} - body.center)).y;
    };
    lift[live] = (rear_height(turning) - rear_height(straight)) * 1000;
    roll[live] = std::abs(turning.roll()) * 180 / std::numbers::pi;
    transfer[live] = std::abs(turning.dynamics.state[3].force - turning.dynamics.state[2].force);
  }
  std::printf("LIVEAXLE rear lift in the turn %.1f / %.1f mm, roll %.2f / %.2f deg, rear load gap %.0f / %.0f N%c",
              lift[0], lift[1], roll[0], roll[1], transfer[0], transfer[1], 10);
  SLRR_REQUIRE(lift[0] > 5);
  SLRR_REQUIRE(std::abs(lift[1]) < lift[0] * .4);
  SLRR_REQUIRE(roll[1] > 1.5);  // it still rolls (3.05 deg; 4.13 jacked up as arms)
}

// #526: the test saloon rolling in `gear` at `speed` m/s with the engine
// tied to the road, for the gearbox tests.
Car rolling_in_gear(int gear, double speed, Gearbox::Type type, bool pedal) {
  Car car;
  auto& drive = car.dynamics.drive;
  drive.clutch_capacity = 600;
  drive.driveline_stiffness = 10000;
  drive.automatic_shift = false;
  drive.auto_clutch = !pedal;
  drive.gearbox.type = type;
  car.dynamics.gear = gear;
  car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -speed});
  for (auto& wheel : car.dynamics.state) wheel.spin = speed / .31;
  car.dynamics.engine_omega = speed / .31 * drive.ratios[gear];
  car.run(.3, .3, 0, 0);
  return car;
}
// One press of a shift control for one host tick.
void press_shift(Car& car, int direction, double throttle) {
  car.dynamics.drive.shift = direction;
  car.run(1. / 60, throttle, 0, 0);
  car.dynamics.drive.shift = 0;
}

SLRR_TEST(a_synchro_box_refuses_a_shift_without_the_clutch) {
  // With the clutch pedal (#526): a shift with the clutch closed grinds and
  // the box stays in gear; with the pedal down it goes through.
  Car car = rolling_in_gear(2, 11.1, Gearbox::Type::Synchro, true);
  press_shift(car, 1, .3);
  car.run(.3, .3, 0, 0);
  const int closed = car.dynamics.gear;
  const unsigned grinds = car.dynamics.shift_grinds;
  car.dynamics.drive.clutch = 0;
  car.run(.1, 0, 0, 0);
  press_shift(car, 1, 0);
  car.run(.3, 0, 0, 0);
  std::printf("GEARBOX synchro: clutch closed gear %d (%u grinds), pressed gear %d%c", closed,
              grinds, car.dynamics.gear, 10);
  SLRR_REQUIRE(closed == 2 && grinds == 1);
  SLRR_REQUIRE(car.dynamics.gear == 3 && car.dynamics.shift_grinds == 1);
}

SLRR_TEST(a_dog_box_shifts_without_the_clutch_once_the_dogs_unload) {
  // #526: flat out with the clutch closed, a dog box's upshift waits until
  // the throttle lifts, then goes through without a grind. Out of neutral it
  // still needs the clutch.
  Car car = rolling_in_gear(2, 11.1, Gearbox::Type::Dog, true);
  press_shift(car, 1, 1);
  car.run(.15, 1, 0, 0);
  const int loaded = car.dynamics.gear;
  car.run(.1, 0, 0, 0);
  const int lifted = car.dynamics.gear;
  std::printf("GEARBOX dog: loaded gear %d, lifted gear %d, grinds %u%c", loaded, lifted,
              car.dynamics.shift_grinds, 10);
  SLRR_REQUIRE(loaded == 2 && lifted == 3 && car.dynamics.shift_grinds == 0);
  // A press held past 0.4 s with the throttle down is dropped.
  Car held = rolling_in_gear(2, 11.1, Gearbox::Type::Dog, true);
  press_shift(held, 1, 1);
  held.run(.5, 1, 0, 0);
  held.run(.2, 0, 0, 0);
  SLRR_REQUIRE(held.dynamics.gear == 2);
  Car neutral = rolling_in_gear(2, 11.1, Gearbox::Type::Dog, true);
  neutral.dynamics.gear = 0;
  press_shift(neutral, 1, 0);
  neutral.run(.2, 0, 0, 0);
  SLRR_REQUIRE(neutral.dynamics.gear == 0 && neutral.dynamics.shift_grinds == 1);
}

SLRR_TEST(an_ignition_cut_shifts_flat_out) {
  // #526: a sequential box with an ignition cut takes an upshift flat out
  // and the clutch closed: the spark is cut for the 50 ms shift, then the
  // engine pulls again in the next gear.
  Car car = rolling_in_gear(2, 16, Gearbox::Type::Sequential, true);
  car.dynamics.drive.gearbox.ignition_cut = true;
  car.run(.3, 1, 0, 0);
  press_shift(car, 1, 1);
  const int gear = car.dynamics.gear;
  // The press's own tick ran the first 17 ms of the cut; sample by step.
  bool cut_seen = car.dynamics.ignition_cutting;
  double cut_time = cut_seen ? 1. / 60 : 0;
  for (int i = 0; i < 300; ++i) {
    car.dynamics.advance(VehicleDynamics::timestep, flat_ground);
    if (car.dynamics.ignition_cutting) cut_time += VehicleDynamics::timestep;
    cut_seen = cut_seen || car.dynamics.ignition_cutting;
  }
  const double speed = car.speed();
  car.run(.3, 1, 0, 0);
  std::printf("GEARBOX flat shift: gear %d, cut for about %.0f ms, then %.2f m/s^2%c", gear,
              cut_time * 1000, (car.speed() - speed) / .3, 10);
  SLRR_REQUIRE(cut_time > .03 && cut_time < .08);
  // With the auto clutch the box also shifts flat under the cut; a box
  // without one never cuts the spark.
  for (bool cut : {true, false}) {
    Car robot = rolling_in_gear(2, 16, Gearbox::Type::Sequential, false);
    robot.dynamics.drive.gearbox.ignition_cut = cut;
    robot.run(.3, 1, 0, 0);
    robot.dynamics.drive.shift = 1;
    robot.dynamics.advance(VehicleDynamics::timestep, flat_ground);
    robot.dynamics.drive.shift = 0;
    SLRR_REQUIRE(robot.dynamics.gear == 3 && robot.dynamics.ignition_cutting == cut);
  }
  SLRR_REQUIRE(gear == 3 && car.dynamics.shift_grinds == 0);
  SLRR_REQUIRE(cut_seen && !car.dynamics.ignition_cutting);
  SLRR_REQUIRE(car.speed() > speed + .3);
}

SLRR_TEST(a_clutchless_downshift_without_a_blip_jolts_the_driven_wheels) {
  // #526: off the throttle in 3rd at 60 km/h, a dog box drops to 2nd with
  // the clutch closed. Without a blip the engine, 1700 rpm below the new
  // gear's speed, is yanked up through the clutch and the rear tyres are
  // dragged back; with the box's auto-blip it already turns at that speed.
  const auto downshift = [](bool blip, double& slip, double& flare) {
    Car car = rolling_in_gear(3, 16.7, Gearbox::Type::Dog, true);
    car.dynamics.drive.gearbox.auto_blip = blip;
    car.run(.2, 0, 0, 0);
    press_shift(car, -1, 0);
    car.run(.1, 0, 0, 0);
    slip = 0;
    for (int i = 0; i < 30; ++i) {
      car.run(1. / 60, 0, 0, 0);
      const double road = car.speed() / .31;
      const double rear = (car.dynamics.state[2].spin + car.dynamics.state[3].spin) / 2;
      slip = std::max(slip, (road - rear) / road);
    }
    flare = car.dynamics.gear;
  };
  double plain_slip, blip_slip, plain_gear, blip_gear;
  downshift(false, plain_slip, plain_gear);
  downshift(true, blip_slip, blip_gear);
  std::printf("GEARBOX downshift rear slip: no blip %.3f, auto-blip %.3f%c", plain_slip, blip_slip,
              10);
  SLRR_REQUIRE(plain_gear == 2 && blip_gear == 2);
  SLRR_REQUIRE(plain_slip > blip_slip * 2 && plain_slip > .03);
}

SLRR_TEST(the_auto_clutch_shifts_like_a_robot) {
  // #526: a manual shift with the auto clutch, flat out at 6000 rpm in 2nd.
  // The throttle is cut and the engine brought down to 3rd's speed over the
  // shift; it used to flare to the limiter on the open throttle.
  Car car = rolling_in_gear(2, 6000 / 9.549 / 7.9 * .31, Gearbox::Type::Synchro, false);
  car.run(.2, 1, 0, 0);
  const double before = car.dynamics.engine_omega * 9.549;
  press_shift(car, 1, 1);
  double peak = 0;
  for (int i = 0; i < 8; ++i) {
    car.run(1. / 60, 1, 0, 0);
    peak = std::max(peak, car.dynamics.engine_omega * 9.549);
  }
  const double road = (car.dynamics.state[2].spin + car.dynamics.state[3].spin) / 2 * 5.6 * 9.549;
  std::printf("GEARBOX robot shift: %.0f rpm before, peak %.0f, after %.0f (3rd's road %.0f)%c",
              before, peak, car.dynamics.engine_omega * 9.549, road, 10);
  SLRR_REQUIRE(car.dynamics.gear == 3);
  SLRR_REQUIRE(peak < before + 150);
  SLRR_REQUIRE(std::abs(car.dynamics.engine_omega * 9.549 - road) < 400);
}

SLRR_TEST(a_sequential_box_loses_less_time_than_a_synchro) {
  // #526: the automatic box through the gears from 30 km/h, flat out for
  // 6 s: the sequential's shorter drive cuts reach a higher speed.
  const auto run = [](Gearbox::Type type) {
    Car car;
    car.dynamics.drive.gearbox.type = type;
    car.dynamics.gear = 1;
    car.dynamics.body.velocity = car.dynamics.body.orientation.rotate({0, 0, -8.3});
    for (auto& wheel : car.dynamics.state) wheel.spin = 8.3 / .31;
    car.dynamics.engine_omega = 8.3 / .31 * 12.9;
    car.run(6, 1, 0, 0);
    return car.speed() * 3.6;
  };
  const double synchro = run(Gearbox::Type::Synchro), sequential = run(Gearbox::Type::Sequential);
  std::printf("GEARBOX 6 s flat out from 30 km/h: synchro %.1f km/h, sequential %.1f km/h%c",
              synchro, sequential, 10);
  SLRR_REQUIRE(sequential > synchro);
}

int main() {
  const slrr::standalone::Test tests[] = {
      hot_tyres_gain_pressure_and_soften, the_tread_wears_with_hot_sliding,
      a_punctured_tyre_deflates_and_the_corner_sinks,
      a_locked_stop_grinds_a_flat_spot_that_thumps_once_a_turn,
      a_kerb_taller_than_the_sidewall_stops_the_tyre_sideways,
      an_angled_kerb_beside_the_tyre_pushes_square_to_itself,
      an_exhaust_scrapes_over_a_hump_instead_of_passing_through,
      an_exhaust_in_the_road_at_rest_is_raised_clear,
      anti_dive_and_anti_squat_carry_part_of_the_load_transfer,
      camber_gain_follows_the_curve_about_the_static_height,
      camber_gain_keeps_the_outer_wheel_leaning_into_a_turn,
      bump_steer_follows_the_toe_curve_about_the_static_height,
      rear_toe_in_under_bump_steers_a_rolling_car_out_of_its_turn,
      a_strut_keeps_its_scripts_static_toe,
      compliance_steer_toes_the_loaded_wheels_by_their_forces,
      a_live_axle_keeps_its_wheels_square_to_the_beam_and_steers_in_roll,
      a_live_axles_roll_centre_moves_load_without_lifting_the_body,
      a_synchro_box_refuses_a_shift_without_the_clutch,
      a_dog_box_shifts_without_the_clutch_once_the_dogs_unload,
      an_ignition_cut_shifts_flat_out,
      a_clutchless_downshift_without_a_blip_jolts_the_driven_wheels,
      the_auto_clutch_shifts_like_a_robot,
      a_sequential_box_loses_less_time_than_a_synchro,
      a_raised_roll_centre_takes_roll_moment_off_the_springs,
      a_live_axle_beam_shares_its_mass_and_winds_up_under_a_launch,
      a_digressive_damper_absorbs_a_kerb_and_still_holds_the_body,
      a_bump_stop_cushions_a_bottoming_wheel,
      a_migrating_roll_centre_drops_on_the_loaded_wheel,
      a_panhard_rod_pulls_the_axle_towards_its_body_end,
      a_lighter_wheel_spins_down_faster_under_the_same_brake,
      the_braking_force_builds_over_the_longitudinal_relaxation_length,
      hard_braking_declutches_so_the_engine_never_pushes_the_rear_wheels,
      coasting_engine_braking_fades_with_the_speed,
      releasing_a_hard_brake_at_speed_takes_up_without_a_jolt,
      tyres_warm_up_rolling_and_sliding_and_set_the_grip,
      hot_brake_fluid_boils_and_the_pressure_falls,
      abs_keeps_the_wheels_turning_and_stops_shorter_than_locked,
      abs_cycles_one_wheel_holds_the_rear_axle_together_and_delays_the_yaw,
      abs_lets_the_wheels_lock_below_walking_pace,
      the_reference_speed_follows_the_accelerometer_while_every_wheel_locks,
      asr_limits_wheelspin_in_second_gear_at_speed,
      asr_brakes_the_one_spinning_wheel_of_an_open_axle,
      pad_friction_has_a_cold_bite_a_working_window_and_fades,
      a_stop_heats_the_rotors_and_unspecified_brakes_stay_cold,
      stock_brake_balance_puts_seventy_percent_on_the_front,
      the_brake_adjuster_moves_the_front_share,
      steering_feedback_pulls_back_and_goes_light_past_the_peak,
      steering_feedback_fades_when_parked_or_airborne,
      steering_feedback_kicks_on_bumps_and_jolts_on_impacts,
      steering_feedback_vibrates_when_the_front_tyres_scrub,
      steering_feedback_centres_a_car_in_a_turn,
      tyre_grip_follows_the_tyre_script,
      tyre_stiffness_and_sliction_shape_the_curve,
      tyre_load_capacity_has_progressive_efficiency,
      wheelspin_uses_up_cornering_grip,
      camber_leaning_into_the_force_adds_grip,
      aligning_torque_turns_the_tyre_towards_its_travel, caster_trail_reads_the_strut_axis,
      a_strut_with_caster_steers_about_its_kingpin,
      steering_feedback_centres_a_rolling_wheel_from_its_kingpin,
      parked_car_settles_without_vibration,
      a_sideways_slide_stops_without_swinging_back,
      full_lock_at_speed_slides_instead_of_rolling_over,
      stored_instant_centres_do_not_change_the_intended_solver,
      more_grip_corners_harder,
      high_grip_braking_remains_finite_with_legacy_centre_fields,
      a_brake_stronger_than_the_drive_holds_its_wheels,
      the_engine_beating_weak_rear_brakes_spins_the_driven_wheels,
      a_car_without_an_engine_coasts_and_still_brakes,
      the_engine_fires_only_with_the_ignition_on_while_the_starter_cranks,
      each_differential_moves_at_most_its_locking_torque,
      a_limited_slip_differential_drives_off_a_split_surface,
      a_clutch_slips_past_its_capacity,
      the_driveline_shunts_and_settles_on_a_throttle_step,
      preapplied_brakes_hold_against_drive_in_both_directions,
      abs_releases_a_locked_wheel_while_the_road_moves,
      sliding_backwards_in_a_forward_gear_keeps_the_wheels_rolling,
      reverse_while_rolling_forwards_drives_the_wheels_backwards,
      nitrous_blends_the_wet_bank_without_changing_dry_drive,
      body_drag_and_lift_follow_half_rho_v_squared,
      sliding_sideways_meets_the_side_area_without_lift,
      a_yawed_car_gets_a_side_force_ahead_without_extra_axial_drag,
      a_wing_face_meeting_the_air_makes_downforce_until_it_stalls,
      a_rear_wing_moves_load_to_the_rear_axle,
      chassis_drag_slows_a_coasting_car,
      chassis_drag_never_reverses_the_motion,
      wind_follows_the_log_profile_with_gusts_it_carries,
      wind_changes_the_air_speed_the_car_meets,
      a_braked_car_holds_against_a_strong_crosswind,
      default_anti_roll_is_identical_to_the_unforced_body,
      anti_roll_has_no_symmetric_heave_force,
      anti_roll_neutral_rest_offsets_do_not_preload_the_chassis,
      anti_roll_moves_load_to_the_compressed_tyre_with_mirrored_equal_opposite_forces,
      anti_roll_damping_resists_the_roll_rate_through_the_tyres,
      front_and_rear_anti_roll_configs_are_independent,
      anti_roll_requires_two_enabled_contacting_nonrigid_corners,
      invalid_anti_roll_coefficients_individually_act_as_zero,
      extreme_anti_roll_coefficients_stay_finite_at_the_paired_weight_cap,
      anti_roll_on_an_engineless_coasting_car_moves_load_between_its_tyres,
  };
  return slrr::standalone::run("vehicle_dynamics", tests);
}
