#include "slrr/camera_config.hpp"

#include "camera_config_default.hpp"  // generated from patch/system/camera.cfg

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <string_view>

namespace slrr {
namespace {

std::string lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text;
}

// Whitespace-separated words, without `#`, `;` or `//` comments.
std::vector<std::string> words(const std::string& line) {
  std::string text = line;
  for (const char* mark : {"#", ";", "//"})
    if (const auto at = text.find(mark); at != std::string::npos) text.erase(at);
  std::istringstream in(text);
  std::vector<std::string> out;
  for (std::string word; in >> word;) out.push_back(word);
  return out;
}

bool number(const std::string& text, float& out) {
  char* end = nullptr;
  const float value = std::strtof(text.c_str(), &end);
  if (end == text.c_str() || *end || !std::isfinite(value)) return false;
  out = value;
  return true;
}

// `x,y,z`, or three separate words.
bool vector3(const std::vector<std::string>& w, size_t at, std::array<float, 3>& out) {
  std::vector<std::string> parts;
  for (size_t i = at; i < w.size(); ++i) {
    std::string item = w[i];
    size_t start = 0;
    for (size_t comma; (comma = item.find(',', start)) != std::string::npos; start = comma + 1)
      parts.push_back(item.substr(start, comma - start));
    parts.push_back(item.substr(start));
  }
  parts.erase(std::remove(parts.begin(), parts.end(), std::string()), parts.end());
  if (parts.size() != 3) return false;
  std::array<float, 3> v{};
  for (int i = 0; i < 3; ++i)
    if (!number(parts[i], v[i])) return false;
  out = v;
  return true;
}

bool anchor(const std::vector<std::string>& w, CameraView& view) {
  static const std::pair<const char*, CameraAnchor> kNames[] = {
      {"origin", CameraAnchor::Origin}, {"center", CameraAnchor::Center},
      {"seat", CameraAnchor::Seat},     {"seats", CameraAnchor::Seats},
      {"camera", CameraAnchor::Camera}, {"hood", CameraAnchor::Hood},
      {"front", CameraAnchor::Front},   {"rear", CameraAnchor::Rear},
      {"wheel", CameraAnchor::Wheel},   {"top", CameraAnchor::Top},
  };
  if (w.size() < 2) return false;
  const auto name = lower(w[1]);
  for (const auto& [text, value] : kNames) {
    if (name != text) continue;
    if (value == CameraAnchor::Camera) {
      float index = 0;
      if (w.size() != 3 || !number(w[2], index) || index < 0 || index > 63) return false;
      view.camera_index = static_cast<int>(index);
    } else if (w.size() != 2) {
      return false;
    }
    view.anchor = value;
    return true;
  }
  return false;
}

// One view key. False: unknown key or bad value; the view is unchanged.
bool view_key(const std::vector<std::string>& w, CameraView& view) {
  const auto key = lower(w[0]);
  float a = 0, b = 0;
  const auto one = [&](float& out, float low, float high) {
    if (w.size() != 2 || !number(w[1], a) || a < low || a > high) return false;
    out = a;
    return true;
  };
  const auto two = [&](float& x, float& y, float low, float high) {
    if (w.size() != 3 || !number(w[1], a) || !number(w[2], b) || a < low || a > high ||
        b < low || b > high)
      return false;
    x = a;
    y = b;
    return true;
  };
  const auto flag = [&](bool& out) {
    float v = 0;
    if (!one(v, 0, 1)) return false;
    out = v >= .5f;
    return true;
  };
  if (key == "rig") {
    if (w.size() != 2) return false;
    const auto rig = lower(w[1]);
    if (rig == "chase") view.rig = CameraRig::Chase;
    else if (rig == "mounted") view.rig = CameraRig::Mounted;
    else return false;
    return true;
  }
  if (key == "anchor") return anchor(w, view);
  if (key == "offset") return vector3(w, 1, view.offset);
  if (key == "look") {
    std::array<float, 3> v{};
    if (!vector3(w, 1, v) || v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 1e-6f) return false;
    view.look = v;
    return true;
  }
  if (key == "back") {
    if (w.size() != 2) return false;
    view.back = lower(w[1]);
    return true;
  }
  if (key == "fov") return one(view.fov, .1f, 4.f);
  if (key == "dynamic") {
    if (!flag(view.dynamic)) return false;
    view.dynamic_explicit = true;
    return true;
  }
  if (key == "dynamic_model" && w.size() == 2) {
    const auto model = lower(w[1]);
    if (model == "longitudinal") view.speed_model = CameraSpeed::Longitudinal;
    else if (model == "curve") view.speed_model = CameraSpeed::Curve;
    else return false;
    return true;
  }
  if (key == "roll") return one(view.roll, 0, 1);
  if (key == "level") return flag(view.level);
  if (key == "znear") return one(view.znear, .01f, 2.f);
  if (key == "orbit") return two(view.orbit_yaw, view.orbit_pitch, 0, 180);
  if (key == "return") return one(view.return_delay, 0, 60);
  if (key == "spring") return two(view.spring_hz, view.spring_damping, 0, 10);
  if (key == "resist") return one(view.orbit_resist, 0, 1);
  if (key == "hold") return one(view.orbit_hold, 0, 1);
  if (key == "mouse") return one(view.orbit_mouse, .0001f, .02f);
  if (key == "hide_head") return flag(view.hide_head);
  if (key == "distance") return one(view.distance, .1f, 10.f);
  if (key == "height") return one(view.height, -5.f, 20.f);
  if (key == "focus") return one(view.focus, -5.f, 10.f);
  if (key == "stiffness") return one(view.stiffness, .1f, 100.f);
  if (key == "accel_reach") return one(view.accel_reach, 0, 2.f);
  if (key == "shake") return one(view.shake, 0, 10.f);
  return false;
}

bool free_key(const std::vector<std::string>& w, FreeCameraConfig& free) {
  if (w.size() < 3) return false;
  const auto key = lower(w[1]);
  if (key == "bind" && (w.size() == 4 || w.size() == 5)) {
    static constexpr std::array<std::string_view, FreeCameraConfig::Count> actions{
        "forward", "backward", "left", "right", "up", "down", "roll_left", "roll_right",
        "fast", "slow", "reset"};
    const auto found = std::find(actions.begin(), actions.end(), lower(w[2]));
    if (found == actions.end()) return false;
    const auto scan = [](const std::string& token, int& result) {
      char* end = nullptr;
      const auto code = std::strtol(token.c_str(), &end, token.starts_with("0x") ? 16 : 10);
      if (end == token.c_str() || *end || code < 0 || code > 255) return false;
      result = int(code);
      return true;
    };
    FreeCameraConfig::Binding binding;
    if (!scan(w[3], binding.primary) || (w.size() == 5 && !scan(w[4], binding.alternate)))
      return false;
    free.keys[size_t(found - actions.begin())] = binding;
    return true;
  }
  float a = 0, b = 0;
  const bool first = number(w[2], a);
  if (!first) return false;
  if (key == "pause" && w.size() == 3 && (a == 0.f || a == 1.f)) {
    free.pause = a == 1.f;
    return true;
  }
  if (key == "fov") {
    if (w.size() != 4 || !number(w[3], b) || a < 1.f || b > 170.f || b <= a) return false;
    free.fov_min = a;
    free.fov_max = b;
    return true;
  }
  if (w.size() != 3 || a <= 0.f) return false;
  if (key == "speed") free.speed = a;
  else if (key == "fast") free.fast = a;
  else if (key == "slow") free.slow = a;
  else if (key == "mouse") free.mouse = a;
  else if (key == "roll_rate") free.roll_rate = a;
  else return false;
  return true;
}

}  // namespace

