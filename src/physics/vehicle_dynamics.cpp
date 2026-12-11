#include "slrr/suspension_geometry.hpp"
#include "slrr/dyno_model.hpp"
#include "slrr/vehicle_dynamics.hpp"
#include <algorithm>

#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace slrr::physics {

double Vec3::length() const { return std::sqrt(dot(*this)); }

Vec3 Vec3::normalized() const {
  const double n = length();
  return n > 1e-12 ? *this / n : Vec3{};
}

bool Vec3::finite() const {
  return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
}

Quaternion Quaternion::operator*(Quaternion b) const {
  return {w * b.x + x * b.w + y * b.z - z * b.y,
          w * b.y - x * b.z + y * b.w + z * b.x,
          w * b.z + x * b.y - y * b.x + z * b.w,
          w * b.w - x * b.x - y * b.y - z * b.z};
}

Quaternion Quaternion::normalized() const {
  double n = std::sqrt(x * x + y * y + z * z + w * w);
  if (!(n > 1e-12) || !std::isfinite(n))
    throw std::runtime_error("invalid rigid orientation");
  return {x / n, y / n, z / n, w / n};
}

Vec3 Quaternion::rotate(Vec3 v) const {
  Vec3 axis{x, y, z};
  Vec3 t = axis.cross(v) * 2;
  return v + t * w + axis.cross(t);
}

Vec3 Quaternion::inverse_rotate(Vec3 v) const {
  return Quaternion{-x, -y, -z, w}.rotate(v);
}

void RigidBody::configure(double kilograms, Vec3 lo, Vec3 hi, Vec3 com) {
  if (!(kilograms > 0) || !std::isfinite(kilograms) || !lo.finite() ||
      !hi.finite() || !com.finite() || hi.x <= lo.x || hi.y <= lo.y ||
      hi.z <= lo.z)
    throw std::invalid_argument("invalid rigid body mass/bounds");
  mass = kilograms;
  minimum = lo;
  maximum = hi;
  center = com;

  // Les masses d'une voiture sont concentrées dans l'empattement et la voie,
  // pas dans les porte-à-faux ni le pavillon. Un facteur ~0.75 sur les dimensions
  // évite de surestimer l'inertie en lacet et en tangage.
  Vec3 s = (hi - lo) * 0.75;
  inverse_inertia_ = {12.0 / (mass * (s.y * s.y + s.z * s.z)),
                      12.0 / (mass * (s.x * s.x + s.z * s.z)),
                      12.0 / (mass * (s.x * s.x + s.y * s.y))};
}

void RigidBody::configure(double kilograms, Vec3 lo, Vec3 hi, Vec3 com,
                          Vec3 inertia) {
  configure(kilograms, lo, hi, com);
  if (inertia.finite() && inertia.x > 0 && inertia.y > 0 && inertia.z > 0) {
    inverse_inertia_ = {1.0 / inertia.x, 1.0 / inertia.y, 1.0 / inertia.z};
  }
}

Vec3 RigidBody::inertia() const {
  return {1.0 / inverse_inertia_.x, 1.0 / inverse_inertia_.y, 1.0 / inverse_inertia_.z};
}

void RigidBody::set_frame(const Matrix &m) {
  for (float v : m)
    if (!std::isfinite(v))
      throw std::invalid_argument("invalid rigid frame");
  const double trace = m[0] + m[5] + m[10];
  if (trace > 0) {
    double s = std::sqrt(trace + 1) * 2;
    orientation = {(m[6] - m[9]) / s, (m[8] - m[2]) / s, (m[1] - m[4]) / s,
                   s / 4};
  } else if (m[0] > m[5] && m[0] > m[10]) {
    double s = std::sqrt(1 + m[0] - m[5] - m[10]) * 2;
    orientation = {s / 4, (m[4] + m[1]) / s, (m[8] + m[2]) / s,
                   (m[6] - m[9]) / s};
  } else if (m[5] > m[10]) {
    double s = std::sqrt(1 + m[5] - m[0] - m[10]) * 2;
    orientation = {(m[4] + m[1]) / s, s / 4, (m[9] + m[6]) / s,
                   (m[8] - m[2]) / s};
  } else {
    double s = std::sqrt(1 + m[10] - m[0] - m[5]) * 2;
    orientation = {(m[8] + m[2]) / s, (m[9] + m[6]) / s, s / 4,
                   (m[1] - m[4]) / s};
  }
  orientation = orientation.normalized();
  position = {m[0] * center.x + m[4] * center.y + m[8] * center.z + m[12],
              m[1] * center.x + m[5] * center.y + m[9] * center.z + m[13],
              m[2] * center.x + m[6] * center.y + m[10] * center.z + m[14]};
  velocity = momentum = force_ = torque_ = {};
}

Matrix RigidBody::frame() const {
  Vec3 x = orientation.rotate({1, 0, 0}), y = orientation.rotate({0, 1, 0}),
       z = orientation.rotate({0, 0, 1});
  Vec3 p = position - orientation.rotate(center);
  return {float(x.x), float(x.y), float(x.z), 0,
          float(y.x), float(y.y), float(y.z), 0,
          float(z.x), float(z.y), float(z.z), 0,
          float(p.x), float(p.y), float(p.z), 1};
}

Vec3 RigidBody::inverse_world_inertia(Vec3 v) const {
  Vec3 a = orientation.inverse_rotate(v);
  return orientation.rotate({a.x * inverse_inertia_.x, a.y * inverse_inertia_.y,
                             a.z * inverse_inertia_.z});
}

Vec3 RigidBody::omega() const { return inverse_world_inertia(momentum); }

void RigidBody::set_omega(Vec3 angular_velocity) {
  const Vec3 local = orientation.inverse_rotate(angular_velocity);
  momentum = orientation.rotate({local.x / inverse_inertia_.x,
                                 local.y / inverse_inertia_.y,
                                 local.z / inverse_inertia_.z});
}

Vec3 RigidBody::point_velocity(Vec3 p) const {
  return velocity + omega().cross(p - position);
}

void RigidBody::add_force(Vec3 f, Vec3 p) {
  force_ += f;
  torque_ += (p - position).cross(f);
}

void RigidBody::impulse(Vec3 j, Vec3 p) {
  velocity += j / mass;
  momentum += (p - position).cross(j);
}

void RigidBody::integrate(double dt) {
  integrate_forces(dt);
  integrate_pose(dt);
}

void RigidBody::integrate_forces(double dt) {
  if (!std::isfinite(dt) || dt <= 0)
    throw std::invalid_argument("invalid physics dt");
  velocity += force_ * (dt / mass);
  velocity.y -= 9.81 * dt;
  momentum = (momentum + torque_ * dt) * std::exp(-0.015 * dt);
  force_ = torque_ = {};
  if (!velocity.finite() || !momentum.finite())
    throw std::runtime_error("non-finite rigid state");
}

void RigidBody::integrate_pose(double dt) {
  if (!std::isfinite(dt) || dt <= 0)
    throw std::invalid_argument("invalid physics dt");
  position += velocity * dt;
  Vec3 w = omega();
  double angle = w.length() * dt;
  if (angle > 1e-12) {
    Vec3 axis = w.normalized() * std::sin(angle * .5);
    orientation =
        (Quaternion{axis.x, axis.y, axis.z, std::cos(angle * .5)} * orientation)
            .normalized();
  }
  if (!position.finite() || !velocity.finite() || !momentum.finite())
    throw std::runtime_error("non-finite rigid state");
}

double RigidBody::contact(Vec3 p, Vec3 normal, double restitution,
                         double friction, RigidBody *other) {
  const Vec3 n = normal.normalized();
  const auto relative_velocity = [&] {
    return point_velocity(p) - (other ? other->point_velocity(p) : Vec3{});
  };
  const auto inverse_mass = [&](const RigidBody &body, Vec3 axis) {
    const Vec3 r = p - body.position;
    return 1 / body.mass +
           axis.dot(body.inverse_world_inertia(r.cross(axis)).cross(r));
  };
  const auto exchange = [&](Vec3 j) {
    impulse(j, p);
    if (other)
      other->impulse(-j, p);
  };
  const Vec3 v = relative_velocity();
  double vn = v.dot(n);
  if (vn >= 0)
    return 0;
  const double denom =
      inverse_mass(*this, n) + (other ? inverse_mass(*other, n) : 0);
  if (!(denom > 0))
    return 0;
  double magnitude = -(1 + (vn < -.8 ? restitution : 0)) * vn / denom;
  exchange(n * magnitude);
  const Vec3 post = other ? relative_velocity() : v;
  Vec3 tangent = post - n * post.dot(n);
  double speed = tangent.length();
  if (speed > 1e-8) {
    tangent = tangent / speed;
    const double d = inverse_mass(*this, tangent) +
                     (other ? inverse_mass(*other, tangent) : 0);
    exchange(tangent * (-std::min(friction * magnitude, speed / d)));
  }
  return magnitude;
}

std::array<Vec3, 8> RigidBody::corners() const {
  std::array<Vec3, 8> out;
  unsigned i = 0;
  for (double x : {minimum.x, maximum.x})
    for (double y : {minimum.y, maximum.y})
      for (double z : {minimum.z, maximum.z})
        out[i++] = position + orientation.rotate(Vec3{x, y, z} - center);
  return out;
}

Vec3 body_point(const RigidBody &body, Vec3 local) {
  return body.position + body.orientation.rotate(local - body.center);
}

namespace {
// The spring and damper along the travel. Rebound fades out near the top
// of the travel so the wheel tops out without a numerical clack when it
// lifts off.
double spring_damper(double length, double speed, double rest, double max, double k,
                     double damper) {
  if (length >= max)
    return 0.0;
  const double spring_force = (rest - length) * k;
  const double travel_left = std::clamp((max - length) / std::max(0.02, max - rest), 0.0, 1.0);
  return std::max(0.0, spring_force + (speed >= 0.0 ? damper * travel_left : damper));
}
double rebound_coefficient(double bump, double rebound) {
  return rebound > 0.0 ? rebound : 0.7 * bump;
}
} // namespace

double suspension_force(double length, double speed, double rest, double max,
                        double k, double bump, double rebound) {
  const double c = speed >= 0.0 ? rebound_coefficient(bump, rebound) : bump;
  return spring_damper(length, speed, rest, max, k, -c * speed);
}

DamperLine damper_line(const WheelConfig &w, double speed) {
  // Up to the knee the coefficient; past it the force goes on from the
  // knee's at `high` times that slope (#502). Continuous and rising, so the
  // implicit solve below has one root.
  const bool rebound = speed >= 0.0;
  const double c = rebound ? rebound_coefficient(w.bump_damping, w.rebound_damping)
                           : w.bump_damping;
  const double knee = std::max(1e-3, rebound ? w.rebound_knee : w.bump_knee);
  const double high = std::max(0.0, rebound ? w.rebound_high : w.bump_high);
  if (std::abs(speed) <= knee)
    return {c, 0.0};
  return {high * c, (rebound ? 1.0 : -1.0) * (1.0 - high) * c * knee};
}

BumpStop bump_stop(const WheelConfig &w, double length) {
  // F = k x (1 + x / L) over the stop's L: k as it touches, 3 k at full
  // squash, k L 2 of force there.
  if (w.bump_stop_length <= 0 || w.bump_stop_rate <= 0) return {};
  const double x = std::clamp(w.minimum + w.bump_stop_length - length, 0.0, w.bump_stop_length);
  const double k = w.bump_stop_rate, l = w.bump_stop_length;
  return {k * x * (1 + x / l), x > 0 ? k * (1 + 2 * x / l) : 0.0};
}

double suspension_force(double length, double speed, const WheelConfig &w) {
  return spring_damper(length, speed, w.rest, w.maximum, w.spring, damper_force(w, speed)) +
         bump_stop(w, length).force;
}

namespace {
// Typical real-world values, not recovered from the original game.
constexpr double air_density = 1.225;      // kg/m³, ISA sea level at 15 °C
constexpr double frontal_fill = .85;       // frontal area / (width × height)
constexpr double body_drag = .32;          // road-car Cd on the frontal area
constexpr double body_cross_drag = 1.0;    // crossflow Cd of the side and plan
constexpr double body_lift = .25;          // road-car CL on the frontal area
// Body panels (#549): the pressure coefficient of a panel meeting the flow
// at incidence c (cos of the angle between the flow and its normal) is
// panel_stagnation c² there, panel_suction less where the flow runs along
// it, panel_base behind; an underbody panel (facing the ground) has
// panel_underbody of suction at the reference clearance, inversely with
// its height over the ground (0.3 to 3 times). Fitted on five stock cars'
// panels to a road car's Cd A 0.53-0.70 m² and CL A 0.25-0.52 m².
constexpr double panel_stagnation = 1.0, panel_suction = .2, panel_base = .2;
// The reference: the stock CoupeSport's underbody panel stands 0.31 m over
// the ground at rest (the panel's centroid, not the floor).
constexpr double panel_underbody = .15, panel_ground_reference = .30;
constexpr double wing_lift_slope = 4.2;    // per radian, 2π·A/(A+2) at A = 4
constexpr double wing_normal_limit = 1.5;  // stalled single-element wing
constexpr double wing_profile_drag = .05;
// Wind at car height: the log wind profile over open terrain (roughness
// length 0.03 m) at 1 m, about the height of a car's aerodynamic centre.
constexpr double wind_roughness = .03, wind_height = 1, wind_report_height = 10;
// Gusts: plane waves frozen in the moving air (Taylor's hypothesis), three
// along the wind and three across it, with fixed phases so a run repeats.
// Their 28–240 m wavelengths span the turbulence length scales near the
// ground.
struct Gust {
  double wavelength, angle, phase;  // m; wave direction from the wind, rad
  bool across;
};
constexpr Gust gusts[] = {{240, 0, 0, false},   {90, .6, 2.1, false},
                          {35, -.9, 4.4, false}, {160, 1.2, 1.3, true},
                          {60, -.4, 3.7, true},  {28, .3, 5.6, true}};

// Calls apply(force, point) with world vectors for each aerodynamic force.
template <class Apply>
void each_aero_force(const Aerodynamics &aero, const RigidBody &body, double dt,
                     Apply &&apply) {
  // One step's impulse never stops a point past rest along a drag force.
  const auto stopping_force = [&](Vec3 point, Vec3 axis, double speed) {
    const Vec3 arm = point - body.position;
    const double inverse =
        1 / body.mass + axis.dot(body.inverse_world_inertia(arm.cross(axis)).cross(arm));
    return inverse > 0 ? std::abs(speed) / (inverse * dt) : 0.0;
  };
  // EXE 0x456A83: Chassis.C_drag as -C |v| v above 1 m/s.
  if (aero.drag > 0) {
    const Vec3 point = body_point(body, aero.drag_center);
    const Vec3 velocity = body.point_velocity(point) - aero.wind;
    const double square = velocity.dot(velocity);
    if (square > 1) {
      const double speed = std::sqrt(square);
      const Vec3 direction = velocity / speed;
      apply(direction * -std::min(aero.drag * square,
                                  stopping_force(point, direction, speed)),
            point);
    }
  }
  // Body panels (#549): each pushes along its normal by its pressure
  // coefficient times the dynamic pressure at it.
  if (aero.body && !aero.panels.empty()) {
    for (const auto &panel : aero.panels) {
      const Vec3 point = body_point(body, panel.position);
      const Vec3 normal = body.orientation.rotate(panel.normal);
      const Vec3 velocity = body.point_velocity(point) - aero.wind;
      const double square = velocity.dot(velocity);
      if (!(square > 1)) continue;
      const double incidence = velocity.dot(normal) / std::sqrt(square);
      double cp;
      if (panel.normal.y < -.5) {
        double factor = .3;  // airborne: little suction left
        if (aero.ground) {
          const double height = (point - aero.ground_point).dot(aero.ground_normal);
          factor = std::clamp(panel_ground_reference / std::max(height, .02), .3, 3.0);
        }
        cp = -panel_underbody * factor;
      } else if (incidence > 0) {
        cp = panel_stagnation * incidence * incidence - panel_suction * (1 - incidence * incidence);
      } else {
        cp = -panel_base * incidence * incidence - panel_suction * (1 - incidence * incidence);
      }
      apply(normal * -(cp * .5 * air_density * square * panel.area), point);
    }
  }
  // The body, from the air's velocity in the car's axes: drag along each
  // axis on the projected bounds, a side force at a quarter of the length
  // from the leading end, and lift from the flow along the car. With panels
  // (#549) only the side force remains: the panels carry the rest.
  if (aero.body) {
    const Vec3 size = body.maximum - body.minimum;
    const Vec3 centre = (body.minimum + body.maximum) * .5;
    const Vec3 point = body_point(body, centre);
    const Vec3 local = body.orientation.inverse_rotate(body.point_velocity(point) - aero.wind);
    const double frontal = frontal_fill * size.x * size.y;
    const double side = frontal_fill * size.z * size.y;
    const double plan = frontal_fill * size.x * size.z;
    // Frontal Cd on the flow along the car, crossflow Cd on the flow across
    // its side and plan views, each at the centre of the bounds.
    const auto axis_drag = [&](Vec3 axis, double speed, double cd_area) {
      if (!(std::abs(speed) > 1e-3)) return;
      const Vec3 direction = body.orientation.rotate(axis);
      apply(direction * -std::copysign(std::min(.5 * air_density * cd_area * speed * speed,
                                                stopping_force(point, direction, speed)),
                                       speed),
            point);
    };
    const bool panels = !aero.panels.empty();
    if (!panels) {
      axis_drag({0, 0, 1}, local.z, body_drag * frontal);
      axis_drag({1, 0, 0}, local.x, body_cross_drag * side);
      axis_drag({0, 1, 0}, local.y, body_cross_drag * plan);
    }
    // Slender-body side force: the side view as a wing of chord L and span
    // 2H, the ground mirroring it, so πAR/2 = πH/L per radian of yaw on the
    // side area, at the quarter chord.
    if (std::abs(local.x) > 1e-3 && std::abs(local.z) > 1e-3) {
      const Vec3 quarter{centre.x, centre.y,
                         local.z < 0 ? body.minimum.z + .25 * size.z
                                     : body.maximum.z - .25 * size.z};
      const Vec3 at = body_point(body, quarter);
      const Vec3 direction = body.orientation.rotate({1, 0, 0});
      const double slope = std::numbers::pi * size.y / size.z;
      apply(direction * -std::copysign(
                            std::min(.5 * air_density * slope * side *
                                         std::abs(local.x * local.z),
                                     stopping_force(at, direction, local.x)),
                            local.x),
            at);
    }
    if (!panels)
      apply(body.orientation.rotate({0, 1, 0}) *
                (.5 * air_density * body_lift * frontal * local.z * local.z),
            point);
  }
  // Wings: the face meeting the air carries the normal force of the whole
  // element, rising with incidence until it stalls, plus its profile drag.
  for (const auto &wing : aero.wings) {
    const Vec3 point = body_point(body, wing.position);
    const Vec3 normal = body.orientation.rotate(wing.normal);
    const Vec3 velocity = body.point_velocity(point) - aero.wind;
    const double square = velocity.dot(velocity);
    if (!(square > 1e-6)) continue;
    const double speed = std::sqrt(square);
    const double incidence = velocity.dot(normal) / speed;  // sin α
    if (incidence <= 0) continue;
    const double pressure = .5 * air_density * wing.area * square;
    apply(normal * -(pressure * std::min(wing_lift_slope * incidence, wing_normal_limit)) -
              velocity / speed * (pressure * wing_profile_drag),
          point);
  }
}
} // namespace

