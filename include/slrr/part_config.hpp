#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace slrr {
class RpkIndex;
using PartMatrix = std::array<float, 16>;
struct PartPose {
  std::array<float, 3> position{};
  std::array<float, 3> rotation{}; // yaw, pitch, roll in radians
};
enum class PartBodyShape : uint8_t {
  None,
  Box,
  Sphere,
  Mesh,
};
// One `body` line. Mass is kilograms; the pose is in the part's own frame.
// Box values are half extents and the sphere value is a radius, all in metres.
struct PartBody {
  PartPose pose;
  float mass = 0;
  PartBodyShape shape = PartBodyShape::None;
  std::array<float, 3> box_half{};
  float sphere_radius = 0.f;
  bool collision = true;
  std::string collision_mesh;
};
// `spring base travel damping` consumed by the next `wheel`. Missing lines
// keep the stock fallback (0.29, 0.10, 0.05). Radius comes from `type sphere`.
struct PartWheelSpring {
  float base = 0.29f;
  float travel = 0.1f;
  float damping = 0.05f;
  float radius = 0.f;
  // `type <kg> sphere R`. Zero keeps the massless ray spring.
  float mass = 0.f;
  bool authored = false;
};
// `wing type x y z nx ny nz area suction exponent`: one aerodynamic panel in
// the part's frame. As the MWM EXE's CFG handler (0x4443C0) does, the normal
// is stored normalised, the area and suction factor as magnitudes, and a
// missing exponent is 1. Only type 4 occurs in the stock CFGs.
struct PartWing {
  int type = 0;
  std::array<float, 3> position{};
  std::array<float, 3> normal{};
  float area = 0.f;
  float suction = 0.f;
  float exponent = 1.f;
};
struct PartSlotLink {
  uint32_t resource = 0;
  int slot = 0;
};
// Running-gear roles of the parts on a chassis's own slots (#535). Native
// physics groups them per corner for the unsprung mass, the wheel's spin
// inertia and the damper curve's default; see docs/vehicles/part-api.md.
enum class PartCornerRole : uint8_t {
  Unknown,
  Brake,       // counted whole in the unsprung mass; its rotor in the spin inertia
  Suspension,  // the arms and upright: six tenths (a live axle's end all of it)
  Damper,      // half; its ShockAbsorber.whats_inside picks the damper curve
  Spring,      // half
  Arm,         // another link on the corner (the stock lower arm): half
  Ignore,      // `slotrole none`: never counted
};
// Where a role or corner came from, most explicit first.
enum class PartRoleSource : uint8_t { None, Cfg, PartClass, SlotType, StockSlot };
struct PartSlot {
  int id = 0;
  int type = 0;
  // `slotrole <role> [corner]` after the slot (#535, OpenSLRR extension):
  // brake, suspension, damper, spring, arm or none, and the corner 1-4 (the
  // cfg's wheel order; also fl, fr, rl, rr). Unknown and -1 when absent.
  PartCornerRole role = PartCornerRole::Unknown;
  int role_corner = -1;
  PartPose pose;
  std::vector<PartSlotLink> attach;
  std::vector<PartSlotLink> compatible;
  // Bare 11-float line after the slot: pivot, axis, direction, closed, open.
  bool has_flap = false;
  float flap_pivot[3] = {};
  float flap_axis[3] = {};
  float flap_dir[3] = {};
  float flap_lo = 0.f;
  float flap_hi = 0.f;
};
// `linked a [b] [parentSlot]`. b == 0 is one anchor. The third value, when
// present, keeps the rule only for that parent slot. First match wins.
struct PartLink {
  int first = 0;
  int second = 0;
  int parent_slot = 0;
  bool filter = false;
};
struct PartRender {
  uint32_t resource = 0;
  std::vector<uint32_t> variants;
  PartPose pose;
  uint32_t flags = 0;
  // -1: always drawn. 0 lo-res, 1 hi-res, 2 extr-hi-res. Alternatives, not
  // layers.
  int lod_level = -1;
  int lod_last = -1;
  // A `render` line after `wheel` is that wheel's mesh. -1 is the body.
  int wheel = -1;
  // `colors N rgb...` on this render. The create string's seventh field
  // picks one: index modulo the count.
  std::vector<uint32_t> colors;
  std::vector<PartLink> links;
};
enum class HudSlot : size_t {
  Gauge, RpmPin, SpeedPin, Rpm, Speed, Gear, Mileage, Handbrake,
  Damage, Nitro, Turbo,
  // The ABS and ASR lamps (#446): build 606's `osd_abs` / `osd_asr`.
  Abs, Asr, Count
};
struct HudElement {
  bool defined = false;
  uint32_t resource = 0;
  std::array<float, 3> position{};
  std::array<float, 4> needle{}; // offset, radians per unit, lower/upper bounds
  uint32_t color = 0xffffffffu;
  std::string format;
};
using VehicleHudLayout = std::array<HudElement, static_cast<size_t>(HudSlot::Count)>;
// Chassis `cockpit_rpm` / `cockpit_speed` (#301): a 3D pin on the dashboard,
// distinct from the overlay `osd_rpmpin` / `osd_spdpin`. MWM build 606 reads
// `x y z yaw pitch roll render offset factor low high`
// (0x00444B60 rpm, 0x00444CB0 speed) and draws the pin at
// (yaw, pitch, roll + angle), angle = value * factor + offset limited to
// [low, high] (0x0043C0A0). Values: |engine rad/s| * 9.5493 rpm and
// |velocity| * 3.6 km/h. Absent fields keep the build-606 defaults.
enum class CockpitGauge : size_t { Rpm, Speed, Count };
struct CockpitNeedle {
  bool defined = false;
  uint32_t resource = 0;
  PartPose pose;
  float offset = 2.2f, factor = 0.f, low = -2.2f, high = 2.2f;
};
using CockpitNeedles =
    std::array<CockpitNeedle, static_cast<size_t>(CockpitGauge::Count)>;