const CameraView* CameraConfig::find(const std::string& name) const {
  const int i = index(name);
  return i >= 0 ? &views[static_cast<size_t>(i)] : nullptr;
}

int CameraConfig::index(const std::string& name) const {
  const auto key = lower(name);
  for (size_t i = 0; i < views.size(); ++i)
    if (views[i].name == key) return static_cast<int>(i);
  return -1;
}

const std::string& camera_config_default_text() {
  static const std::string text = kCameraConfigDefault;
  return text;
}

CameraConfig parse_camera_config(const std::string& text) {
  CameraConfig config;
  std::istringstream in(text);
  CameraView* view = nullptr;
  int line_number = 0;
  const auto fail = [&](const std::string& line) {
    config.errors.push_back("camera.cfg:" + std::to_string(line_number) + ": " + line);
  };
  for (std::string line; std::getline(in, line);) {
    ++line_number;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const auto w = words(line);
    if (w.empty()) continue;
    const auto key = lower(w[0]);
    if (view) {
      if (key == "end" && w.size() == 1) view = nullptr;
      else if (!view_key(w, *view)) fail(line);
      continue;
    }
    float a = 0, b = 0;
    if (key == "view" && w.size() == 2) {
      const auto name = lower(w[1]);
      if (name == "turn") { fail(line); continue; }  // reserved by `back turn`
      const int existing = config.index(name);
      if (existing >= 0) {
        view = &config.views[static_cast<size_t>(existing)];  // a later block amends it
      } else {
        config.views.push_back({});
        view = &config.views.back();
        view->name = name;
      }
    } else if (key == "cycle" || key == "special") {
      auto& list = key == "cycle" ? config.cycle : config.special;
      list.clear();
      for (size_t i = 1; i < w.size(); ++i) list.push_back(lower(w[i]));
    } else if (key == "transition" && w.size() == 2 && number(w[1], a) && a >= 0 && a <= 5) {
      config.transition = a;
    } else if (key == "dynamic_max" && w.size() == 2 && number(w[1], a) && a >= 0 && a <= 60) {
      config.dynamic_max = a;
    } else if (key == "dynamic_speed" && w.size() == 3 && number(w[1], a) && number(w[2], b) &&
               a >= 0 && b > a) {
      config.dynamic_from = a;
      config.dynamic_to = b;
    } else if (key == "dynamic_rate" && w.size() == 2 && number(w[1], a) && a > 0) {
      config.dynamic_rate = a;
    } else if (key == "shake_bump" && w.size() == 2 && number(w[1], a) && a >= 0 && a <= 10) {
      config.shake_bump = a;
    } else if (key == "shake_threshold" && w.size() == 2 && number(w[1], a) && a >= 0) {
      config.shake_threshold = a;
    } else if (key == "free" && free_key(w, config.free)) {
    } else {
      fail(line);
    }
  }
  if (view) config.errors.push_back("camera.cfg: view " + view->name + " has no end");
  // Resolve defaults after all amendment blocks. Even a renamed interior
  // uses the fixed lens unless the author has explicitly requested motion.
  for (auto& v : config.views) {
    if (!v.dynamic_explicit && v.rig == CameraRig::Mounted)
      v.dynamic = v.anchor != CameraAnchor::Seat && v.anchor != CameraAnchor::Seats &&
                  v.anchor != CameraAnchor::Camera;
    if (v.speed_model == CameraSpeed::Automatic)
      v.speed_model = v.rig == CameraRig::Chase ? CameraSpeed::Longitudinal : CameraSpeed::Curve;
  }
  // A list names only views that exist.
  for (auto* list : {&config.cycle, &config.special}) {
    for (const auto& name : *list)
      if (!config.find(name)) config.errors.push_back("camera.cfg: no view " + name);
    list->erase(std::remove_if(list->begin(), list->end(),
                               [&](const std::string& n) { return !config.find(n); }),
                list->end());
  }
  for (const auto& v : config.views)
    if (!v.back.empty() && v.back != "turn" && !config.find(v.back))
      config.errors.push_back("camera.cfg: view " + v.name + " looks back at no view " + v.back);
  return config;
}

void camera_math::apply_attach(float* eye, const float* at, const float* attach, float roll) {
  if (attach[0] == 0.f && attach[1] == 0.f && attach[2] == 0.f) return;
  const float x = at[0] - eye[0], y = at[1] - eye[1], z = at[2] - eye[2];
  const float flat = std::hypot(x, z), length = std::hypot(flat, y);
  if (!(length > 1e-6f)) return;
  const float rx = flat > 1e-6f ? -z / flat : 1.f, rz = flat > 1e-6f ? x / flat : 0.f;
  const float forward[] = {x / length, y / length, z / length};
  const float right[] = {rx, 0, rz};
  const float up[] = {-rz * forward[1], flat / length, rx * forward[1]};
  const float lateral = attach[0] * std::cos(roll) + attach[1] * std::sin(roll);
  const float height = attach[1] * std::cos(roll) - attach[0] * std::sin(roll);
  for (int i = 0; i < 3; ++i)
    eye[i] += forward[i] * attach[2] - right[i] * lateral - up[i] * height;
}

}  // namespace slrr