Vec3 wind_velocity(const Wind &wind, Vec3 position, double seconds) {
  if (!(wind.speed > 0) || !std::isfinite(wind.speed) || !std::isfinite(wind.heading) ||
      !position.finite() || !std::isfinite(seconds))
    return {};
  const double profile = std::log(wind_height / wind_roughness);
  const double mean = wind.speed * profile / std::log(wind_report_height / wind_roughness);
  // Turbulence intensity 1/ln(z/z0) along the wind (EN 1991-1-4 §4.4), 0.75
  // of it across; each set of three waves shares its variance.
  const double along_gust = mean / profile * std::sqrt(2. / 3);
  const double across_gust = .75 * along_gust;
  const double heading = wind.heading * std::numbers::pi / 180;
  const Vec3 along{std::sin(heading), 0, std::cos(heading)};
  const Vec3 across{along.z, 0, -along.x};
  // The point's coordinates in the air that the mean wind carries.
  const double x = position.dot(along) - mean * seconds, y = position.dot(across);
  Vec3 air = along * mean;
  for (const auto &gust : gusts) {
    const double phase = 2 * std::numbers::pi / gust.wavelength *
                             (x * std::cos(gust.angle) + y * std::sin(gust.angle)) +
                         gust.phase;
    air += (gust.across ? across * across_gust : along * along_gust) * std::sin(phase);
  }
  return air;
}

AeroLoad aero_load(const Aerodynamics &aero, const RigidBody &body, double dt) {
  AeroLoad load;
  each_aero_force(aero, body, dt, [&](Vec3 force, Vec3 point) {
    load.force += force;
    load.torque += (point - body.position).cross(force);
  });
  return load;
}

void VehicleDynamics::apply_aero() {
  // The ground under the car (#549): the mean contact patch and normal of
  // the wheels touching it.
  Vec3 point, normal;
  int touching = 0;
  for (size_t i = 0; i < state.size(); ++i)
    if (wheels[i].enabled && state[i].contact && state[i].patch.finite()) {
      point += state[i].patch;
      normal += state[i].normal;
      ++touching;
    }
  aero.ground = touching > 0 && normal.length() > 1e-6;
  if (aero.ground) {
    aero.ground_point = point / touching;
    aero.ground_normal = normal.normalized();
  }
  each_aero_force(aero, body, dt_, [&](Vec3 force, Vec3 point) {
    if (force.finite()) body.add_force(force, point);
  });
}

AeroLoad water_load(const Water &water, const RigidBody &body) {
  AeroLoad load;
  if (!water.present || !(water.density > 0 || water.viscosity > 0)) return load;
  const Vec3 size = body.maximum - body.minimum;
  if (!(size.x > 0 && size.y > 0 && size.z > 0)) return load;
  const double reach = .5 * size.length();
  const auto submerged = [&](Vec3 p, double margin) {
    for (const auto &[point, normal] : water.limits)
      if ((p - point).dot(normal) >= margin) return false;
    return (p - water.point).dot(water.normal) < margin;
  };
  // Skip a body wholly above the water or past a limit, as the exe does
  // with its bounding radius.
  if (!submerged(body_point(body, (body.minimum + body.maximum) * .5), reach)) return load;
  // The box in cells; each cell's share under the plane, from its depth
  // against its extent along the normal.
  constexpr int nx = 4, ny = 3, nz = 6;
  const Vec3 cell{size.x / nx, size.y / ny, size.z / nz};
  const double cell_volume = cell.x * cell.y * cell.z;
  const Vec3 up = body.orientation.inverse_rotate(water.normal);
  const double extent = std::abs(up.x) * cell.x + std::abs(up.y) * cell.y + std::abs(up.z) * cell.z;
  for (int i = 0; i < nx; ++i)
    for (int j = 0; j < ny; ++j)
      for (int k = 0; k < nz; ++k) {
        const Vec3 local = body.minimum + Vec3{(i + .5) * cell.x, (j + .5) * cell.y, (k + .5) * cell.z};
        const Vec3 p = body_point(body, local);
        if (!submerged(p, .5 * extent)) continue;
        const double depth = -(p - water.point).dot(water.normal);
        const double share = extent > 1e-9 ? std::clamp(depth / extent + .5, 0.0, 1.0) : 1.0;
        const double volume = cell_volume * share;
        if (!(volume > 0)) continue;
        const Vec3 force = water.normal * (water.density * 9.81 * volume) -
                           body.point_velocity(p) * (water.viscosity * volume);
        if (!force.finite()) continue;
        load.force += force;
        load.torque += (p - body.position).cross(force);
      }
  return load;
}

void VehicleDynamics::apply_water() {
  const auto load = water_load(water, body);
  if (load.force.finite() && load.torque.finite()) {
    body.add_force(load.force, body.position);
    body.add_torque(load.torque);
  }
}

// A passenger-car tyre's radial stiffness and damping, and how far it may
// squash before the rim (about half a 55-series sidewall): typical values,
// not recovered from the original game (#380).
constexpr double kTyreRate = 250000, kTyreDamping = 1500, kTyreDeflection = .06;
// The tyre's side (#467): the sidewall bulge stands 2 cm outside the tread
// edge and 10 cm above the ground; ground beside the tyre higher than 12 cm
// bears on the sidewall as a wall, at the carcass' lateral rate.
constexpr double kSidewallBulge = .02, kWallHeight = .12;
constexpr double kWallRate = 200000, kWallDamping = 2000;
// A ground face steeper than 45 degrees, such as a kerb's chamfer, is a step
// rather than a plane to ride on (#559): the tyre and the body's low points
// meet it as the edge of a step, pushed up as on a square kerb. Taken as a
// plane its nearly horizontal normal stood the tyre against it, and stopped
// a car whose front lip touched it within one step (the MC on Valo City's
// 12 cm kerbs, 5.6 m/s lost in 1/120 s).
constexpr double kSteepFace = .7071;  // cos 45 deg
Vec3 face_normal(Vec3 normal) {
  normal = normal.normalized();
  return normal.y < kSteepFace ? Vec3{0, 1, 0} : normal;
}
// A kerb face within 20 degrees of the wheel's heading bears on the sidewall
// (#559); cos 20 deg.
constexpr double kWallParallel = .9397;
// Hanging engine hardware on the ground (#467): 20 kN/m over the first 3 cm
// (rubber exhaust hangers, engine mounts), then 1 MN/m (the pipe or the pan
// itself: the suspension, in series, then lifts the car), damped, sliding at
// 0.35 (steel on asphalt).
constexpr double kHangerRate = 20000, kHangerGive = .03, kScrapeRate = 1e6;
constexpr double kScrapeDamping = 4000, kScrapeFriction = .35;

