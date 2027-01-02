#pragma once

// Driving camera views (#561), read from `system/camera.cfg`. The file is
// global: one set of views for every car. Each view is a generic rig (chase,
// mounted) placed on an anchor the host measures on the driven car (its
// ext_camera, its cfg cameras, its bounding box), so a mod adds or changes a
// view in the file without any host change. See docs/ui/camera.md.

#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace slrr {

enum class CameraRig { Chase, Mounted };
enum class CameraSpeed { Automatic, Longitudinal, Curve };

// Where a mounted view sits, in the chassis frame (x right, y up, -z ahead,
// like car cfgs). Box anchors come from the drawn chassis and body panels.
enum class CameraAnchor {
  Origin,   // chassis origin
  Center,   // middle of the bounding box
  Seat,     // the car cfg's camera 0 (driver's eyes), with its rotation
  Seats,    // camera 0 moved to the car's centre line, no rotation
  Camera,   // the car cfg's camera <index>, with its rotation
  Hood,     // above the bonnet, 35 % of the length back from the nose
  Front,    // nose, bumper height
  Rear,     // tail, bumper height
  Wheel,    // left side, low, by the rear wheel
  Top,      // middle of the roof
};

struct CameraView {
  std::string name;
  CameraRig rig = CameraRig::Chase;
  CameraAnchor anchor = CameraAnchor::Origin;
  int camera_index = 0;                    // Camera anchor
  std::array<float, 3> offset{};           // metres, chassis frame
  std::array<float, 3> look{0, 0, -10};    // mounted aim, from the eye, view frame
  float fov = 1.f;                         // times the CAMERA FOV option
  bool dynamic = true, dynamic_explicit = false;
  CameraSpeed speed_model = CameraSpeed::Automatic;
  float roll = 0.f;                        // 0 level horizon .. 1 rolls with the car
  bool level = false;                      // mounted: heading only, no pitch or roll
  float znear = .2f;
  std::string back;                        // look-back view; "turn" turns the chase rig
  // Mouse look: limits (degrees), and the spring that holds it to the
  // centre: frequency (Hz) and damping ratio, the drag's resistance toward
  // the limit (0 none .. 1 stiff), the share of the spring while the button
  // is held still, and the seconds after a release before it returns.
  float orbit_yaw = 180.f, orbit_pitch = 60.f;
  float spring_hz = 1.2f, spring_damping = .75f;
  float orbit_resist = .7f, orbit_hold = .3f;
  float return_delay = 0.f;
  float orbit_mouse = .0018f;              // radians per pixel of drag
  bool hide_head = false;
  // Chase rig, the stock follow camera on the car's ext_camera: distance
  // scales its distance (7 m on the stock line), height is the eye's lift
  // over the followed point, focus that point's height over the car.
  float distance = 1.f, height = 1.4f, focus = 1.1f;
  float stiffness = 5.f;                   // eye follow rate (1/s)
  float accel_reach = .12f;                // metres back per m/s^2 of pull
  float shake = 0.f;                       // times the bump shake (off)
};

struct FreeCameraConfig {
  enum Action { Forward, Backward, Left, Right, Up, Down, RollLeft, RollRight,
                Fast, Slow, Reset, Count };
  struct Binding { int primary = 0, alternate = 0; };
  // DirectInput scan codes. Entries in camera.cfg replace a whole pair.
  std::array<Binding, Count> keys{{
      {0x11, 0xC8}, {0x1F, 0xD0}, {0x1E, 0xCB}, {0x20, 0xCD}, {0x39}, {0x1D},
      {0x10}, {0x12}, {0x2A, 0x36}, {0x38}, {0x0E}}};
  float speed = 12.f, fast = 4.f, slow = .25f;  // m/s, multipliers
  float mouse = .003f;                           // radians per pixel
  float roll_rate = 45.f;                        // degrees per second
  float fov_min = 10.f, fov_max = 100.f;
  bool pause = true;  // hold simulation while the detached eye moves
};

struct CameraConfig {
  std::vector<CameraView> views;
  std::vector<std::string> cycle;    // SWITCH CAMERA
  std::vector<std::string> special;  // F1
  float transition = .35f;
  float dynamic_max = 8.f;           // degrees added at most
  float dynamic_from = 30.f, dynamic_to = 250.f;  // km/h
  float dynamic_rate = 2.f;
  // Bump shake: degrees the aim kicks on a jolt, and the jolt (m/s^2 of
  // velocity change) it starts from. Each view scales it by its `shake`.
  float shake_bump = 0.f, shake_threshold = 25.f;  // off by default
  FreeCameraConfig free;
  std::vector<std::string> errors;   // line-numbered, the line is skipped

  const CameraView* find(const std::string& name) const;
  int index(const std::string& name) const;
};

// Unknown keys and bad values are reported in `errors` and skipped; the
// rest of the file still applies. Names are case-insensitive.
CameraConfig parse_camera_config(const std::string& text);
// The shipped system/camera.cfg, also used when the file is missing.
const std::string& camera_config_default_text();

namespace camera_math {
// Camera-local +Z points backwards. Keep the target fixed and move the
// eye so its attachment point, rather than its origin, sits on the spring.
void apply_attach(float* eye, const float* at, const float* attach, float roll = 0.f);
// MWM 0x4541e3. Both quantities are signed along the car's forward (-Z)
// direction. The host's dynamic_max option still caps the effect.
inline float speed_zoom(float forward, float acceleration) {
  return .003f * forward + .004f * acceleration;
}
// Frame-rate independent share of the way to the goal after dt.
inline float approach(float dt, float rate) {
  return dt > 0.f && rate > 0.f ? 1.f - std::exp(-dt * rate) : 0.f;
}
inline float smooth01(float t) {
  t = t < 0.f ? 0.f : t > 1.f ? 1.f : t;
  return t * t * (3.f - 2.f * t);
}
// Degrees the speed adds to a view's angle: 0 below `from` km/h, `max` from
// `to` km/h, a smoothstep between; never more than `max`.
inline float dynamic_fov(float kmh, float from, float to, float max) {
  if (max <= 0.f || to <= from) return 0.f;
  return max * smooth01((kmh - from) / (to - from));
}
}  // namespace camera_math

}  // namespace slrr
