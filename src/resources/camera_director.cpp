#include "slrr/game_path.hpp"
#include "slrr/camera_director.hpp"

#include "slrr/camera_config.hpp"
#include "slrr/gameref.hpp"
#include "slrr/host_game_options.hpp"
#include "slrr/host_input.hpp"
#include "slrr/part_runtime.hpp"
#include "slrr/scene_instances.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>
#include <unordered_map>

namespace slrr {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kDeg = kPi / 180.f;

struct V3 {
  float x = 0, y = 0, z = 0;
  V3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
  V3 operator-(V3 o) const { return {x - o.x, y - o.y, z - o.z}; }
  V3 operator*(float s) const { return {x * s, y * s, z * s}; }
  float dot(V3 o) const { return x * o.x + y * o.y + z * o.z; }
  V3 cross(V3 o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
  float length() const { return std::sqrt(dot(*this)); }
  V3 normalized() const {
    const float l = length();
    return l > 1e-6f ? *this * (1.f / l) : V3{0, 0, -1};
  }
};
V3 lerp(V3 a, V3 b, float t) { return a + (b - a) * t; }
V3 from(const float* p) { return {p[0], p[1], p[2]}; }
V3 from(const std::array<float, 3>& p) { return {p[0], p[1], p[2]}; }
float wrap(float a) { return std::remainder(a, 2.f * kPi); }

// A rigid frame: three axes and an origin, as the column-major matrices
// part_camera_pose returns (x right, y up, z back).
struct Frame {
  V3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, o;
  static Frame of(const float* m) {
    return {from(m), from(m + 4), from(m + 8), from(m + 12)};
  }
  V3 point(V3 p) const { return o + x * p.x + y * p.y + z * p.z; }
  V3 dir(V3 d) const { return x * d.x + y * d.y + z * d.z; }
  V3 local_point(V3 w) const { return local_dir(w - o); }
  V3 local_dir(V3 d) const { return {d.dot(x), d.dot(y), d.dot(z)}; }
};

struct Pose {
  V3 eye, at, up{0, 1, 0};
  float fov = 42.f, znear = .2f;
};

// The stock cars' ext_camera line (#529). The chase view was tuned with it;
// a car's own line moves the view by its difference from it.
constexpr float kStockExtFov = 120.f, kStockExtDistance = 5.f;
const V3 kStockExtMove{0.f, 1.8f, 0.f}, kStockExtLook{0.f, 1.f, -2.f};

// Physical keys (DirectInput scan codes).
enum Key : int {
  kF1 = 0x3B, kF2 = 0x3C, kF3 = 0x3D, kF4 = 0x3E, kF5 = 0x3F, kF9 = 0x43,
};
constexpr int kAxisSwitch = 12, kAxisLookBack = 13;  // Input.AXIS_LOOK_PREVNEXT / _REAR

bool key(int scan) { return host_input_physical_axis(0, scan) > .5f; }

struct ChaseState {
  bool init = false;
  V3 eye, focus;
};

struct ViewState {
  ChaseState chase;
  float orbit_yaw = 0, orbit_pitch = 0, zoom = 1, idle = 99;
  float yaw_speed = 0, pitch_speed = 0;  // orbit spring, rad/s
};

// Which view a pose comes from: a config view, maybe turned round.
struct ViewKey {
  int view = -1;
  bool turn = false;
  bool operator==(const ViewKey& o) const { return view == o.view && turn == o.turn; }
};

struct FreeCamera {
  V3 pos;
  float yaw = 0, pitch = 0, roll = 0, fov = 42;
};

struct Director {
  CameraConfig config;
  std::filesystem::path file;
  std::filesystem::file_time_type stamp{};
  float reload_wait = 0;

  // The car and its shape (refreshed every half second).
  void* car = nullptr;
  PartCameraShape shape;
  float shape_age = 99;

  int cycle = 0, special = 0;
  bool in_special = false, look_back = false, free = false;
  FreeCamera free_cam;
  std::unordered_map<int, ViewState> states;  // by view index, turned views * -1 - 2

  // Car motion, once per frame.
  float speed = 0, kmh = 0, accel = 0, heading = 0;
  float bump = 0, clock = 0, fov_add = 0;
  float filtered_accel = 0, longitudinal_zoom = 0;
  V3 velocity;
  bool motion_init = false;

  // Blend from the last view, kept in the car frame so it rides along.
  bool blending = false;
  float blend_t = 0;
  Pose blend_from;  // car frame

  Pose last;        // world, last pose built
  bool have_last = false;
  bool posing = false;
  bool hide_head = false;
  const GameRefState* posed_cam = nullptr;
  int posed_seq = 0;
  bool user_override = false;

