#pragma once

#include "slrr/suspension_geometry.hpp"

#include <algorithm>
#include <cmath>

namespace slrr::drawn_motion {

// Only the arguments to state_pose and the wheel's rotation cross the tick
// boundary. The tyre and contact state belongs to the solver.
struct Wheel {
  double length = 0, steer = 0, correction = 0, camber = 0, rotation = 0, turn = 0;
  physics::Vec3 offset;

  void start(const physics::WheelState& state, double angle) {
    length = state.length;
    steer = angle;
    correction = physics::steer_total(state, 0);
    camber = state.axle_camber;
    rotation = state.rotation;
    turn = 0;
    offset = state.compliance_offset + state.wrap_offset + state.axle_shift;
  }

  void step(const physics::WheelState& state, double dt) {
    // The solver wraps each rotation at pi. Resolve the number of turns at
    // substep rate so even a wheel turning >180 degrees per frame rolls in
    // the right direction. spin is in radians per second.
    constexpr double revolution = 6.283185307179586;
    const double expected = turn + state.spin * dt;
    const double delta = state.rotation - rotation;
    turn = delta + revolution * std::round((expected - delta) / revolution);
  }

  double sample(const physics::WheelState& current, double angle, double alpha,
                physics::WheelState& drawn) const {
    drawn.length = std::lerp(length, current.length, alpha);
    drawn.axle_camber = std::lerp(camber, current.axle_camber, alpha);
    const auto target = current.compliance_offset + current.wrap_offset + current.axle_shift;
    drawn.compliance_offset = offset + (target - offset) * alpha;
    drawn.compliance_steer = std::lerp(correction, physics::steer_total(current, 0), alpha);
    drawn.rotation = rotation + turn * alpha;
    return std::lerp(steer, angle, alpha);
  }
};

// Walker jobs span the time accumulated while the previous job ran. Blend
// a late result over its own interval from the last visible point and turn
// through the short arc. A fresh spawn starts at its actual position.
struct Walker {
  struct Point { float x, y, z, yaw; };
  Point shown{}, from{};
  float duration = 0, elapsed = 0;

  void retarget(float seconds) {
    from = shown;
    duration = seconds;
    elapsed = 0;
  }
  Point advance(Point to, float dt, bool spawn) {
    if (spawn) duration = 0;
    elapsed += std::max(0.f, dt);
    if (elapsed >= duration) return shown = to;
    const float alpha = elapsed / duration;
    return shown = {std::lerp(from.x, to.x, alpha), std::lerp(from.y, to.y, alpha),
                    std::lerp(from.z, to.z, alpha),
                    from.yaw + std::remainder(to.yaw - from.yaw, 6.28318530718f) * alpha};
  }
};

}  // namespace slrr::drawn_motion
