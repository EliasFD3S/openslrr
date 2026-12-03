#include "slrr/steering_feedback.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace slrr::physics {
namespace {
constexpr double kProbeSpeed = 20;  // m/s; the curve is in slip, not speed
constexpr double kMaxProbe = .6;    // tan(slip angle), about 31 degrees
constexpr int kProbes = 120;

TireForces probe(double load, double tan_alpha, const TireParameters& tyre) {
  return tire_forces(load, 1, kProbeSpeed, kProbeSpeed, kProbeSpeed * tan_alpha, tyre);
}
double lateral_force(double load, double tan_alpha, const TireParameters& tyre) {
  return std::abs(probe(load, tan_alpha, tyre).lateral);
}
// TireParameters holds doubles only.
bool same_tyre(const TireParameters& a, const TireParameters& b) {
  return std::memcmp(&a, &b, sizeof(TireParameters)) == 0;
}
bool near(double value, double cached, double tolerance) {
  return cached > 0 && std::abs(value - cached) <= tolerance * cached;
}
}  // namespace

double SteeringFeedback::cached_peak(size_t wheel, double load, const TireParameters& tyre) {
  auto& cache = peaks_[wheel];
  if (!near(load, cache.load, .02) || !same_tyre(tyre, cache.tyre)) {
    cache.load = load;
    cache.tyre = tyre;
    cache.angle = peak_slip_angle(load, tyre);
  }
  return cache.angle;
}

double SteeringFeedback::peak_slip_angle(double load, const TireParameters& tyre) {
  if (!(load > 0)) return .14;
  double best = 0, best_tan = .14;
  for (int i = 1; i <= kProbes; ++i) {
    const double t = kMaxProbe * i / kProbes;
    const double f = lateral_force(load, t, tyre);
    if (f > best) {
      best = f;
      best_tan = t;
    }
  }
  return std::atan(best_tan);
}

double SteeringFeedback::moment(double load, double tan_alpha, const TireParameters& tyre,
                                double caster_trail) {
  const auto f = probe(load, tan_alpha, tyre);
  return f.aligning + caster_trail * f.lateral;
}

SteeringFeedbackOutput SteeringFeedback::update(const std::array<SteeringFeedbackWheel, 2>& front,
                                                double speed, double dt, double jolt) {
  SteeringFeedbackOutput out;
  speed = std::abs(speed);
  out.damper = static_cast<float>(.1 + .5 * std::exp(-speed / 4));
  const double fade = std::clamp(speed / kFadeSpeed, 0.0, 1.0);
  double steering = 0, jacking = 0, load = 0, excess = 0, caster = 0;
  int touching = 0;
  const TireParameters* tyre = nullptr;
  for (size_t wheel = 0; wheel < front.size(); ++wheel) {
    const auto& w = front[wheel];
    if (!w.contact || !(w.load > 0)) continue;
    const double peak = cached_peak(wheel, w.load, w.tyre);
    const double alpha = std::atan(std::abs(w.slip_angle));
    const double trail = std::isfinite(w.caster_trail) ? w.caster_trail : kDefaultCasterTrail;
    steering += w.aligning + trail * w.lateral;
    if (std::isfinite(w.jacking)) jacking += w.jacking;
    excess = std::max(excess, alpha / peak - 1);
    load += w.load;
    caster += trail;
    ++touching;
    tyre = &w.tyre;
  }
  double target = 0;
  if (touching) {
    const double per_wheel = load / touching;
    // The resting front load, not this instant's: a bump or a brake dive
    // must change the torque, not its scale.
    if (reference_load_ <= 0) reference_load_ = per_wheel;
    else reference_load_ += (per_wheel - reference_load_) * (1 - std::exp(-dt / 3.0));
    // Positive slip turns the wheel right (a negative moment).
    const double trail = caster / touching;
    if (!near(reference_load_, full_load_, .01) || !same_tyre(*tyre, full_tyre_) ||
        std::abs(trail - full_caster_) > 1e-4) {
      full_load_ = reference_load_;
      full_tyre_ = *tyre;
      full_caster_ = trail;
      full_ = 0;
      for (int i = 1; i <= kProbes; ++i)
        full_ = std::max(full_, -moment(reference_load_, kMaxProbe * i / kProbes, *tyre, trail));
    }
    const double full = full_;
    // The weight's centring needs the tyre to roll: a parked tyre's scrub
    // holds the wheel where it is.
    const double rolling = std::clamp(speed / kJackingSpeed, 0.0, 1.0);
    if (full > 0)
      target = std::clamp((steering * fade + jacking * rolling) / (2 * full), -1.0, 1.0);
  }
  // A light low-pass: the solver's relaxation already smooths the slip.
  const float alpha = static_cast<float>(1 - std::exp(-dt / .02));
  torque_ += (static_cast<float>(target) - torque_) * alpha;
  out.torque = torque_;

  // Detail. Index 0 is the left wheel (the solver's side axis points right).
  // A bump under the left wheel shortens its suspension and drags that
  // wheel back: the steering turns left (positive), and the other way round.
  const double moving = std::clamp(speed / 5, 0.0, 1.0);
  // The rates are filtered and a dead band drops the solver's step-to-step
  // chatter: unfiltered, the kick changed every frame and the wheel rattled.
  const double apart = front[0].contact && front[1].contact
                           ? front[1].suspension_speed - front[0].suspension_speed
                           : 0;
  bump_ += (apart - bump_) * (1 - std::exp(-dt / kBumpFilter));
  const double past = std::max(0.0, std::abs(bump_) - kBumpDeadband);
  out.detail = static_cast<float>(
      std::copysign(std::min(kBumpGain * past, kBumpLimit), bump_) * moving);

  // An impact knocks the wheel once and dies out in about 0.15 s. No ring:
  // a geared wheel plays an oscillation as a rattle.
  if (std::abs(jolt) > std::abs(jolt_) * std::exp(-jolt_time_ / kImpactDecay)) {
    jolt_ = std::clamp(jolt, -kImpactLimit, kImpactLimit);
    jolt_time_ = 0;
  } else {
    jolt_time_ += dt;
  }
  out.impact = static_cast<float>(jolt_ * std::exp(-jolt_time_ / kImpactDecay));

  // Vibration: only the front tyres scrubbing past their peak, low and light.
  out.vibration = static_cast<float>(std::clamp(excess * .25, 0.0, .15) * fade);
  out.vibration_hz = static_cast<float>(18 + 8 * std::min(excess, 1.0));
  return out;
}

}  // namespace slrr::physics