void solve_linked(RigidBody &body, const WheelConfig &w, WheelState &s,
                  const Terrain &terrain, double ceiling, double dt, double steer) {
  const Vec3 local_down = w.down.normalized();
  const Vec3 down = body.orientation.rotate(local_down);
  // The tyre's vertical rate (#461): its pressure and a puncture's
  // deflation (step_drive sets it), or the stock 250 kN/m.
  const double tyre_rate = s.tyre_rate > 0 ? s.tyre_rate : kTyreRate;
  const Vec3 hard = body_point(body, w.center + w.bend_offset - local_down * w.anchor_length());
  const bool fresh = !s.seeded;
  if (!s.seeded) {
    s.length = std::clamp(w.rest, w.minimum, w.maximum);
    s.speed = 0;
    s.seeded = true;
  }
  s.length = std::clamp(s.length, w.minimum, w.maximum);
  const auto project = [&](double length) {
    return body_point(body, state_pose(w, s, length, steer).hub_origin);
  };
  const auto sample = [&](Vec3 world, GroundHit &hit) {
    return down.y < -.05 &&
           terrain(world.x, world.z, std::max(ceiling, world.y + 1), hit);
  };
  // The tyre's footprint (#380): the ground under points along the rolling
  // direction and across the section, each kept as its local plane. A point
  // `along` the rolling direction reaches sqrt(R^2 - along^2) below the hub;
  // across, the tread edge and the sidewall sit higher (`drop`). On any one
  // plane the centre point is the deepest, as with the former single-point
  // contact; another point wins only at an edge such as a kerb, and lifts the
  // wheel progressively as the edge moves under the tyre.
  struct Footprint {
    Vec3 ground, normal;
    double reach = 0;
    bool valid = false;
  };
  struct Point {
    double along, side, drop;  // fractions of R (along) and metres
  };
  // Centre line: 7 points along the tread. Across: the tread edge (a third of
  // the half width up) and the sidewall bulge 2 cm beyond it (10 cm up),
  // near the bottom of the tyre only.
  const double hw = w.half_width;
  const Point points[] = {
      {0, 0, 0},         {-.3, 0, 0},        {.3, 0, 0},         {-.6, 0, 0},
      {.6, 0, 0},        {-.85, 0, 0},       {.85, 0, 0},
      {0, -hw, hw / 3},  {0, hw, hw / 3},    {-.4, -hw, hw / 3}, {-.4, hw, hw / 3},
      {.4, -hw, hw / 3}, {.4, hw, hw / 3},
      {0, -hw - .02, .1}, {0, hw + .02, .1}, {-.4, -hw - .02, .1}, {-.4, hw + .02, .1},
      {.4, -hw - .02, .1}, {.4, hw + .02, .1}};
  constexpr size_t kPoints = sizeof(points) / sizeof(points[0]);
  constexpr size_t kTreadPoints = 13;  // the centre line and the tread edges
  const size_t used = hw > 1e-3 ? kPoints : 7;
  // After the grid, one refined point per direction (front, back, left,
  // right) at the exact position of the nearest step.
  std::array<Footprint, kPoints + 4> footprint{};
  // A kerb beside the tyre that stands above its sidewall bulge (#467): the
  // tyre cannot roll onto it sideways, its sidewall bears against the kerb's
  // face. Per side: how far the face is inside the tyre's outer face (m),
  // where, and the horizontal push away from it.
  struct Wall {
    bool active = false;
    double depth = 0;
    Vec3 point, normal;
  };
  std::array<Wall, 2> walls{};
  const auto sample_footprint = [&](Vec3 hub) {
    const auto pose = state_pose(w, s, s.length, steer);
    const Quaternion turn = body.orientation * pose.hub_rotation *
                            wheel_steering(pose.steer_axis, steer);
    Vec3 forward = turn.rotate({0, 0, -1}), across = turn.rotate({1, 0, 0});
    forward.y = across.y = 0;
    forward = forward.length() > 1e-6 ? forward.normalized() : Vec3{0, 0, -1};
    across = across.length() > 1e-6 ? across.normalized() : Vec3{1, 0, 0};
    // The tread's material (#452): grip and drag averaged over the tread
    // samples (the centre line and both tread edges, not the sidewall), so
    // a tyre half on the grass loses part of its grip; the marks, sound and
    // bounce from the centre sample (else the first tread sample).
    double friction_sum = 0, rolling_sum = 0;
    int tread_samples = 0;
    GroundSurface centre;
    for (size_t k = 0; k < used; ++k) {
      auto &f = footprint[k];
      const double along = points[k].along * w.radius;
      const Vec3 point = hub + forward * along + across * points[k].side;
      GroundHit hit;
      f.valid = sample(point, hit);
      if (!f.valid) continue;
      f.ground = {point.x, hit.height, point.z};
      f.normal = face_normal(hit.normal);
      f.reach = std::sqrt(std::max(0.0, w.radius * w.radius - along * along)) - points[k].drop;
      if (k < kTreadPoints) {
        if (k == 0 || !tread_samples) centre = hit.surface;
        friction_sum += hit.surface.friction;
        rolling_sum += hit.surface.rolling;
        ++tread_samples;
      }
    }
    s.surface = centre;
    if (tread_samples) {
      s.surface.friction = static_cast<float>(friction_sum / tread_samples);
      s.surface.rolling = static_cast<float>(rolling_sum / tread_samples);
    }
    // Grid points are centimetres apart, so a kerb edge between two of them
    // would lift the wheel in steps (a step of a few centimetres bottoms the
    // suspension). Walking out from the centre, find the first point that
    // stands on higher ground than the one inside it and bisect for the edge:
    // the point just past it lifts the wheel continuously as the edge moves.
    const auto at = [&](const Point &p) {
      return hub + forward * (p.along * w.radius) + across * p.side;
    };
    const auto refine = [&](size_t slot, std::initializer_list<size_t> walk) {
      auto &out = footprint[kPoints + slot];
      out.valid = false;
      size_t inner = *walk.begin();
      for (auto it = walk.begin() + 1; it != walk.end(); ++it) {
        const size_t outer = *it;
        if (outer >= used) return;
        const auto &fi = footprint[inner], &fo = footprint[outer];
        if (!fi.valid || !fo.valid) return;
        // Higher ground: the outer point stands above the inner point's plane.
        const auto higher = [&](const Vec3 &ground) {
          return fi.normal.dot(ground - fi.ground) > .005;
        };
        if (higher(fo.ground)) {
          Point lo = points[inner], hi = points[outer];
          Footprint best = fo;
          for (int i = 0; i < 6; ++i) {
            const Point mid{(lo.along + hi.along) * .5, (lo.side + hi.side) * .5,
                            (lo.drop + hi.drop) * .5};
            const Vec3 point = at(mid);
            GroundHit hit;
            if (!sample(point, hit)) break;
            const Vec3 ground{point.x, hit.height, point.z};
            if (higher(ground)) {
              hi = mid;
              const double along = mid.along * w.radius;
              best.ground = ground;
              best.normal = face_normal(hit.normal);
              best.reach =
                  std::sqrt(std::max(0.0, w.radius * w.radius - along * along)) - mid.drop;
            } else {
              lo = mid;
            }
          }
          out = best;
          return;
        }
        inner = outer;
      }
    };
    refine(0, {0, 2, 4, 6});
    refine(1, {0, 1, 3, 5});
    refine(2, {0, 7, 13});
    refine(3, {0, 8, 14});
    // Across, ground higher than the sidewall bulge stands against the
    // sidewall rather than under it: those samples leave the support (they
    // lifted the wheel by the kerb's excess in one step) and become a wall.
    // Along the tread a kerb still lifts the wheel as it rolls onto it.
    walls = {};
    const auto &centre_sample = footprint[0];
    if (hw > 1e-3 && centre_sample.valid) {
      const auto above = [&](const Footprint &f) {
        return f.valid && centre_sample.normal.dot(f.ground - centre_sample.ground) > kWallHeight;
      };
      // The wall is decided beside the hub (the tread edge, the bulge and the
      // refined edge across): ahead of it a kerb is rolled onto, and the
      // centre line, reaching further ahead, finds it first.
      const size_t beside[2][3] = {{7, 13, kPoints + 2}, {8, 14, kPoints + 3}};
      for (int side = 0; side < 2; ++side)
        for (size_t k : beside[side]) {
          const auto &f = footprint[k];
          if (!above(f)) continue;
          const double offset = std::abs(across.dot(f.ground - hub));
          const double depth = std::max(0.0, hw + kSidewallBulge - offset);
          auto &wall = walls[side];
          if (!wall.active || depth > wall.depth)
            wall = {true, depth, f.ground, across * (side == 0 ? 1.0 : -1.0)};
        }
      // The kerb's face square to its edge: where it crosses the tyre's side
      // 0.4 R ahead of and behind the hub (bisected across from the centre
      // line to the outer face). A kerb met at an angle then pushes square
      // to itself, by the overlap beside the hub measured along that push.
      const auto face = [&](int side, double along_fraction, Vec3 &edge) {
        const double sign = side == 0 ? -1.0 : 1.0;
        const double along = along_fraction * w.radius;
        const auto ground_at = [&](double lateral, Vec3 &out) {
          const Vec3 point = hub + forward * along + across * (sign * lateral);
          GroundHit hit;
          if (!sample(point, hit)) return false;
          out = {point.x, hit.height, point.z};
          return true;
        };
        const auto high = [&](const Vec3 &ground) {
          return centre_sample.normal.dot(ground - centre_sample.ground) > kWallHeight;
        };
        // The edge must cross the tyre's side there: high ground at its outer
        // face, low ground under its centre line (a kerb already under the
        // centre line is being rolled onto, as when met nearly square).
        Vec3 ground;
        if (!ground_at(hw + kSidewallBulge, ground) || !high(ground)) return false;
        Vec3 inner;
        if (!ground_at(0, inner) || high(inner)) return false;
        double lo = 0, hi = hw + kSidewallBulge;
        edge = ground;
        for (int i = 0; i < 6; ++i) {
          const double mid = .5 * (lo + hi);
          if (!ground_at(mid, ground)) break;
          if (high(ground)) {
            hi = mid;
            edge = ground;
          } else {
            lo = mid;
          }
        }
        return true;
      };
      for (int side = 0; side < 2; ++side) {
        auto &wall = walls[side];
        if (!wall.active) continue;
        // Two points of the edge: both ends, or one end and the edge beside
        // the hub when the kerb crosses only half of the tyre's side.
        Vec3 front, back;
        const bool has_front = face(side, -.4, front), has_back = face(side, .4, back);
        if (!has_front && !has_back) continue;
        if (!has_front) front = wall.point;
        if (!has_back) back = wall.point;
        Vec3 line = front - back;
        line.y = 0;
        if (line.length() < 1e-4) continue;
        line = line.normalized();
        Vec3 normal{-line.z, 0, line.x};
        Vec3 inward = hub - wall.point;
        inward.y = 0;
        if (normal.dot(inward) < 0) normal = normal * -1.0;
        // A face the wheel meets at more than 20 degrees is rolled onto (the
        // tread climbs it, scrubbing), not a wall; only a nearly parallel
        // face stands against the sidewall (#559: at 45 degrees no pavement
        // could be climbed at an angle).
        if (std::abs(normal.dot(across)) < kWallParallel) {
          wall.active = false;
          continue;
        }
        // The overlap beside the hub, measured square to the face.
        wall.normal = normal;
        wall.depth *= std::abs(normal.dot(across));
      }
      // On a side with a wall, the samples standing on the kerb leave the
      // support: they lifted the wheel by the kerb's excess in one step.
      for (size_t k = 7; k < footprint.size(); ++k) {
        if ((k >= used && k < kPoints) || k == kPoints || k == kPoints + 1) continue;
        auto &f = footprint[k];
        if (!above(f)) continue;
        if (walls[across.dot(f.ground - hub) < 0 ? 0 : 1].active) f.valid = false;
      }
    }
  };
  // Penetration of the deepest footprint sample for a hub at `world`, and
  // which sample it is (-1: none).
  const auto tyre_error = [&](Vec3 world, int &deepest) {
    double error = -1e9;
    deepest = -1;
    for (size_t k = 0; k < footprint.size(); ++k) {
      const auto &f = footprint[k];
      if (!f.valid) continue;
      // A flat spot under the patch takes its depth off the tyre (#461).
      const double e = f.normal.dot(f.ground - world) + f.reach - s.flat_drop;
      if (e > error + 1e-9) {
        error = e;
        deepest = static_cast<int>(k);
      }
    }
    return error;
  };
  // The contact normal at a hub: the deepest sample's plane, unless that plane
  // does not reach under the hub (an edge, such as a kerb's): then the tyre
  // touches the edge itself, and the normal runs from the edge to the hub.
  // The sidewall against a kerb's face: a lateral spring and damper on the
  // body at the kerb's edge, as stiff as the tyre's carcass sideways.
  const auto push_walls = [&] {
    for (const auto &wall : walls) {
      if (!wall.active) continue;
      const double closing = -body.point_velocity(wall.point).dot(wall.normal);
      const double push = std::clamp(kWallRate * wall.depth + kWallDamping * closing, 0.0,
                                     body.mass * 9.81 * 3);
      body.add_force(wall.normal * push, wall.point);
    }
  };
  const auto contact_normal_at = [&](Vec3 hub, int deepest) {
    const auto &f = footprint[static_cast<size_t>(deepest)];
    if (deepest == 0) return f.normal;
    const Vec3 foot = hub - f.normal * (f.normal.dot(hub - f.ground));
    GroundHit under;
    const bool same_plane =
        sample(foot, under) &&
        std::fabs(f.normal.dot(Vec3{foot.x, under.height, foot.z} - f.ground)) < .01;
    const Vec3 edge = hub - f.ground;
    return same_plane || edge.length() <= 1e-6 ? f.normal : edge.normalized();
  };
  if (w.unsprung > 0) {
    // Quarter car (#380). The wheel is a mass between the suspension (spring
    // and damper to the body) and the tyre (a radial spring and damper to the
    // ground), integrated implicitly along the suspension travel. It used to be
    // placed kinematically on the ground each step: a rigid tyre, so a kerb
    // edge lifted it at v * tan(angle), up to 1.6 times the car's speed, into
    // a firm damper, and the car jumped. Now the tyre squashes on the edge
    // first and the wheel rises with the suspension.
    double l0 = s.length, v0 = s.speed;
    Vec3 hub0 = project(l0);
    sample_footprint(hub0);
    int deepest = -1;
    double p0 = tyre_error(hub0, deepest);
    // Hub displacement per metre of travel (pointing out of the body).
    const double probe = l0 < w.maximum - 1e-4 ? l0 + 1e-3 : l0 - 1e-3;
    const Vec3 axis = (project(probe) - hub0) / (probe - l0);
    const Vec3 axis_dir = axis.length() > 1e-9 ? axis.normalized() : down;
    if (fresh && deepest >= 0) {
      // A new wheel starts on the ground, not inside it.
      const double g = -axis.dot(footprint[static_cast<size_t>(deepest)].normal);
      if (g > 1e-3) {
        l0 = std::clamp(l0 - p0 / g, w.minimum, w.maximum);
        v0 = 0;
        hub0 = project(l0);
        p0 = tyre_error(hub0, deepest);
      }
    }
    Vec3 n{0, 1, 0};
    double g = 0, body_rate = 0;
    if (deepest >= 0) {
      const Vec3 plane = footprint[static_cast<size_t>(deepest)].normal;
      n = contact_normal_at(hub0, deepest);
      // Penetration per metre of extension, and its rate from the body's motion.
      g = std::max(0.0, -axis.dot(plane));
      body_rate = -body.point_velocity(hub0).dot(plane);
    } else {
      p0 = -1;
    }
    // A live axle's beam (#494): each end carries a third of it alone and
    // feels a sixth through the other end's acceleration (a uniform beam:
    // half each in heave, a sixth each in roll).
    const double m = w.unsprung + (w.live_axle ? w.axle_mass / 3 : 0);
    // No gravity on the wheel: the body's mass already includes the wheels,
    // and their weight reaches the tyres through it. Counting it again added
    // 7 % of grip in the Lab.
    const double gravity = 0;
    const double spring = s.length < w.rest ? w.spring : 0;
    const BumpStop stop = bump_stop(w, l0);
    // Solve m (v1 - v0) / dt = suspension(l1, v1) - tyre(l1, v1) g + m gravity
    // with l1 = l0 + dt v1, the tyre active only while it penetrates. The
    // damper is linear in each of its four pieces (#502: bump and rebound,
    // below and above the knee) and rises overall, so exactly one piece
    // holds its own root; take it.
    const double bump_knee = std::max(1e-3, w.bump_knee);
    const double rebound_knee = std::max(1e-3, w.rebound_knee);
    const double inf = std::numeric_limits<double>::infinity();
    const double piece_speed[4] = {-2 * bump_knee, -.5 * bump_knee, .5 * rebound_knee, 2 * rebound_knee};
    const double low[4] = {-inf, -bump_knee, 0, rebound_knee};
    const double high[4] = {-bump_knee, 0, rebound_knee, inf};
    const auto solve = [&](bool tyre) {
      // The bump stop (#502) linearised about this step's start, like the spring.
      double lhs = m / dt + spring * dt + stop.rate * dt;
      // The arms' push (#469) acts with the spring between body and wheel.
      double rhs = m * v0 / dt + spring * (w.rest - l0) + stop.force + m * gravity + s.jacking +
                   s.axle_coupling;
      if (tyre) {
        lhs += g * (tyre_rate * g * dt + kTyreDamping * g);
        rhs -= g * (tyre_rate * (p0 + body_rate * dt) + kTyreDamping * body_rate);
      }
      double best = 0, miss = inf;
      for (int piece = 0; piece < 4 && miss > 0; ++piece) {
        const DamperLine line = damper_line(w, piece_speed[piece]);
        const double v = (rhs - line.offset) / (lhs + line.slope);
        const double off = std::max({0.0, low[piece] - v, v - high[piece]});
        if (off < miss) miss = off, best = v;
      }
      return best;
    };
    bool tyre = p0 > 0;
    double v1 = solve(tyre);
    const auto penetration = [&](double v) { return p0 + (body_rate + g * v) * dt; };
    if (tyre != (penetration(v1) > 0)) {
      tyre = !tyre;
      v1 = solve(tyre);
    }
    double l1 = l0 + v1 * dt;
    bool bottomed = false;
    if (l1 <= w.minimum) {
      l1 = w.minimum;
      v1 = std::max(0.0, v1);
      bottomed = true;
    } else if (l1 >= w.maximum) {
      l1 = w.maximum;
      v1 = std::min(0.0, v1);
    }
    const double p1 = p0 + body_rate * dt + g * (l1 - l0);
    const double p_rate = body_rate + g * v1;
    const double tyre_force =
        p1 > 0 ? std::clamp(tyre_rate * std::min(p1, kTyreDeflection) + kTyreDamping * p_rate,
                            0.0, body.mass * 9.81 * 3)
               : 0.0;
    // Squashed to the rim while closing fast: a rim strike, which pinches
    // the tyre (#461); the host decides the puncture.
    const bool rim = p1 >= kTyreDeflection;
    if (rim && !s.on_rim && p_rate > kPinchSpeed * std::sqrt(tyre_rate / kTyreRate)) {
      ++s.rim_strikes;
      s.rim_strike_speed = p_rate;
    }
    s.on_rim = rim;
    double suspension = suspension_force(l1, v1, w) + s.jacking;
    const bool contact = tyre_force > 0;
    if (contact) {
      // Through the bump stop the body takes the whole tyre force; otherwise
      // the spring and damper along the travel, and the arms the tyre force's
      // part across it.
      const double along = n.dot(axis_dir);
      if (bottomed) body.add_force(n * tyre_force, hard);
      else body.add_force(axis_dir * -suspension + (n - axis_dir * along) * tyre_force, hard);
    } else if (suspension > 0) {
      body.add_force(axis_dir * -suspension, hard);
    }
    const auto pose = state_pose(w, s, l1, steer);
    s.length = l1;
    s.travel_acceleration = (v1 - v0) / dt;
    s.speed = v1;
    s.contact = contact;
    s.force = tyre_force;
    s.normal = contact ? n : Vec3{0, 1, 0};
    s.hub = pose.hub_origin;
    s.hub_rotation = pose.hub_rotation;
    s.steer_axis = pose.steer_axis;
    s.center = body_point(body, pose.hub_origin);
    s.patch = s.center - s.normal * w.radius;
    push_walls();
    return;
  }
  double speed = 0;
  double free_length = w.maximum;
  if (w.unsprung > 0) {
    const double hold = suspension_force(s.length, s.speed, w);
    speed = s.speed + (hold - w.unsprung * 9.81 * down.y) / w.unsprung * dt;
    free_length = s.length + speed * dt;
  }
  double seated = std::clamp(s.length, w.minimum, w.maximum);
  sample_footprint(project(seated));
  for (int i = 0; i < 8; ++i) {
    const Vec3 world = project(seated);
    int deepest = -1;
    const double error = tyre_error(world, deepest);
    if (deepest < 0)
      break;
    if (std::fabs(error) < 1e-4)
      break;
    const double probe =
        seated < w.maximum - 1e-4 ? seated + 1e-3 : seated - 1e-3;
    const double slope =
        (project(probe) - world).dot(footprint[static_cast<size_t>(deepest)].normal) /
        (probe - seated);
    if (std::fabs(slope) < 1e-5)
      break;
    const double next =
        std::clamp(seated + error / slope, w.minimum, w.maximum);
    if (next == seated)
      break;
    seated = next;
  }
  const Vec3 seated_hub = project(seated);
  int deepest = -1;
  // A wheel a few millimetres short of the ground is still on it: the tyre's
  // radial give, which this rigid contact lacks. Without it, a wheel lifted by
  // a kerb edge left the ground for a step or two every few milliseconds at
  // 1000 Hz, and its load flickered (#380).
  const bool contact = free_length >= seated - 3e-3 &&
                       tyre_error(seated_hub, deepest) >= -2e-3 && deepest >= 0;
  // The contact normal: the deepest sample's plane, unless that plane does
  // not reach under the hub (an edge, such as a kerb's): then the tyre
  // touches the edge itself, and the normal runs from the edge to the hub.
  Vec3 contact_normal{0, 1, 0};
  if (contact) {
    const auto &f = footprint[static_cast<size_t>(deepest)];
    contact_normal = f.normal;
    if (deepest != 0) {
      const Vec3 foot = seated_hub - f.normal * (f.normal.dot(seated_hub - f.ground));
      GroundHit under;
      const bool same_plane =
          sample(foot, under) &&
          std::fabs(f.normal.dot(Vec3{foot.x, under.height, foot.z} - f.ground)) < .01;
      if (!same_plane) {
        const Vec3 edge = seated_hub - f.ground;
        if (edge.length() > 1e-6) contact_normal = edge.normalized();
      }
    }
  }
  const double length =
      contact ? seated : std::clamp(free_length, w.minimum, w.maximum);
  // On the ground the wheel moves with it: the damper sees the ground-relative
  // rate (speed 0 below), but the wheel keeps the travel rate it actually had
  // this step for the next step's free-length prediction (#380). Starting
  // that prediction from rest allowed only a*dt^2 of extension per step
  // (0.24 mm at 1000 Hz against 1.7 cm at 120 Hz), so ground falling away a
  // little faster, as on a kerb, made the wheel leave and retouch it every
  // other step.
  // A massless wheel never predicts from it, but its travel rate is what an
  // anti-roll bar's damping reads (#770). Only once it was already on the
  // ground, so the landing from full extension is not read as a rate.
  double travel = 0;
  if (contact) {
    if (w.unsprung > 0 || s.contact) travel = std::clamp((length - s.length) / dt, -10.0, 10.0);
    speed = 0;
  }
  const auto pose = state_pose(w, s, length, steer);
  const Vec3 hub_w = body_point(body, pose.hub_origin);
  const Vec3 normal = contact_normal;
  // The damper works on the suspension's own travel rate. On the ground it
  // used the hard point's velocity along the contact normal: right on flat
  // ground, but on a kerb edge the normal leans back, and the car's forward
  // speed read as compression (#380): at 8 km/h, 1.9 m/s and about 10 kN of
  // extra damping per wheel on a firm sport damper, which threw the car up.
  const double rate = contact && w.unsprung > 0 && s.contact
                          ? (length - s.length) / dt
                          : speed + body.point_velocity(hard).dot(normal);
  double force = suspension_force(length, rate, w) + s.jacking;
  // Bottomed: the ground still pushes the wheel in, and the tyre takes it
  // as a radial spring (#380). Before, the remaining penetration went to the
  // rigid deep-penetration stop, so a kerb taller than the bump travel (7 cm
  // on a lowered car) threw the car up. The rigid stop now acts only past
  // kTyreDeflection, the tyre squashed to the rim.
  if (contact && length <= w.minimum + 1e-6) {
    int deepest_at_stop = -1;
    const double squash =
        std::clamp(tyre_error(project(w.minimum), deepest_at_stop), 0.0, kTyreDeflection);
    if (squash > 0) {
      const double closing = -body.point_velocity(hard).dot(normal);
      const double tyre = std::max(0.0, tyre_rate * squash + kTyreDamping * closing);
      const bool rim = squash >= kTyreDeflection - 1e-6;
      if (rim && !s.on_rim && closing > kPinchSpeed * std::sqrt(tyre_rate / kTyreRate)) {
        ++s.rim_strikes;
        s.rim_strike_speed = closing;
      }
      s.on_rim = rim;
      force = std::max(force, tyre);
    }
  }
  force = std::clamp(force, 0.0, body.mass * 9.81 * 3);
  if (length <= w.minimum && speed < 0)
    speed = 0;
  if (length >= w.maximum && speed > 0)
    speed = 0;
  if (contact) {
    if (length <= w.minimum && travel < 0) travel = 0;
    if (length >= w.maximum && travel > 0) travel = 0;
  }
  s.length = length;
  s.speed = contact ? travel : speed;
  s.contact = contact;
  s.force = s.contact ? force : 0;
  if (s.contact)
    body.add_force(normal * s.force, hard);
  s.normal = normal;
  s.hub = pose.hub_origin;
  s.hub_rotation = pose.hub_rotation;
  s.steer_axis = pose.steer_axis;
  s.center = hub_w;
  s.patch = s.center - normal * w.radius;
  push_walls();
}

