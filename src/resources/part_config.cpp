#include "slrr/part_config.hpp"
#include "slrr/rpk_index.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace slrr {
namespace {
PartMatrix identity() {
  PartMatrix m{};
  m[0] = m[5] = m[10] = m[15] = 1;
  return m;
}
std::vector<std::string> words(std::string line) {
  size_t cut = line.size();
  for (const char *marker : {"#", ";", "//"})
    cut = std::min(cut, line.find(marker));
  line.resize(cut);
  std::istringstream input(line);
  std::vector<std::string> out;
  for (std::string word; input >> word;)
    out.push_back(word);
  return out;
}
float number(const std::vector<std::string> &t, size_t index) {
  if (index >= t.size())
    throw std::runtime_error("missing number");
  size_t used = 0;
  float value = std::stof(t[index], &used);
  if (used != t[index].size() || !std::isfinite(value))
    throw std::runtime_error("invalid finite number");
  return value;
}
int integer(const std::vector<std::string> &t, size_t index) {
  float value = number(t, index);
  if (value < 0 || value > 16777215 || std::floor(value) != value)
    throw std::runtime_error("invalid slot/category integer");
  return static_cast<int>(value);
}
PartPose pose(const std::vector<std::string> &t, size_t offset = 1) {
  PartPose result;
  for (size_t i = 0; i < 3; i++) {
    result.position[i] = number(t, offset + i);
    result.rotation[i] = number(t, offset + 3 + i);
  }
  return result;
}
} // namespace

PartMatrix part_matrix_multiply(const PartMatrix &a, const PartMatrix &b) {
  PartMatrix out{};
  for (int c = 0; c < 4; c++)
    for (int r = 0; r < 4; r++)
      for (int k = 0; k < 4; k++)
        out[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
  return out;
}
PartMatrix part_pose_matrix(const PartPose &p) {
  auto y = identity(), x = identity(), z = identity();
  float cy = std::cos(p.rotation[0]), sy = std::sin(p.rotation[0]);
  float cp = std::cos(p.rotation[1]), sp = std::sin(p.rotation[1]);
  float cr = std::cos(p.rotation[2]), sr = std::sin(p.rotation[2]);
  y[0] = cy;
  y[2] = -sy;
  y[8] = sy;
  y[10] = cy;
  x[5] = cp;
  x[6] = sp;
  x[9] = -sp;
  x[10] = cp;
  z[0] = cr;
  z[1] = sr;
  z[4] = -sr;
  z[5] = cr;
  auto out = part_matrix_multiply(part_matrix_multiply(y, x), z);
  for (int i = 0; i < 3; i++)
    out[12 + i] = p.position[i];
  return out;
}
PartMatrix part_matrix_inverse_rigid(const PartMatrix &m) {
  auto out = identity();
  for (int c = 0; c < 3; c++)
    for (int r = 0; r < 3; r++)
      out[c * 4 + r] = m[r * 4 + c];
  for (int r = 0; r < 3; r++)
    out[12 + r] = -(out[r] * m[12] + out[4 + r] * m[13] + out[8 + r] * m[14]);
  return out;
}
float cockpit_needle_angle(const CockpitNeedle &needle, double value) {
  if (!std::isfinite(value))
    value = 0;
  float angle = static_cast<float>(value) * needle.factor + needle.offset;
  if (angle < needle.low)
    angle = needle.low;
  else if (angle > needle.high)
    angle = needle.high;
  return std::isfinite(angle) ? angle : needle.offset;
}
bool part_parked_spring_length(float rest, float minimum, float maximum,
                               float force, float mass_on_wheel,
                               float &length) {
  if (!(force > 0.f && rest > 0.f) || !std::isfinite(mass_on_wheel))
    return false;
  const float low = minimum > 0.f ? minimum : 0.f;
  const float high = maximum > 0.f ? maximum : rest;
  const float sag = mass_on_wheel * 9.81f / force;
  length = std::clamp(rest - sag, low, high);
  return true;
}

namespace {
std::string lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text;
}
// `slotrole <role> [corner]` (#535). The corner is 1-4 or fl/fr/rl/rr.
bool parse_slot_role(const std::vector<std::string> &t, PartCornerRole &role,
                     int &corner) {
  if (t.size() < 2 || t.size() > 3)
    return false;
  static const std::pair<const char *, PartCornerRole> roles[] = {
      {"brake", PartCornerRole::Brake},     {"suspension", PartCornerRole::Suspension},
      {"damper", PartCornerRole::Damper},   {"spring", PartCornerRole::Spring},
      {"arm", PartCornerRole::Arm},         {"none", PartCornerRole::Ignore}};
  const auto name = lower(t[1]);
  role = PartCornerRole::Unknown;
  for (const auto &[text, value] : roles)
    if (name == text)
      role = value;
  if (role == PartCornerRole::Unknown)
    return false;
  corner = -1;
  if (t.size() == 3) {
    static const char *names[] = {"fl", "fr", "rl", "rr"};
    const auto word = lower(t[2]);
    for (int i = 0; i < 4; ++i)
      if (word == names[i] || word == std::to_string(i + 1))
        corner = i;
    if (corner < 0)
      return false;
  }
  return true;
}
// The SLRR method's exponents: 0.666 for surfaces, 0.667 for wings.
bool slrr_method(const PartWing &wing) {
  return std::abs(wing.exponent - .6665f) < .002f;
}
} // namespace