// Below `low` gives `low`, otherwise above `high` gives `high`, in that
// order (no swap when low > high); a non-finite value reads as 0.
float cockpit_needle_angle(const CockpitNeedle &needle, double value);
struct PartConfig {
  uint32_t resource = 0;
  std::string source;
  std::string native_kind;
  std::string name;
  int category = 0;
  float mass = 0;
  std::vector<PartBody> bodies;
  // The main body (#555): the first `body`, or the body before a `bone` line
  // (EXE handlers 0x46BB80 and 0x46C280, [part+0xFF0]). -1 without bodies.
  int main_body = -1;
  // Cached turn of the slots this part's children mount on (#555,
  // part_runtime.cpp:mount_matrix): twice its main body's rotation about that
  // body's centre.
  mutable bool mount_turn_ready = false;
  mutable PartMatrix mount_turn{};
  // At most 16, the EXE's per-part capacity.
  std::vector<PartWing> wings;
  std::vector<PartWheelSpring> wheel_springs;
  uint32_t render = 0, mesh = 0, texture = 0;
  PartPose render_pose;
  PartPose steering;
  bool has_steering = false;
  // Driver locators. `seat` is the pose Vin is parented to. `pedals` is a
  // point (no orientation): the feet aim there. Neither is a separate mesh.
  PartPose seat;
  bool has_seat = false;
  float pedals[3] = {};
  bool has_pedals = false;
  // Gear lever knob, chassis-local metres (`shifter x y z`). Build 606
  // stores it at car+0x9AC and keeps it at the origin when the cfg has no
  // line, which is the case for every stock racer.
  float shifter[3] = {};
  std::vector<PartPose> wheels;
  float max_steer = .6f, ackermann_length = 0;
  std::vector<PartPose> cameras;
  // `ext_camera <fov> <move x,y,z> <look x,y,z> <attach x,y,z> <distance>`
  // (#529): the chase camera of the car's driver. The exe (0x48ce30) sends
  // it as `look <car> <look> 0,0,-1`, `move <car> <move> <distance>
  // <attach>` and `zoom <fov>`, the fov scaled by Config.camera_FOV (0.625)
  // and the distance by Config.camera_distance (1). The last line wins.
  struct ExtCamera {
    bool set = false;
    float fov = 0, distance = 0;
    std::array<float, 3> move{}, look{}, attach{};
  } ext_camera;
  float brake_power = 1000.f, handbrake_power = 2000.f;
  float brake_inertia = 50.f;
  std::vector<float> wheel_steering;
  std::vector<PartSlot> slots;
  std::vector<uint32_t> stock;
  // `sfx_loop <sound>` of a native car: the sound resource of its radio loop.
  uint32_t sfx_loop = 0;
  std::vector<PartRender> renders;
  // `lods N s0 s1 ...` (map objects): the size ratios at which the object
  // switches to LOD level 1, 2, ... (ascending). Renders choose their levels
  // with `lod first last`. Empty when the cfg has no `lods` line.
  std::vector<float> lod_sizes;
  VehicleHudLayout hud{};
  CockpitNeedles cockpit{};
  std::vector<std::string> unknown;
  std::vector<std::string> errors;
  bool valid = false;
};