namespace {
// Host-designed compliant support, solved implicitly and jointly. Independent
// explicit dampers can exceed the 120 Hz stability bound when several low
// points act on the same rotation, even if each individual damper is stable.
struct FixedSupport {
  Vec3 point, normal;
  double inverse = 0, softness = 0, target = 0, limit = 0, impulse = 0;
  int wheel = -1;
};
FixedSupport fixed_support(const RigidBody& body, Vec3 point, Vec3 normal,
                           double depth, bool metal, double dt, int wheel = -1,
                           double installed_damping = 0) {
  const Vec3 arm = point - body.position;
  const double inverse = 1 / body.mass +
      normal.dot(body.inverse_world_inertia(arm.cross(normal)).cross(arm));
  const double stiffness = body.mass * (metal ? 800.0 : 160.0);
  const double damping = 1.4 * std::sqrt(stiffness / inverse) +
                         std::max(0.0, installed_damping);
  const double response = damping + stiffness * dt;
  return {point, normal, inverse, 1 / (dt * response),
          stiffness * depth / response, body.mass * 9.81 * 3 * dt, 0, wheel};
}
void solve_fixed_support(const RigidBody& body, std::array<FixedSupport, 12>& contacts,
                         size_t count, double dt) {
  if (!count) return;
  auto predicted = body;
  predicted.integrate_forces(dt); // healthy springs, external forces and gravity
  for (int iteration = 0; iteration < 16; ++iteration) {
    for (size_t i = 0; i < count; ++i) {
      auto& c = contacts[i];
      const double speed = predicted.point_velocity(c.point).dot(c.normal);
      const double delta = (c.target - speed - c.softness * c.impulse) /
                           (c.inverse + c.softness);
      const double next = std::clamp(c.impulse + delta, 0.0, c.limit);
      predicted.impulse(c.normal * (next - c.impulse), c.point);
      c.impulse = next;
    }
  }
}

struct RestContact {
  Vec3 point, normal, heading;
  double limit_x = 0, limit_y = 0;
  Vec3 impulse;
};

// Project the contact impulses into their friction disks, after gravity but
// before pose integration. Unlike velocity damping this can actually stick
// without advancing the chassis downhill by a tiny amount every tick.
void solve_rest_contacts(RigidBody& body, std::array<RestContact, 12>& contacts,
                         size_t count) {
  for (int iteration = 0; iteration < 12; ++iteration) {
    for (size_t i = 0; i < count; ++i) {
      auto& c = contacts[i];
      const Vec3 seed = std::abs(c.normal.y) < .9 ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
      const Vec3 x = c.heading.length() > .5 ? c.heading.normalized() : seed.cross(c.normal).normalized();
      const Vec3 y = c.normal.cross(x);
      const Vec3 r = c.point - body.position;
      const auto inverse = [&](Vec3 a, Vec3 b) {
        return a.dot(b) / body.mass +
            a.dot(body.inverse_world_inertia(r.cross(b)).cross(r));
      };
      const double xx = inverse(x, x), yy = inverse(y, y), xy = inverse(x, y);
      const double determinant = xx * yy - xy * xy;
      if (!(determinant > 1e-18)) continue;
      const Vec3 v = body.point_velocity(c.point);
      const double vx = v.dot(x), vy = v.dot(y);
      const double old_x = c.impulse.dot(x), old_y = c.impulse.dot(y);
      const double gx = vx - xx * old_x - xy * old_y;
      const double gy = vy - xy * old_x - yy * old_y;
      double ix = 0, iy = 0;
      if (c.limit_x <= 0) {
        if (c.limit_y > 0) iy = std::clamp(-gy / yy, -c.limit_y, c.limit_y);
      } else if (c.limit_y <= 0) {
        ix = std::clamp(-gx / xx, -c.limit_x, c.limit_x);
      } else {
        ix = (xy * gy - yy * gx) / determinant;
        iy = (xy * gx - xx * gy) / determinant;
        if (std::hypot(ix / c.limit_x, iy / c.limit_y) > 1) {
          // Project in the effective-mass metric, not radially. This is the
          // minimum post-impulse kinetic energy inside the friction ellipse;
          // arbitrary anisotropic clipping can otherwise add energy.
          double a = xx * c.limit_x * c.limit_x, b = yy * c.limit_y * c.limit_y;
          double cross = xy * c.limit_x * c.limit_y;
          double fx = gx * c.limit_x, fy = gy * c.limit_y;
          const double scale = std::max({a, b, std::abs(cross), std::abs(fx), std::abs(fy)});
          a /= scale; b /= scale; cross /= scale; fx /= scale; fy /= scale;
          const auto at = [&](double multiplier) {
            const double d = (a + multiplier) * (b + multiplier) - cross * cross;
            return Vec3{(cross * fy - (b + multiplier) * fx) / d,
                        (cross * fx - (a + multiplier) * fy) / d, 0};
          };
          double lo = 0, hi = std::hypot(fx, fy);
          for (int pass = 0; pass < 24; ++pass) {
            const double middle = (lo + hi) * .5;
            if (at(middle).length() > 1) lo = middle;
            else hi = middle;
          }
          const auto q = at(hi);
          ix = q.x * c.limit_x;
          iy = q.y * c.limit_y;
        }
      }
      const auto energy = [&](double a, double b) {
        return .5 * (xx * a * a + 2 * xy * a * b + yy * b * b) + gx * a + gy * b;
      };
      if (!std::isfinite(ix) || !std::isfinite(iy) || energy(ix, iy) > energy(old_x, old_y)) {
        ix = old_x;
        iy = old_y;
      }
      const Vec3 candidate = x * ix + y * iy;
      body.impulse(candidate - c.impulse, c.point);
      c.impulse = candidate;
    }
  }
}

constexpr double rpm_per_rad = 9.54929658551372;
// The wheel's spin inertia (kg m^2): WheelConfig::spin_inertia (#497,
// from its rim, tyre and brake rotor), or the fixed 1.6 it replaces.
constexpr double kWheelInertia = 1.6;
// The longitudinal relaxation length as a share of the lateral one (#498):
// a tyre's is about half (Pacejka, Tyre and Vehicle Dynamics, ch. 7-8).
constexpr double kLongitudinalRelaxation = .5;
double spin_inertia(const WheelConfig &w) { return w.spin_inertia > 0 ? w.spin_inertia : kWheelInertia; }

// The tyre as it is now (#446, #452, #461): its grip at the tread
// temperature, on the ground's material and at its wear; its stiffness,
// relaxation and nominal load at its hot pressure.
TireParameters effective_tyre(const DriveWheel &cfg, const WheelState &s, double radius,
                              TyrePressureEffect *pressure_out = nullptr) {
  TireParameters tyre = cfg.tyre;
  const auto pressure = tyre_pressure_effect(cfg.tyre_heat, cfg.inflation, s.tyre_temperature);
  tyre.friction *= tyre_grip_factor(cfg.tyre_heat, tyre_grip_temperature(s.tyre_temperature)) *
                   s.surface.friction * tyre_wear_grip(cfg.tread_wear);
  tyre.stiffness *= pressure.stiffness * tyre_wear_stiffness(cfg.tread_wear);
  tyre.relaxation_length *= pressure.relaxation;
  tyre.longitudinal_relaxation *= pressure.relaxation;
  if (pressure.nominal_load != 1)
    tyre.maximum_load = (tyre.maximum_load > 0 ? tyre.maximum_load : 8000) * pressure.nominal_load;
  // Flat (#461): the sidewall folds; the tyre grips and steers poorly and
  // lags far behind its slip.
  const double flat = std::clamp(s.deflation, 0.0, 1.0);
  tyre.friction *= 1 - .55 * flat;
  tyre.stiffness *= 1 - .75 * flat;
  tyre.relaxation_length *= 1 + 2 * flat;
  tyre.longitudinal_relaxation *= 1 + 2 * flat;
  tyre.radius = radius;
  if (pressure_out) *pressure_out = pressure;
  return tyre;
}

// The tyre's vertical rate (#461): the stock 250 kN/m at its working
// pressure, 70 % of it carried by the air and 30 % by the carcass, and a
// quarter of it once flat (the folded sidewall; past 6 cm the rim stop).
double tyre_vertical_rate(const DriveWheel &cfg, const WheelState &s) {
  const auto pressure = tyre_pressure_effect(cfg.tyre_heat, cfg.inflation, s.tyre_temperature);
  return kTyreRate * (.3 + .7 * pressure.ratio) * (1 - .75 * std::clamp(s.deflation, 0.0, 1.0));
}

// Flat spots (#461). A wheel locked while the car slides on (under a tenth
// of the road speed, above 2 m/s) grinds the place of its tread on the
// ground; a lock at the same place (within 0.2 rad) deepens the old spot,
// another one grinds a new spot that replaces it once deeper. Rolling, the
// spot passes under the patch once a turn: it takes its depth off the
// tyre's support over the arc of its chord and the patch (0.12 rad), which
// the suspension and the steering feel as a thump per turn.
void update_flat_spot(WheelState &s, const WheelConfig &wheel, const DriveWheel &cfg,
                      double road, double radius, double worn) {
  constexpr double kTwoPi = 6.283185307179586;
  const std::uintptr_t tyre = cfg.tyre_id;
  // Another tyre, a loaded game or a repair: the spot the Tyre carries.
  if (tyre != s.flat_tyre || cfg.flat_serial != s.flat_serial) {
    s.flat_spot = std::clamp(cfg.flat_spot, 0.0, .01);
    s.flat_spot_angle = cfg.flat_spot_angle;
    s.lock_spot = s.flat_drop = 0;
    s.locked = false;
    s.flat_tyre = tyre;
    s.flat_serial = cfg.flat_serial;
  }
  if (!tyre || wheel.metal_contact) {
    s.flat_drop = 0;
    return;
  }
  const bool locked = s.contact && s.force > 0 && std::abs(road) > 2 &&
                      std::abs(s.spin * radius) < .1 * std::abs(road);
  if (locked) {
    if (!s.locked) {
      const bool same = s.flat_spot > 0 &&
                        std::abs(std::remainder(s.rotation - s.flat_spot_angle, kTwoPi)) < .2;
      s.lock_angle = same ? s.flat_spot_angle : s.rotation;
      s.lock_spot = same ? s.flat_spot : 0;
    }
    s.lock_spot = std::min(s.lock_spot + worn / kFlatSpotEnergy, .01);
    if (s.lock_spot > s.flat_spot) {
      s.flat_spot = s.lock_spot;
      s.flat_spot_angle = s.lock_angle;
    }
  }
  s.locked = locked;
  s.flat_drop = 0;
  if (s.flat_spot > 0 && s.contact && wheel.radius > 0) {
    const double chord = std::acos(std::clamp(1 - s.flat_spot / wheel.radius, -1.0, 1.0));
    const double half = chord + .12;
    const double phase = std::remainder(s.rotation - s.flat_spot_angle, kTwoPi);
    if (std::abs(phase) < half) {
      const double c = std::cos(1.5707963267948966 * phase / half);
      s.flat_drop = s.flat_spot * c * c;
    }
  }
}

// The effective rolling radius (#461): the loaded tyre rolls on about its
// free radius less a third of its deflection, and on a flat spot's chord
// while it passes under the patch.
double rolling_radius(const WheelConfig &w, const WheelState &s) {
  if (w.metal_contact || !s.contact || !(s.force > 0)) return w.radius;
  const double rate = s.tyre_rate > 0 ? s.tyre_rate : kTyreRate;
  return w.radius - std::min(s.force / rate, kTyreDeflection) / 3 - s.flat_drop;
}

Vec3 wheel_forward(const RigidBody &body, double steer, Quaternion hub = {}) {
  return body.orientation.rotate(
      (hub * wheel_steering(steer)).rotate({0, 0, -1}));
}
// The steered hub (#458): turned about its kingpin, so caster leans the
// outer wheel's top into the turn. The bushings' compliance steer (#484)
// and a live axle's roll steer (#490) add to the driver's.
Quaternion steered_hub(const WheelState &s, double steer) {
  return (s.hub_rotation * wheel_steering(s.steer_axis, steer_total(s, steer))).normalized();
}
Vec3 wheel_forward(const RigidBody &body, double steer, const WheelState &s) {
  return body.orientation.rotate(steered_hub(s, steer).rotate({0, 0, -1}));
}

double limiter_factor(double rpm, double previous, double limit) {
  const double predicted = 2 * rpm - previous;
  if (predicted <= limit)
    return rpm > limit ? (limit - predicted) / (rpm - predicted) : 1;
  return rpm > limit ? 0 : (limit - rpm) / (predicted - rpm);
}
} // namespace

double gearbox_shift_time(const Gearbox &box, bool upshift) {
  // A synchro box's are the old auto-box times. A dog ring has no cone to
  // spin up, so it engages as soon as the selector has moved (60-120 ms on
  // an H dog box); a sequential barrel turns in 40-70 ms.
  const double own = upshift ? box.upshift_time : box.downshift_time;
  if (std::isfinite(own) && own > 0)
    return std::min(own, 1.0);
  switch (box.type) {
  case Gearbox::Type::Dog:
    return upshift ? .08 : .11;
  case Gearbox::Type::Sequential:
    return upshift ? .05 : .07;
  case Gearbox::Type::Synchro:
    break;
  }
  return upshift ? .12 : .22;
}

double clutch_pack_lock(double ramp_degrees) {
  // A ramp at angle a turns the input torque into a separating force
  // T / (r tan a) on the clutch pack, whose plates then hold a torque
  // proportional to it: a lock of k / tan(a). k 0.5 (friction 0.12 to 0.15,
  // 8 to 10 faces, plate radius about half the ramp's) puts 45 deg near the
  // 40-55 % commonly quoted for road and club LSDs.
  if (!std::isfinite(ramp_degrees) || ramp_degrees >= 89.9)
    return 0;
  const double angle = std::clamp(ramp_degrees, 10.0, 89.9) * std::numbers::pi / 180;
  return std::clamp(.5 / std::tan(angle), 0.0, 1.0);
}

double differential_transfer(const Differential &diff, double delta, double inertia,
                             double input, bool power, double dt) {
  // The impulse that evens the two sides; a differential never moves more
  // (it would reverse the slip). A locking torque T lets the two sides'
  // torques differ by T, so it moves at most T dt / 2.
  const double even = delta * inertia;
  const double input_torque = std::abs(input) / std::max(dt, 1e-9);
  double locking = std::max(0.0, diff.preload);
  switch (diff.type) {
  case Differential::Type::Open:
    return 0;
  case Differential::Type::Locked:
    return even;
  case Differential::Type::ClutchPack:
    locking += input_torque * std::clamp(power ? diff.power : diff.coast, 0.0, 1.0);
    break;
  case Differential::Type::Viscous: {
    // Implicit over the step: the fluid's torque c * delta falls as the
    // sides close up, so even a stiff coupling never overshoots.
    const double c = std::max(0.0, diff.viscous) * dt;
    return std::clamp(even * c / (c + inertia) + std::copysign(diff.preload * dt / 2, delta),
                      std::min(0.0, even), std::max(0.0, even));
  }
  case Differential::Type::Torsen: {
    const double bias = std::max(1.0, power ? diff.power : diff.coast);
    locking += input_torque * (bias - 1) / (bias + 1);
    break;
  }
  }
  const double limit = locking * dt / 2;
  return std::clamp(even, -limit, limit);
}