bool part_wing_is_airfoil(const PartWing &wing) {
  return wing.type == 5 || (wing.type == 4 && std::abs(wing.exponent - .667f) < 5e-4f);
}

float part_wing_area(const PartWing &wing) {
  if (slrr_method(wing))
    return wing.area / (part_wing_is_airfoil(wing) ? 90.f : 30.f);
  return wing.area / 1.27f;
}

bool part_slot_matrix(const PartConfig &config, const PartSlot &slot,
                      PartMatrix &matrix) {
  PartMatrix frame = identity();
  if (slot.type == 11) {
    if (!config.has_steering)
      return false;
    frame = part_pose_matrix(config.steering);
  } else if ((slot.type >= 101 && slot.type <= 199) ||
             (slot.type >= 201 && slot.type <= 204) ||
             (slot.type >= 301 && slot.type <= 304)) {
    int wheel = slot.type % 100 - 1;
    if (wheel < 0 || static_cast<size_t>(wheel) >= config.wheels.size())
      return false;
    frame = part_pose_matrix(config.wheels[wheel]);
  } else if (slot.type >= 500) {
    // Einvagen hangs the front spring on slottype 501, the upper-arm
    // locator whose slot id is 501. The wheel-body codes stop at 304.
    const PartSlot *locator = nullptr;
    for (const auto &other : config.slots)
      if (other.id == slot.type && other.type < 500) {
        locator = &other;
        break;
      }
    if (!locator || !part_slot_matrix(config, *locator, frame))
      return false;
  } else if (slot.type != 0)
    return false;
  matrix = part_matrix_multiply(frame, part_pose_matrix(slot.pose));
  return true;
}

