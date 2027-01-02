#pragma once

// Driving camera director (#561). While a car is driven, the host owns the
// camera keys and every view: the script's follow camera (`camera <id>` on
// the controller) is posed by the view chosen here instead of the stock
// follow rig. Views come from system/camera.cfg (camera_config.hpp).
//
// Keys, read by the host, never delivered to scripts while a car is driven:
//   SWITCH CAMERA  ControlSet AXIS_LOOK_PREVNEXT (12), V by default: `cycle`
//   LOOK BACK      AXIS_LOOK_REAR (13), B by default: the view's `back`
//   F1             `special` views
//   F2             free camera
// The stock view keys F3, F4, F5 and F9 are swallowed too.

#include <string>

namespace slrr {

struct GameRefState;
struct Object;

// CAMERA FOV and DYNAMIC FOV options (host options 34 and 35).
struct CameraTuning {
  int fov = 42;              // vertical degrees of a view with `fov 1`
  bool dynamic_fov = true;
};
CameraTuning& host_camera_tuning();

// Reads <root>/system/camera.cfg (or the built-in copy) and watches it.
void camera_director_set_root(const std::string& game_root);

// A car is driven and a camera on it is on screen: the host owns the
// camera keys.
bool camera_director_engaged();
// A script hotkey on this key must not run (see the key list above).
bool camera_director_claims_hotkey(int axis, bool virtual_axis);
// Once per frame after the hotkeys. keys_live: no dialog has the focus
// over the driving screen, so the camera keys may act.
void camera_director_input(const Object* controller, bool keys_live);
// Mouse drag and zoom while the director poses the camera. False: not ours.
bool camera_director_orbit(float mouse_dx, float mouse_dy, float zoom_axis, float dt);
// Poses `cam` when it is the driven car's follow camera. dt > 0 advances the
// views; dt == 0 rebuilds the same pose.
bool camera_director_pose(GameRefState& cam, float* eye, float* at, float* up, float* fov,
                          float* znear, float* zfar, float dt);
// The director posed the scene camera in the last pose query.
bool camera_director_posing();
// The view on screen is a driver's-eye view of this chassis.
bool camera_director_hides_head(const void* chassis);
// The free camera has the keys: the car gets no driving input.
bool camera_director_free_camera();
// A local simulation hold. Script time-warp ownership stays with the VM.
bool camera_director_pauses_simulation();
// Optional replay diagnostic, in degrees before the transition blend.
const char* camera_director_view(float* shake_amplitude = nullptr);

}  // namespace slrr