void VehicleDynamics::update_gear(double rpm, double shaft,
                                  double road_shaft) {
  const bool shift_pressed = drive.shift && drive.shift != previous_shift_;
  previous_shift_ = drive.shift;
  const bool reverse_pressed = drive.reverse && !previous_reverse_;
  previous_reverse_ = drive.reverse;
  if (!drive.engaged || drive.gears <= 0) {
    gear = 0;
    shift_time_ = 0;
    forced_reverse_ = false;
    pending_shift_ = 0;
    upshifting_ = blipping_ = cutting_ = false;
    return;
  }

  shift_time_ = std::max(0.0, shift_time_ - dt_);
  if (shift_time_ == 0)
    blipping_ = cutting_ = false;
  if (gear != 7 && gear > drive.gears)
    gear = drive.gears;
  // The gearbox (#526). The auto clutch opens itself for every shift; the
  // driver with the clutch pedal changes gear freely only with it pressed.
  const bool declutched = drive.auto_clutch || drive.clutch < .5;
  const auto begin_shift = [&](int next) {
    const int current = gear == 7 ? -1 : gear;
    upshifting_ = next > current;
    // A downshift into a forward gear is blipped by the auto clutch or a
    // box with an auto-blip. An upshift with the throttle held is a flat
    // shift under the box's ignition cut, with the auto clutch too (a
    // sequential rally box is shifted flat out without the clutch); only
    // the pedal driver who presses the clutch shifts without the cut.
    blipping_ = !upshifting_ && next > 0 && (drive.auto_clutch || drive.gearbox.auto_blip);
    cutting_ = upshifting_ && next > 1 && drive.gearbox.ignition_cut && drive.throttle >= .2 &&
               (drive.auto_clutch || drive.clutch >= .5);
    if (cutting_)
      ++ignition_cuts;
    gear = next < 0 ? 7 : next;
    shift_time_ = gearbox_shift_time(drive.gearbox, upshifting_);
  };
  if (drive.reverse && !forced_reverse_ && drive.ratios[7] < 0) {
    // Reverse has no synchro on most boxes, and a dog box's cannot be
    // engaged under load: the pedal driver needs the clutch.
    if (declutched) {
      forced_reverse_ = true;
      gear = 7;
      shift_time_ = 0;
      pending_shift_ = 0;
    } else if (reverse_pressed) {
      ++shift_grinds;
    }
  } else if (!drive.reverse && forced_reverse_) {
    forced_reverse_ = false;
    gear = drive.automatic_shift || drive.automatic_first ? 1 : 0;
  }
  if (shift_pressed && !forced_reverse_) {
    // A press made during a shift, or while the dogs are loaded, waits
    // (#526): two quick presses go down two gears instead of one.
    if (pending_shift_ * drive.shift < 0)
      pending_shift_ = 0;
    pending_shift_ = std::clamp(pending_shift_ + drive.shift, -3, 3);
    pending_time_ = .4;
  }
  if (pending_shift_ && !forced_reverse_) {
    pending_time_ -= dt_;
    const int current = gear == 7 ? -1 : gear;
    const int step = pending_shift_ > 0 ? 1 : -1;
    const int next = std::clamp(current + step, drive.ratios[7] < 0 ? -1 : 0, drive.gears);
    if (next == current) {
      pending_shift_ = 0;
    } else if (shift_time_ == 0) {
      // Without the clutch: a synchro's cones cannot match the speeds
      // against the engine, so the box grinds and stays in gear. A dog
      // box changes between forward gears (or out to neutral) once the
      // dogs are unloaded, the throttle lifted, or under the ignition
      // cut on an upshift; it cannot engage a gear from neutral or
      // reverse while the input shaft turns with the engine.
      bool allowed = declutched, grind = false;
      if (!allowed) {
        if (drive.gearbox.type == Gearbox::Type::Synchro || current < 1 || next < 0)
          grind = true;
        else
          allowed = drive.throttle < .2 || (next > current && drive.gearbox.ignition_cut);
      }
      if (allowed) {
        begin_shift(next);
        pending_shift_ -= step;
      } else if (grind) {
        ++shift_grinds;
        pending_shift_ = 0;
      }
    }
    if (pending_time_ <= 0)
      pending_shift_ = 0;
  }

  if ((!drive.automatic_shift && !drive.automatic_first) || !engine_running ||
      shift_time_ > 0 || drive.clutch < .5)
    return;
  if (gear == 0 && drive.throttle > .1)
    gear = 1;
  if (!drive.automatic_shift)
    return;
  if (gear <= 0 || gear == 7)
    return;
  const double ratio = drive.ratios[gear];
  if (drive.throttle <= .05) {
    // Accelerator released (#448): the box shifts for the engine braking,
    // not for power. It used to downshift at 2940 rpm, as under power, back
    // up to 4000-4650 rpm, so the engine braking grew as the car slowed
    // (0.06 g in third, then 0.16 g in first at 43 km/h) with a jolt at
    // every downshift. It now keeps its gear, so the engine braking fades
    // with the speed, and downshifts near idle, when the lower gear stays
    // below 42 % of the limiter; it only upshifts to protect the engine, as
    // under power. The road speed picks the gear: under braking the wheels
    // may be locked and the clutch open, and the box still stops in first.
    const auto road_rpm = [&](int g) {
      return std::abs(road_shaft * drive.ratios[g]) * rpm_per_rad;
    };
    if (gear > 1 && drive.ratios[gear - 1] > 0 &&
        road_rpm(gear) < drive.idle * 1.6 &&
        road_rpm(gear - 1) < drive.limit * .42) {
      begin_shift(gear - 1);
    } else if (gear < drive.gears && drive.ratios[gear + 1] > 0 &&
               rpm > drive.limit * .88 && road_rpm(gear) > drive.limit * .7) {
      begin_shift(gear + 1);
    }
    return;
  }
  if (shaft <= 2)
    return;
  const double coupled_rpm = std::abs(road_shaft * ratio) * rpm_per_rad;
  if (gear < drive.gears && rpm > drive.limit * .88 &&
      coupled_rpm > drive.limit * .7 && drive.ratios[gear + 1] > 0) {
    begin_shift(gear + 1);
  } else if (gear > 1 &&
             rpm < std::max(drive.idle * 1.45, drive.limit * .42) &&
             shaft * ratio * rpm_per_rad < drive.limit * .65) {
    begin_shift(gear - 1);
  }
}

double VehicleDynamics::engine_limit_fraction() const {
  return std::clamp(limiter_factor(engine_omega * rpm_per_rad, previous_rpm_, drive.limit), 0.0, 1.0);
}