  // Input edges and pending mouse.
  bool down_switch = false, down_prev = false, down_f1 = false, down_f2 = false;
  bool pending_switch = false, pending_prev = false, pending_f1 = false, pending_f2 = false;
  float mouse_dx = 0, mouse_dy = 0, zoom = 0;
  bool mouse_moved = false;
};

Director& director() {
  static Director d;
  return d;
}

void load_config(Director& d, bool report) {
  std::string text = camera_config_default_text();
  std::error_code error;
  if (!d.file.empty() && std::filesystem::exists(d.file, error)) {
    std::ifstream in(d.file, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    text = buffer.str();
    d.stamp = std::filesystem::last_write_time(d.file, error);
  }
  d.config = parse_camera_config(text);
  if (d.config.cycle.empty() && !d.config.views.empty()) d.config.cycle.push_back(d.config.views[0].name);
  if (d.config.views.empty()) {
    // An empty or broken file: keep driving with the built-in views.
    d.config.errors.push_back("camera.cfg: no views, using the built-in file");
    auto errors = d.config.errors;
    d.config = parse_camera_config(camera_config_default_text());
    d.config.errors.insert(d.config.errors.begin(), errors.begin(), errors.end());
  }
  if (report)
    for (const auto& line : d.config.errors) std::fprintf(stderr, "[camera] %s\n", line.c_str());
  d.states.clear();
  d.cycle = std::clamp(d.cycle, 0, std::max(0, int(d.config.cycle.size()) - 1));
  d.special = std::clamp(d.special, 0, std::max(0, int(d.config.special.size()) - 1));
  if (d.config.special.empty()) d.in_special = false;
}

void watch_config(Director& d, float dt) {
  d.reload_wait -= dt;
  if (d.reload_wait > 0.f || d.file.empty()) return;
  d.reload_wait = 1.f;
  std::error_code error;
  const auto stamp = std::filesystem::last_write_time(d.file, error);
  if (!error && stamp != d.stamp) {
    std::fprintf(stderr, "[camera] reloading %s\n", d.file.string().c_str());
    load_config(d, true);
  }
}

const CameraView& view_of(const Director& d, int index) {
  return d.config.views[static_cast<size_t>(index)];
}

ViewKey current_key(Director& d) {
  const auto& list = d.in_special ? d.config.special : d.config.cycle;
  if (list.empty()) return {};
  const int at = d.in_special ? d.special : d.cycle;
  ViewKey key{d.config.index(list[static_cast<size_t>(at) % list.size()]), false};
  if (d.look_back && key.view >= 0) {
    const auto& back = view_of(d, key.view).back;
    if (back == "turn") key.turn = true;
    else if (const int other = d.config.index(back); other >= 0) key.view = other;
  }
  return key;
}

ViewState& state_of(Director& d, ViewKey key) {
  return d.states[key.turn ? -key.view - 2 : key.view];
}

// The car's posed (drawn) frame, or false.
bool car_frame(void* car, Frame& frame) {
  float m[16];
  if (!part_camera_pose(car, -1, m)) return false;
  frame = Frame::of(m);
  return true;
}

// Heading-only frame at the car origin: level views ignore pitch and roll.
Frame level_frame(const Frame& car) {
  V3 back{car.z.x, 0, car.z.z};
  back = back.length() > 1e-4f ? back.normalized() : V3{0, 0, 1};
  Frame f;
  f.z = back;
  f.y = {0, 1, 0};
  f.x = f.y.cross(f.z);
  f.o = car.o;
  return f;
}

V3 box_anchor(const Director& d, CameraAnchor anchor) {
  const auto& s = d.shape;
  const V3 lo = s.has_box ? from(s.box_min) : V3{-.85f, 0, -2.2f};
  const V3 hi = s.has_box ? from(s.box_max) : V3{.85f, 1.4f, 2.2f};
  const V3 mid = (lo + hi) * .5f;
  const float tall = hi.y - lo.y, length = hi.z - lo.z;
  const float bumper = lo.y + std::min(.55f, .6f * tall);
  switch (anchor) {
    case CameraAnchor::Center: return mid;
    case CameraAnchor::Hood: return {0, hi.y - .06f * tall, lo.z + .35f * length};
    case CameraAnchor::Front: return {0, bumper, lo.z - .05f};
    case CameraAnchor::Rear: return {0, bumper, hi.z + .05f};
    case CameraAnchor::Wheel: {
      float anchor[3];
      if (part_wheel_camera_anchor(d.car, anchor)) return from(anchor);
      return {lo.x - .15f, lo.y + .3f, hi.z - .2f * length};
    }
    case CameraAnchor::Top: return {0, hi.y, mid.z};
    case CameraAnchor::Seats:
      if (!s.cameras.empty()) return {0, s.cameras[0].position[1], s.cameras[0].position[2]};
      return {0, lo.y + .75f * tall, mid.z};
    default: return {};
  }
}

// The ext_camera of the car, or the stock line.
PartConfig::ExtCamera ext_of(void* car) {
  PartConfig::ExtCamera ext;
  if (!part_ext_camera(car, &ext) || ext.fov <= 0 || ext.distance <= 0) {
    ext.fov = kStockExtFov;
    ext.distance = kStockExtDistance;
    ext.move = {kStockExtMove.x, kStockExtMove.y, kStockExtMove.z};
    ext.look = {kStockExtLook.x, kStockExtLook.y, kStockExtLook.z};
  }
  return ext;
}

V3 rotate_about(V3 v, V3 axis, float angle) {
  const float c = std::cos(angle), s = std::sin(angle);
  return v * c + axis.cross(v) * s + axis * (axis.dot(v) * (1 - c));
}

// Shake: bumps and knocks only, never at a steady speed. A sharp change of
// the chassis' velocity (a kerb, a pothole, a landing, a crash) kicks the
// aim, which turns a little about the eye and settles within a few tenths
// of a second; the eye stays put, so the car does not jump in the frame.
// camera.cfg `shake_bump` (degrees per jolt) and `shake_threshold` (m/s^2),
// scaled by the view's `shake`.
void shake(const Director& d, const CameraView& view, Pose& pose) {
  if (view.shake <= 0.f || d.bump <= 1e-4f) return;
  const float a = view.shake * d.bump * kDeg;
  const float t = d.clock;
  const float yaw = a * .3f * std::sin(29.f * t + 1.3f);
  const float pitch = a * std::sin(37.f * t);
  const V3 forward = pose.at - pose.eye;
  const V3 up = pose.up.normalized(), right = forward.cross(up).normalized();
  pose.at = pose.eye + rotate_about(rotate_about(forward, up, yaw), right, pitch);
}

float base_fov(const Director& d, const CameraView& view, float lens) {
  const float base = float(host_camera_tuning().fov) * view.fov * lens *
                     host_game_options().camera_fov_scale;
  float add = 0.f;
  if (view.dynamic && host_camera_tuning().dynamic_fov && d.posed_cam->camera_dynamic)
    add = view.speed_model == CameraSpeed::Longitudinal
              ? std::clamp(base * d.longitudinal_zoom, -d.config.dynamic_max, d.config.dynamic_max)
              : d.fov_add;
  return std::clamp(base + add, 5.f, 120.f);
}

// The chase view follows the car the way the stock OpenSLRR follow camera
// did before #561 (`driving_camera_pose`, #428 and #529): no slide, lag or
// lean effects. The car's ext_camera moves it relative to the stock line
// `120 0,1.8,0 0,1,-2 0,0,0 5`, by which the view was tuned:
//   distance 7 m x distance / 5, angle x fov / 120;
//   followed point 1.1 m above the car plus (move - 0,1.8,0);
//   aim: the followed point plus (look - 0,1,-2).
// The eye is 1.4 m over the followed point and eases toward its place;
// it drops back a little while the car pulls and closes in while it brakes.
bool chase_pose(Director& d, ViewKey key, const Frame& car, float dt, Pose& pose) {
  const auto& view = view_of(d, key.view);
  auto& vs = state_of(d, key);
  auto& cs = vs.chase;
  const auto ext = ext_of(d.car);
  const float mirror = key.turn ? -1.f : 1.f;
  const auto along = [&](V3 local) {
    return V3{car.x.x * local.x + car.z.x * local.z, local.y, car.x.z * local.x + car.z.z * local.z};
  };
  V3 shift = from(ext.move) - kStockExtMove, aim = from(ext.look) - kStockExtLook;
  shift.x *= mirror;
  shift.z *= mirror;
  aim.x *= mirror;
  aim.z *= mirror;
  const float distance = std::clamp(7.f * ext.distance / kStockExtDistance * view.distance *
                                        vs.zoom * host_game_options().camera_distance_scale, .5f, 80.f);
  const float reach = distance + std::clamp(d.accel * view.accel_reach, -.8f, 1.2f) * distance / 7.f;
  const float elevation =
      std::clamp(std::atan2(view.height, reach) + vs.orbit_pitch, -1.35f, 1.35f);
  const float radius = std::hypot(reach, view.height);
  // The drawn car's heading, not the one of the last camera step.
  const float heading = std::atan2(car.z.x, car.z.z);
  const float azimuth = heading + (key.turn ? kPi : 0.f) + vs.orbit_yaw;
  const V3 offset{std::sin(azimuth) * std::cos(elevation) * radius, std::sin(elevation) * radius,
                  std::cos(azimuth) * std::cos(elevation) * radius};
  const V3 focus = car.o + V3{0, view.focus, 0} + along(shift);
  const V3 desired = focus + offset;
  if (!cs.init) {
    cs.eye = desired;
    cs.focus = focus;
    cs.init = true;
  } else {
    // The eye rides with the followed point and eases toward its place. It
    // rides on every query, as the stock follow camera does: the physics
    // thread publishes the car between the camera step and the draw, and an
    // eye left at the step's car shook against it at speed.
    cs.eye = lerp(cs.eye + (focus - cs.focus), desired, camera_math::approach(dt, view.stiffness));
    cs.focus = focus;
  }
  pose.at = focus + along(aim);
  pose.eye = cs.eye;
  float spring_eye[] = {pose.eye.x, pose.eye.y, pose.eye.z};
  const float target[] = {pose.at.x, pose.at.y, pose.at.z};
  camera_math::apply_attach(spring_eye, target, ext.attach.data());
  pose.eye = from(spring_eye);
  // Walls pull the eye in toward the followed point.
  float start[3] = {focus.x, focus.y, focus.z};
  float delta[3] = {pose.eye.x - focus.x, pose.eye.y - focus.y, pose.eye.z - focus.z};
  SceneSphereHit hit;
  if (scene_instances_sweep_sphere(start, delta, .15f, hit)) {
    const float fraction = std::clamp(hit.fraction - .02f, .05f, 1.f);
    pose.eye = focus + V3{delta[0], delta[1], delta[2]} * fraction;
  }
  pose.up = {0, 1, 0};
  // The car's ext_camera angle against the stock 120 (#529).
  pose.fov = base_fov(d, view, ext.fov / kStockExtFov);
  pose.znear = view.znear;
  shake(d, view, pose);
  return true;
}

bool mounted_pose(Director& d, ViewKey key, const Frame& car, Pose& pose) {
  const auto& view = view_of(d, key.view);
  const auto& vs = state_of(d, key);
  Frame frame = view.level ? level_frame(car) : car;
  V3 anchor;
  float lens = 90.f;
  if (view.anchor == CameraAnchor::Seat || view.anchor == CameraAnchor::Camera) {
    // The cfg camera, with the driver's head lean on camera 0.
    float m[16];
    const int index = view.anchor == CameraAnchor::Seat ? 0 : view.camera_index;
    if (part_camera_pose(d.car, index, m, &lens)) {
      frame = Frame::of(m);
      if (view.level) frame = level_frame(frame);
    } else {
      anchor = box_anchor(d, CameraAnchor::Seats);
    }
  } else if (view.anchor != CameraAnchor::Origin) {
    anchor = box_anchor(d, view.anchor);
    if (view.anchor == CameraAnchor::Seats && !d.shape.cameras.empty())
      lens = d.shape.cameras.front().fov;
  }
  V3 offset = from(view.offset), look = from(view.look);
  if (key.turn) {
    offset = {-offset.x, offset.y, -offset.z};
    look = {-look.x, look.y, -look.z};
  }
  // Mouse look: yaw about the view's up, then pitch.
  look = rotate_about(look, {0, 1, 0}, -vs.orbit_yaw);
  const V3 side = look.cross({0, 1, 0}).normalized();
  look = rotate_about(look, side, -vs.orbit_pitch);
  pose.eye = frame.point(anchor + offset);
  pose.at = pose.eye + frame.dir(look);
  pose.up = lerp({0, 1, 0}, frame.y, std::clamp(view.roll, 0.f, 1.f)).normalized();
  pose.fov = base_fov(d, view, lens / 90.f);
  pose.znear = view.znear;
  shake(d, view, pose);
  return true;
}

bool view_pose(Director& d, ViewKey key, const Frame& car, float dt, Pose& pose) {
  if (key.view < 0 || key.view >= int(d.config.views.size())) return false;
  return view_of(d, key.view).rig == CameraRig::Chase ? chase_pose(d, key, car, dt, pose)
                                                      : mounted_pose(d, key, car, pose);
}

void step_motion(Director& d, const Frame& car, float dt) {
  float v[3] = {};
  part_car_velocity(d.car, v);
  const V3 velocity = from(v);
  const float heading = std::atan2(car.z.x, car.z.z);
  if (!d.motion_init) {
    d.velocity = velocity;
    d.heading = heading;
    d.speed = velocity.length();
    d.fov_add = d.filtered_accel = 0.f;
    d.longitudinal_zoom = camera_math::speed_zoom(-velocity.dot(car.z), 0.f);
    d.motion_init = true;
  }
  if (dt <= 0.f) return;
  d.clock += dt;
  // Bump: the velocity change over at least a 60 Hz frame (a render frame
  // between two physics ticks reads no spike). Vertical changes count fully,
  // sideways and lengthways ones (braking, cornering) only past 4 g, so a
  // knock or a crash shakes but driving hard does not. It sets the shake
  // amplitude, which then dies out at 8/s.
  const float step = std::max(dt, 1.f / 60.f);
  const float vertical = std::fabs(velocity.y - d.velocity.y) / step;
  const float flat = std::hypot(velocity.x - d.velocity.x, velocity.z - d.velocity.z) / step;
  const float jolt = std::max(vertical, flat - 40.f);
  const float over = jolt - d.config.shake_threshold;
  const float kick = over > 0.f ? d.config.shake_bump * std::min(1.f, over / 40.f) : 0.f;
  d.bump = std::max(d.bump * std::exp(-8.f * dt), kick);
  // Project the acceleration before filtering. A turn at a constant speed
  // must not turn the car's lateral acceleration into extra zoom.
  const float longitudinal = -(velocity - d.velocity).dot(car.z) / dt;
  d.filtered_accel += (longitudinal - d.filtered_accel) * std::min(5.f * dt, 1.f);
  const float zoom = camera_math::speed_zoom(-velocity.dot(car.z), d.filtered_accel);
  d.longitudinal_zoom += (zoom - d.longitudinal_zoom) * camera_math::approach(dt, d.config.dynamic_rate);
  d.velocity = velocity;
  d.heading = heading;
  const float prev = d.speed;
  d.speed += (velocity.length() - prev) * camera_math::approach(dt, 4.f);
  const float back = std::max(1e-4f, std::hypot(car.z.x, car.z.z));
  const float forward = -(velocity.x * car.z.x + velocity.z * car.z.z) / back;
  const float accel = forward >= 0.f ? (d.speed - prev) / dt : 0.f;
  d.accel += (std::clamp(accel, -15.f, 15.f) - d.accel) * camera_math::approach(dt, 2.5f);
  d.kmh = d.speed * 3.6f;
  const float goal = camera_math::dynamic_fov(d.kmh, d.config.dynamic_from, d.config.dynamic_to,
                                              d.config.dynamic_max);
  d.fov_add += (goal - d.fov_add) * camera_math::approach(dt, d.config.dynamic_rate);
}

// Mouse look on the shown view, and its return to centre.
void step_orbit(Director& d, ViewKey key, float dt) {
  if (key.view < 0) return;
  const auto& view = view_of(d, key.view);
  auto& vs = state_of(d, key);
  // Mouse and wheel apply once, on the camera step: the scene queries the
  // pose several times a frame.
  if (dt <= 0.f) return;
  // The orbit is held by a spring to its centre (behind the car, or straight
  // ahead for a mounted view). A drag away from the centre weakens as it
  // nears the limit (`resist`, a rubber band). While the button is held
  // still, a weak share of the spring (`hold`) draws the view back; after a
  // release and `return` seconds, the full spring brings it home with a
  // little give (`spring` frequency and damping ratio).
  const float limit_yaw = view.orbit_yaw * kDeg, limit_pitch = view.orbit_pitch * kDeg;
  const auto pull = [&](float& angle, float& speed, float delta, float limit) {
    if (limit <= 0.f) {
      angle = speed = 0.f;
      return;
    }
    const float share = std::min(1.f, std::fabs(angle) / limit);
    const float scale = delta * angle > 0.f
        ? std::max(.05f, 1.f - view.orbit_resist * share * share) : 1.f;
    angle = std::clamp(angle + delta * scale, -limit, limit);
    speed = 0.f;
  };
  if (d.mouse_moved) {
    const bool chase = view.rig == CameraRig::Chase;
    pull(vs.orbit_yaw, vs.yaw_speed, d.mouse_dx * view.orbit_mouse, limit_yaw);
    pull(vs.orbit_pitch, vs.pitch_speed, d.mouse_dy * view.orbit_mouse * (chase ? 1.f : -1.f),
         limit_pitch);
    vs.idle = 0;
  } else {
    vs.idle += dt;
  }
  if (std::fabs(d.zoom) > 1e-5f && view.rig == CameraRig::Chase) {
    const float axis = std::fabs(d.zoom) >= .5f ? std::copysign(.15f, d.zoom) : d.zoom;
    vs.zoom = std::clamp(vs.zoom * std::max(.25f, 1.f - axis * 100.f * std::max(dt, 1.f / 60.f)), .4f, 3.f);
  }
  if (d.mouse_moved) return;
  const bool held = host_input().rmb_down;
  float share = 1.f;
  if (held) share = view.orbit_hold;
  else if (vs.idle < view.return_delay) share = 0.f;
  const float omega = 2.f * kPi * view.spring_hz * std::sqrt(share);
  const float stiffness = omega * omega, damping = 2.f * view.spring_damping * omega;
  // Semi-implicit steps of at most 5 ms keep a stiff spring stable.
  const int steps = std::max(1, int(std::ceil(dt / .005f)));
  const float h = dt / float(steps);
  const auto spring = [&](float& angle, float& speed, float limit) {
    for (int s = 0; s < steps; ++s) {
      speed += (-stiffness * angle - damping * speed) * h;
      angle += speed * h;
    }
    if (std::fabs(angle) >= limit) {
      angle = std::clamp(angle, -limit, limit);
      speed = 0.f;
    }
  };
  if (stiffness > 0.f) {
    spring(vs.orbit_yaw, vs.yaw_speed, limit_yaw);
    spring(vs.orbit_pitch, vs.pitch_speed, limit_pitch);
  } else {
    vs.yaw_speed = vs.pitch_speed = 0.f;
  }
}

void step_free(Director& d, float dt) {
  if (dt <= 0.f) return;
  auto& f = d.free_cam;
  const auto& c = d.config.free;
  f.yaw = wrap(f.yaw - d.mouse_dx * c.mouse);
  f.pitch = std::clamp(f.pitch - d.mouse_dy * c.mouse, -1.5f, 1.5f);
  if (std::fabs(d.zoom) > 1e-5f) {
    const float axis = std::fabs(d.zoom) >= .5f ? std::copysign(1.f, d.zoom) : d.zoom * 10.f;
    f.fov = std::clamp(f.fov * std::exp(-axis * .1f), c.fov_min, c.fov_max);
  }
  using Action = FreeCameraConfig::Action;
  const auto down = [&](Action action) {
    const auto [first, second] = c.keys[action];
    return (first && key(first)) || (second && key(second));
  };
  const float scale = (down(Action::Fast) ? c.fast : 1.f) * (down(Action::Slow) ? c.slow : 1.f);
  const V3 forward{-std::sin(f.yaw) * std::cos(f.pitch), std::sin(f.pitch),
                   -std::cos(f.yaw) * std::cos(f.pitch)};
  const V3 right{std::cos(f.yaw), 0, -std::sin(f.yaw)};
  const float ahead = float(down(Action::Forward)) - float(down(Action::Backward));
  const float side = float(down(Action::Right)) - float(down(Action::Left));
  const float lift = float(down(Action::Up)) - float(down(Action::Down));
  f.pos = f.pos + (forward * ahead + right * side + V3{0, lift, 0}) * (c.speed * scale * dt);
  f.roll = wrap(f.roll + (float(down(Action::RollRight)) - float(down(Action::RollLeft))) *
                              c.roll_rate * kDeg * dt);
  if (down(Action::Reset)) {
    f.roll = 0;
    f.fov = float(host_camera_tuning().fov);
  }
}

Pose free_pose(const Director& d) {
  const auto& f = d.free_cam;
  const V3 forward{-std::sin(f.yaw) * std::cos(f.pitch), std::sin(f.pitch),
                   -std::cos(f.yaw) * std::cos(f.pitch)};
  Pose pose;
  pose.eye = f.pos;
  pose.at = f.pos + forward;
  pose.up = rotate_about({0, 1, 0}, forward, f.roll);
  pose.fov = f.fov;
  pose.znear = .1f;
  return pose;
}

void start_free(Director& d) {
  auto& f = d.free_cam;
  f.pos = d.have_last ? d.last.eye : V3{};
  const V3 dir = d.have_last ? (d.last.at - d.last.eye).normalized() : V3{0, 0, -1};
  f.yaw = std::atan2(-dir.x, -dir.z);
  f.pitch = std::asin(std::clamp(dir.y, -1.f, 1.f));
  f.roll = 0;
  f.fov = d.have_last ? d.last.fov : float(host_camera_tuning().fov);
}

// Start a blend from the last pose, carried in the car frame.
void blend_from_last(Director& d, const Frame& car) {
  if (!d.have_last || d.config.transition <= 0.f) {
    d.blending = false;
    return;
  }
  d.blend_from = {car.local_point(d.last.eye), car.local_point(d.last.at),
                  car.local_dir(d.last.up), d.last.fov, d.last.znear};
  d.blend_t = 0;
  d.blending = true;
}

GameRefState* driven_car_state() {
  const int32_t id = part_controlled_vehicle();
  return id ? gameref_find_live(id) : nullptr;
}

// The scene camera the director may pose: the follow camera on the car or
// the car's cockpit camera, unless a script is staging it (held, aimed,
// attached). After a camera key the player's choice wins over any camera
// still bound to the car, until the scene camera changes.
bool on_car(const GameRefState& cam, const GameRefState& car) {
  const auto* followed = cam.follow_vehicle ? gameref_find_live(cam.follow_vehicle) : nullptr;
  return followed && part_chassis(static_cast<Object*>(followed->key)) ==
                         part_chassis(static_cast<Object*>(car.key));
}

bool may_pose(Director& d, const GameRefState& cam, const GameRefState& car) {
  if (cam.camera_free) return false;
  if (&cam != d.posed_cam || cam.cam_seq != d.posed_seq) d.user_override = false;
  if (!on_car(cam, car)) return false;
  if (d.user_override) return true;
  return cam.cockpit_index < 0 && !cam.follow_hold && cam.angle_gain <= 0.f &&
         !cam.camera_attached && cam.follow_variant == 0;
}

}  // namespace

CameraTuning& host_camera_tuning() {
  static CameraTuning tuning;
  return tuning;
}

void camera_director_set_root(const std::string& game_root) {
  auto& d = director();
  d.file = game_root.empty() ? std::filesystem::path() :
           game_path(std::filesystem::path(game_root) / "system" / "camera.cfg");
  load_config(d, true);
}

bool camera_director_engaged() {
  // A camera on the driven car is on screen. A script shot elsewhere (a TV
  // camera) leaves the stock keys to the script, so F3 still brings it back.
  const auto* car = driven_car_state();
  const auto* cam = car ? fullscreen_script_camera() : nullptr;
  return cam && !cam->camera_free && on_car(*cam, *car);
}

bool camera_director_claims_hotkey(int axis, bool virtual_axis) {
  const bool camera_key = virtual_axis
      ? axis == kAxisSwitch || axis == kAxisLookBack
      : axis == kF1 || axis == kF2 || axis == kF3 || axis == kF4 || axis == kF5 || axis == kF9;
  return camera_key && camera_director_engaged();
}

void camera_director_input(const Object* controller, bool keys_live) {
  auto& d = director();
  const float axis = host_input_controller_axis(controller, kAxisSwitch);
  const bool next = axis > .5f, prev = axis < -.5f;
  const bool back = std::fabs(host_input_controller_axis(controller, kAxisLookBack)) > .5f;
  const bool f1 = key(kF1), f2 = key(kF2);
  // Scripts may poll the hotkeys again with another focus in the same
  // frame: only a live call changes the look back.
  const bool engaged = camera_director_engaged();
  if (keys_live && engaged) {
    d.pending_switch |= next && !d.down_switch;
    d.pending_prev |= prev && !d.down_prev;
    d.pending_f1 |= f1 && !d.down_f1;
    d.pending_f2 |= f2 && !d.down_f2;
    d.look_back = back && !d.free;
  } else if (!engaged || !back) {
    d.look_back = false;
  }
  d.down_switch = next;
  d.down_prev = prev;
  d.down_f1 = f1;
  d.down_f2 = f2;
}

bool camera_director_orbit(float mouse_dx, float mouse_dy, float zoom_axis, float) {
  auto& d = director();
  if (!d.posing) return false;
  d.mouse_dx += mouse_dx;
  d.mouse_dy += mouse_dy;
  d.mouse_moved |= mouse_dx != 0.f || mouse_dy != 0.f;
  d.zoom += zoom_axis;
  return true;
}

bool camera_director_pose(GameRefState& cam, float* eye, float* at, float* up, float* fov,
                          float* znear, float* zfar, float dt) {
  auto& d = director();
  if (dt > 0.f) watch_config(d, dt);
  GameRefState* car_state = driven_car_state();
  const bool had = d.posing;
  d.posing = false;
  d.hide_head = false;
  if (!car_state || d.config.views.empty() || !may_pose(d, cam, *car_state)) {
    if (dt > 0.f) {
      d.free = false;  // the scene took the camera back
      d.pending_switch = d.pending_prev = d.pending_f1 = d.pending_f2 = false;
      d.mouse_dx = d.mouse_dy = d.zoom = 0;
      d.mouse_moved = false;
    }
    if (had) d.have_last = false;
    return false;
  }
  if (car_state->key != d.car) {
    d.car = car_state->key;
    d.shape_age = 99;
    d.motion_init = false;
    d.states.clear();
    d.blending = false;
  }
  d.shape_age += dt;
  if (d.shape_age > .5f) {
    PartCameraShape shape;
    if (part_car_camera_shape(d.car, &shape)) d.shape = std::move(shape);
    d.shape_age = 0;
  }
  Frame car;
  if (!car_frame(d.car, car)) return false;
  d.posing = true;
  d.posed_cam = &cam;
  d.posed_seq = cam.cam_seq;
  if (!had) blend_from_last(d, car);  // a script view ends: slide out of it

  // Keys pressed since the last step.
  if (dt > 0.f) {
    const bool any = d.pending_switch || d.pending_prev || d.pending_f1 || d.pending_f2;
    if (any) d.user_override = true;
    if (d.pending_f2) {
      d.free = !d.free;
      if (d.free) start_free(d);
      else blend_from_last(d, car);
    } else if (any && d.free) {
      d.free = false;
      blend_from_last(d, car);
    }
    if (d.pending_switch || d.pending_prev) {
      const int n = int(d.config.cycle.size());
      if (n > 0) {
        if (d.in_special) d.in_special = false;
        else d.cycle = (d.cycle + (d.pending_prev ? n - 1 : 1)) % n;
        blend_from_last(d, car);
      }
    }
    if (d.pending_f1 && !d.config.special.empty()) {
      const int n = int(d.config.special.size());
      if (d.in_special) d.special = (d.special + 1) % n;
      else d.in_special = true;
      blend_from_last(d, car);
    }
    d.pending_switch = d.pending_prev = d.pending_f1 = d.pending_f2 = false;
  }

  step_motion(d, car, dt);
  Pose pose;
  if (d.free) {
    step_free(d, dt);
    pose = free_pose(d);
  } else {
    const ViewKey key = current_key(d);
    // Looking back cuts at once; other changes blend (blend_from_last).
    step_orbit(d, key, dt);
    if (!view_pose(d, key, car, dt, pose)) {
      d.posing = false;
      return false;
    }
    d.hide_head = view_of(d, key.view).hide_head;
    if (d.blending) {
      if (dt > 0.f) d.blend_t += dt / std::max(d.config.transition, 1e-3f);
      if (d.blend_t >= 1.f) {
        d.blending = false;
      } else {
        const float t = camera_math::smooth01(d.blend_t);
        const auto& b = d.blend_from;
        pose.eye = lerp(car.point(b.eye), pose.eye, t);
        pose.at = lerp(car.point(b.at), pose.at, t);
        pose.up = lerp(car.dir(b.up), pose.up, t).normalized();
        pose.fov = b.fov + (pose.fov - b.fov) * t;
        pose.znear = std::min(b.znear, pose.znear);
      }
    }
  }
  if (dt > 0.f) {
    d.mouse_dx = d.mouse_dy = d.zoom = 0;
    d.mouse_moved = false;
  }
  d.last = pose;
  d.have_last = true;
  std::copy_n(&pose.eye.x, 3, eye);
  std::copy_n(&pose.at.x, 3, at);
  if (up) std::copy_n(&pose.up.x, 3, up);
  if (fov) *fov = pose.fov;
  if (znear) *znear = pose.znear;
  if (zfar) *zfar = 3000.f;
  if (dt > 0.f) {
    std::copy_n(eye, 3, cam.pos);
    cam.ypr[0] = std::atan2(eye[0] - at[0], eye[2] - at[2]);
    cam.ypr[1] = std::atan2(at[1] - eye[1], std::hypot(eye[0] - at[0], eye[2] - at[2]));
  }
  return true;
}

bool camera_director_hides_head(const void* chassis) {
  const auto& d = director();
  // The director only poses the driven car, whose chassis this is.
  return d.posing && d.hide_head && !d.free && chassis && chassis == part_controlled_chassis();
}

bool camera_director_posing() { return director().posing; }

bool camera_director_free_camera() { return director().posing && director().free; }

bool camera_director_pauses_simulation() {
  return camera_director_free_camera() && director().config.free.pause && camera_director_engaged();
}

const char* camera_director_view(float* shake_amplitude) {
  auto& d = director();
  if (shake_amplitude) *shake_amplitude = 0.f;
  if (!d.posing) return "script";
  if (d.free) return "free";
  const auto key = current_key(d);
  if (key.view < 0) return "none";
  const auto& view = view_of(d, key.view);
  if (shake_amplitude && d.bump > 1e-4f) *shake_amplitude = view.shake * d.bump;
  return view.name.c_str();
}

}  // namespace slrr