// Resource references are qualified against their owning RPK, never against
// the caller's pack. CFG poses are meters, independently of SCX centimeters.
PartConfig parse_part_config(const std::string &source,
                             const RpkIndex *resources = nullptr,
                             int owner_pack = 0);
PartConfig load_part_config(const RpkIndex &resources, uint32_t resource);
PartMatrix part_pose_matrix(const PartPose &pose);
PartMatrix part_matrix_multiply(const PartMatrix &a, const PartMatrix &b);
PartMatrix part_matrix_inverse_rigid(const PartMatrix &matrix);
bool part_slot_matrix(const PartConfig &config, const PartSlot &slot,
                      PartMatrix &matrix);
// Parked ride length: rest minus the static sag, clamped to the Java limits.
// `force` is the spring rate in N/m. Returns false when the spring is unset.
bool part_parked_spring_length(float rest, float minimum, float maximum,
                               float force, float mass_on_wheel, float &length);
// How the original Invictus Aero calculator authored a `wing` line: a wing
// (airfoil) face or a body surface, and the face's flattened area in m².
// Its SLRR method stores 30× that area for surfaces and 90× for wings
// (exponent 0.667); its CRC and Experimental methods store about 1.27× and
// write wings as type 5.
bool part_wing_is_airfoil(const PartWing &wing);
float part_wing_area(const PartWing &wing);

// --- Corner roles (#535) ---------------------------------------------------
const char *part_corner_role_name(PartCornerRole role);
const char *part_role_source_name(PartRoleSource source);
// The stock chassis's corner slot ids, the fallback when neither the cfg nor
// the part's class identifies a part: 111-114 brake, 121-124 (hub) and
// 131-134 (hub up) suspension, 301-304 damper, 311-314 spring, 351-354 lower
// arm; the last digit is the corner + 1. Unknown (corner -1) for other ids.
PartCornerRole part_stock_slot_role(int slot_id, int &corner);
// Whether a chassis cfg declares any of those stock corner slot ids.
bool part_config_has_stock_corner_slots(const PartConfig &chassis);
// The corner a chassis slot names explicitly: its `slotrole` corner, else
// its slottype's wheel code (101-104 wheel, 201-204 hub, 301-304 body; a 5xx
// locator followed once to the slot of that id, as part_slot_matrix does).
// -1 (source None) when neither names a corner.
int part_slot_cfg_corner(const PartConfig &chassis, const PartSlot &slot,
                         PartRoleSource &source);
// One part on a chassis slot: the slot id it is installed on, the role its
// class gives (Brake, Suspension, Damper, Spring or Unknown) and a name for
// the log.
struct PartCornerInput {
  int slot = 0;
  PartCornerRole class_role = PartCornerRole::Unknown;
  std::string part;
};
struct PartCornerAssignment {
  int slot = 0;
  int corner = -1;
  PartCornerRole role = PartCornerRole::Unknown;
  PartRoleSource role_source = PartRoleSource::None;
  PartRoleSource corner_source = PartRoleSource::None;
  std::string part;
};
// The chassis's running gear by corner. Role: `slotrole`, else the part's
// class, else the stock slot id. Corner: `slotrole`, else the slottype, else
// the stock slot id. A part with a role but no corner, or on a corner slot
// with no role, is left out and noted. Slot lists are in ascending slot id,
// so the stock layout sums its masses in the order #494 did.
struct PartCornerLayout {
  std::vector<PartCornerAssignment> parts;  // counted parts, ascending slot id
  std::array<std::vector<int>, 4> brakes, suspensions, halves;
  // Damper and Spring slots: where the damper curve looks for a
  // ShockAbsorber, ascending slot id (the stock 301 before 311).
  std::array<std::vector<int>, 4> dampers;
  // Parts left out or resolved against the cfg, one line each, for the
  // once-per-car log.
  std::vector<std::string> notes;
};
PartCornerLayout part_resolve_corners(const PartConfig &chassis,
                                      std::vector<PartCornerInput> installed);
// The corner's parts' share of its unsprung mass (#494): brakes whole, the
// suspension six tenths (all of it on a live axle), dampers, springs and arms
// half. `mass` gives a slot's installed subtree mass in kg.
double part_corner_unsprung_parts(const PartCornerLayout &layout, size_t corner,
                                  bool live_axle,
                                  const std::function<double(int)> &mass);
// The corner's brake mass, for the rotor's share of the spin inertia (#497).
double part_corner_brake_mass(const PartCornerLayout &layout, size_t corner,
                              const std::function<double(int)> &mass);
// The log lines for a car (`[parts] <car>: <note>`), one per note.
std::vector<std::string> part_corner_log_lines(const std::string &car,
                                               const PartCornerLayout &layout);
} // namespace slrr