void VehicleDynamics::step_drive() {
  const double rpm = engine_omega * rpm_per_rad;
  // square_weights: the sum of weight^2 / spin inertia, for the driven
  // wheels' inertia seen at the shaft (weights^2 / it; #497).
  double weights = 0, shaft = 0, road_shaft = 0, square_weights = 0;
  for (size_t i = 0; i < wheels.size(); ++i) {
    if (!wheels[i].enabled)
      continue;
    const auto &cfg = drive.wheels[i];
    const auto &s = state[i];
    const double w = cfg.weight;
    weights += w;
    shaft += w * s.spin;
    square_weights += w * w / spin_inertia(wheels[i]);
    if (s.contact && wheels[i].radius > 0) {
      const Vec3 forward = wheel_forward(body, cfg.steer, s);
      const Vec3 tangent =
          (forward - s.normal * forward.dot(s.normal)).normalized();
      const double road_speed = body.point_velocity(s.patch).dot(tangent);
      road_shaft += w * road_speed / rolling_radius(wheels[i], s);
    }
  }
  if (weights > 0) {
    shaft /= weights;
    road_shaft /= weights;
  }
  update_gear(rpm, shaft, road_shaft);
  const double ratio = drive.ratios[gear];
  const double forward_speed = body.velocity.dot(wheel_forward(body, 0));
  // A gear only drives the wheels in its own direction through the clutch;
  // moving against it never applies the brakes. The old direction brake
  // locked every wheel whenever the car slid backwards in a forward gear,
  // so a spin could not be caught.
  // A shift with the auto clutch is a robot's (#526): the throttle is cut
  // and the engine matched to the new gear, in every auto-clutch mode (only
  // the automatic box did before; a manual shift with the auto clutch let
  // the engine flare on the open throttle). A flat shift under the ignition
  // cut cuts the spark too.
  const bool robot_shift = drive.auto_clutch && shift_time_ > 0;
  ignition_cutting = cutting_ && shift_time_ > 0;
  const bool spark_cut = robot_shift || ignition_cutting;
  const bool accelerator = drive.throttle > .1;
  if (drive.auto_start && !engine_running && accelerator && !accelerator_down_)
    starter_remaining_ = 2;
  if (!drive.auto_start)
    starter_remaining_ = 0;
  accelerator_down_ = accelerator;
  // Switching the ignition off cuts the fuel and the spark (#504); the
  // engine then spins down on its friction. The starter turns it with the
  // ignition off too, but it only fires with the ignition on.
  if (!drive.ignition)
    engine_running = false;
  const bool starting =
      !engine_running && drive.starter > 0 &&
      (drive.cranking || (drive.auto_start && (accelerator || starter_remaining_ > 0)));
  starter_remaining_ = std::max(0.0, starter_remaining_ - dt_);
  starter_turning = starting;
  // The starter's torque falls with its speed (#504), so it turns the
  // engine at about crank_rpm. With the ignition on the cylinders catch
  // after crank_time of cranking: combustion then runs at full strength
  // from cranking speed and pulls the engine up to the firing rpm.
  const double crank_limit =
      drive.crank_rpm > 0 ? std::clamp(1 - rpm / drive.crank_rpm, 0.0, 1.0) : 1.0;
  if (starting && drive.ignition && rpm > .3 * drive.crank_rpm)
    crank_timer_ += dt_;
  else if (!starting)
    crank_timer_ = 0;
  // An engine an overheat stalled (#553) will not fire until its coolant is
  // back under 105 C.
  if (drive.cooling_model && coolant_ < -100) coolant_ = drive.ambient;
  if (overheated_ && coolant_ < 105) overheated_ = false;
  const bool catching = starting && drive.ignition && drive.crank_time > 0 &&
                        crank_timer_ >= drive.crank_time && !overheated_;
  service_brake_ = std::lerp(service_brake_, drive.brake,
                             -std::expm1(-dt_ / .08));
  const double friction = engine_friction_torque(rpm);
  const double pumping = 14 + std::max(0.0, rpm - drive.idle) * .012;
  const double idle_torque =
      rpm < drive.idle ? std::min(80.0, 25.0 + (drive.idle - rpm) * .25) : 0;
  const double combustion = std::clamp((rpm - 200) / 450, 0.0, 1.0);
  const double kph = std::abs(forward_speed) * 3.6;
  double gas = std::clamp(drive.throttle, 0.0, 1.0);
  // The driver's pedal before traction control: the auto clutch follows it
  // (#380). Following the reduced `gas` made a launch-control cut lower the
  // engagement rpm, so the clutch grabbed harder, the wheels spun more and
  // the cut deepened until the clutch locked in a few milliseconds.
  const double pedal = gas;

  // ABS/ASR sensors (#446): the wheels' circumferential speeds along the
  // direction of travel, their rates and the longitudinal accelerometer.
  // Near standstill the direction is the gear's.
  const double direction = forward_speed > .5    ? 1
                           : forward_speed < -.5 ? -1
                           : gear == 7           ? -1
                           : gear > 0            ? 1
                                                 : travel_direction_;
  std::array<double, 4> wheel_speed{};
  std::array<bool, 4> enabled{}, contact{}, driven{}, undriven{};
  for (size_t i = 0; i < wheels.size(); ++i) {
    enabled[i] = wheels[i].enabled;
    contact[i] = enabled[i] && state[i].contact;
    driven[i] = enabled[i] && drive.wheels[i].weight > 0;
    undriven[i] = enabled[i] && !driven[i];
    wheel_speed[i] = state[i].spin * rolling_radius(wheels[i], state[i]) * direction;
  }
  if (!sensors_seeded_ || direction != travel_direction_) {
    wheel_speed_previous_ = wheel_speed;
    wheel_acceleration_ = {};
    forward_speed_previous_ = forward_speed;
    reference_.reset(std::abs(forward_speed));
    travel_direction_ = direction;
    sensors_seeded_ = true;
  }
  for (size_t i = 0; i < wheels.size(); ++i) {
    const double rate = (wheel_speed[i] - wheel_speed_previous_[i]) / dt_;
    wheel_acceleration_[i] += (rate - wheel_acceleration_[i]) * -std::expm1(-dt_ / .004);
  }
  wheel_speed_previous_ = wheel_speed;
  const double acceleration = (forward_speed - forward_speed_previous_) / dt_ * direction;
  forward_speed_previous_ = forward_speed;
  const double reference =
      reference_.update(dt_, acceleration, service_brake_ > .02 || drive.handbrake > .05,
                        wheel_speed, contact, undriven);
  // ASR: engine torque cut on driven-wheel slip, in any gear and at any
  // speed, while the driver accelerates and does not brake.
  const bool asr_allowed = engine_running && gear != 0 && drive.clutch >= .5 &&
                           drive.brake < .05 && drive.handbrake < .2 && gas > .05 &&
                           !robot_shift;
  gas *= asr_.update(dt_, drive.asr_strength, asr_allowed, reference, wheel_speed, driven,
                     contact);
  // Hard braking with the auto clutch declutches, as a driver does for a
  // hard stop (#448). A closed clutch adds the engine's inertia times the
  // ratio squared to the driven wheels: 0.38 x 12.9^2 = 63 kg m^2 in first
  // against 1.6 per wheel. Braking then mostly slowed the engine, which
  // pushed the rear wheels (rear tyre force 1.8 -> 0.5 kN below 37 km/h on
  // a 100-0 stop) once the box had downshifted to first. SLRR_rev's
  // brakingClutchHelp opens only near stall speed; the reflected inertia
  // loads the wheels in any gear, so this opens whatever the rpm. It opens
  // in 40 ms and takes up again over 250 ms when the brake is released.
  const double braking_target =
      drive.auto_clutch && pedal <= .05
          ? std::clamp((drive.brake - .5) / .3, 0.0, 1.0)
          : 0.0;
  braking_clutch_ = std::lerp(
      braking_clutch_, braking_target,
      -std::expm1(-dt_ / (braking_target > braking_clutch_ ? .04 : .25)));
  // Turbo lag (#547). The turbo spools toward the boost the exhaust drives,
  // the static full-throttle boost times the throttle: slower at low rpm
  // (less exhaust flow) and for a bigger turbo (a band starting higher),
  // 0.3 s at 3,500 rpm for a turbo whose band starts at 2,500. A closed
  // throttle dumps the boost through the blow-off valve in about 0.1 s; a
  // partly closed one bleeds it through the wastegate in 0.25 s. Torque
  // blends the naturally aspirated curve toward the boosted one by the
  // share of the static boost the turbo holds.
  double full_torque = 0;
  if (drive.torque && drive.torque_na && drive.boost_target && engine_running) {
    boost_full_ = std::max(0.0, drive.boost_target(rpm));
    const double target = boost_full_ * gas;
    double tau;
    if (target > boost_) {
      const double size = std::max(.4, drive.turbo_spool_rpm / 2500.0);
      tau = std::clamp(.3 * size * 3500.0 / std::max(rpm, 800.0), .08, 2.5);
    } else {
      tau = gas < .2 ? .1 : .25;
    }
    boost_ += (target - boost_) * -std::expm1(-dt_ / tau);
    const double share = boost_full_ > .01 ? std::clamp(boost_ / boost_full_, 0.0, 1.0) : 0.0;
    const double na = drive.torque_na(rpm);
    full_torque = na + (drive.torque(rpm) - na) * share;
  } else {
    boost_ += (0 - boost_) * -std::expm1(-dt_ / .1);
    boost_full_ = drive.boost_target ? std::max(0.0, drive.boost_target(rpm)) : 0;
    // Cranking or catching: no boost yet.
    if (drive.torque) full_torque = drive.torque_na ? drive.torque_na(rpm) : drive.torque(rpm);
  }
  double combustion_torque = 0;
  if ((engine_running || catching) && rpm < drive.limit && !spark_cut) {
    const double limiter = engine_limit_fraction();
    // Dyno banks are net torque: recover indicated torque before scaling.
    // Overheating (#553): past 108 C the engine loses 3 % per degree (the
    // ECU retards the spark, the charge is hot), down to half.
    const double heat_loss =
        drive.cooling_model && coolant_ > 108 ? std::max(.5, 1 - .03 * (coolant_ - 108)) : 1.0;
    double torque = (full_torque + friction) * gas * limiter * heat_loss;
    // MWM 454A15: blend the limited dry output toward the wet bank; the
    // nitrous input is independent of the accelerator (unlike visual flames).
    if (drive.nitro > 0 && drive.nitro_torque)
      torque = std::lerp(torque, drive.nitro_torque(rpm) + friction,
                         std::clamp(drive.nitro, 0.0, 1.0) * limiter);
    combustion_torque = (torque + idle_torque * limiter) * (catching ? 1.0 : combustion);
  }
  // Coolant (#553). In: about the brake power at load (a petrol engine's
  // coolant takes about as much as its crank) plus 5 kW running, so an
  // idling engine warms up in about 12 minutes. Out: the radiator, by its
  // cooling times the airflow (the road speed over 100 km/h, or the
  // electric fan's 0.35 above 95 C) times the thermostat's
  // opening (82 to 92 C), and the block's own 30 W/K. Past 125 C the engine
  // stalls.
  if (drive.cooling_model && coolant_ > -100) {
    const bool burning = engine_running || catching;
    const double heat = burning ? .9 * std::max(0.0, combustion_torque * engine_omega) + 5000 : 0;
    double airflow = std::min(1.8, kph / 100);
    if (burning && coolant_ > 95) airflow = std::max(airflow, .35);
    const double thermostat = std::clamp((coolant_ - 82) / 10, 0.0, 1.0);
    const double over = coolant_ - drive.ambient;
    const double out = drive.radiator_cooling * 1000 * airflow * thermostat * over + 30 * over;
    coolant_ += (heat - out) * dt_ / (std::max(10.0, drive.heat_capacity) * 1000);
    if (engine_running && coolant_ > 125) {
      engine_running = false;
      overheated_ = true;
    }
  }
  previous_rpm_ = rpm;
  // The dyno supplies net WOT torque. Recover its indicated contribution
  // before scaling combustion, then apply the shared mechanical loss once.
  // The existing drag curve is incremental closed-throttle pumping, not a
  // second WOT friction loss. Fuel cut leaves mechanical friction active.
  // With the ignition off (#504) the pumping and compression losses stay
  // whatever the pedal: an open throttle no longer lets a dead engine spin
  // on with nothing but the small friction term to slow it.
  const double net = combustion_torque + (starting ? 4 * drive.starter * crank_limit : 0) -
                     friction - pumping * (drive.ignition ? 1 - gas : 1);
  engine_omega = std::max(0.0, engine_omega + net * dt_ / drive.inertia);

  double drive_impulse = 0;
  if (weights > 0 && ratio != 0 && shift_time_ == 0 &&
      (engine_running || !drive.auto_clutch)) {
    // The clutch and the driveline (#508). `transmission` is the driven
    // wheels' inertia seen at the shaft, `reflected` the same at the clutch.
    // The torque a holding clutch passes this step is solved implicitly:
    // with a driveline spring (stiffness k, damping c, wound up by phi at
    // the clutch) it is k phi + (k dt + c) times the end-of-step speed
    // difference; with no spring it is the impulse that evens the engine
    // and the wheels in one step, the old rigid exchange (0.999 of it).
    // The clutch then passes that torque up to its capacity and slips
    // beyond it.
    const double transmission = weights * weights / square_weights;
    const double reflected = transmission / (ratio * ratio);
    const double inverse_mass = 1 / drive.inertia + 1 / reflected;
    const double slip = engine_omega - shaft * ratio;
    const bool compliant = drive.driveline_stiffness > 0;
    const double stiffness = compliant ? drive.driveline_stiffness / (ratio * ratio) : 0;
    const double damping =
        compliant ? 2 * std::max(.01, drive.driveline_damping) *
                        std::sqrt(stiffness / inverse_mass)
                  : 0;
    const double windup = driveline_windup_ * ratio;
    constexpr double exchange_rate = .9990000128746033;
    const double gain = stiffness * dt_ + damping;
    const double locked =
        compliant ? (stiffness * windup + gain * slip) / (1 + gain * dt_ * inverse_mass)
                  : exchange_rate * slip / (dt_ * inverse_mass);
    // Capacity: the clutch's (Nm) times the pedal's bite, or without one
    // the pedal's share of the locked torque (the old grip).
    double capacity;
    if (drive.clutch_capacity > 0) {
      const double bite = std::clamp((drive.clutch - .15) / .7, 0.0, 1.0);
      capacity = drive.clutch_capacity * bite * bite * (3 - 2 * bite);
    } else {
      capacity = std::abs(locked) * std::clamp(drive.clutch, 0.0, 1.0);
    }
    const double stall_risk = std::clamp(
        (drive.idle * 1.5 -
         std::min(rpm, std::abs(shaft * ratio) * rpm_per_rad)) /
            std::max(1.0, drive.idle * .5),
        0.0, 1.0);
    if (drive.auto_clutch && locked > 0) {
      // The auto clutch never lets the wheels pull the engine below its
      // engagement rpm (raised for a launch in first or reverse).
      double engagement_rpm = drive.idle * .85;
      if (drive.automatic_shift && (gear == 1 || gear == 7) &&
          drive.brake < .05 && drive.handbrake < .05 && pedal > 0) {
        engagement_rpm = std::lerp(
            engagement_rpm, std::max(engagement_rpm, drive.limit * .4), pedal);
      }
      capacity = std::min(capacity, std::max(0.0, engine_omega - engagement_rpm / rpm_per_rad) *
                                        drive.inertia / dt_);
    }
    if (drive.auto_clutch && pedal <= .05) {
      const double low_speed = std::clamp((12 - kph) / 10, 0.0, 1.0);
      capacity *= 1 - stall_risk * low_speed;
    }
    capacity *= 1 - braking_clutch_;
    const double torque = std::clamp(locked, -capacity, capacity);
    clutch_slipping = std::abs(locked) > capacity + 1e-9;
    if (compliant) {
      if (!clutch_slipping) {
        // The spring follows the two sides' end-of-step speeds.
        driveline_windup_ = (windup + dt_ * (slip - torque * dt_ * inverse_mass)) / ratio;
      } else {
        // A slipping clutch passes its capacity: the spring carries that
        // torque and relaxes toward it through its damper.
        driveline_windup_ =
            (windup + dt_ * torque / damping) / (1 + dt_ * stiffness / damping) / ratio;
      }
    }
    engine_omega = std::max(0.0, engine_omega - torque * dt_ / drive.inertia);
    drive_impulse = torque * ratio * dt_;
    for (size_t i = 0; i < wheels.size(); ++i)
      if (wheels[i].enabled)
        state[i].spin +=
            drive_impulse * drive.wheels[i].weight / (weights * spin_inertia(wheels[i]));
  } else {
    // Clutch open or no gear: the driveline unwinds.
    clutch_slipping = false;
    driveline_windup_ *= std::exp(-dt_ / .02);
  }
  if ((robot_shift || blipping_) && engine_running && shift_time_ > 0) {
    // The engine is matched to the new gear's road speed over the shift:
    // the robot's clutch on every shift, a blip on a downshift. It settles
    // in a third of the shift's time (at most 70 ms) so the short dog and
    // sequential shifts are matched too.
    const double target =
        std::max(drive.idle, std::abs(road_shaft * ratio) * rpm_per_rad);
    const double settle = std::min(.07, gearbox_shift_time(drive.gearbox, upshifting_) / 3);
    engine_omega = std::lerp(engine_omega, target / rpm_per_rad,
                             -std::expm1(-dt_ / settle));
  }
  if (braking_clutch_ > 0 && engine_running && ratio != 0 && !robot_shift) {
    // While declutched for a hard stop the engine follows the road speed in
    // the gear (#448), as the shift blip does: the clutch takes up again
    // without a jolt when the brake is released at speed, and the engine
    // idles at rest instead of keeping the rpm of the last downshift.
    const double target = std::clamp(std::abs(road_shaft * ratio) * rpm_per_rad,
                                     drive.idle, drive.limit * .9);
    engine_omega = std::lerp(engine_omega, target / rpm_per_rad,
                             -std::expm1(-dt_ / .07) * braking_clutch_);
  }

  // Differentials (#506): the drive impulse above is split by the wheels'
  // drive weights, an open differential everywhere (and an open centre on
  // an AWD car). Each differential then moves part of the impulse from its
  // faster side to its slower one, up to its locking torque. The centre
  // works on the two axles' mean spins; each axle then on its two wheels.
  // "Power" is the engine driving the wheels in the gear's direction.
  if (weights > 0) {
    const bool power = drive_impulse * ratio > 0;
    const auto driven_axle = [&](size_t left) {
      const size_t right = left + 1;
      return right < wheels.size() && wheels[left].enabled && wheels[right].enabled &&
             drive.wheels[left].weight > 0 && drive.wheels[right].weight > 0;
    };
    const auto axle_weight = [&](size_t left) {
      return drive.wheels[left].weight + drive.wheels[left + 1].weight;
    };
    if (driven_axle(0) && driven_axle(2) &&
        drive.center_differential.type != Differential::Type::Open) {
      double inertia[2]{}, spin[2]{};
      for (size_t axle = 0; axle < 2; ++axle)
        for (size_t i = axle * 2; i < axle * 2 + 2; ++i) {
          const double it = spin_inertia(wheels[i]);
          inertia[axle] += it;
          spin[axle] += it * state[i].spin;
        }
      spin[0] /= inertia[0];
      spin[1] /= inertia[1];
      const double transfer = differential_transfer(
          drive.center_differential, spin[0] - spin[1],
          inertia[0] * inertia[1] / (inertia[0] + inertia[1]), drive_impulse, power, dt_);
      for (size_t i = 0; i < 4; ++i)
        state[i].spin += (i < 2 ? -transfer / inertia[0] : transfer / inertia[1]);
    }
    for (size_t left = 0; left < wheels.size(); left += 2) {
      if (!driven_axle(left))
        continue;
      const size_t right = left + 1;
      const double left_inertia = spin_inertia(wheels[left]),
                   right_inertia = spin_inertia(wheels[right]);
      const double transfer = differential_transfer(
          drive.axle_differential[left / 2], state[left].spin - state[right].spin,
          left_inertia * right_inertia / (left_inertia + right_inertia),
          drive_impulse * axle_weight(left) / weights, power, dt_);
      state[left].spin -= transfer / left_inertia;
      state[right].spin += transfer / right_inertia;
    }
  }

  const double next_rpm = engine_omega * rpm_per_rad;
  if (engine_running && next_rpm < std::max(250.0, drive.idle * .35))
    engine_running = false;
  else if (drive.ignition && !engine_running && !overheated_ &&
           next_rpm >= std::max(500.0, drive.idle * .65) &&
           (starting || (!drive.auto_clutch && gas > 0))) {
    engine_running = true;
    starter_remaining_ = 0;
  }

  // ABS: the hydraulic unit sets each caliper's pressure from the pedal's.
  abs_.update(dt_, service_brake_, drive.abs_strength, reference, std::max(0.0, -acceleration),
              wheel_speed, wheel_acceleration_, enabled, contact, 2);

  for (size_t i = 0; i < wheels.size(); ++i) {
    const auto &wheel = wheels[i];
    const auto &cfg = drive.wheels[i];
    auto &s = state[i];
    if (!wheel.enabled)
      continue;
    const double wheel_inertia = spin_inertia(wheel);
    const auto brake = [](double speed, double amount) {
      return std::copysign(std::max(0.0, std::abs(speed) - amount), speed);
    };
    const Vec3 heading = wheel_forward(body, cfg.steer, s);
    const Vec3 forward =
        (heading - s.normal * heading.dot(s.normal)).normalized();
    const Vec3 side = forward.cross(s.normal);
    // An axle winding up (#494) carries the patch with it.
    const Vec3 speed = body.point_velocity(s.patch) + body.orientation.rotate(s.wrap_velocity);
    const double road = speed.dot(forward), lateral = speed.dot(side);

    // Consume one brake-impulse budget, before traction sees the driven spin.
    // Any unused budget can hold a locked wheel against the tyre reaction
    // below; applying the full brake a second time would double its torque.
    // The friction brakes' work heats the rotor (#446); the bearing's does
    // not. `remaining_friction` is the friction brakes' part of the budget.
    double remaining_brake = 0, remaining_friction = 0, heat = 0;
    const auto apply_brake = [&](double amount, bool friction) {
      amount = std::max(0.0, amount);
      const double before = s.spin;
      s.spin = brake(s.spin, amount);
      const double unused = std::max(0.0, amount - std::abs(before - s.spin));
      remaining_brake += unused;
      if (friction) {
        remaining_friction += unused;
        heat += .5 * wheel_inertia * (before * before - s.spin * s.spin);
      }
    };
    apply_brake(500 * dt_ * cfg.bearing * drive.bearing_scale, false);
    const double torque_step = dt_ / wheel_inertia;
    // The caliper's pressure (ABS, or the ASR braking a spinning wheel) and
    // the pad friction at the rotor's temperature.
    double pressure = std::max(abs_.pressure(i), asr_.brake(i));
    // With ABS its electronic distribution replaces the valve (#446).
    if (i >= 2 && drive.abs_strength <= 0 && drive.rear_valve_knee > 0 &&
        pressure > drive.rear_valve_knee)
      pressure = drive.rear_valve_knee + (pressure - drive.rear_valve_knee) * drive.rear_valve_slope;
    s.brake_pressure = pressure;
    apply_brake(torque_step * pressure * cfg.brake * drive.brake_scale *
                    pad_friction_factor(cfg.hardware, s.brake_temperature) *
                    fluid_pressure_factor(cfg.hardware, s.fluid_temperature),
                true);
    // A puncture lets the air out: a blowout in a fraction of a second, a
    // pinch over a few; a sound tyre (new, or repaired) is full (#461).
    if (!cfg.puncture) s.deflation = 0;
    else
      s.deflation += (1 - s.deflation) * (1 - std::exp(-dt_ / (cfg.puncture == 2 ? .15 : 6.0)));
    TyrePressureEffect hot;
    const double radius = rolling_radius(wheel, s);
    const TireParameters tyre = effective_tyre(cfg, s, radius, &hot);
    s.tyre_pressure = hot.pressure * (1 - s.deflation);
    const double rolling_resistance =
        cfg.rolling_resistance * hot.rolling + .06 * std::clamp(s.deflation, 0.0, 1.0);
    double sliding_power = 0, rolling_power = 0;
    apply_brake(torque_step * drive.handbrake * cfg.handbrake * drive.handbrake_scale, true);

    if (!s.contact || s.force <= 0) {
      s.spin *= 1 - .25 * dt_ / wheel_inertia;
      s.slip_angle = s.slip_ratio = 0;
    } else {
      s.slip_speed = s.spin * radius - road;
      s.lateral_speed = lateral;
      // Relaxation length, integrated implicitly: the deflection follows
      // lateral / speed with a lag of relaxation / speed (12 ms at 90 km/h
      // for the 0.3 m of a tyre at its optimal pressure). The patched Tyre
      // script lengthens it as the pressure falls.
      const double reference = std::max(1.5, std::abs(road));
      // Both lengths grow with the load as the cornering stiffness does
      // (#498): a light wheel's tyre follows its slip sooner.
      const double load_factor = relaxation_load_factor(s.force, tyre);
      const double relaxation = std::clamp(tyre.relaxation_length * load_factor, .05, 2.0);
      s.slip_angle = (relaxation * s.slip_angle + lateral * dt_) /
                     (relaxation + reference * dt_);
      const double relaxed_lateral = s.slip_angle * reference;
      // Longitudinal relaxation (#498): the tread's fore-and-aft deflection
      // builds the same way, over the tyre's scripted longitudinal length
      // or kLongitudinalRelaxation of the lateral one, both following the
      // pressure, temperature and load. Faded out from 5 m/s down to walking
      // pace, where a lagged force would push a stopping car back and forth
      // (#426).
      const double longitudinal_length =
          tyre.longitudinal_relaxation > 0
              ? std::clamp(tyre.longitudinal_relaxation * load_factor, .02, 1.0)
              : kLongitudinalRelaxation * relaxation;
      const double longitudinal_relaxation =
          longitudinal_length * std::clamp((std::abs(road) - 1) / 4, 0.0, 1.0);
      s.slip_ratio = (longitudinal_relaxation * s.slip_ratio + s.slip_speed * dt_) /
                     (longitudinal_relaxation + reference * dt_);
      const double relaxed_slip = s.slip_ratio * reference;
      // Camber against the road (#418): the hub's down axis leaning along the
      // tyre's lateral axis; positive when the tyre's top leans to +side.
      const Vec3 hub_down = body.orientation.rotate(steered_hub(s, cfg.steer).rotate({0, -1, 0}));
      const double camber = std::asin(std::clamp(-hub_down.dot(side), -1.0, 1.0));
      TireForces force{};
      if (wheel.metal_contact) {
        // Hub/disc contact is sliding metal, never the removed tyre's curve.
        const double slip = std::hypot(s.slip_speed, lateral);
        const double factor = slip > 1e-9 ? .4 * s.surface.friction * s.force / slip : 0;
        force = {s.slip_speed * factor, -lateral * factor};
      } else {
        force = tire_forces(s.force, 1, road + relaxed_slip, road, relaxed_lateral,
                            tyre, camber, lateral, s.slip_speed);
      }

      // The patch across the tread (setCPatch, #748; exe 0x004564D6): the
      // lean of the road normal along the hub's x axis, against the tyre's
      // patch angle, slides it from the tread's centre to an edge, plus the
      // rim offset. The tyre's forces act there.
      Vec3 contact = s.patch;
      if (tyre.patch_angle > 0 && (tyre.patch_half_width > 0 || tyre.patch_offset != 0)) {
        const Vec3 axle = body.orientation.rotate(steered_hub(s, cfg.steer).rotate({1, 0, 0}));
        const double lean = std::clamp(s.normal.dot(axle) / std::sin(tyre.patch_angle), -1.0, 1.0);
        const Vec3 across = axle - s.normal * s.normal.dot(axle);
        if (across.length() > 1e-6)
          contact = s.patch + across.normalized() * (tyre.patch_offset - tyre.patch_half_width * lean);
      }
      const Vec3 arm = contact - body.position;
      const double inverse_mass =
          1 / body.mass +
          forward.dot(
              body.inverse_world_inertia(arm.cross(forward)).cross(arm));
      const double inverse_spin = radius * radius / wheel_inertia;
      const double limit =
          std::abs(s.slip_speed) / (dt_ * (inverse_mass + inverse_spin));
      const double unclamped = force.longitudinal;
      force.longitudinal = std::clamp(force.longitudinal, -limit, limit);
      force.aligning += force.offset * (force.longitudinal - unclamped);
      s.tire_force = force;
      // Tyre heat: the friction work of the sliding patch and the rubber's
      // hysteresis as it rolls (not the soft ground's drag, which works the
      // ground).
      sliding_power = std::abs(force.longitudinal * s.slip_speed) + std::abs(force.lateral * lateral);
      // On loose ground (grass, gravel, sand: a surface with rolling drag) the
      // slip shears the soil under a tread that barely slides on it, so the
      // rubber takes a small share of that work (#559: five minutes of
      // wheelspin on a lawn took a sport tyre's tread to 400 deg C and wore
      // it through).
      sliding_power /= 1 + 100 * std::max(0.0, double(s.surface.rolling));
      rolling_power = s.force * (rolling_resistance > 0 ? rolling_resistance : .01) *
                      std::abs(road);
      body.add_force(forward * force.longitudinal + side * force.lateral,
                     contact);
      // The aligning torque (#458) turns the wheel back towards its travel;
      // the steering holds it, so the body takes it about the patch normal.
      body.add_torque(s.normal * force.aligning);
      const double rolling_torque =
          s.spin == 0 ? 0
                      : std::copysign(
                            s.force * radius *
                                (rolling_resistance + s.surface.rolling),
                            s.spin);
      s.spin -=
          (force.longitudinal * radius + rolling_torque + s.spin * .15) *
          dt_ / wheel_inertia;
    }
    const double before_hold = s.spin;
    s.spin = brake(s.spin, remaining_brake);
    if (remaining_brake > 0)
      heat += .5 * wheel_inertia * (before_hold * before_hold - s.spin * s.spin) *
              remaining_friction / remaining_brake;
    s.brake_temperature =
        step_rotor_temperature(cfg.hardware, s.brake_temperature, heat, road, dt_);
    s.fluid_temperature =
        step_fluid_temperature(cfg.hardware, s.fluid_temperature, s.brake_temperature, dt_);
    // The tread wears with the sliding work, faster when hot (#461).
    const double worn = sliding_power * tyre_wear_weight(s.tyre_temperature.surface) * dt_;
    s.wear_work += worn;
    update_flat_spot(s, wheel, cfg, road, radius, worn);
    s.tyre_temperature = step_tyre_temperature(cfg.tyre_heat, s.tyre_temperature, sliding_power,
                                               rolling_power, s.brake_temperature, road, dt_);
    const double unspent = std::max(0.0, remaining_brake - std::abs(before_hold - s.spin));
    s.holding_impulse = unspent * wheel_inertia / std::max(.01, radius);
    s.rotation =
        std::remainder(s.rotation + s.spin * dt_, 6.283185307179586);
  }
}

