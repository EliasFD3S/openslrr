// camera.cfg parsing (#561): the shipped file (global, one set of views
// for every car), error reporting and the dynamic FOV clamp.
#include "slrr/camera_config.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

using namespace slrr;

static int failures = 0;
#define CHECK(x)                                                        \
  do {                                                                  \
    if (!(x)) {                                                         \
      std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #x); \
      ++failures;                                                       \
    }                                                                   \
  } while (0)

static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

static std::string strip_cr(std::string text) {
  text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
  return text;
}

int main() {
  // The shipped file is the built-in copy and parses without errors.
  {
    std::ifstream in(SLRR_CAMERA_CFG_PATH, std::ios::binary);
    std::stringstream file;
    file << in.rdbuf();
    CHECK(!file.str().empty());
    CHECK(strip_cr(file.str()) == strip_cr(camera_config_default_text()));
    const auto config = parse_camera_config(camera_config_default_text());
    for (const auto& e : config.errors) std::fprintf(stderr, "%s\n", e.c_str());
    CHECK(config.errors.empty());
    CHECK((config.cycle == std::vector<std::string>{"chase", "hood", "bumper", "interior"}));
    CHECK((config.special == std::vector<std::string>{"wheel", "seats", "top"}));
    const auto* chase = config.find("chase");
    CHECK(chase && chase->rig == CameraRig::Chase && chase->back == "turn");
    const auto* bumper = config.find("BUMPER");
    CHECK(bumper && bumper->rig == CameraRig::Mounted && bumper->anchor == CameraAnchor::Front);
    CHECK(bumper && bumper->back == "rear");
    const auto* interior = config.find("interior");
    CHECK(interior && interior->anchor == CameraAnchor::Seat && interior->hide_head);
    CHECK(interior && !interior->dynamic);
    CHECK(chase && chase->speed_model == CameraSpeed::Longitudinal);
    CHECK(bumper && bumper->dynamic && bumper->speed_model == CameraSpeed::Curve);
    CHECK(config.free.pause && config.free.keys[FreeCameraConfig::Up].primary == 0x39);
    const auto* top = config.find("top");
    CHECK(top && top->level && near(top->offset[1], 10.f));
    CHECK(near(config.dynamic_max, 8.f) && near(config.dynamic_from, 30.f));
    CHECK(near(config.free.fov_min, 10.f) && near(config.free.fov_max, 100.f));
    // The chase view is the stock follow camera (1.4 m over a point 1.1 m up).
    CHECK(chase && near(chase->height, 1.4f) && near(chase->focus, 1.1f) &&
          near(chase->distance, 1.f) && near(chase->stiffness, 5.f));
    CHECK(near(config.shake_bump, 0.f) && near(config.shake_threshold, 25.f));
    // The chase orbit is held by a spring.
    CHECK(chase && near(chase->spring_hz, 1.2f) && near(chase->spring_damping, .75f) &&
          near(chase->orbit_resist, .7f) && near(chase->orbit_hold, .3f) &&
          near(chase->return_delay, 0.f) && near(chase->orbit_mouse, .0018f));
    CHECK(parse_camera_config("view c\n resist 2\n return 0.8 2.5\nend\n").errors.size() == 2);
    // Bounded shake; the UG2-style effects are gone.
    CHECK(parse_camera_config("shake_bump 50\n").errors.size() == 1);
    CHECK(parse_camera_config("view c\n slip 0.6 35\n tilt 0.05 3\n lag 4 70\nend\n")
              .errors.size() == 3);
  }
  // Bad lines are reported with their number and skipped; the rest applies.
  {
    const auto config = parse_camera_config(
        "cycle a b ghost\n"
        "view a\n"
        "  rig mounted\n"
        "  anchor camera 5\n"
        "  offset 1, 2, 3\n"
        "  fov 99\n"            // out of range
        "  wobble 1\n"          // unknown key
        "  back nowhere\n"
        "end\n"
        "view b\n"
        "  stiffness 8\n"
        "end\n"
        "view a\n"              // a later block amends the view
        "  roll 0.5\n"
        "end\n"
        "dynamic_speed 100 50\n"  // to < from
        "car _main_Foo a offset 0,0.02,-0.04\n");  // global file: no per-car lines
    CHECK(config.views.size() == 2);
    CHECK((config.cycle == std::vector<std::string>{"a", "b"}));
    const auto* a = config.find("a");
    CHECK(a && a->anchor == CameraAnchor::Camera && a->camera_index == 5);
    CHECK(a && near(a->offset[0], 1) && near(a->offset[1], 2) && near(a->offset[2], 3));
    CHECK(a && near(a->fov, 1.f) && near(a->roll, .5f));
    const auto* b = config.find("b");
    CHECK(b && near(b->stiffness, 8.f));
    CHECK(near(config.dynamic_from, 30.f) && near(config.dynamic_to, 250.f));
    // fov, wobble, dynamic_speed, the car line, ghost, back nowhere.
    CHECK(config.errors.size() == 6);
    bool numbered = false, car_line = false;
    for (const auto& e : config.errors) {
      numbered |= e.rfind("camera.cfg:6:", 0) == 0;
      car_line |= e.rfind("camera.cfg:17:", 0) == 0;
    }
    CHECK(numbered && car_line);
  }
  // An unterminated view is reported.
  {
    const auto config = parse_camera_config("view x\n rig chase\n");
    CHECK(config.views.size() == 1 && config.errors.size() == 1);
  }
  {
    const auto config = parse_camera_config(
        "view first\n dynamic 1\n rig mounted\n anchor seat\nend\n"
        "view second\n rig mounted\n anchor camera 2\nend\n"
        "view first\n dynamic_model longitudinal\nend\n"
        "free bind up 0x12 32\nfree bind up 256\nfree bind left 0\n"
        "free pause 0\nfree pause 2\nfree bind fast -1\n");
    CHECK(config.errors.size() == 3 && config.views.size() == 2);
    CHECK(config.views[0].dynamic && config.views[0].speed_model == CameraSpeed::Longitudinal);
    CHECK(!config.views[1].dynamic);
    CHECK(!config.free.pause && config.free.keys[FreeCameraConfig::Up].primary == 18);
    CHECK(config.free.keys[FreeCameraConfig::Up].alternate == 32);
    CHECK(config.free.keys[FreeCameraConfig::Left].primary == 0 &&
          config.free.keys[FreeCameraConfig::Left].alternate == 0);
  }
  {
    const float at[] = {0, 0, 0}, mount[] = {1, 2, 3};
    float eye[] = {0, 0, 7}, rotated[] = {7, 0, 0}, vertical[] = {0, 7, 0};
    camera_math::apply_attach(eye, at, mount);
    CHECK(near(eye[0], -1) && near(eye[1], -2) && near(eye[2], 4));
    camera_math::apply_attach(rotated, at, mount);
    CHECK(near(rotated[0], 4) && near(rotated[1], -2) && near(rotated[2], 1));
    camera_math::apply_attach(vertical, at, mount);
    CHECK(near(vertical[0], -1) && near(vertical[1], 4) && near(vertical[2], 2));
    CHECK(near(camera_math::speed_zoom(20, 5), .08f));
    CHECK(near(camera_math::speed_zoom(-10, 0), -.03f));
    CHECK(near(camera_math::speed_zoom(0, 0), 0.f));
  }
  // Speed widening: none below `from`, `max` from `to`, never more.
  {
    using camera_math::dynamic_fov;
    CHECK(near(dynamic_fov(10, 30, 250, 8), 0.f));
    CHECK(near(dynamic_fov(140, 30, 250, 8), 4.f));
    CHECK(near(dynamic_fov(250, 30, 250, 8), 8.f));
    CHECK(near(dynamic_fov(400, 30, 250, 8), 8.f));
    CHECK(near(dynamic_fov(400, 250, 30, 8), 0.f));
    CHECK(near(camera_math::approach(0.f, 5.f), 0.f));
    CHECK(camera_math::approach(1.f, 5.f) > .99f);
  }
  if (failures) {
    std::fprintf(stderr, "%d failure(s)\n", failures);
    return 1;
  }
  std::printf("camera_config: ok\n");
  return 0;
}