PartConfig parse_part_config(const std::string &source,
                             const RpkIndex *resources, int owner_pack) {
  PartConfig out;
  std::istringstream input(source);
  std::string raw;
  size_t line = 0;
  uint32_t deformable = 0;
  PartPose deformable_pose;
  bool have_spring = false;
  // The wheel whose `render` lines are still open. Slot and stock lines
  // close it, so a body render is never tagged as a wheel.
  int open_wheel = -1;
  float spring[3] = {0.29f, 0.1f, 0.05f};
  float wheel_radius = 0.f;
  float wheel_mass = 0.f;
  auto rid = [&](const std::string &text) {
    std::string word = text;
    if (!word.empty() && (word.back() == 'r' || word.back() == 'R'))
      word.pop_back();
    size_t used = 0;
    unsigned long long value = std::stoull(word, &used, 0);
    if (used != word.size() || value > UINT32_MAX)
      throw std::runtime_error("invalid resource reference");
    return resources ? resources->resolve_embedded_id(
                           owner_pack, static_cast<uint32_t>(value))
                     : static_cast<uint32_t>(value);
  };
  while (std::getline(input, raw)) {
    ++line;
    auto t = words(raw);
    if (t.empty())
      continue;
    std::string command = t[0];
    std::transform(
        command.begin(), command.end(), command.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    try {
      if (command == "eof")
        break;
      if (command.starts_with("osd_")) {
        constexpr const char *names[] = {"osd_gauge", "osd_rpmpin", "osd_spdpin",
            "osd_rpm", "osd_speed", "osd_gear", "osd_mileage", "osd_hbrake",
            "osd_damage", "osd_nos", "osd_turbo", "osd_abs", "osd_asr"};
        const auto field = std::find(std::begin(names), std::end(names), command);
        if (field == std::end(names)) continue;
        const size_t slot = static_cast<size_t>(field - std::begin(names));
        HudElement item;
        const auto raw_id = std::stoull(t.at(1), nullptr, 0);
        if (raw_id > UINT32_MAX) continue;
        item.resource = raw_id == 0 || raw_id == UINT32_MAX ? 0 : rid(t[1]);
        for (size_t i = 0; i < item.position.size(); ++i)
          item.position[i] = std::stof(t.at(i + 2));
        if (slot == size_t(HudSlot::RpmPin) || slot == size_t(HudSlot::SpeedPin)) {
          for (size_t i = 0; i < item.needle.size(); ++i)
            item.needle[i] = std::stof(t.at(i + 5));
        } else if (slot >= size_t(HudSlot::Rpm) && slot <= size_t(HudSlot::Mileage)) {
          if (t.size() > 5) item.color = static_cast<uint32_t>(std::stoull(t[5], nullptr, 0));
          if (t.size() > 6) item.format = t[6];
        }
        if (std::all_of(item.position.begin(), item.position.end(), [](float n) { return std::isfinite(n); }) &&
            std::all_of(item.needle.begin(), item.needle.end(), [](float n) { return std::isfinite(n); })) {
          item.defined = true;
          out.hud[slot] = std::move(item);
        }
      } else if (command == "cockpit_rpm" || command == "cockpit_speed") {
        // The original scanner keeps the defaults of every field after the
        // first it cannot read. Without a render id there is no pin to draw,
        // so a line shorter than the pose and id is reported as unknown.
        if (t.size() < 8) {
          out.unknown.push_back(raw);
          continue;
        }
        const bool rpm = command == "cockpit_rpm";
        CockpitNeedle item;
        item.factor = rpm ? -0.0005f : -0.02f;
        item.pose = pose(t);
        item.resource = rid(t[7]);
        float *fields[] = {&item.offset, &item.factor, &item.low, &item.high};
        for (size_t i = 0; i < 4 && 8 + i < t.size(); ++i)
          *fields[i] = number(t, 8 + i);
        item.defined = item.resource != 0;
        out.cockpit[static_cast<size_t>(rpm ? CockpitGauge::Rpm : CockpitGauge::Speed)] = item;
      } else if (command == "slot") {
        open_wheel = -1;
        PartSlot slot;
        slot.pose = pose(t);
        // PE sscanf "%f %f %f %f %f %f %d": a missing id stays 0.
        // Duhen SunStrip 1.8 and 2.2 omit it on the FR shock line. Rejecting
        // the whole cfg dropped those two cars, and every later catalog
        // click loaded the chassis two slots earlier.
        if (t.size() > 7)
          slot.id = integer(t, 7);
        if (std::any_of(out.slots.begin(), out.slots.end(),
                        [&](const auto &prior) { return prior.id == slot.id; }))
          throw std::runtime_error("duplicate slot ID");
        out.slots.push_back(slot);
      } else if (command == "attach" || command == "compatible") {
        if (out.slots.empty())
          throw std::runtime_error("attachment before slot");
        PartSlotLink link{rid(t.at(1)), integer(t, 2)};
        (command == "attach" ? out.slots.back().attach
                             : out.slots.back().compatible)
            .push_back(link);
      } else if (command == "slottype") {
        if (out.slots.empty())
          throw std::runtime_error("slottype before slot");
        out.slots.back().type = integer(t, 1);
      } else if (command == "slotrole") {
        // #535, an OpenSLRR extension: a malformed line is reported as
        // unknown and never invalidates the cfg.
        PartCornerRole role = PartCornerRole::Unknown;
        int corner = -1;
        if (!out.slots.empty() && parse_slot_role(t, role, corner)) {
          out.slots.back().role = role;
          out.slots.back().role_corner = corner;
        } else {
          out.unknown.push_back(raw);
        }
      } else if (!out.slots.empty() &&
                 ((command == "flap" && t.size() >= 12) ||
                  (t.size() == 11 &&
                 (std::isdigit(static_cast<unsigned char>(command[0])) ||
                  command[0] == '-' || command[0] == '+' ||
                  command[0] == '.')))) {
        PartSlot &slot = out.slots.back();
        // Stock CFGs prefix the hinge parameters with `flap`. Older
        // files may contain the same eleven numbers without the keyword.
        const size_t first = command == "flap" ? 1 : 0;
        for (int i = 0; i < 3; ++i) {
          slot.flap_pivot[i] = number(t, first + i);
          slot.flap_axis[i] = number(t, first + 3 + i);
          slot.flap_dir[i] = number(t, first + 6 + i);
        }
        slot.flap_lo = number(t, first + 9);
        slot.flap_hi = number(t, first + 10);
        slot.has_flap = true;
      } else if (command == "type") {
        have_spring = false;
        wheel_radius = 0.f;
        wheel_mass = t.size() >= 2 ? number(t, 1) : 0.f;
        if (wheel_mass < 0.f)
          throw std::runtime_error("wheel mass must be non-negative");
        if (t.size() >= 4 && (t[2] == "sphere" || t[2] == "Sphere")) {
          wheel_radius = number(t, 3);
          if (wheel_radius <= 0.f)
            throw std::runtime_error("wheel radius must be positive");
        }
      } else if (command == "spring") {
        for (int i = 0; i < 3; ++i)
          spring[i] = number(t, static_cast<size_t>(i + 1));
        if (spring[0] <= 0.f || spring[1] <= 0.f || spring[2] <= 0.f)
          throw std::runtime_error("spring components must be positive");
        have_spring = true;
      } else if (command == "wheel") {
        out.wheels.push_back(pose(t));
        out.wheel_steering.push_back(t.size() > 7 ? number(t, 7) : 0.f);
        PartWheelSpring spec;
        spec.radius = wheel_radius;
        spec.mass = wheel_mass;
        if (have_spring) {
          spec.base = spring[0];
          spec.travel = spring[1];
          spec.damping = spring[2];
          spec.authored = true;
        }
        out.wheel_springs.push_back(spec);
        open_wheel = static_cast<int>(out.wheels.size()) - 1;
      } else if (command == "maxsteer") {
        open_wheel = -1;
        out.max_steer = number(t, 1);
        out.ackermann_length = t.size() > 2 ? number(t, 2) : 0.f;
      } else if (command == "brakepower" && t.size() > 2) {
        open_wheel = -1;
        out.brake_power = number(t, 1);
        out.handbrake_power = number(t, 2);
      } else if (command == "enginepower" && t.size() > 6) {
        open_wheel = -1;
        out.brake_inertia = number(t, 6);
      } else if (command == "ext_camera" && t.size() >= 6) {
        // Vectors are comma-joined tokens: "0,1.8,0".
        const auto vector = [&](size_t i, std::array<float, 3> &v) {
          float x = 0, y = 0, z = 0;
          if (std::sscanf(t[i].c_str(), "%f,%f,%f", &x, &y, &z) != 3) return false;
          v = {x, y, z};
          return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
        };
        PartConfig::ExtCamera camera;
        camera.fov = number(t, 1);
        camera.distance = number(t, 5);
        camera.set = vector(2, camera.move) && vector(3, camera.look) && vector(4, camera.attach) &&
                     std::isfinite(camera.fov) && std::isfinite(camera.distance) &&
                     camera.fov > 0 && camera.distance > 0;
        if (camera.set) out.ext_camera = camera;
      } else if (command == "camera" && t.size() >= 7) {
        open_wheel = -1;
        out.cameras.push_back(pose(t));
      } else if (command == "steering") {
        open_wheel = -1;
        out.steering = pose(t);
        out.has_steering = true;
      } else if (command == "seat") {
        open_wheel = -1;
        out.seat = pose(t);
        out.has_seat = true;
      } else if (command == "pedals" && t.size() >= 4) {
        open_wheel = -1;
        for (int i = 0; i < 3; ++i) out.pedals[i] = number(t, 1 + i);
        out.has_pedals = true;
      } else if (command == "shifter" && t.size() >= 4) {
        open_wheel = -1;
        for (int i = 0; i < 3; ++i) out.shifter[i] = number(t, 1 + i);
      } else if (command == "sfx_loop" && t.size() >= 2) {
        open_wheel = -1;
        out.sfx_loop = rid(t[1]);
      } else if (command == "stockpart") {
        open_wheel = -1;
        out.stock.push_back(rid(t.at(1)));
      } else if (command == "render") {
        PartRender render;
        render.resource = rid(t.at(1));
        render.wheel = open_wheel;
        if (t.size() == 5)
          for (int i = 0; i < 3; i++)
            render.pose.position[i] = number(t, 2 + i);
        else if (t.size() > 2)
          render.pose = pose(t, 2);
        out.renders.push_back(render);
      } else if (command == "rendertypes" && !out.renders.empty()) {
        const auto count = static_cast<size_t>(integer(t, 1));
        if (count <= t.size() - 2) {
          std::vector<uint32_t> variants;
          for (size_t i = 0; i < count; ++i) {
            const auto id = rid(t[i + 2]);
            variants.push_back((id & 0xffffu) != 0 ? id : 0);
          }
          out.renders.back().variants = std::move(variants);
        }
      } else if (command == "colors" && !out.renders.empty()) {
        for (size_t i = 2; i < t.size(); ++i)
          out.renders.back().colors.push_back(
              static_cast<uint32_t>(std::stoul(t[i], nullptr, 0)) & 0xffffffu);
      } else if (command == "deformable") {
        open_wheel = -1;
        deformable = rid(t.at(1));
        if (t.size() > 2)
          deformable_pose = pose(t, 2);
      } else if (command == "flags" && !out.renders.empty())
        out.renders.back().flags |= static_cast<uint32_t>(integer(t, 1));
      else if (command == "lods") {
        out.lod_sizes.clear();
        for (size_t i = 2; i < t.size(); ++i) out.lod_sizes.push_back(number(t, i));
        if (!std::is_sorted(out.lod_sizes.begin(), out.lod_sizes.end())) out.lod_sizes.clear();
      } else if (command == "lod" && !out.renders.empty()) {
        out.renders.back().lod_level = integer(t, 1);
        out.renders.back().lod_last = t.size() > 2 ? integer(t, 2) : out.renders.back().lod_level;
      } else if (command == "linked" && !out.renders.empty()) {
        PartLink link;
        link.first = integer(t, 1);
        if (t.size() > 2)
          link.second = integer(t, 2);
        if (t.size() > 3) {
          link.parent_slot = integer(t, 3);
          link.filter = true;
        }
        out.renders.back().links.push_back(link);
      }       else if (command == "mesh") {
        open_wheel = -1;
        out.mesh = rid(t.at(1));
      } else if (command == "texture") {
        open_wheel = -1;
        out.texture = rid(t.at(1));
      } else if (command == "category") {
        open_wheel = -1;
        out.category = integer(t, 1);
      } else if (command == "body" && t.size() >= 8) {
        open_wheel = -1;
        PartBody body;
        body.pose = pose(t);
        body.mass = number(t, 7);
        if (body.mass < 0.f)
          throw std::runtime_error("body mass must be non-negative");
        if (t.size() > 8) {
          std::string shape = t[8];
          std::transform(shape.begin(), shape.end(), shape.begin(),
                         [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
          // A malformed shape keeps the body and its mass without collision
          // geometry, as unknown shapes always have; the line is reported as
          // unknown rather than as an error, which would invalidate the CFG.
          const auto positive = [&](size_t index, float& value) {
            if (index >= t.size()) return false;
            try {
              value = number(t, index);
            } catch (const std::exception&) {
              return false;
            }
            return std::isfinite(value) && value > 0.f;
          };
          if (shape == "box") {
            if (positive(9, body.box_half[0]) && positive(10, body.box_half[1]) &&
                positive(11, body.box_half[2]))
              body.shape = PartBodyShape::Box;
            else
              out.unknown.push_back(raw);
          } else if (shape == "sphere") {
            if (positive(9, body.sphere_radius))
              body.shape = PartBodyShape::Sphere;
            else
              out.unknown.push_back(raw);
          } else {
            auto extension = std::filesystem::path(t[8]).extension().string();
            std::transform(extension.begin(), extension.end(), extension.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (extension == ".scx") {
              body.shape = PartBodyShape::Mesh;
              body.collision_mesh = t[8];
            }
          }
        }
        out.bodies.push_back(body);
        out.mass += body.mass;
        if (out.main_body < 0)
          out.main_body = static_cast<int>(out.bodies.size()) - 1;
      } else if (command == "bone") {
        // The body before a `bone` line becomes the main body (#555).
        if (!out.bodies.empty())
          out.main_body = static_cast<int>(out.bodies.size()) - 1;
      } else if (command == "wing") {
        // EXE sscanf "%d %f..." (0x4443C0): the values after the first one
        // that fails keep their defaults, so a malformed line never
        // invalidates the part. Fields after the exponent are read but unused.
        float value[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
        size_t parsed = 0;
        for (; parsed < std::size(value) && parsed + 1 < t.size(); ++parsed) {
          try {
            value[parsed] = number(t, parsed + 1);
          } catch (const std::exception &) {
            break;
          }
        }
        if (parsed > 0 && std::floor(value[0]) == value[0] &&
            std::abs(value[0]) <= 65535 && out.wings.size() < 16) {
          PartWing wing;
          wing.type = static_cast<int>(value[0]);
          const float length = std::hypot(value[4], value[5], value[6]);
          for (size_t i = 0; i < 3; ++i) {
            wing.position[i] = value[1 + i];
            wing.normal[i] = length > 0.f ? value[4 + i] / length : 0.f;
          }
          wing.area = std::abs(value[7]);
          wing.suction = std::abs(value[8]);
          wing.exponent = value[9];
          out.wings.push_back(wing);
        }
      } else if (command == "nocollision" && !out.bodies.empty()) {
        out.bodies.back().collision = false;
        out.bodies.back().collision_mesh.clear();
      } else if (command == "name") {
        open_wheel = -1;
        for (size_t i = 1; i < t.size(); i++) {
          if (i > 1)
            out.name += ' ';
          out.name += t[i];
        }
      } else
        out.unknown.push_back(raw);
    } catch (const std::exception &e) {
      if (command.starts_with("osd_")) continue;
      // A malformed instrument line loses the pin, not the whole chassis.
      if (command.starts_with("cockpit_")) {
        out.unknown.push_back(raw);
        continue;
      }
      out.errors.push_back("line " + std::to_string(line) + " (" + command +
                           "): " + e.what());
    }
  }
  if (deformable) {
    out.render = deformable;
    out.render_pose = deformable_pose;
  } else if (!out.renders.empty()) {
    // The first render is the lo-res box. The catalog camera sits inside the
    // closest band, which is the last level (the deck and the bores).
    const PartRender *chosen = &out.renders[0];
    for (const auto &r : out.renders)
      if (!r.flags && r.wheel < 0 &&
          (chosen->flags || chosen->wheel >= 0 ||
           r.lod_level >= chosen->lod_level))
        chosen = &r;
    out.render = chosen->resource;
    out.render_pose = chosen->pose;
  }
  out.valid = out.errors.empty() && (!out.slots.empty() || out.render != 0);
  return out;
}

PartConfig load_part_config(const RpkIndex &resources, uint32_t resource) {
  PartConfig missing;
  missing.resource = resource;
  const std::string native = resources.payload_prop(resource, "native");
  std::istringstream properties(native);
  std::string kind, path;
  properties >> kind;
  std::getline(properties, path);
  size_t begin = path.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos)
    return missing;
  path = path.substr(begin);
  while (!path.empty() && std::isspace(static_cast<unsigned char>(path.back())))
    path.pop_back();
  if (kind != "car" && kind != "part")
    return missing;
  std::replace(path.begin(), path.end(), '\\', '/');
  std::ifstream input(std::filesystem::path(resources.game_root()) / path,
                      std::ios::binary);
  if (!input) {
    missing.errors.push_back("missing CFG: " + path);
    return missing;
  }
  std::ostringstream bytes;
  bytes << input.rdbuf();
  auto out = parse_part_config(bytes.str(), &resources,
                               RpkIndex::pack_from_full(resource));
  out.resource = resource;
  out.source = path;
  out.native_kind = kind;
  return out;
}

// --- Corner roles (#535) ---------------------------------------------------

const char *part_corner_role_name(PartCornerRole role) {
  switch (role) {
  case PartCornerRole::Brake: return "brake";
  case PartCornerRole::Suspension: return "suspension";
  case PartCornerRole::Damper: return "damper";
  case PartCornerRole::Spring: return "spring";
  case PartCornerRole::Arm: return "arm";
  case PartCornerRole::Ignore: return "none";
  default: return "unknown";
  }
}

const char *part_role_source_name(PartRoleSource source) {
  switch (source) {
  case PartRoleSource::Cfg: return "slotrole";
  case PartRoleSource::PartClass: return "part class";
  case PartRoleSource::SlotType: return "slottype";
  case PartRoleSource::StockSlot: return "stock slot id";
  default: return "none";
  }
}

PartCornerRole part_stock_slot_role(int slot_id, int &corner) {
  corner = -1;
  const int digit = slot_id % 10;
  if (slot_id < 0 || digit < 1 || digit > 4)
    return PartCornerRole::Unknown;
  PartCornerRole role = PartCornerRole::Unknown;
  switch (slot_id - digit) {
  case 110: role = PartCornerRole::Brake; break;
  case 120:
  case 130: role = PartCornerRole::Suspension; break;
  case 300: role = PartCornerRole::Damper; break;
  case 310: role = PartCornerRole::Spring; break;
  case 350: role = PartCornerRole::Arm; break;
  default: return PartCornerRole::Unknown;
  }
  corner = digit - 1;
  return role;
}

bool part_config_has_stock_corner_slots(const PartConfig &chassis) {
  int corner = -1;
  return std::any_of(chassis.slots.begin(), chassis.slots.end(), [&](const PartSlot &slot) {
    return part_stock_slot_role(slot.id, corner) != PartCornerRole::Unknown;
  });
}

namespace {
// The slottype that places a slot: its own, or a 5xx locator's (the slot of
// that id), followed once as part_slot_matrix does. 0 when unresolved.
int effective_slot_type(const PartConfig &chassis, const PartSlot &slot) {
  if (slot.type < 500)
    return slot.type;
  for (const auto &other : chassis.slots)
    if (other.id == slot.type && other.type < 500)
      return other.type;
  return 0;
}
bool wheel_code(int type) {
  return (type >= 101 && type <= 104) || (type >= 201 && type <= 204) ||
         (type >= 301 && type <= 304);
}
std::string corner_label(int corner) {
  static const char *names[] = {"FL", "FR", "RL", "RR"};
  return "corner " + std::to_string(corner + 1) +
         (corner >= 0 && corner < 4 ? std::string(" (") + names[corner] + ")" : std::string());
}
} // namespace

int part_slot_cfg_corner(const PartConfig &chassis, const PartSlot &slot,
                         PartRoleSource &source) {
  if (slot.role_corner >= 0) {
    source = PartRoleSource::Cfg;
    return slot.role_corner;
  }
  const int type = effective_slot_type(chassis, slot);
  if (wheel_code(type)) {
    source = PartRoleSource::SlotType;
    return type % 100 - 1;
  }
  source = PartRoleSource::None;
  return -1;
}

PartCornerLayout part_resolve_corners(const PartConfig &chassis,
                                      std::vector<PartCornerInput> installed) {
  PartCornerLayout out;
  std::stable_sort(installed.begin(), installed.end(),
                   [](const PartCornerInput &a, const PartCornerInput &b) { return a.slot < b.slot; });
  const int corners = static_cast<int>(std::min<size_t>(4, chassis.wheels.size()));
  for (const auto &input : installed) {
    const PartSlot *decl = nullptr;
    for (const auto &slot : chassis.slots)
      if (slot.id == input.slot) {
        decl = &slot;
        break;
      }
    int stock_corner = -1;
    const PartCornerRole stock_role = part_stock_slot_role(input.slot, stock_corner);
    PartCornerAssignment a;
    a.slot = input.slot;
    a.part = input.part;
    if (decl && decl->role != PartCornerRole::Unknown) {
      a.role = decl->role;
      a.role_source = PartRoleSource::Cfg;
    } else if (input.class_role != PartCornerRole::Unknown) {
      a.role = input.class_role;
      a.role_source = PartRoleSource::PartClass;
    } else if (stock_role != PartCornerRole::Unknown) {
      a.role = stock_role;
      a.role_source = PartRoleSource::StockSlot;
    }
    a.corner = decl ? part_slot_cfg_corner(chassis, *decl, a.corner_source) : -1;
    const bool wheel_slot = decl && a.corner_source == PartRoleSource::SlotType &&
                            effective_slot_type(chassis, *decl) < 200;
    const std::string label =
        "part " + (input.part.empty() ? std::string("?") : input.part) + " on slot " +
        std::to_string(input.slot);
    if (a.corner < 0 && stock_corner >= 0) {
      a.corner = stock_corner;
      a.corner_source = PartRoleSource::StockSlot;
    } else if (a.corner >= 0 && stock_corner >= 0 && a.corner != stock_corner &&
               a.role != PartCornerRole::Unknown && a.role != PartCornerRole::Ignore) {
      out.notes.push_back(label + ": its " + part_role_source_name(a.corner_source) +
                          " puts it on " + corner_label(a.corner) +
                          ", not the stock slot id's " + corner_label(stock_corner));
    }
    if (a.role == PartCornerRole::Ignore) {
      out.notes.push_back(label + ": ignored (slotrole none)");
      continue;
    }
    if (a.role == PartCornerRole::Unknown) {
      if (a.corner >= 0 && !wheel_slot)
        out.notes.push_back(label + " on " + corner_label(a.corner) +
                            ": ignored: no running-gear class (Brake, Suspension, "
                            "ShockAbsorber, Spring) or slotrole, so it is not in the "
                            "corner's unsprung mass");
      continue;
    }
    if (a.corner < 0) {
      out.notes.push_back(label + ": ignored: a " + part_corner_role_name(a.role) + " by its " +
                          part_role_source_name(a.role_source) +
                          ", but the slot names no corner (slottype " +
                          std::to_string(decl ? decl->type : 0) +
                          "); give it slottype 201-204 or `slotrole " +
                          part_corner_role_name(a.role) + " <1-4>`");
      continue;
    }
    if (a.corner >= corners) {
      out.notes.push_back(label + ": ignored: " + corner_label(a.corner) + " but the cfg has " +
                          std::to_string(chassis.wheels.size()) + " wheels");
      continue;
    }
    const auto corner = static_cast<size_t>(a.corner);
    switch (a.role) {
    case PartCornerRole::Brake: out.brakes[corner].push_back(a.slot); break;
    case PartCornerRole::Suspension: out.suspensions[corner].push_back(a.slot); break;
    case PartCornerRole::Damper:
    case PartCornerRole::Spring:
      out.dampers[corner].push_back(a.slot);
      out.halves[corner].push_back(a.slot);
      break;
    default: out.halves[corner].push_back(a.slot); break;
    }
    out.parts.push_back(std::move(a));
  }
  return out;
}

double part_corner_unsprung_parts(const PartCornerLayout &layout, size_t corner,
                                  bool live_axle,
                                  const std::function<double(int)> &mass) {
  if (corner >= layout.brakes.size())
    return 0.0;
  // Each group sums in ascending slot id from zero, so the stock layout
  // gives exactly #494's 111 + share x (121 + 131) + 0.5 x (301 + 311 + 351).
  double brake = 0, suspension = 0, half = 0;
  for (int slot : layout.brakes[corner]) brake += mass(slot);
  for (int slot : layout.suspensions[corner]) suspension += mass(slot);
  for (int slot : layout.halves[corner]) half += mass(slot);
  return brake + (live_axle ? 1.0 : .6) * suspension + .5 * half;
}

double part_corner_brake_mass(const PartCornerLayout &layout, size_t corner,
                              const std::function<double(int)> &mass) {
  if (corner >= layout.brakes.size())
    return 0.0;
  double brake = 0;
  for (int slot : layout.brakes[corner]) brake += mass(slot);
  return brake;
}

std::vector<std::string> part_corner_log_lines(const std::string &car,
                                               const PartCornerLayout &layout) {
  std::vector<std::string> lines;
  lines.reserve(layout.notes.size());
  for (const auto &note : layout.notes)
    lines.push_back("[parts] " + car + ": " + note);
  return lines;
}
} // namespace slrr