// Anti-dive / anti-lift / anti-squat (#469). Longitudinal force moves F x
// h / L of load between the axles (h the CoM's height above the tyres, L the
// wheelbase): braking dives the front and lifts the rear, driving squats.
// anti_brake / anti_drive are the usual percentages: the share of the
// axle's load transfer its arms carry at the car's own split (the front
// axle's share of the brake torques; the drive on the driven axles, halved
// on four-wheel drive). That fixes each arm's side-view slope, A x h / L /
// split, and each wheel's arms push body and wheel apart (or together) by
// its own force times that slope, which the spring no longer takes. From
// the last step's force; braking is a force against the wheel's spin.
void VehicleDynamics::update_jacking() {
  double front_z = 0, rear_z = 0, ground = 0;
  int fronts = 0, rears = 0, touching = 0;
  for (size_t i = 0; i < wheels.size(); ++i) {
    if (!wheels[i].enabled) continue;
    (wheels[i].center.z < body.center.z ? front_z : rear_z) += wheels[i].center.z;
    ++(wheels[i].center.z < body.center.z ? fronts : rears);
    if (state[i].contact) {
      ground += state[i].patch.y;
      ++touching;
    }
  }
  const double base = fronts && rears ? rear_z / rears - front_z / fronts : 0;
  const double height = touching ? body.position.y - ground / touching : 0;
  bool front_driven = false, rear_driven = false;
  double front_brake = 0, rear_brake = 0;
  for (size_t i = 0; i < wheels.size() && i < drive.wheels.size(); ++i) {
    if (!wheels[i].enabled) continue;
    const bool is_front = wheels[i].center.z < body.center.z;
    if (drive.wheels[i].weight > 0) (is_front ? front_driven : rear_driven) = true;
    (is_front ? front_brake : rear_brake) += std::max(0.0, drive.wheels[i].brake);
  }
  const double drive_split = front_driven && rear_driven ? .5 : 1;
  // Without brake torques (a car with none set), the usual 70 / 30.
  const double front_split =
      front_brake + rear_brake > 0 ? std::clamp(front_brake / (front_brake + rear_brake), .3, .9)
                                   : .7;
  // Roll centre push per wheel, kept to combine a live axle's pair below.
  std::array<double, 4> rc_inboard{}, rc_slope{};
  std::array<bool, 4> rc_set{};
  std::array<int, 4> rc_partner{-1, -1, -1, -1};
  for (size_t i = 0; i < wheels.size(); ++i) {
    auto &s = state[i];
    s.jacking = 0;
    const auto &w = wheels[i];
    if (!w.enabled || !s.contact) continue;
    const bool is_front = w.center.z < body.center.z;
    if (base > .5 && height > 0) {
      const double force = s.tire_force.longitudinal;
      const bool braking = force * (s.spin != 0 ? s.spin : 1) < 0;
      const double share = braking ? w.anti_brake : w.anti_drive;
      const double split = braking ? (is_front ? front_split : 1 - front_split) : drive_split;
      s.jacking = (is_front ? -1 : 1) * std::clamp(share, 0.0, 1.5) / split * force * height / base;
    }
    // Roll centre (#490): the arms take the cornering force into the body
    // at the roll centre's height, not at the ground. Their slope from the
    // patch to it, height over half the track, turns the force into a push:
    // a force towards the car's middle (the outer wheel's) lifts the body,
    // one away from it (the inner wheel's) pulls it down, so that much of
    // the roll moment no longer goes through the springs.
    if (w.roll_center_height > 0) {
      double across = 0;
      int partners = 0;
      for (size_t j = 0; j < wheels.size(); ++j)
        if (j != i && wheels[j].enabled && (wheels[j].center.z < body.center.z) == is_front &&
            (wheels[j].center.x < 0) != (w.center.x < 0)) {
          across += wheels[j].center.x;
          ++partners;
          rc_partner[i] = static_cast<int>(j);
        }
      const double half_track = partners ? std::abs(w.center.x - across / partners) / 2
                                          : std::abs(w.center.x - body.center.x);
      if (half_track > .3) {
        const double toward_middle = w.center.x < 0 ? 1 : -1;
        const double inboard = s.tire_force.lateral * toward_middle;
        double slope = w.roll_center_height / half_track;
        // Migration (#496): the arms swing about a front-view instant centre
        // fixed in the body, on the static force line (patch to roll centre)
        // at -half_track / migration from the patch: inboard when the
        // centre drops in bump, outboard when it rises. The force line runs
        // from the patch as it is now to that point, so the centre moves
        // with the corner's travel and with the body's roll, and the two
        // wheels' centres part in a turn.
        if (w.roll_center_migration != 0 && w.static_length > 0) {
          const double reach =
              std::clamp(-half_track / w.roll_center_migration, -20.0, 20.0);
          const Vec3 rest_patch = wheel_pose(w, w.static_length).hub_origin - Vec3{0, w.radius, 0};
          const Vec3 centre = body_point(
              body, rest_patch + Vec3{toward_middle * reach, w.roll_center_height * reach / half_track, 0});
          const Vec3 across_body = body.orientation.rotate({toward_middle, 0, 0});
          const Vec3 inward = Vec3{across_body.x, 0, across_body.z}.normalized();
          const Vec3 line = centre - s.patch;
          const double run = line.dot(inward);
          if (std::abs(run) > .05) slope = line.y / run;
        }
        rc_inboard[i] = inboard;
        rc_slope[i] = std::clamp(slope, -.6 / half_track, .6 / half_track);
        rc_set[i] = true;
      }
    }
  }
  // An independent corner's arm pushes on its own (#490): the outer wheel's
  // larger force lifts the body more than the inner one pulls it down, the
  // jacking of a high roll centre. A live axle (#524) is one beam located
  // sideways by its Panhard rod or links: the roll centre moves load from
  // the inner wheel to the outer one with the same anti-roll moment, but no
  // net lift. Each of its wheels takes half the pair's push, in opposite
  // directions, on the pair's mean slope. Applied per wheel, it lifted the
  // MC GT's rear in a turn (about 1.3 kN at 1 g with its 0.36 m centre)
  // instead of letting the body roll.
  for (size_t i = 0; i < wheels.size(); ++i) {
    if (!rc_set[i]) continue;
    const int j = rc_partner[i];
    if (wheels[i].live_axle && j >= 0 && rc_set[j] && wheels[j].live_axle)
      state[i].jacking += .5 * (rc_slope[i] + rc_slope[j]) * .5 * (rc_inboard[i] - rc_inboard[j]);
    else
      state[i].jacking += rc_inboard[i] * rc_slope[i];
  }
  // Anti-roll bars (#564): the bar twists between an axle's two wheels and
  // pushes each end on its corner, so it acts like a spring in each corner's
  // suspension: the compressed side's body is pushed up and its wheel down
  // onto the tyre, the other side the reverse. Its force moves load from the
  // inner tyre to the outer one, the axle's share of the roll moment, as a
  // real bar does. It was a couple on the body alone (after SLRR_rev
  // 77b0fb6): the body rolled less but no tyre load changed, so a stiff
  // front bar never made a car understeer (the Duhen, 13.2 kN/m front and
  // 3.4 rear, was neutral and lifted its inner rear in every slalom).
  // From the last step's travel: the deflection is the right corner's
  // extension past its rest length minus the left's, the damping on its
  // rate; capped at half the car's weight. Both corners must touch, be
  // enabled and not rigid.
  for (size_t axle = 0; axle < anti_roll.size(); ++axle) {
    const auto coefficient = [](double value) { return std::isfinite(value) && value > 0 ? value : 0.0; };
    const double stiffness = coefficient(anti_roll[axle].stiffness);
    const double damping = coefficient(anti_roll[axle].damping);
    const size_t left = axle * 2, right = left + 1;
    if (!(stiffness > 0 || damping > 0) || right >= wheels.size()) continue;
    if (!wheels[left].enabled || !wheels[right].enabled || wheels[left].rigid_contact ||
        wheels[right].rigid_contact || !state[left].contact || !state[right].contact)
      continue;
    const double deflection = (state[right].length - wheels[right].rest) -
                              (state[left].length - wheels[left].rest);
    const double rate = state[right].speed - state[left].speed;
    const double limit = body.mass * (.5 * 9.81);
    if (!std::isfinite(deflection) || !std::isfinite(rate) || !(limit > 0)) continue;
    // Scaled before combining, so huge finite coefficients cannot overflow.
    const double scale = std::max(stiffness, damping);
    const double response = (stiffness / scale) * deflection + (damping / scale) * rate;
    if (response == 0) continue;
    const double force = std::abs(response) >= limit / scale ? std::copysign(limit, response)
                                                             : response * scale;
    state[left].jacking += force;
    state[right].jacking -= force;
  }
}

// Camber gain (#481) and bump steer (#484): each wheel's curves are centred on its static ride
// height, the spring length under its share of the car's weight. The
// shares follow the centre of mass between the axles and, on each axle,
// between its wheels.
void VehicleDynamics::update_static_references() {
  double front_z = 0, rear_z = 0;
  int fronts = 0, rears = 0;
  for (const auto &w : wheels) {
    if (!w.enabled) continue;
    (w.center.z < body.center.z ? front_z : rear_z) += w.center.z;
    ++(w.center.z < body.center.z ? fronts : rears);
  }
  if (!fronts || !rears) {
    for (auto &w : wheels) w.static_length = 0;
    return;
  }
  front_z /= fronts;
  rear_z /= rears;
  const double front_share = std::clamp((rear_z - body.center.z) / (rear_z - front_z), 0.0, 1.0);
  for (auto &w : wheels) {
    if (!w.enabled || !w.needs_static_length()) {
      w.static_length = 0;
      continue;
    }
    const bool is_front = w.center.z < body.center.z;
    // The wheels across this axle, for the side split.
    double across = 0;
    int partners = 0;
    for (const auto &o : wheels)
      if (&o != &w && o.enabled && (o.center.z < body.center.z) == is_front &&
          (o.center.x < 0) != (w.center.x < 0)) {
        across += o.center.x;
        ++partners;
      }
    double side_share = 1;
    if (partners) {
      across /= partners;
      side_share = std::abs(w.center.x - across) > 1e-3
                       ? std::clamp((across - body.center.x) / (across - w.center.x), 0.0, 1.0)
                       : .5;
    }
    // The springs carry the whole car: the wheels have no weight of their
    // own here (the body's mass includes them, see solve_linked).
    const double load = body.mass * 9.81 * (is_front ? front_share : 1 - front_share) * side_share;
    update_static_reference(w, std::max(0.0, load));
  }
}

// Compliance steer (#484): the bushings let the tyre's forces steer and
// move the wheel. A cornering force pushing the patch inboard and a braking force
// each toe it in by their compliance (a road front's negative values toe
// it out: understeer); driving reverses the braking part. From the last
// step's forces, settling over 30 ms so the toe does not chase the slip it
// changes.
void VehicleDynamics::update_compliance_steer() {
  const double settle = 1 - std::exp(-dt_ / .03);
  for (size_t i = 0; i < wheels.size(); ++i) {
    auto &s = state[i];
    const auto &w = wheels[i];
    double target = 0;
    Vec3 offset;
    if (w.enabled && s.contact) {
      const double left = w.center.x < 0 ? 1 : -1;
      const double inboard = s.tire_force.lateral * left;
      const double braking = -s.tire_force.longitudinal * (s.spin < 0 ? -1 : 1);
      const double toe_in = std::clamp(w.compliance_lateral * inboard + w.compliance_braking * braking,
                                       -.035, .035);
      // Toe-in turns a left wheel to the right: a negative steering angle.
      target = -toe_in * left;
      // The hub gives along the forces, on the steered wheel's own axes in
      // the body's frame (its heading, and the side the lateral force acts
      // along), at most 15 mm each way.
      const double steer = i < drive.wheels.size() ? drive.wheels[i].steer : 0;
      const Vec3 heading = steered_hub(s, steer).rotate({0, 0, -1});
      const Vec3 ahead = Vec3{heading.x, 0, heading.z}.normalized();
      const Vec3 across{-ahead.z, 0, ahead.x};
      offset = across * std::clamp(w.bushing_lateral * s.tire_force.lateral, -.015, .015) +
               ahead * std::clamp(w.bushing_longitudinal * s.tire_force.longitudinal, -.015, .015);
    }
    s.compliance_steer += (target - s.compliance_steer) * settle;
    s.compliance_offset += (offset - s.compliance_offset) * settle;
    // Axle wrap (#494): a live axle winds up fore and aft on its leaf springs
    // or links under the tyre's longitudinal force, a lightly damped mode of
    // the beam's end (half its parts, a quarter of the beam) on the wrap
    // rate, integrated implicitly. Its velocity moves the patch, so it feeds
    // back into the slip: a launch at the grip's peak can hop.
    if (w.enabled && w.live_axle && w.axle_wrap_rate > 0) {
      const double steer = i < drive.wheels.size() ? drive.wheels[i].steer : 0;
      const Vec3 heading = steered_hub(s, steer).rotate({0, 0, -1});
      const Vec3 ahead = Vec3{heading.x, 0, heading.z}.normalized();
      const double mass = std::max(5.0, .5 * w.unsprung + w.axle_mass / 4);
      const double k = w.axle_wrap_rate;
      const double c = 2 * std::clamp(w.axle_wrap_damping, .02, 1.0) * std::sqrt(k * mass);
      const double force = s.contact ? s.tire_force.longitudinal : 0;
      double x = s.wrap, v = s.wrap_rate;
      v = (v + dt_ * (force - k * x) / mass) / (1 + dt_ * c / mass + dt_ * dt_ * k / mass);
      x = std::clamp(x + dt_ * v, -.04, .04);
      s.wrap = x;
      s.wrap_rate = v;
      s.wrap_offset = ahead * x;
      s.wrap_velocity = ahead * v;
    } else {
      s.wrap = s.wrap_rate = 0;
      s.wrap_offset = s.wrap_velocity = {};
    }
  }
}

// Live axle (#490): both wheels sit square to the beam joining their hubs.
// The beam tilts against the body by atan(length difference / track): the
// wheel on the longer (drooping) spring is lower, so both lean towards its
// side, positive camber on it and negative on the other. In roll the beam
// stays near the road's slope, so the wheels stay near upright on the road.
// The beam also yaws by roll_steer times that tilt, towards the turn for a
// rear axle (roll understeer), away from it for a front one. From the last
// step's lengths.
void VehicleDynamics::update_live_axles() {
  for (size_t i = 0; i < wheels.size(); ++i) {
    auto &s = state[i];
    s.axle_camber = s.axle_steer = s.axle_coupling = 0;
    s.axle_shift = {};
    const auto &w = wheels[i];
    if (!w.enabled || !w.live_axle) continue;
    const bool is_front = w.center.z < body.center.z;
    for (size_t j = 0; j < wheels.size(); ++j) {
      const auto &o = wheels[j];
      if (j == i || !o.enabled || !o.live_axle || (o.center.z < body.center.z) != is_front ||
          (o.center.x < 0) == (w.center.x < 0))
        continue;
      const bool left = w.center.x < 0;
      const double track = std::abs(w.center.x - o.center.x);
      if (!(track > .5)) break;
      const double left_length = left ? s.length : state[j].length;
      const double right_length = left ? state[j].length : s.length;
      const double tilt = std::atan2(left_length - right_length, track);
      s.axle_camber = left ? tilt : -tilt;
      s.axle_steer = std::clamp(w.roll_steer, -1.0, 1.0) * tilt * (is_front ? -1 : 1);
      // The beam's shared mass (#494), from the other end's last motion.
      s.axle_coupling = -w.axle_mass / 6 * state[j].travel_acceleration;
      // Panhard rod (#496): level at the static height, the rod's axle end
      // swings on its arc as the body moves over the axle, pulling the axle
      // towards the rod's body end by bump^2 / (2 L), the same for both ends.
      if (w.panhard_length > .2 && w.static_length > 0 && o.static_length > 0) {
        const double bump = .5 * ((w.static_length - s.length) + (o.static_length - state[j].length));
        const double shift = std::min(bump * bump / (2 * w.panhard_length), .02);
        s.axle_shift = {(w.panhard_side < 0 ? -1.0 : 1.0) * shift, 0, 0};
      }
      break;
    }
  }
}

void VehicleDynamics::step(const Terrain &terrain) {
  apply_aero();
  apply_water();
  update_jacking();
  update_static_references();
  update_compliance_steer();
  update_live_axles();
  double ceiling = body.position.y;
  for (Vec3 p : body.corners())
    ceiling = std::max(ceiling, p.y);
  std::array<RestContact, 12> rest_contacts{};
  size_t rest_count = 0;
  std::array<FixedSupport, 12> fixed_contacts{};
  size_t fixed_count = 0;
  for (size_t i = 0; i < std::min(body_support_count, body_supports.size()); ++i) {
    const Vec3 point = body_point(body, body_supports[i]);
    GroundHit hit;
    if (!terrain(point.x, point.z, ceiling, hit) || hit.normal.normalized().y <= .05) continue;
    const Vec3 normal = face_normal(hit.normal);
    const double depth = (hit.height - point.y) * normal.y;
    if (depth < 0) continue;
    const Vec3 surface = point + normal * depth;
    fixed_contacts[fixed_count++] = fixed_support(body, surface, normal, depth, true, dt_);
  }
  // Exhausts and sumps scrape (#467): a compliant contact that pushes up
  // and drags, never a support the car rests on.
  for (size_t i = 0; i < std::min(scrape_count, scrape_points.size()); ++i) {
    const Vec3 point = body_point(body, scrape_points[i] + Vec3{0, scrape_lift[i], 0});
    GroundHit hit;
    if (!terrain(point.x, point.z, ceiling, hit) || hit.normal.normalized().y <= .05) continue;
    const Vec3 normal = face_normal(hit.normal);
    const double depth = (hit.height - point.y) * normal.y;
    if (depth <= 0) continue;
    const Vec3 velocity = body.point_velocity(point);
    const double closing = -velocity.dot(normal);
    const double push = std::clamp(kHangerRate * std::min(depth, kHangerGive) +
                                       kScrapeRate * std::max(0.0, depth - kHangerGive) +
                                       kScrapeDamping * closing,
                                   0.0, body.mass * 9.81 * 3);
    const Vec3 slide = velocity - normal * velocity.dot(normal);
    const double speed = slide.length();
    // Full drag above 0.5 m/s, fading to none at rest so a parked car is not
    // pushed around.
    const Vec3 drag = speed > 1e-6 ? slide * (-kScrapeFriction * push * std::min(1.0, speed / .5) / speed)
                                   : Vec3{};
    body.add_force(normal * push + drag, point);
  }
  for (size_t i = 0; i < wheels.size(); ++i) {
    const auto &w = wheels[i];
    auto &s = state[i];
    s.contact = false;
    s.force = 0;
    s.slip_speed = s.lateral_speed = 0;
    s.holding_impulse = 0;
    s.tire_force = {};
    if (!s.seeded)
      s.length = w.maximum;
    if (!w.enabled)
      continue;
    if (w.rigid_contact) {
      s.length = w.minimum;
      s.speed = 0;
      s.seeded = true;
      const auto pose = state_pose(w, s, s.length, drive.wheels[i].steer);
      const Vec3 hub = body_point(body, pose.hub_origin);
      GroundHit hit;
      if (terrain(hub.x, hub.z, ceiling, hit)) {
        s.normal = hit.normal.normalized();
        s.patch = hub - s.normal * w.radius;
        const double depth = w.radius -
            (hub - Vec3{hub.x, hit.height, hub.z}).dot(s.normal);
        s.contact = depth >= 0;
        if (s.contact) s.patch += s.normal * depth;
        const double speed = body.point_velocity(s.patch).dot(s.normal);
        // The damper's secant coefficient at this speed (#502), for the
        // joint solve's linear damping.
        const double damper = std::abs(speed) > 1e-6 ? -damper_force(w, speed) / speed
                                                     : damper_line(w, speed).slope;
        s.hub_rotation = pose.hub_rotation;
        s.steer_axis = pose.steer_axis;
        if (s.contact)
          fixed_contacts[fixed_count++] = fixed_support(body, s.patch, s.normal,
              depth, w.metal_contact, dt_, static_cast<int>(i), damper);
      }
      continue;
    }
    if (w.linked()) {
      s.tyre_rate = tyre_vertical_rate(drive.wheels[i], s);
      solve_linked(body, w, s, terrain, ceiling, dt_, drive.wheels[i].steer);
      continue;
    }
    s.length = w.maximum;
    s.speed = 0;
    Vec3 down = body.orientation.rotate(w.down.normalized());
    Vec3 hard =
        body.position +
        body.orientation.rotate(
            w.center + w.bend_offset - w.down.normalized() * w.anchor_length() - body.center);
    GroundHit hit;
    if (down.y >= -.05 ||
        !terrain(hard.x, hard.z, std::max(ceiling, hard.y), hit))
      continue;
    const double length = (hard.y - hit.height - w.radius) / -down.y;
    s.length = std::clamp(length, w.minimum, w.maximum);
    s.hub_rotation = w.hub_alignment;
    s.steer_axis = {0, 1, 0};
    s.contact = length < w.maximum;
    if (!s.contact)
      continue;
    s.normal = hit.normal.normalized();
    s.surface = hit.surface;
    // The damper's rate, kept as the travel rate an anti-roll bar's damping
    // reads (#770): the hard point moving off the ground extends the corner.
    const double rate = body.point_velocity(hard).dot(s.normal);
    s.speed = rate;
    double force = suspension_force(length, rate, w);
    force += std::max(0.0, w.minimum - length) * w.spring * 8 + s.jacking;
    s.force = std::clamp(force, 0.0, body.mass * 9.81 * 3);
    body.add_force(s.normal * s.force, hard);

    const Vec3 point =
        body_point(body, state_pose(w, s, s.length, drive.wheels[i].steer).hub_origin) -
        s.normal * w.radius;
    s.patch = point;
  }

  solve_fixed_support(body, fixed_contacts, fixed_count, dt_);
  for (size_t i = 0; i < fixed_count; ++i) {
    const auto& c = fixed_contacts[i];
    const double force = c.impulse / dt_;
    body.add_force(c.normal * force, c.point);
    if (c.wheel >= 0) state[static_cast<size_t>(c.wheel)].force = force;
    else if (force > 0)
      rest_contacts[rest_count++] = {c.point, c.normal, {}, .4 * c.impulse, .4 * c.impulse, {}};
  }

  if (drive.torque && drive.inertia > 0)
    step_drive();
  if (drive.native_traffic) {
    for (size_t i = 0; i < wheels.size(); ++i) {
      auto &s = state[i];
      if (!wheels[i].enabled || !s.contact)
        continue;
      auto forward = wheel_forward(body, drive.wheels[i].steer, s);
      forward = (forward - s.normal * forward.dot(s.normal)).normalized();
      auto side = forward.cross(s.normal).normalized(),
           velocity = body.point_velocity(s.patch);
      double speed = velocity.dot(forward),
             sign = speed > 0 ? 1 : speed < 0 ? -1 : 0;
      double braking =
          sign * std::min(drive.brake * 8, std::abs(speed) / dt_);
      double hold = drive.brake > .5 ? 9.81 * forward.y : 0;
      double longitudinal =
          (drive.throttle * 5 - braking - speed * .05 + hold) * body.mass / 4;
      double lateral = -velocity.dot(side) * body.mass / 4 * 8;
      auto force = forward * longitudinal + side * lateral;
      double limit = s.force * .9;
      if (force.length() > limit)
        force = force.normalized() * limit;
      body.add_force(force, s.patch);
      s.rotation += speed / rolling_radius(wheels[i], s) * dt_;
      s.spin = speed / rolling_radius(wheels[i], s);
    }
  }
  const bool parked = !drive.torque && !drive.native_traffic && !drive.free_rolling;
  for (size_t i = 0; i < wheels.size(); ++i) {
    const auto& s = state[i];
    const auto& cfg = drive.wheels[i];
    if (!wheels[i].enabled || !s.contact || !(s.force > 0)) continue;
    const bool braked = (drive.brake > .05 && cfg.brake > 0) ||
                        (drive.handbrake > .05 && cfg.handbrake > 0) ||
                        (drive.native_traffic && drive.brake > .5);
    const Vec3 v = body.point_velocity(s.patch);
    const double speed = (v - s.normal * v.dot(s.normal)).length();
    if (!parked && !(braked && speed < .05 && std::abs(s.spin * rolling_radius(wheels[i], s)) < .05))
      continue;
    const double mu = (wheels[i].metal_contact ? .4 : .8) * s.surface.friction;
    TireForces caps{mu * s.force, mu * s.force};
    if (!wheels[i].metal_contact && !drive.native_traffic) {
      const double tilt =
          body.orientation.rotate(steered_hub(s, cfg.steer).rotate({0, -1, 0})).dot(s.normal);
      const double camber = std::acos(std::clamp(std::abs(tilt), 0.0, 1.0));
      const TireParameters tyre = effective_tyre(cfg, s, rolling_radius(wheels[i], s));
      const auto peaks = tire_friction_limits(s.force, 1, tyre, camber);
      caps.longitudinal = std::min(caps.longitudinal, peaks.longitudinal);
      caps.lateral = std::min(caps.lateral, peaks.lateral);
    }
    const double used = std::hypot(
        caps.longitudinal > 0 ? s.tire_force.longitudinal / caps.longitudinal : 0,
        caps.lateral > 0 ? s.tire_force.lateral / caps.lateral : 0);
    const bool no_capacity = (caps.longitudinal <= 0 && s.tire_force.longitudinal != 0) ||
                             (caps.lateral <= 0 && s.tire_force.lateral != 0);
    const double remaining = no_capacity ? 0 : std::max(0.0, 1 - used);
    double limit_x = caps.longitudinal * remaining * dt_;
    const double limit_y = caps.lateral * remaining * dt_;
    if (!parked && !drive.native_traffic) limit_x = std::min(limit_x, s.holding_impulse);
    Vec3 heading = wheel_forward(body, cfg.steer, s);
    heading = (heading - s.normal * heading.dot(s.normal)).normalized();
    Vec3 surface = s.patch;
    GroundHit hit;
    if (terrain(surface.x, surface.z, ceiling, hit))
      surface += s.normal * ((hit.height - surface.y) * s.normal.y);
    rest_contacts[rest_count++] = {surface, s.normal, heading, limit_x, limit_y, {}};
  }
  body.integrate_forces(dt_);
  solve_rest_contacts(body, rest_contacts, rest_count);
  body.integrate_pose(dt_);
  for (int iteration = 0; iteration < 4; ++iteration) {
    double depth = 0;
    Vec3 correction;
    auto solve = [&](Vec3 point, double restitution, bool chassis = false,
                     bool tyre = false, double allowance = 0) {
      GroundHit ground;
      if (!terrain(point.x, point.z, ceiling, ground))
        return false;
      double overlap = ground.height - point.y - allowance;
      if (overlap <= 0)
        return false;
      ground.normal = face_normal(ground.normal);
      if (chassis && iteration == 0) {
        const double speed = -body.point_velocity(point).dot(ground.normal);
        if (speed > ground_impact.speed)
          ground_impact = {point, ground.normal, speed};
      }
      // The original's body contact (#452): the lower of the body's 0.6 and
      // the ground's friction, and the mean of the body's bounce (0.2) and
      // the ground's collcoeff, here scaling the host restitution. It stops
      // at 0.5: Dead_Island's sand says 15, which would throw a car.
      const double friction =
          tyre && drive.torque && drive.inertia > 0 ? 0
                                                    : std::min(.6, double(ground.surface.friction));
      const double bounce = (.2 + std::max(0.0, double(ground.surface.bounce))) * .5;
      body.contact(point, ground.normal, std::min(.5, restitution * bounce / .2), friction);
      if (overlap > depth) {
        depth = overlap;
        correction = ground.normal.normalized();
      }
      return true;
    };
    // An AABB corner is not necessarily material on the underside of a car.
    // Prefer installed-mesh low points; keep the old box fallback for callers
    // without them, and for the roof/side after a rollover.
    if (!body_support_count || body.orientation.rotate({0, 1, 0}).y < .5) {
      if (hull_count)
        for (size_t i = 0; i < std::min(hull_count, hull_points.size()); ++i)
          solve(body_point(body, hull_points[i]), .12, true);
      else
        for (Vec3 point : body.corners()) solve(point, .12, true);
    }
    for (size_t i = 0; i < std::min(body_support_count, body_supports.size()); ++i)
      solve(body_point(body, body_supports[i]), 0, true, false, .03);
    for (size_t i = 0; i < wheels.size(); ++i) {
      const auto &wheel = wheels[i];
      if (!wheel.enabled)
        continue;
      const bool linked = wheel.linked() && !wheel.rigid_contact;
      if (linked && state[i].length > wheel.minimum + .002)
        continue;
      const auto down = wheel.down.normalized();
      if (!wheel.rigid_contact && body.orientation.rotate(down).y >= -.05)
        continue;
      const auto local = wheel_pose(wheel, wheel.minimum).hub_origin;
      const auto point = body.position +
                         body.orientation.rotate(local - body.center) -
                         Vec3{0, wheel.radius, 0};
      // Fixed-travel corners carry a same-step compliant load above. This
      // is only a deep-penetration safety stop, not the normal support path.
      // A linked wheel at its bump stop squashes its tyre first (solve_linked).
      if (solve(point, 0, false, true, wheel.rigid_contact ? .03 : linked ? kTyreDeflection : 0) &&
          wheel.rigid_contact)
        state[i].contact = true;
    }
    if (depth > .001)
      body.position += correction * ((depth - .001) * .6);
    else
      break;
  }
  sync_wheels();
}

void VehicleDynamics::sync_wheels() {
  for (size_t i = 0; i < wheels.size(); ++i) {
    const auto &w = wheels[i];
    auto &s = state[i];
    const auto pose = state_pose(w, s, s.length, drive.wheels[i].steer);
    s.hub = pose.hub_origin;
    s.hub_rotation = pose.hub_rotation;
    s.steer_axis = pose.steer_axis;
    s.center = body_point(body, s.hub);
  }
}

void VehicleDynamics::set_frequency(unsigned hz) {
  if (hz < 60 || hz > 4000)
    throw std::invalid_argument("solver rate must be 60-4000 Hz");
  frequency = hz;
  timestep = 1.0 / hz;
}

unsigned VehicleDynamics::steps_in_host_tick(uint64_t tick) {
  return static_cast<unsigned>((tick + 1) * frequency / update_frequency -
                               tick * frequency / update_frequency);
}

unsigned VehicleDynamics::advance(double seconds, const Terrain &terrain, bool merge) {
  if (!std::isfinite(seconds) || seconds < 0)
    throw std::invalid_argument("invalid elapsed physics time");
  ground_impact = {};
  accumulator_ += seconds;
  dt_ = timestep;
  if (merge) {
    // One step over every owed solver step (#380 multi-rate traffic).
    const unsigned owed = static_cast<unsigned>(
        std::min(64.0, std::floor((accumulator_ + timestep * 1e-10) / timestep)));
    if (!owed) return 0;
    dt_ = owed * timestep;
    step(terrain);
    dt_ = timestep;
    accumulator_ = std::max(0.0, accumulator_ - owed * timestep);
    ticks += owed;
    return owed;
  }
  unsigned count = 0;
  const unsigned max_steps =
      (frequency + update_frequency - 1) / update_frequency;
  while (accumulator_ + timestep * 1e-10 >= timestep && count < max_steps) {
    step(terrain);
    accumulator_ = std::max(0.0, accumulator_ - timestep);
    ++ticks;
    ++count;
  }
  return count;
}

void VehicleDynamics::reset_clock() {
  accumulator_ = 0;
  ticks = 0;
}

void VehicleDynamics::reset_drive() {
  engine_omega = previous_rpm_ = shift_time_ = 0;
  starter_remaining_ = service_brake_ = crank_timer_ = driveline_windup_ = 0;
  clutch_slipping = false;
  gear = previous_shift_ = pending_shift_ = 0;
  pending_time_ = 0;
  upshifting_ = blipping_ = cutting_ = previous_reverse_ = ignition_cutting = false;
  boost_ = boost_full_ = 0;
  abs_.reset();
  asr_.reset();
  sensors_seeded_ = false;
  accelerator_down_ = engine_running = forced_reverse_ = starter_turning = false;
}

void VehicleDynamics::release_wheels() {
  for (auto &wheel : state)
    wheel = {};
}

uint64_t VehicleDynamics::backlog() const {
  return static_cast<uint64_t>((accumulator_ + timestep * 1e-10) / timestep);
}

} // namespace slrr::physics