#include "slrr/worker_thread.hpp"
#include "slrr/game_path.hpp"
#include "slrr/race_runtime.hpp"
#include "slrr/frame_profiler.hpp"
#include "slrr/thread_placement.hpp"
#include "slrr/gc_roots.hpp"
#include "slrr/camera_director.hpp"
#include "slrr/part_runtime.hpp"
#include "slrr/pedestrian_lines.hpp"
#include "slrr/dyno_model.hpp"
#include "slrr/flap_hinge.hpp"
#include "slrr/gameref.hpp"
#include "slrr/host_game_options.hpp"
#include "slrr/host_input.hpp"
#include "slrr/deformation_cage.hpp"
#include "slrr/crash_structure.hpp"
#include <map>
#include "slrr/mass_properties.hpp"
#include "slrr/wheel_mount.hpp"
#include "slrr/host_sfx.hpp"
#include "slrr/osd_registry.hpp"
#include "slrr/paint_texture.hpp"
#include "slrr/jvm.hpp"
#include "slrr/light_resource.hpp"
#include "slrr/rpk_index.hpp"
#include "slrr/scene_ambience.hpp"
#include "slrr/scene_instances.hpp"
#include "slrr/scene_collision.hpp"
#include "slrr/scx_mesh.hpp"
#include "slrr/skeleton.hpp"
#include "slrr/brake_balance.hpp"
#include "slrr/particle_cloud.hpp"
#include "slrr/skid_marks.hpp"
#include "slrr/script_particles.hpp"
#include "slrr/surface_effects.hpp"
#include "slrr/water.hpp"
#include "slrr/steering_feedback.hpp"
#include "slrr/step_team.hpp"
#include "slrr/debug_stats.hpp"
#include "slrr/job_system.hpp"
#include "slrr/suspension_geometry.hpp"
#include "slrr/vehicle_dynamics.hpp"
#include "drawn_motion.hpp"
#include "slrr/vehicle_contacts.hpp"
#include <algorithm>
#include <cctype>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <random>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <thread>
#include <deque>
#include <unordered_map>
#include <unordered_set>

namespace slrr {
namespace {
// One wheel record of a chassis. getWheel hands out a fresh wrapper; the
// setters land here. Width is stored as half the script value (the exe
// multiplies by 0.5). Pacejka 0/2/4/11/12/14 mirror sliction, friction,
// stiffness, max load, frictn_x and load smooth.
struct WheelPhys {
  bool has_arm = false, has_hub = false;
  bool steer_set = false;
  bool live = false, contact = false, has_pos = false, has_ypr = false;
  float pos[3]{}, ypr[3]{};
  float drive = 0, steer = 0, radius = 0, width = 0;
  float cpatch_hw = 0, cpatch_ang = 0, cpatch_off = 0;
  float friction = 1.49f, frictn_x = 1, sliction = 1.4f, stiffness = 15.2f;
  float roll_res = 0.001f, bearing = 20, max_load = 8000, load_smooth = .4f;
  float relaxation = .3f;  // setRelaxation (patched Tyre), metres
  float relaxation_longitudinal = 0;  // setLongitudinalRelaxation (#498); 0 half the lateral
  float pacejka[17] = {1.4f, 0, 1.49f,  0,   15.2f,  0,    0, 0, -1.f,
                       0,    0, 8000.f, 1.f, 0.015f, 0.4f, 0, 0};
  float force = 0, damp_bound = 0, damp_rebound = 0;
  // setDampingCurve (patched WheelRef, #502): knee shaft speeds (m/s) and
  // the slope past them as a fraction of setDamping's; no curve when not set.
  bool has_damping_curve = false;
  float damp_knee_bound = 0, damp_high_bound = 1, damp_knee_rebound = 0, damp_high_rebound = 1;
  // setBumpStop (patched WheelRef, #502): the stop's length (m) and its
  // rate as it touches (N/mm); 0 none.
  float bump_stop_length = 0, bump_stop_rate = 0;
  float rest = 0, min_len = 0, max_len = 0;
  float ic[6]{};
  // Raw setInstantCenter arguments: offsets from the wheel centre. 10000 is
  // the stock "no instant centre" value Chassis.updatevariables writes.
  float ic_offset[6] = {10000, 10000, 10000, 10000, 10000, 10000};
  float brake = 0, hbrake = 0;
  // setBrakeSpec (patched DiscBrake, #446): pad compound, rotor type and
  // rotor diameter (m). A zero diameter: the stock scripts, no spec.
  float brake_pad = 0, brake_rotor = 0, brake_diameter = 0;
  // setTyreSpec (patched Tyre, #446): the compound, Tyre.tcSTREET (0) to
  // tcDRAGRADIAL (3); -1 without the patch.
  float tyre_compound = -1;
  // setAnti (patched suspensions, #469): the share of the axle's load
  // transfer the arms carry, braking and driving; -1 when not set.
  float anti_brake = -1, anti_drive = -1;
  // setMotionRatio (patched WheelRef, #512): the wheel's travel per unit of
  // spring and damper travel, inverted; -1 when not set.
  float motion_ratio = -1;
  // setRideFrequency (patched WheelRef, #778): the corner's body frequency
  // in Hz, the host picking its ratio; -1 when not set.
  float ride_frequency = -1;
  // setDifferential / setCenterDifferential (patched WheelRef, #506): the
  // axle's and the centre's differential; type -1 when not set (the host
  // then uses the stock diff_lock).
  struct Diff {
    int type = -1;
    float preload = 0, power = 0, coast = 0, viscous = 0;
  };
  Diff diff, center_diff;
  // setCamberGain (patched suspensions, #481): degrees per 25 mm of bump at
  // the static height and its change per 25 mm.
  bool has_camber_gain = false;
  float camber_gain = 0, camber_progression = 0;
  // setBumpSteer (patched suspensions, #484): degrees of toe-in per 25 mm
  // of bump at the static height and its change per 25 mm.
  bool has_bump_steer = false;
  float bump_steer = 0, bump_steer_progression = 0;
  // setComplianceSteer (patched suspensions, #484): degrees of toe-in per
  // kN of inboard cornering force and per kN of braking force.
  bool has_compliance = false;
  float compliance_lateral = 0, compliance_braking = 0;
  // setBushingCompliance (patched suspensions, #484): the hub's give in mm
  // per kN of cornering and of longitudinal force.
  bool has_bushing = false;
  float bushing_lateral = 0, bushing_longitudinal = 0;
  // setLiveAxle (patched suspensions, #490): degrees of axle steer per
  // degree of axle roll; NaN when not set.
  float roll_steer = std::numeric_limits<float>::quiet_NaN();
  // setRollCenterHeight (patched suspensions, #490): metres above the
  // ground; -1 when not set.
  float roll_center_height = -1;
  // setUnsprungMass, setAxleMass and setAxleWrap (patched suspensions,
  // #494): kg; kg; kN per mm and damping ratio. -1 when not set.
  float unsprung_mass = -1, axle_mass = -1, axle_wrap_rate = -1, axle_wrap_damping = -1;
  // setRollCenterMigration and setPanhardRod (patched suspensions, #496):
  // m per m of bump (NaN not set); the rod's length (m, 0 none) and side.
  float roll_center_migration = std::numeric_limits<float>::quiet_NaN();
  float panhard_length = 0, panhard_side = 0;
  int opp = -1;
  float arm[7]{}, hub[10]{};
  bool authored_position = false;
  float input_position[3]{};
};
struct SfxItem {
  std::string path;
  int32_t voice = 0;
  float pitch = 1, pmin = 0, pmax = 0, vmin = 0, vmax = 0;
  // SfxTable.addItemLoad (#532): the throttle window it is heard in and its
  // variant (0 any engine, 1 stock only, 2 prepped only).
  float load_min = 0, load_max = 1;
  int variant = 0;
  bool same_layer(const SfxItem &o) const {
    return load_min == o.load_min && load_max == o.load_max && variant == o.variant;
  }
};
struct WheelDraw {
  std::array<drawn_motion::Wheel, 4> wheels{};
  float input = 0, correction = 0;
  bool active = false, drawn = false;
  std::array<PartMatrix, 4> hubs{};
};
struct Record {
  // This car's own tree revision (#658), on a chassis record.
  uint64_t tree_revision = 1;
  // The gauge uses the closed, installed layout. Only the monitored
  // chassis builds it. Conditions are sampled live, never cached.
  struct HudLocation {
    Object *key;
    VehicleHudPart part;
  };
  uint64_t hud_revision = 0;
  std::vector<HudLocation> hud_locations;
  // Creation order (#772): lists built from the records keep it, so the
  // physics batch and the AI's peers do not follow the heap's addresses.
  uint64_t created = 0;
  bool external_motion = false;
  // A car on its traffic lane was hit as a kinematic contact body (#620);
  // traffic reads and clears it (part_take_lane_hit).
  bool lane_hit = false;
  // Any hit over 1 m/s since it was built: a recycled car must be clean.
  bool ever_hit = false;
  // SLRR_rev TrafficNative/TrafficVehicle distinguishes native stock templates
  // from full Java mechanical vehicles, independently of wheel mesh layout.
  bool native_vehicle = false;
  struct InlineWheel {
    Object *node;
    PartMatrix base, mesh;
    float radius, steer_factor;
    size_t corner;
    double spin = 0;
  };
  std::vector<InlineWheel> inline_wheels;
  // Chassis `cockpit_rpm` / `cockpit_speed` pins (#301). Not in `renders`:
  // they turn every frame, so deformation, lamp snapping and bounds skip them.
  struct Needle {
    Object *node = nullptr;
    CockpitGauge gauge = CockpitGauge::Rpm;
  };
  std::vector<Needle> needles;
  std::unique_ptr<physics::DeformationCage> deformation;
  // The floor under the chassis, kept across solver steps (#380). Only the
  // step that uses it touches it; the batch holds the same object.
  std::shared_ptr<SceneFloorPatch> floor_patch = std::make_shared<SceneFloorPatch>();
  std::unique_ptr<ScxGeometry> collision, deformed_collision;
  unsigned deformation_upload_ticks = 0;
  float steering_input = 0;
  float steering_request = 0, steering_correction = 0;
  float steering_help = 0, abs_strength = 0, asr_strength = 0;
  int transmission = 1;
  uint64_t driving_options_revision = 0;
  float damage_multiplier = -1.f;
  physics::Vec3 cockpit_offset;
  bool horn_down = false;
  int horn_slot = 0;
  // Ignition and starter (#504). The player's car starts with the ignition
  // off. `engine_auto` (driverless cars, the benchmark, the `engine`
  // command's auto mode) keeps the ignition on and cranks on the
  // accelerator. `starter_command` is the time left of a crank asked by the
  // `engine` command.
  bool ignition = false, ignition_down = false, engine_auto = false;
  // Speed limiter (#748), the stock `cruise` command: the throttle falls to
  // zero at the speed limit of the zone the car is in (Vehicle.hasCrime).
  bool cruise = false;
  // The stock `brake` command (#748): throttle cut, full brake until the car
  // stops or Java sends `start`.
  bool brake_hold = false;
  double starter_command = 0;
  int starter_voice = 0, starter_sfx = 0;
  // The gearbox (#526): the stock box's type (stock_gearbox), the box's
  // straight-cut gears (their whine), the whine loop and the grinds already
  // heard.
  const struct StockGearbox *stock_box = nullptr;
  bool straight_cut = false;
  // The `gearbox` command's box, replacing the part's while set.
  std::optional<physics::Gearbox> box_override;
  bool box_override_straight = false;
  int whine_voice = 0, whine_dec_voice = 0;
  // backfires_heard: the ignition cuts already banged (#528).
  unsigned grinds_heard = 0, backfires_heard = 0;
  // The corners' parked spring lengths at the scripts' rates (#512,
  // apply_wheel_rates); 0 until the car is parked.
  std::array<float, 4> rate_parked{};
  // The ratio^2 a setRideFrequency corner got when parked (#778); 0 if none.
  std::array<float, 4> rate_share{};
  // The stock transmission's and centre extension's differentials (#506,
  // stock_diff), found by dynamics_wheels; null for other parts.
  const struct StockDiff *stock_axle_diff = nullptr, *stock_center_diff = nullptr;
  // The stock clutch's grip (#508): Clutch.maxF / 500 times the flywheel's
  // surface_roughness, found by dynamics_wheels; 1 without them.
  float clutch_grip = 1;
  // The tree_revision the part walk above ran at, and the calls since: the
  // walk is redone when the parts change, at a configure, and every 64
  // calls for part fields a script writes directly (#636).
  uint64_t walk_revision = 0;
  uint32_t walk_age = 0;
  // Race AI of a far car (#647): traffic_stride of its distance to the
  // player in the last batch, the input of the last race_drive_input call, the
  // frames to keep it and the time since that call.
  unsigned ai_stride = 1;
  RaceDriveInput ai_last;
  bool ai_last_valid = false;
  uint8_t ai_wait = 0;
  float ai_elapsed = 0;
  bool engine_running = false;
  uint8_t signals = 0, signal_buttons = 0;
  uint64_t signal_start = 0;
  InstalledPart state;
  std::shared_ptr<const PartConfig> config;
  // Mass accumulation and shell sweeps walk the installed tree. The first
  // shell wins a tie, so use the same slot order on every standard library.
  std::map<int, Object *> children;
  // disableSlot status: 0 absent, 1 blocked, 2 blocked-and-hidden.
  std::unordered_map<int, int> slot_status;
  std::unordered_map<int, std::string> slot_damage;
  struct PoseOverride {
    bool pos = false, ypr = false;
    float p[3]{}, y[3]{};
  };
  std::unordered_map<int, PoseOverride> slot_pose;
  // Latest intentional setSlotPos values, kept separate from damage overlays so
  // repair can restore a user pose even when both target the same slot.
  std::unordered_map<int, PoseOverride> slot_script_pose;
  std::vector<Object *> renders;
  struct LinkVisual {
    Object *node = nullptr;
    uint32_t resource = 0;
    std::vector<PartLink> rules;
    PartMatrix rest_pose{};
    // Skinned bone00/bone01 rig of the render type `rig_type`, -1 when absent.
    int32_t rig_type = 0;
    int bone_from = -1, bone_to = -1;
  };
  std::vector<LinkVisual> links;
  float max_wear = 1.f;
  // Car lights placed by this part's cfg: one headlight/brake group (#279)
  // and every authored NOS glow placement (#304), in part-local script space.
  struct Lamp {
    CarLightKind kind = CarLightKind::Headlight;
    uint32_t resource = 0, flags = 0;
    LightResource light;
    std::shared_ptr<const HeadlightProfile> profile;
    std::array<float, 3> position{}, direction{}, right{};
  };
  std::vector<Lamp> lamps;
  // Native traffic CFGs put every lens directly on the chassis.
  std::vector<TrafficFlare> markers;
  uint8_t traffic_side = 0;
  double traffic_phase = 0, traffic_hold = 0;
  // Hinge of this part on its parent's CFG `flap` slot (flap_hinge.hpp).
  // The state belongs to one mount; a part moved or taken off starts latched.
  physics::FlapState flap;
  // What its open panels' contacts gave the car since the last batch (#336):
  // linear velocity and angular momentum, added to the body when the next
  // batch takes it, so the published state stays the batch's.
  physics::Vec3 panel_velocity, panel_momentum;
  physics::FlapGeometry flap_geometry;
  Object *flap_parent = nullptr;
  int flap_slot = 0;
  bool flap_sized = false;
  // Hit directly this tick: the obstacle, not the carrier, sets its motion.
  bool flap_struck = false;
  bool flap_carrier_valid = false;
  physics::Vec3 flap_carrier_velocity, flap_carrier_omega;
  // Part-local bounds of the panel, its world collision box (flap_world_contact).
  bool flap_box = false;
  physics::Vec3 flap_box_min, flap_box_max;
  // Last world centre of that box, so a fast pass is swept, not stepped.
  bool flap_world_valid = false;
  physics::Vec3 flap_world_centre;
  // Seventh field of the create string, an index into each render's colors.
  bool colour_set = false;
  int colour_index = 0;
  bool mesh_set = false, render_set = false;
  uint32_t mesh_id = 0, render_id = 0;
  float sfx_a = 0, sfx_b = 0;
  float torque = 0, torque_scale = 0, ackermann = 0, mileage = 0;
  float cooling[3] = {10.f, 50.f, 0.01f};
  float exhaust_min = 0, steer_radius = 0, steer_r = 0, steer_z = 0;
  int nitro_sfx = 0, nitro_voice = 0;
  float nitro_pitch = 1;
  // Tyre slide loop and collision one-shots (update_slide_audio, play_impact_audio).
  int32_t slide_voice = 0;
  std::string slide_path;  // the clip slide_voice plays (#452)
  bool sharp_skid = false;
  // Tyre smoke and ground dust (#454): one emitter per wheel, re-initialised
  // when the wheel's ground names another cloud.
  std::array<ParticleSystem, 4> tyre_dust{};
  std::array<uint16_t, 4> tyre_cloud{0xffff, 0xffff, 0xffff, 0xffff};
  // A dust's companion debris (#568, the cfg's `companion`).
  std::array<ParticleSystem, 4> tyre_debris{};
  std::array<uint16_t, 4> tyre_debris_cloud{0xffff, 0xffff, 0xffff, 0xffff};
  // Sparks from a rim on the road or a hit, and water spray (#454).
  ParticleSystem sparks{}, splash{}, glass{};
  // Exhaust backfires (#528): how prone the engine is (1 stock, up to 5
  // tuned; configure_drive), the exhaust's heat (0..1), the time since the
  // throttle was last open, whether this lift was judged, pops still to fire
  // (delay s, strength), their flames and the flash of light they cast (s
  // left, its length, strength, script world position).
  float backfire_tune = 1, exhaust_heat = 0, backfire_open_age = 9;
  bool lift_seen = false;
  std::vector<std::pair<float, float>> pending_pops;
  // The jets of fire burning at the outlets (part_flame_jets): each follows
  // its outlet (part and child pose), with its full length (m), half-width,
  // age and life (s; a negative age waits), seed and the pop's strength.
  struct FlameJet {
    Object *part = nullptr;
    PartMatrix pose{};
    float length = 0, width = 0, age = 0, life = 0, seed = 0, strength = 0;
  };
  std::vector<FlameJet> flame_jets;
  ParticleSystem flames{};
  float flame_light = 0, flame_light_duration = 0, flame_light_strength = 0;
  std::array<float, 3> flame_light_position{};
  std::chrono::steady_clock::time_point last_impact_sound{};
  // MWM keeps a native aggregate, initially empty; `reload` fills it.
  // Canister.actual is script save data, not the engine's consumption owner.
  double nitro_remaining = 0;
  float nitro_input = 0;
  bool nitro_requested = false, nitro_active = false, nitro_flame = false;
  bool nitro_sound_down = false;
  uint32_t nitro_random = 1;
  struct Horn {
    int sfx = 0;
    float pitch = 1;
  };
  std::unordered_map<int, Horn> horns;
  struct Buck {
    int part = 0, id = 0;
    float freq = 0, prob = 0, rpm = 0, amp = 0;
  };
  std::vector<Buck> bucks;
  std::array<WheelPhys, 8> wheels{};
  std::array<std::string, 8> wheel_damage{};
  // Chassis only, 1 intact: each corner's wheel mount against settled
  // hardpoint travel (settle_wheel_mounts) and its strut against impact
  // energy (damage_wheel_mounts). Either at zero breaks the wheels off.
  std::array<float, 4> wheel_mount{1.f, 1.f, 1.f, 1.f};
  std::array<float, 4> wheel_strut{1.f, 1.f, 1.f, 1.f};
  // Settled cage displacement of each corner's hardpoints when its wheel was
  // fitted; only crush beyond it counts against the mount.
  std::array<double, 4> wheel_shift_base{};
  // Bent corners (#574). The chassis cage's displacement at five points round
  // each corner's wheel centre (centre, 20 cm ahead and behind, 15 cm above
  // and below) when its wheel was fitted: only the dent since then moves it.
  std::array<std::array<physics::Vec3, 5>, 4> wheel_bend_base{};
  // A direct hit's bend on top of the cage's (damage_wheel_mounts), and the
  // corner's whole bend as last applied to its WheelConfig.
  struct WheelBend {
    physics::Vec3 offset;
    double toe = 0, camber = 0;
  };
  std::array<WheelBend, 4> wheel_bend_hit{}, wheel_bend{};
  // How far each crash member has crushed (#576), by name: a dented member
  // has less left to give.
  std::map<std::string, double> crash_crushed;
  // A window's or a light's glass (#577): where it was first struck, in the
  // part's frame, how cracked it is (0 to 1) and whether it has shattered.
  physics::Vec3 glass_impact;
  float glass_crack = 0, glass_seed = 0;
  bool glass_shattered = false;
  // Chassis only (#581): the car's top as a particle surface its broken
  // glass lands on, 0xffff none yet.
  uint16_t glass_surface = 0xffff;
  // A dent changed the car's shape since that surface was built (#587); it
  // is built again at most four times a second.
  bool glass_surface_dirty = false;
  std::chrono::steady_clock::time_point glass_surface_built{};
  // Chassis only (#461): each corner's tyre part (looked up again when its
  // rim or tyre changes) and how much of the corner's wear work
  // (WheelState::wear_work) has been charged to a tyre.
  std::array<Object *, 4> tyre_part{};
  std::array<double, 4> wear_charged{};
  // A corner's puncture this session (1 a pinch, 2 a blowout; a flat tyre
  // loaded from a save leaks slowly) and the rim strikes already judged.
  std::array<int, 4> puncture{};
  std::array<int, 4> strikes_seen{};
  // Distance run flat (m) and whether the corner's tyre came off its rim
  // (#461): the rim then runs as metal until a tyre is fitted again.
  std::array<double, 4> flat_distance{};
  std::array<bool, 4> debeaded{};
  std::array<Object *, 4> lost_tyre{};
  // The flat spot last read from or written to each corner's Tyre and for
  // which tyre; another value there (a loaded game, a repair) bumps the
  // serial so the solver takes it (#461).
  std::array<float, 4> flat_seen{-1.f, -1.f, -1.f, -1.f};
  std::array<Object *, 4> flat_tyre{};
  std::array<int, 4> flat_serial{};
  // Chassis only: the engine mount against impact energy
  // (damage_engine_mount). At zero the engine breaks off as a loose body,
  // thrown with `engine_release_velocity`. `engine_lost` keeps the chassis
  // colliding after its engine (and so its drive torque) is gone.
  float engine_mount = 1.f;
  Object *engine_release = nullptr;
  physics::Vec3 engine_release_velocity;
  bool engine_lost = false;
  bool dynamic_frames = false;
  bool physics_pending_placement = true;
  // start releases the body. Until then a chassis only settles onto a floor.
  // The catalog preview has none, so integrating gravity walks it out of frame.
  bool physics_released = false;
  // Rolls without a driver (#570, part_set_free_rolling).
  bool free_rolling = false;
  // Game clock (game_seconds) of the last coolant catch-up (#553); -1 before
  // the first one.
  double coolant_clock = -1;
  unsigned physics_quiet_ticks = 0;
  std::array<PartMatrix, 4> travel_frame{}, steered_frame{}, rolling_frame{};
  std::array<bool, 4> geometry_solved{};
  physics::VehicleDynamics dynamics;
  bool physics_ready = false, physics_dirty = true, physics_suspended = false;
  // The chassis-local ground point of the last park (#636).
  physics::Vec3 park_contact;
  bool park_contact_valid = false;
  bool body_support_dirty = true;
  bool physics_reported = false, physics_fault_reported = false;
  int reported_contacts = -1, physics_status_lines = 0;
  void *physics_parent = nullptr;
  PartMatrix published_frame{};
  // Body pose before the last host tick and the parent frame of that tick.
  // The drawn pose blends from it to the published one (publish_render_poses).
  bool render_blend = false;
  physics::Vec3 render_from_position;
  physics::Quaternion render_from_orientation;
  PartMatrix render_parent{};
  std::unique_ptr<WheelDraw> wheel_draw;
  // SfxTables (#532): 0 the engine under load, 1 off load (when it has
  // items; the stock blocks leave it empty), 2 the exhaust; 3 the backfire
  // pops and 4 the ignition cut's bang, both overriding the defaults.
  std::array<Object *, 5> sfx{};
  // The smoothed throttle the engine loops' load windows follow (#532).
  float sound_load = 0;
  // Turbo sounds (#547): the turbo's peak static boost (bar), the blow-off's
  // level after a lift (the share of that boost dumped) and the last frame's
  // boost share.
  float boost_peak = 0, blowoff_level = 0, boost_share = 0;
  // Host engine loop of a native (script-less) car: one voice per diesel
  // sample, cross-faded by a speed-modelled RPM. See update_traffic_engine_audio.
  std::array<int32_t, 3> traffic_voice{};
  int32_t radio_voice = 0; // CFG `sfx_loop` of a native car (its radio)
  float traffic_rpm = 0;
  uint32_t traffic_audio_epoch = 0;
};
std::unordered_map<Object *, std::vector<SfxItem>> sfx_items;
// SfxTable.setReverb / setEcho (#532), by table.
std::unordered_map<Object *, HostSfxEffects> sfx_effects;
std::unordered_map<Object *, Record> records;
uint64_t records_created = 0;  // Record::created (#772)
// Host only. A hit can wake a settled panel, and a save can restore one.
// Removal or repair may leave this true until the next commit checks it.
bool panel_cages_pending = false;
// At least the number of live backfire jets in `records` (#676): with none,
// part_flame_jets skips walking every part record (0.1 ms a frame). A
// record erased with live jets leaves it high until the next walk recounts.
size_t g_flame_jet_bound = 0;
// The car chassis records ("car" kind), in creation order for the solver
// and in the original records scan order for the traffic motion list.
// About 2000 to 4000 part records exist in career, and a dozen
// per-frame loops visited all of them to keep the cars: each visit is a
// cache miss on a large Record. Every insertion into or erasure from
// `records` sets `car_list_dirty`, and both orders are rebuilt on next use
// (#652, #772). A record's kind never changes
// after its insertion. A loop holds the list it started with: a record
// created inside the loop (records keep their addresses) rebuilds a new
// list and leaves the loop's own intact.
using CarList = std::vector<std::pair<Object*, Record*>>;
enum class CarOrder { Creation, RecordScan };
std::shared_ptr<const CarList> car_list, car_scan_list;
bool car_list_dirty = true;
// The records part_car_lights visits (#676): those with lamps or a
// backfire flash, in `records`' order. Rebuilt with the car list, when a
// part's lamps are collected and when a flash starts; walking every record
// for them cost 0.2 to 0.3 ms a frame.
CarList light_list;
// Full ids belong to this resource index. Cache misses too so a mod
// without complete optics keeps the analytic beam without retrying.
std::unordered_map<uint64_t, std::shared_ptr<const HeadlightProfile>> headlight_profiles;
bool light_list_dirty = true;
std::shared_ptr<const CarList> car_records(CarOrder order = CarOrder::Creation) {
  if (car_list_dirty || !car_list) {
    auto list = std::make_shared<CarList>();
    for (auto& [part, rec] : records)
      if (rec.config && rec.config->native_kind == "car") list->emplace_back(part, &rec);
    car_scan_list = std::make_shared<const CarList>(*list);
    // In creation order, not the hash map's (#772): the AI reads its peers
    // in this order, which made two runs with the same --seed drift apart.
    std::sort(list->begin(), list->end(),
              [](const auto& a, const auto& b) { return a.second->created < b.second->created; });
    car_list = std::move(list);
    car_list_dirty = false;
  }
  return order == CarOrder::RecordScan ? car_scan_list : car_list;
}
// What a park result depends on changed somewhere (#636).
uint64_t tree_revision = 1;
uint64_t committed_impacts = 0;  // impacts committed since start (#772)
// Pedal travel above which brake lamps light (#279).
constexpr float kBrakeLampMin = .05f;
// drive.handbrake at full pull: what a handbrake key has always given.
constexpr double kHandbrakeFull = .3;
// Weak, one-shot repair work consumed by the next part update. Stock Java may
// repair descendants before their parents, so links must not be relinked early.
std::unordered_set<Object *> repair_relink_pending;
// Saved crash damage waiting for its part to be drawn (#576).
std::unordered_map<Object *, std::string> pending_damage;
void apply_pending_damage();
struct BodyPose {
  physics::Vec3 position;
  physics::Quaternion orientation;
};

// Snapshot the pose on the worker, then keep the publication parent on the
// host for redraws between ticks. Never carry a pose across a reparent.
struct BodyDraw {
  BodyPose from;
  PartMatrix parent{};
  void* root = nullptr;
};

struct LoosePanel {
  Object* part = nullptr;
  physics::RigidBody body;
  BodyDraw draw;
  PartMatrix carrier_frame{};
  int32_t vehicle = 0;
  unsigned quiet_ticks = 0;
  // Native map placement: each render slot's CFG pose in the object frame,
  // parallel to Record::renders.
  std::vector<PartMatrix> render_offsets;
  physics::Vec3 rest_anchor;  // see map_object_quiet_ticks
  unsigned far_awake_ticks = 0;  // awake beyond car reach; see sim_loose_bodies
  // Ticks left during which a body released from inside the car (the engine)
  // skips the car contacts while it leaves; see leaving_carrier.
  unsigned exit_ticks = 0;
  std::chrono::steady_clock::time_point last_sound{};  // see play_body_sound
};
// Loose bodies exchange impulses with a car one after another. Keep them
// in Record::created order so pointer layout cannot change the solution.
// Sorting on insertion also avoids moving rigid bodies every frame.
std::map<uint64_t, LoosePanel> loose_panels;
// Wheel parts whose corner mount failed when a chassis cage settled during
// a batch commit; commit_batch detaches them after the cages.
std::vector<Object *> settled_wheel_releases;
// Script PhysicsRef bodies released by setStatic(0), keyed by their GameRef.
struct FreeBody {
  bool configured = false;
  BodyDraw draw;
  int32_t live_id = 0;  // guards against a reused key
  int32_t type_id = 0;
  physics::RigidBody body;
  PartMatrix carrier_frame{};
  unsigned quiet_ticks = 0;
  physics::Vec3 rest_anchor;  // see map_object_quiet_ticks
  float pos[3] = {}, ypr[3] = {};  // last published pose; a change is setMatrix
  std::chrono::steady_clock::time_point last_sound{};  // see play_body_sound
};
std::unordered_map<void *, FreeBody> free_bodies;
std::unordered_set<uint32_t> invalid_dynamic_types;
int32_t controlled_vehicle = 0;
// The Controller or brain that last sent `osd <id>` (#748).
Object *hud_sender = nullptr;

struct DriverSeat {
  Object* render = nullptr;
  // False when the render is the script's player.render. That object stays
  // alive after the car is released; only a render this host created is removed.
  bool owned = false;
  // Other copies of the same driver (the bind-pose Mitch parented to the map)
  // are hidden while this seat is active, then shown again on release.
  GameRefRenderMask duplicate_mask;
  // Gear-shift gesture: last gear seen and the physics tick it changed.
  int gear = -1;
  uint64_t shift_tick = 0;
  bool shifting = false;
};
std::unordered_map<Object*, DriverSeat> drivers;

struct PedKind {
  uint32_t render = 0;
  uint32_t anim = 0;
  PartPose pose{};
  float sole = 0.f;
  bool ready = false;
};
struct PedAgent {
  Object* render = nullptr;
  drawn_motion::Walker draw;
  int kind = 0;
  float x = 0.f, z = 0.f, yaw = 0.f;
  bool placed = false;
  // The body was last left in the scene (#671): a retired walker is hidden
  // once, not looked up again on every frame.
  bool shown = false;
  uint32_t sim_gen = 0;
  PedestrianWalker line;
  CharacterAnimationSlot animation;
};
struct PedCrowd {
  float density = 0.f;
  // Map value before the options slider (day 0.003, night 0.0005).
  float map_density = 0.f;
  std::vector<void*> types;
  std::vector<PedKind> kinds;
  std::vector<PedAgent> agents;
  bool announced = false;
  bool preloaded = false;
  // The whole radius is created once, when the map comes up. Later gaps
  // refill a few at a time as the car moves.
  bool stocked = false;
  int next_kind = 0;
  double refill_at = 0;
  double prune_at = 0;
  double report_at = 0;
};
std::unordered_map<void*, PedCrowd> crowds;
uint32_t ped_rng = 0x51ee5u;
float ped_backlog = 0.f;
VehicleHudLayout hud_preview;
std::string hud_preview_directory;
constexpr double kPhysicsTick = 1.0 / physics::VehicleDynamics::update_frequency;
// Host ticks run since start: places each tick on the solver-step grid (#380).
uint64_t host_tick_clock = 0;
constexpr unsigned kMaxPhysicsTicksPerFrame = 4;
double physics_elapsed = 0;
std::unordered_map<uint32_t, std::shared_ptr<const PartConfig>> configurations;
RpkIndex *index = nullptr;
Jvm *runtime = nullptr;
Object *canonical(Object *object) {
  auto *node = gameref_get(object);
  return node ? static_cast<Object *>(node->key) : object;
}
Record *record(Object *object) {
  auto found = records.find(canonical(object));
  return found == records.end() ? nullptr : &found->second;
}
// Painter textures belong to the parts that show them. One no live part
// uses any more is freed (a copied texture may be shared by two parts).
bool texture_in_use(uint32_t texture, const Object *except = nullptr) {
  for (const auto &[part, rec] : records)
    if (part != except && rec.state.texture == texture)
      return true;
  return false;
}
void assign_texture(Object *, Record &rec, uint32_t texture) {
  rec.state.texture = texture;
  for (auto *render : rec.renders)
    if (auto *node = gameref_get(render))
      node->paint_texture = texture;
  // Reclaim after script callbacks, not in the middle of a part rebuild.
}
void repair_part(Object *part, Record &rec);
bool flap_geometry_for(Object *part, Record &rec,
                       physics::FlapGeometry *out = nullptr);
void pose_wheels(Object *chassis, Record &rec);
bool contact_visible(Object *chassis, float* fade = nullptr);
Object *object(const std::vector<Value> &args, size_t i) {
  return i < args.size() && args[i].tag == ValueTag::Obj ? args[i].v.o
                                                         : nullptr;
}
int number(const std::vector<Value> &args, size_t i, int fallback = 0) {
  return i >= args.size()                 ? fallback
         : args[i].tag == ValueTag::Int   ? args[i].v.i
         : args[i].tag == ValueTag::Float ? static_cast<int>(args[i].v.f)
                                          : fallback;
}
float scalar(const std::vector<Value> &args, size_t i, float fallback = 1) {
  return i >= args.size()                 ? fallback
         : args[i].tag == ValueTag::Float ? args[i].v.f
         : args[i].tag == ValueTag::Int   ? static_cast<float>(args[i].v.i)
                                          : fallback;
}
void queue_part_mass(const std::shared_ptr<const PartConfig> &config);
std::shared_ptr<const PartConfig> configuration(uint32_t resource) {
  auto found = configurations.find(resource);
  if (found != configurations.end())
    return found->second;
  auto cfg = std::make_shared<PartConfig>(load_part_config(*index, resource));
  configurations.emplace(resource, cfg);
  queue_part_mass(cfg);
  return cfg;
}
std::unordered_map<uint64_t, std::unordered_set<uint64_t>> slot_aliases;
uint64_t slot_identity(uint32_t resource, int slot) {
  return (static_cast<uint64_t>(resource) << 32) | static_cast<uint32_t>(slot);
}
const std::unordered_set<uint64_t> &aliases(uint32_t resource,
                                            const PartSlot &slot) {
  const auto key = slot_identity(resource, slot.id);
  auto found = slot_aliases.find(key);
  if (found != slot_aliases.end())
    return found->second;
  std::unordered_set<uint64_t> result;
  std::vector<PartSlotLink> queue{{resource, slot.id}};
  for (size_t cursor = 0; cursor < queue.size() && result.size() < 256;
       ++cursor) {
    auto current = queue[cursor];
    if (!result.insert(slot_identity(current.resource, current.slot)).second)
      continue;
    auto cfg = configuration(current.resource);
    for (const auto &own : cfg->slots)
      if (own.id == current.slot)
        queue.insert(queue.end(), own.compatible.begin(), own.compatible.end());
  }
  return slot_aliases.emplace(key, std::move(result)).first->second;
}
bool matches(const Record &parent, const PartSlot &mount, const Record &child,
             const PartSlot &mate) {
  const auto &child_aliases = aliases(child.state.resource, mate);
  for (const auto &link : mount.attach)
    if (child_aliases.count(slot_identity(link.resource, link.slot)))
      return true;
  const auto &parent_aliases = aliases(parent.state.resource, mount);
  for (const auto &link : mate.attach)
    if (parent_aliases.count(slot_identity(link.resource, link.slot)))
      return true;
  return false;
}
bool wheel_on_suspension_service(const Record& parent, int slot, Object* child) {
  if (!runtime || parent.config->native_kind != "car" ||
      !((slot >= 301 && slot <= 304) || (slot >= 311 && slot <= 314)))
    return false;
  return runtime->tree_instance_of(child, "java.game.parts.rgearpart.Spring") ||
         runtime->tree_instance_of(child, "java.game.parts.rgearpart.ShockAbsorber") ||
         runtime->tree_instance_of(child, "java.game.parts.rgearpart.Pneumatic_ShockAbsorber");
}
struct Selection {
  Object *parent = nullptr;
  const PartSlot *mount = nullptr;
  const PartSlot *mate = nullptr;
};
PartMatrix node_local(Object *obj) {
  PartMatrix m{};
  m[0] = m[5] = m[10] = m[15] = 1;
  auto *n = gameref_get(obj);
  if (!n)
    return m;
  if (n->matrix_override) {
    std::copy(n->local_matrix, n->local_matrix + 16, m.begin());
    return m;
  }
  PartPose pose;
  std::copy(n->pos, n->pos + 3, pose.position.begin());
  std::copy(n->ypr, n->ypr + 3, pose.rotation.begin());
  return part_pose_matrix(pose);
}
// Part-assembly transform (not a generic scene-node transform). A RenderRef
// has no Record; compose its node_local matrix with its owning part instead.
PartMatrix world_matrix(Object *obj) {
  std::vector<PartMatrix> chain;
  for (int i = 0; obj && i < 32; ++i) {
    chain.push_back(node_local(obj));
    auto *rec = record(obj);
    obj = rec ? rec->state.parent : nullptr;
  }
  PartMatrix w{};
  w[0] = w[5] = w[10] = w[15] = 1;
  for (auto it = chain.rbegin(); it != chain.rend(); ++it)
    w = part_matrix_multiply(w, *it);
  return w;
}
bool mount_matrix(const PartConfig &config, const PartSlot &slot, PartMatrix &matrix);
bool slot_world(Object *parent, const PartSlot &slot, float out[3]) {
  auto *p = record(parent);
  if (!p)
    return false;
  PartMatrix local;
  if (!mount_matrix(*p->config, slot, local))
    return false;
  const PartMatrix world = part_matrix_multiply(world_matrix(parent), local);
  out[0] = world[12];
  out[1] = world[13];
  out[2] = world[14];
  return true;
}
// `hint` is a drop point. Without it the first compatible free slot wins,
// which is how a stock install walks the tree. With it, the slot whose
// mount is closest to the point wins.
Selection select(Object *child, Object *root, int own, int target,
                 bool free_only = true, const float *hint = nullptr) {
  auto *c = record(child);
  if (!c)
    return {};
  std::unordered_set<Object *> seen;
  Selection best;
  float best_d = 0;
  bool any = false;
  auto consider = [&](Object *parent, const PartSlot *mount,
                      const PartSlot *mate) {
    if (!hint) {
      best = {parent, mount, mate};
      return true;
    }
    float at[3]{};
    float d = 1e30f;
    if (slot_world(parent, *mount, at)) {
      const float dx = at[0] - hint[0], dy = at[1] - hint[1],
                  dz = at[2] - hint[2];
      d = dx * dx + dy * dy + dz * dz;
    }
    if (!any || d < best_d) {
      best = {parent, mount, mate};
      best_d = d;
      any = true;
    }
    return false;
  };
  auto visit = [&](auto &&visit, Object *parent) -> bool {
    auto *p = record(parent);
    if (!p || !seen.insert(parent).second || parent == child)
      return false;
    for (const auto &mount : p->config->slots) {
      const auto blocked = p->slot_status.find(mount.id);
      if ((target && mount.id != target) ||
          (free_only && p->children.count(mount.id)) ||
          (free_only && blocked != p->slot_status.end() && blocked->second &&
           !(blocked->second == 1 && wheel_on_suspension_service(*p, mount.id, child))) ||
          mount.id == p->state.own_slot)
        continue;
      for (const auto &mate : c->config->slots)
        if ((!own || mate.id == own) && matches(*p, mount, *c, mate))
          if (consider(parent, &mount, &mate))
            return true;
    }
    // Stock installation follows CFG declaration order (#383). It can
    // differ from slot ID order, e.g. the front and rear rims on a GT III.
    // Any extra slots follow in ID order.
    std::vector<Object *> ordered;
    ordered.reserve(p->children.size());
    for (const auto &mount : p->config->slots)
      if (const auto it = p->children.find(mount.id); it != p->children.end())
        ordered.push_back(it->second);
    if (ordered.size() < p->children.size()) {
      for (const auto &entry : p->children)
        if (std::find_if(p->config->slots.begin(), p->config->slots.end(),
                         [&](const auto &slot) { return slot.id == entry.first; }) ==
            p->config->slots.end())
          ordered.push_back(entry.second);
    }
    for (Object *next : ordered)
      if (visit(visit, next))
        return true;
    return false;
  };
  visit(visit, canonical(root));
  return best;
}
Record *installed_chassis(Record *part) {
  // A part tree is a few levels deep; a longer walk is a cycle (#666: the
  // set that caught one cost a heap allocation per call, and the world list
  // asks for the car of every lamp mesh each frame).
  int depth = 0;
  while (part) {
    if (++depth > 256)
      return nullptr;
    if (!part->state.parent)
      return part->config->native_kind == "car" ? part : nullptr;
    part = record(part->state.parent);
  }
  return nullptr;
}
Object *car(Object *self) {
  const auto *root = installed_chassis(record(self));
  return root ? root->state.object : nullptr;
}
// The part tree changed at `part` (#658): the global revision and that of
// the car holding it. Call it while `part` is still linked to its car.
void tree_changed(Object *part) {
  ++tree_revision;
  if (auto *chassis = part ? car(part) : nullptr)
    if (auto *vehicle = record(chassis)) ++vehicle->tree_revision;
}
// The part's own car lights (#279), from its cfg `render` light children.
void collect_lamps(Record &rec) {
  rec.lamps.clear();
  rec.markers.clear();
  light_list_dirty = true;
  if (!index)
    return;
  bool head = false, brake = false;
  for (const auto &r : rec.config->renders) {
    if (r.wheel >= 0 || (r.flags & 0x40u) || !(r.flags & 0x137u) ||
        !is_light_resource(*index, r.resource))
      continue;
    const auto light = load_light_resource(*index, r.resource);
    if (!light)
      continue;
    // Keep the distinct CITY anchors, including the paired CITY | BRAKE
    // rears. The two stock fronts share a Spot resource with no cone.
    const bool marker = rec.native_vehicle && (r.flags & 0x37u) && !(r.flags & 256u) &&
        (light->type == LightResourceType::Spot || light->type == LightResourceType::FakeSpot) &&
        light->has_flare && light->flare.texture && light->flare.max_size > 0 && light->range > 0;
    Record::Lamp lamp;
    if (!marker) {
      if (r.flags & 256u) {
        lamp.kind = CarLightKind::Nitro;
      } else if (!head && (r.flags & 4u) && light->type == LightResourceType::Spot) {
        lamp.kind = CarLightKind::Headlight;
        head = true;
      } else if (!brake && (r.flags & 1u)) {
        lamp.kind = CarLightKind::Brake;
        brake = true;
      } else if (r.flags & 2u) {
        lamp.kind = CarLightKind::Reverse;
      } else if (r.flags & 48u) {
        lamp.kind = CarLightKind::Indicator;
      } else {
        continue;
      }
    }
    const auto frame = part_pose_matrix(r.pose);
    const auto &p = light->position, &d = light->direction;
    for (int i = 0; i < 3; ++i) {
      lamp.position[i] = frame[i] * p[0] + frame[4 + i] * p[1] +
                         frame[8 + i] * p[2] + frame[12 + i];
      lamp.direction[i] = frame[i] * d[0] + frame[4 + i] * d[1] + frame[8 + i] * d[2];
    }
    if (marker) {
      TrafficFlare lens;
      lens.flags = r.flags;
      lens.position = lamp.position;
      lens.direction = lamp.direction;
      lens.texture = light->flare.texture;
      lens.color = light->flare.color;
      lens.range = light->range;
      // SLRR_rev's metre-scale approximation to the stock screen size.
      lens.radius = .5f * std::clamp(light->flare.max_size * .14f, .05f, 2.f);
      lens.offset = .08f + std::clamp(light->glow_offset * .01f, .01f, .2f);
      lens.outer = light->phi > 0 ? std::max(0.f, std::cos(.5f * std::min(light->phi, 3.14159265f))) : 0.f;
      lens.tile = light->flare_texture_mode == 2 ? .5f : 1.f;
      // CITY alone also occurs on rear markers, and the front spot
      // resource can be reused for reversing. Require a real spot facing
      // ahead in the mounted chassis frame (script -Z).
      if ((r.flags & 4u) && light->type == LightResourceType::Spot && lamp.direction[2] < 0.f) {
        lens.diffuse = light->diffuse;
        lens.attenuation = light->attenuation;
      }
      rec.markers.push_back(lens);
      continue;
    }
    if (lamp.kind == CarLightKind::Headlight && light->att_h_texture && light->att_v_texture) {
      const uint64_t key = (uint64_t(light->att_h_texture) << 32) | light->att_v_texture;
      const auto [it, inserted] = headlight_profiles.try_emplace(key);
      if (inserted) it->second = load_headlight_profile(*index, *light);
      lamp.profile = it->second;
      lamp.right = {frame[0], frame[1], frame[2]};
    }
    lamp.resource = r.resource;
    lamp.flags = r.flags;
    lamp.light = *light;
    rec.lamps.push_back(lamp);
  }
  // SLRR_rev traffic-lamps.ts: a front-only indicator pair can use
  // the corresponding reversing or tail lens for its rear flash.
  for (const uint32_t side : {16u, 32u}) {
    const auto rear = [&](uint32_t flag) {
      return std::find_if(rec.markers.begin(), rec.markers.end(), [&](const auto &m) {
        return m.position[2] > 0 && (m.flags & flag) &&
               (flag == side || (m.position[0] < 0 ? 16u : 32u) == side);
      });
    };
    if (rear(side) != rec.markers.end()) continue;
    auto anchor = rear(2u);
    if (anchor == rec.markers.end()) anchor = rear(4u);
    if (anchor == rec.markers.end()) continue;
    auto signal = *anchor;
    signal.flags = side;
    signal.color = 0xff990000u | (signal.color & 255u);
    signal.diffuse = {};
    rec.markers.push_back(signal);
  }
}

// Positive wheel yaw is a left turn. Start with a visible pulse and
// retain brief steering inputs across successive lane samples. Advance
// in simulation time, independently of render passes and time of day.
void traffic_turn(Record &rec, double steer, double speed, double seconds) {
  if (rec.markers.empty() || !(seconds > 0)) return;
  const uint8_t side = std::abs(steer) > 5. * std::numbers::pi / 180. ? (steer > 0 ? 16 : 32) : 0;
  rec.traffic_hold -= seconds;
  if (speed <= .05 || (!side && rec.traffic_hold <= 0)) {
    rec.traffic_side = 0;
    return;
  }
  rec.traffic_phase = std::fmod(rec.traffic_phase + seconds, 1.);
  if (side) {
    if (side != rec.traffic_side) rec.traffic_phase = 0;
    rec.traffic_side = side;
    rec.traffic_hold = .8;
  }
}
// Lamp glass (#284): the stock `_CITY`/`_BRAKE` meshes are authored about
// 1 cm in front of the lamp body, so the lit glass floated off the lens.
// Each glass vertex moves onto the nearest body triangle within
// kGlassSnapReach (measured along that triangle's plane, oriented by the
// glass normal) and kGlassSnapGap in front of it; vertices with no body
// triangle in reach take the mean move of the others, so the glass keeps its
// shape. The copy is the node's own geometry (deformed_geometry, which the
// deformation pass leaves alone on lamp nodes); the game files and the shared
// mesh cache are unchanged.
constexpr double kGlassSnapReach = .03, kGlassSnapGap = .0005;
// Lens triangles face within 60 degrees of the glass normal.
constexpr double kGlassLensAlignment = .5;
void snap_lamp_glass(Record &rec) {
  using physics::Vec3;
  struct Tri { Vec3 a, n, e0, e1; double d00, d01, d11, inv; };
  std::vector<Tri> body;
  for (auto *render : rec.renders) {
    const auto *node = gameref_get(render);
    if (!node || node->light_flags || node->empty) continue;
    const auto mesh = scene_instances_geometry(static_cast<uint32_t>(node->type_id));
    if (!mesh || !(mesh->position_scale > 0)) continue;
    const auto m = node_local(render);
    const double k = mesh->position_scale;
    const auto at = [&](uint32_t i) {
      const double x = mesh->positions[i * 3] * k, y = mesh->positions[i * 3 + 1] * k,
                   z = mesh->positions[i * 3 + 2] * k;
      return Vec3{m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13],
                  m[2] * x + m[6] * y + m[10] * z + m[14]};
    };
    for (size_t t = 0; t + 2 < mesh->indices.size(); t += 3) {
      Tri tri;
      tri.a = at(mesh->indices[t]);
      tri.e0 = at(mesh->indices[t + 1]) - tri.a;
      tri.e1 = at(mesh->indices[t + 2]) - tri.a;
      const Vec3 n = tri.e0.cross(tri.e1);
      const double length = std::sqrt(n.dot(n));
      if (!(length > 1e-10)) continue;
      tri.n = n / length;
      tri.d00 = tri.e0.dot(tri.e0); tri.d01 = tri.e0.dot(tri.e1); tri.d11 = tri.e1.dot(tri.e1);
      const double det = tri.d00 * tri.d11 - tri.d01 * tri.d01;
      if (!(std::abs(det) > 1e-20)) continue;
      tri.inv = 1 / det;
      body.push_back(tri);
    }
  }
  if (body.empty()) return;
  for (auto *render : rec.renders) {
    auto *node = gameref_get(render);
    if (!node || !node->light_flags || (node->light_flags & 256u)) continue;
    const auto mesh = scene_instances_geometry(static_cast<uint32_t>(node->type_id));
    if (!mesh || !(mesh->position_scale > 0) || mesh->normals.size() != mesh->positions.size())
      continue;
    const auto m = node_local(render);
    const Vec3 x{m[0], m[1], m[2]}, y{m[4], m[5], m[6]}, z{m[8], m[9], m[10]};
    const Vec3 origin{m[12], m[13], m[14]};
    const double k = mesh->position_scale;
    const size_t count = mesh->positions.size() / 3;
    std::vector<Vec3> points(count), normals(count);
    for (size_t v = 0; v < count; ++v) {
      points[v] = origin + (x * mesh->positions[v * 3] + y * mesh->positions[v * 3 + 1] +
                            z * mesh->positions[v * 3 + 2]) * k;
      normals[v] = (x * mesh->normals[v * 3] + y * mesh->normals[v * 3 + 1] +
                    z * mesh->normals[v * 3 + 2]).normalized();
    }
    const std::vector<Vec3> stock = points;
    // The move that puts p kGlassSnapGap in front of the nearest lens
    // triangle: one roughly parallel to the glass (housing walls are not
    // lenses), within reach, whose plane projection holds p.
    const auto snap = [&](const Vec3 &p, const Vec3 &normal, Vec3 &move) {
      double best = kGlassSnapReach;
      bool hit = false;
      for (const auto &tri : body) {
        // Front of the lens is the side the glass faces.
        const Vec3 n = tri.n.dot(normal) < 0 ? tri.n * -1. : tri.n;
        if (n.dot(normal) < kGlassLensAlignment) continue;
        const double d = (p - tri.a).dot(n);
        if (std::abs(d) >= best) continue;
        const Vec3 q = p - n * d - tri.a;
        const double d20 = q.dot(tri.e0), d21 = q.dot(tri.e1);
        const double b1 = (tri.d11 * d20 - tri.d01 * d21) * tri.inv;
        const double b2 = (tri.d00 * d21 - tri.d01 * d20) * tri.inv;
        if (b1 < -.02 || b2 < -.02 || b1 + b2 > 1.04) continue;
        best = std::abs(d);
        move = n * (kGlassSnapGap - d);
        hit = true;
      }
      return hit;
    };
    // Pass 1 moves the vertices over a lens and the others by their mean;
    // later passes settle vertices that the mean brought over a lens.
    bool any = false;
    for (int pass = 0; pass < 3; ++pass) {
      Vec3 mean;
      size_t snapped = 0;
      std::vector<Vec3> moves(count);
      std::vector<char> found(count, 0);
      for (size_t v = 0; v < count; ++v)
        if ((found[v] = snap(points[v], normals[v], moves[v]))) { mean = mean + moves[v]; ++snapped; }
      if (!snapped) break;
      any = true;
      mean = mean / double(snapped);
      for (size_t v = 0; v < count; ++v)
        if (found[v]) points[v] = points[v] + moves[v];
        else if (pass == 0) points[v] = points[v] + mean;
    }
    if (!any) continue;
    auto copy = std::make_shared<ScxGeometry>(*mesh);
    for (size_t v = 0; v < count; ++v) {
      const Vec3 delta = (points[v] - stock[v]) / k;
      copy->positions[v * 3] += float(delta.dot(x));
      copy->positions[v * 3 + 1] += float(delta.dot(y));
      copy->positions[v * 3 + 2] += float(delta.dot(z));
    }
    node->deformed_geometry = std::move(copy);
    node->deformed_type = node->type_id;
  }
}
// The pin's pose with the gauge angle added to its roll, as build 606 does
// (0x0043C0A0): with part_pose_matrix's yaw-pitch-roll order this turns it
// about its own posed Z axis.
PartMatrix cockpit_needle_matrix(const CockpitNeedle &needle, double value) {
  PartPose pose = needle.pose;
  pose.rotation[2] += cockpit_needle_angle(needle, value);
  return part_pose_matrix(pose);
}
void render_part(Jvm &jvm, Object *self, Record &rec) {
  rec.inline_wheels.clear();
  collect_lamps(rec);
  auto paint_of = [&](const std::vector<uint32_t> &colors) {
    uint32_t paint = 0xffffff;
    if (!rec.colour_set || colors.empty())
      return paint;
    int count = static_cast<int>(colors.size());
    int pick = rec.colour_index % count;
    if (pick < 0)
      pick += count;
    return colors[static_cast<size_t>(pick)];
  };
  auto create = [&](uint32_t resource, const PartMatrix &local,
                    const std::vector<uint32_t> *colors,
                    uint32_t light_flags) -> Object * {
    if (!resource ||
        !index
             ->model_for_resource(RpkIndex::pack_from_full(resource),
                                  resource & 0xffff)
             .ok)
      return nullptr;
    Object *render = jvm.new_object("java.util.resource.RenderRef");
    auto *node = gameref_upsert(render, GameRefKind::RenderRef);
    gameref_set_type(*node, static_cast<int32_t>(resource));
    node->script = render;
    node->alias = "part render";
    node->paint_source = rec.config->texture;
    node->vehicle_material = true;
    node->light_flags = light_flags;
    node->paint_texture = rec.state.texture;
    node->color = paint_of(colors ? *colors : std::vector<uint32_t>{});
    node->empty = false;
    gameref_set_parent(render, self);
    std::copy(local.begin(), local.end(), node->local_matrix);
    node->matrix_override = true;
    render->fields["id"] = Value::make_int(resource);
    return render;
  };
  auto add = [&](uint32_t resource, const PartMatrix &local,
                 const std::vector<PartLink> *rules,
                 const std::vector<uint32_t> *colors,
                 uint32_t light_flags = 0) {
    Object *render = create(resource, local, colors, light_flags);
    if (!render)
      return;
    rec.renders.push_back(render);
    if (rules && !rules->empty())
      rec.links.push_back({render, resource, *rules, local});
  };
  const PartRender *chosen =
      rec.config->renders.empty() ? nullptr : &rec.config->renders[0];
  for (const auto &r : rec.config->renders) {
    if (r.wheel >= 0 || r.flags)
      continue;
    if (!chosen || chosen->flags || chosen->wheel >= 0 ||
        r.lod_level >= chosen->lod_level)
      chosen = &r;
  }
  add(rec.config->render, part_pose_matrix(rec.config->render_pose),
      chosen ? &chosen->links : nullptr, chosen ? &chosen->colors : nullptr);
  // Wheel meshes are placed on their wheel below. The other LOD levels
  // are stand-ins for this mesh. A light-state flag is a separate mesh
  // (city, brake, reverse, indicator), shown only while that light is on.
  for (const auto &r : rec.config->renders) {
    if (r.flags || r.wheel >= 0 || r.lod_level >= 0 ||
        r.resource == rec.config->render)
      continue;
    add(r.resource, part_pose_matrix(r.pose), &r.links, &r.colors);
  }
  for (const auto &r : rec.config->renders) {
    if (r.wheel >= 0 || (r.flags & 0x40u) || (r.flags & 0x13fu) == 0)
      continue;
    add(r.resource, part_pose_matrix(r.pose), &r.links, &r.colors, r.flags);
  }
  // A car with no script draws its wheels from the cfg `render` lines that
  // follow each `wheel`. They stay on the wheel, not on the chassis origin.
  if (rec.config->native_kind == "car" &&
      self->class_name == "java.game.parts.Part") {
    for (const auto &r : rec.config->renders) {
      if (r.wheel < 0 || r.flags)
        continue;
      if (r.wheel >= static_cast<int>(rec.config->wheels.size()))
        continue;
      bool finer = false;
      for (const auto &other : rec.config->renders)
        if (&other != &r && other.wheel == r.wheel && !other.flags &&
            other.lod_level > r.lod_level)
          finer = true;
      if (finer)
        continue;
      PartMatrix local = part_matrix_multiply(
          part_pose_matrix(rec.config->wheels[static_cast<size_t>(r.wheel)]),
          part_pose_matrix(r.pose));
      const auto count = rec.renders.size();
      add(r.resource, local, &r.links, &r.colors);
      if (rec.renders.size() > count) {
        const auto i = static_cast<size_t>(r.wheel);
        const float radius = i < rec.config->wheel_springs.size()
                                 ? rec.config->wheel_springs[i].radius
                                 : 0;
        const float factor = i < rec.config->wheel_steering.size()
                                 ? rec.config->wheel_steering[i]
                                 : 0;
        rec.inline_wheels.push_back(
            {rec.renders.back(), part_pose_matrix(rec.config->wheels[i]),
             part_pose_matrix(r.pose), radius > 0 ? radius : .33f, factor, i});
      }
    }
  }
  snap_lamp_glass(rec);
  for (const auto &needle : rec.needles)
    gameref_remove(needle.node);
  rec.needles.clear();
  if (rec.config->native_kind == "car")
    for (size_t i = 0; i < rec.config->cockpit.size(); ++i) {
      const auto &cfg = rec.config->cockpit[i];
      if (!cfg.defined)
        continue;
      const auto gauge = static_cast<CockpitGauge>(i);
      if (Object *pin = create(cfg.resource, cockpit_needle_matrix(cfg, 0), nullptr, 0))
        rec.needles.push_back({pin, gauge});
    }
}
void stock_parts(Jvm &jvm, Object *part, Object *descriptor, int depth = 0) {
  if (depth > 48 || records.size() > 2000)
    return;
  jvm.invoke_by_name(part->class_name, "addStockParts",
                     {Value::make_obj(part), Value::make_obj(descriptor)},
                     false);
  auto *current = record(part);
  if (!current)
    return;
  auto stock = current->config->stock;
  for (uint32_t resource : stock) {
    Object *child = part_create(
        jvm, *index, static_cast<Object *>(gameref_get(part)->parent), resource,
        "stockpart");
    if (!child)
      continue;
    if (!part_install(child, part)) {
      part_destroy(child);
      continue;
    }
    stock_parts(jvm, child, descriptor, depth + 1);
  }
}
Object *add_part(Jvm &jvm, Object *parent, uint32_t resource,
                 Object *descriptor, const std::string &alias) {
  if (!record(parent) || records.size() >= 2000)
    return nullptr;
  Object *child = part_create(
      jvm, *index, static_cast<Object *>(gameref_get(parent)->parent), resource,
      alias);
  if (!child)
    return nullptr;
  // Part.addPart installs onto the car (`install 0 <car> 0 <caller> 0`).
  // The caller's own slots win, so a camshaft stays on the head. A part the
  // caller cannot hold, such as the camshaft belt added by the head and
  // attached to the crankshaft, is then sought on the rest of the car.
  Object *root = parent;
  if (!select(child, parent, 0, 0).parent)
    if (Object *chassis = car(parent); chassis && chassis != parent)
      root = chassis;
  if (!part_install(child, root)) {
    part_destroy(child);
    return nullptr;
  }
  if (descriptor) {
    auto *rec = record(child);
    auto field = [&](const char *name, float fallback) {
      auto it = descriptor->fields.find(name);
      return it == descriptor->fields.end()      ? fallback
             : it->second.tag == ValueTag::Float ? it->second.v.f
             : it->second.tag == ValueTag::Int
                 ? static_cast<float>(it->second.v.i)
                 : fallback;
    };
    rec->state.wear = field("wear", 1);
    rec->state.tear = field("tear", 1);
    // A resource id, read as an integer: a Painter id (0xFFFFxxxx) is
    // negative and does not survive a trip through float.
    const auto color = descriptor->fields.find("color");
    const uint32_t texture =
        color == descriptor->fields.end() ? 0u
        : color->second.tag == ValueTag::Int
            ? static_cast<uint32_t>(color->second.v.i)
            : static_cast<uint32_t>(field("color", 0));
    // Match paint_one and Part.setTexture. A descriptor supplies the body
    // colour to every stock child, but only a CFG texture slot can use it
    // or restore it from a save.
    if (rec->config->texture) assign_texture(child, *rec, texture);
    stock_parts(jvm, child, descriptor);
  }
  return child;
}
void release_side(Record &rec) {
  host_sfx_stop(rec.nitro_voice);
  rec.nitro_voice = 0;
  host_sfx_stop(rec.starter_voice);
  rec.starter_voice = 0;
  host_sfx_stop(rec.whine_voice);
  rec.whine_voice = 0;
  host_sfx_stop(rec.whine_dec_voice);
  rec.whine_dec_voice = 0;
  for (auto &voice : rec.traffic_voice) {
    host_sfx_stop(voice);
    voice = 0;
  }
  host_sfx_stop(rec.radio_voice);
  rec.radio_voice = 0;
  host_sfx_stop(rec.slide_voice);
  rec.slide_voice = 0;
  skid_marks_forget(reinterpret_cast<uintptr_t>(rec.state.object));
  for (Object *tab : rec.sfx) {
    auto table = sfx_items.find(tab);
    if (table == sfx_items.end()) continue;
    for (auto &item : table->second) host_sfx_stop(item.voice);
    sfx_items.erase(table);
    sfx_effects.erase(tab);
  }
}
float comp(Object *o, const char *name) {
  if (!o)
    return 0;
  auto it = o->fields.find(name);
  if (it == o->fields.end())
    return 0;
  if (it->second.tag == ValueTag::Float)
    return it->second.v.f;
  if (it->second.tag == ValueTag::Int)
    return static_cast<float>(it->second.v.i);
  return 0;
}
// Stock Swaybar fields belong to the currently installed part, not an
// accumulating add/remove command. Mount IDs choose the axle; CFG compatibility
// remains authoritative, including the absence of a mount on some chassis.
void configure_anti_roll(Record &rec) {
  rec.dynamics.anti_roll = {};
  if (!runtime || rec.config->native_kind != "car") return;
  for (size_t axle = 0; axle < rec.dynamics.anti_roll.size(); ++axle) {
    const int slot = 701 + static_cast<int>(axle);
    const auto found = rec.children.find(slot);
    const auto *bar = found == rec.children.end() ? nullptr : record(found->second);
    if (!bar || bar->state.parent != rec.state.object || bar->state.parent_slot != slot ||
        !runtime->tree_instance_of(bar->state.object, "java.game.parts.rgearpart.Swaybar"))
      continue;
    const double stiffness = comp(bar->state.object, "force");
    const double damping = comp(bar->state.object, "damping");
    const double wear = bar->state.wear, tear = bar->state.tear;
    if (!std::isfinite(stiffness) || stiffness < 0 || !std::isfinite(damping) || damping < 0 ||
        !std::isfinite(wear) || !std::isfinite(tear))
      continue;
    const double health = std::clamp(wear, 0., 1.) * std::clamp(tear, 0., 1.);
    rec.dynamics.anti_roll[axle] = {stiffness * health, damping * health};
  }
}
double nitro_capacity(Object *chassis) {
  const float capacity = comp(chassis, "tank_nitro");
  return std::isfinite(capacity) ? std::max(0.f, capacity) : 0.;
}
void clamp_nitro(Object *chassis, Record &rec) {
  rec.nitro_remaining = std::clamp(rec.nitro_remaining, 0., nitro_capacity(chassis));
  const float rate = comp(chassis, "consumption_nitro");
  if (!(rec.nitro_remaining > 0 && std::isfinite(rate) && rate > 0))
    rec.nitro_active = rec.nitro_flame = false;
}
void stop_nitro(Record &rec) {
  rec.nitro_requested = rec.nitro_active = rec.nitro_flame = false;
  rec.nitro_input = 0;
  rec.dynamics.drive.nitro = 0;
  rec.nitro_sound_down = false;
  host_sfx_stop(rec.nitro_voice);
  rec.nitro_voice = 0;
}
int field_int(Object *o, const char *name, int fallback = 0) {
  if (!o)
    return fallback;
  auto it = o->fields.find(name);
  if (it == o->fields.end())
    return fallback;
  if (it->second.tag == ValueTag::Int)
    return it->second.v.i;
  if (it->second.tag == ValueTag::Float)
    return static_cast<int>(it->second.v.f);
  return fallback;
}
Object *as_part(Object *obj, int depth = 0) {
  if (!obj || depth > 4)
    return nullptr;
  Object *key = canonical(obj);
  if (record(key))
    return key;
  auto it = obj->fields.find("chassis");
  if (it != obj->fields.end() && it->second.tag == ValueTag::Obj)
    return as_part(it->second.v.o, depth + 1);
  return nullptr;
}
int res_id(Object *o) {
  if (!o)
    return 0;
  if (auto *st = gameref_get(o); st && st->type_id)
    return st->type_id;
  return field_int(o, "id");
}
void retarget(Record &rec, uint32_t id) {
  if (rec.renders.empty())
    return;
  auto *n = gameref_get(rec.renders[0]);
  if (!n)
    return;
  gameref_set_type(*n, static_cast<int32_t>(id));
  n->empty = id == 0;
  if (auto *vehicle = record(car(rec.state.object))) vehicle->hud_revision = 0;
}
PartSlot posed_slot(const Record &rec, const PartSlot &slot) {
  PartSlot copy = slot;
  auto it = rec.slot_pose.find(slot.id);
  if (it == rec.slot_pose.end())
    return copy;
  if (it->second.pos)
    std::copy(it->second.p, it->second.p + 3, copy.pose.position.begin());
  if (it->second.ypr)
    std::copy(it->second.y, it->second.y + 3, copy.pose.rotation.begin());
  return copy;
}
PartMatrix eye_matrix() {
  PartMatrix m{};
  m[0] = m[5] = m[10] = m[15] = 1.f;
  return m;
}
// Root mount type 101–400 selects the corner. The CFG id is not the wheel
// index.
int mount_group(Object *part) {
  int type = 0;
  std::unordered_set<Object *> seen;
  for (Object *child = part; child && seen.insert(child).second;) {
    auto *rec = record(child);
    if (!rec || !rec->state.parent)
      break;
    auto *parent = record(rec->state.parent);
    if (!parent)
      break;
    for (const auto &slot : parent->config->slots)
      if (slot.id == rec->state.parent_slot) {
        type = slot.type;
        break;
      }
    child = rec->state.parent;
  }
  return type >= 101 && type <= 400 ? (type - 101) % 10 : 0;
}
bool corner_gear(int type);
bool linked_frame(Object *part, int base, PartMatrix &out,
                  bool follow_steering = true) {
  if (!base)
    return false;
  const int id = base + mount_group(part);
  std::unordered_set<Object *> seen;
  for (Object *owner = part; owner && seen.insert(owner).second;) {
    auto *rec = record(owner);
    if (!rec)
      break;
    const PartSlot *slot = nullptr;
    for (const auto &candidate : rec->config->slots)
      if (candidate.id == id) {
        slot = &candidate;
        break;
      }
    if (!slot) {
      owner = rec->state.parent;
      continue;
    }
    PartMatrix frame;
    if (!mount_matrix(*rec->config, posed_slot(*rec, *slot), frame))
      return false;
    const int type = slot->type;
    if (rec->dynamic_frames && corner_gear(type)) {
      const int corner = type % 100 - 1;
      // A link follows the suspension, never the spin of the rim mesh.
      const auto& delta = type >= 301 || !follow_steering
                              ? rec->travel_frame[corner] : rec->steered_frame[corner];
      frame = part_matrix_multiply(delta, frame);
    }
    out = part_matrix_multiply(
        part_matrix_multiply(part_matrix_inverse_rigid(world_matrix(part)),
                             world_matrix(owner)),
        frame);
    return true;
  }
  return false;
}
bool mesh_span(uint32_t resource, float &min_y, float &max_y, float &cx,
               float &cz) {
  struct Box {
    bool ok = false;
    float min[3]{}, max[3]{};
  };
  static std::unordered_map<uint32_t, Box> cache;
  auto found = cache.find(resource);
  if (found == cache.end()) {
    Box box;
    if (index) {
      auto model = index->model_for_resource(RpkIndex::pack_from_full(resource),
                                             resource & 0xffffu);
      if (model.ok && !model.source.empty()) {
        std::replace(model.source.begin(), model.source.end(), '\\', '/');
        auto mesh = load_scx_geometry(
            (std::filesystem::path(index->game_root()) / model.source)
                .string());
        if (mesh.info.ok) {
          box.ok = true;
          for (int i = 0; i < 3; ++i) {
            box.min[i] = mesh.info.bbox_min[i] * mesh.position_scale;
            box.max[i] = mesh.info.bbox_max[i] * mesh.position_scale;
          }
        }
      }
    }
    found = cache.emplace(resource, box).first;
  }
  if (!found->second.ok || found->second.max[1] - found->second.min[1] < 1e-6f)
    return false;
  min_y = found->second.min[1];
  max_y = found->second.max[1];
  cx = 0.5f * (found->second.min[0] + found->second.max[0]);
  cz = 0.5f * (found->second.min[2] + found->second.max[2]);
  return true;
}
// Local +Y turned onto the two linked anchors (shortest rotation), origin on
// the first. Shared by the bone rig and the stretched fallback.
PartMatrix anchor_axis(const PartMatrix &a, const PartMatrix &b) {
  using physics::Vec3;
  const Vec3 axis{b[12] - a[12], b[13] - a[13], b[14] - a[14]};
  const Vec3 direction = axis / axis.length();
  const auto turn = direction.y < -1 + 1e-8
      ? physics::Quaternion{1, 0, 0, 0}
      : physics::Quaternion{direction.z, 0, -direction.x, 1 + direction.y};
  auto frame = physics::corner_matrix({}, turn);
  frame[12] = a[12];
  frame[13] = a[13];
  frame[14] = a[14];
  return frame;
}
// Fallback for a two-anchor render without a bone rig (a CV shaft): the
// authored +Y bounds are scaled to span the anchors.
PartMatrix span_between(const PartMatrix &a, const PartMatrix &b, float min_y,
                        float max_y, float cx, float cz) {
  const float dx = b[12] - a[12], dy = b[13] - a[13], dz = b[14] - a[14];
  PartMatrix scale = eye_matrix(), center = eye_matrix();
  scale[5] = std::sqrt(dx * dx + dy * dy + dz * dz) / (max_y - min_y);
  center[12] = -cx;
  center[13] = -min_y;
  center[14] = -cz;
  return part_matrix_multiply(anchor_axis(a, b),
                              part_matrix_multiply(scale, center));
}
// The original add_linked binds bone00 of a linked render to its first
// anchor and bone01 to its second. Only a skinned mesh with both bones can
// follow them; the lookup is redone when the render changes type.
bool link_rig(Record::LinkVisual &vis, const GameRefState &node) {
  if (vis.rig_type == node.type_id)
    return vis.bone_from >= 0;
  vis.rig_type = node.type_id;
  vis.bone_from = vis.bone_to = -1;
  if (!index || node.type_id == 0)
    return false;
  const auto mesh = scene_instances_geometry(static_cast<uint32_t>(node.type_id));
  if (!mesh || mesh->skin_weights.empty())
    return false;
  const int from = character_find_bone(vis.node, node.type_id, *index, "bone00");
  const int to = character_find_bone(vis.node, node.type_id, *index, "bone01");
  if (from < 0 || to < 0 || from == to)
    return false;
  vis.bone_from = from;
  vis.bone_to = to;
  return true;
}
void relink_one(Object *part) {
  auto *rec = record(part);
  if (!rec || rec->links.empty())
    return;
  const bool mounted = car(part) != nullptr;
  for (auto &vis : rec->links) {
    auto *node = gameref_get(vis.node);
    if (!node)
      continue;
    // Always start from the authored pose and the bind skeleton; an
    // inventory part has no chassis anchors and must not keep its last
    // compressed/tilted matrix or bone pose.
    std::copy(vis.rest_pose.begin(), vis.rest_pose.end(), node->local_matrix);
    node->matrix_override = true;
    const bool rigged = link_rig(vis, *node);
    bool posed_bones = false;
    const PartLink *rule = nullptr;
    if (mounted)
      for (const auto &candidate : vis.rules)
        if (!candidate.filter || !candidate.parent_slot ||
            candidate.parent_slot == rec->state.parent_slot) {
          rule = &candidate;
          break;
        }
    PartMatrix first{}, second{};
    if (rule && linked_frame(part, rule->first, first, rule->second != 0)) {
      PartMatrix pose = first;
      bool placed = true;
      if (rule->second) {
        float min_y = 0, max_y = 0, cx = 0, cz = 0;
        const bool found = linked_frame(part, rule->second, second);
        const float dx = second[12] - first[12], dy = second[13] - first[13],
                    dz = second[14] - first[14];
        const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!found || length < 1e-6f) {
          placed = false;
        } else if (rigged) {
          // The rig's frame sits on the first anchor with +Y toward the
          // second; the skin weights deform the mesh between the bones.
          pose = anchor_axis(first, second);
          const float origin[3] = {0, 0, 0}, end[3] = {0, length, 0};
          posed_bones =
              character_place_bone(vis.node, node->type_id, *index, vis.bone_from, origin) &&
              character_place_bone(vis.node, node->type_id, *index, vis.bone_to, end);
        } else if (mesh_span(vis.resource, min_y, max_y, cx, cz)) {
          pose = span_between(first, second, min_y, max_y, cx, cz);
        } else {
          placed = false;
        }
      }
      if (placed)
        std::copy(pose.begin(), pose.end(), node->local_matrix);
    }
    // One anchor moves the whole render (bone00 is its root); a rig left
    // unposed keeps its bind shape.
    if (rigged && !posed_bones)
      character_reset_pose(vis.node);
  }
}
void relink_assembly(Object *part) {
  Object *top = canonical(part);
  std::unordered_set<Object *> seen;
  while (auto *rec = record(top)) {
    if (!seen.insert(top).second)
      return;
    if (!rec->state.parent)
      break;
    top = rec->state.parent;
  }
  seen.clear();
  std::vector<Object *> pending{top};
  for (size_t i = 0; i < pending.size() && i < 512; ++i) {
    if (!seen.insert(pending[i]).second)
      continue;
    relink_one(pending[i]);
    if (auto *rec = record(pending[i]))
      for (const auto &child : rec->children)
        pending.push_back(child.second);
  }
}
double column_angle(const Record& rec, float input, float correction) {
  const double max_steer = std::max(0.f, rec.config->max_steer);
  return std::clamp(input * max_steer + correction, -max_steer, max_steer);
}
double chassis_steering_angle(const Record& rec) {
  return column_angle(rec, rec.steering_input, rec.steering_correction);
}

// The steering constants of a chassis, copied so the physics thread can
// steer between host ticks without reading the record (#203).
struct SteeringGeometry {
  float max_steer = 0, ackermann = 0, ackermann_length = 0, help = 0;
  float speed_sensitivity = .5f;  // wheel lock narrowing with speed, 0-1
  float pad_countersteer_assist = 0.f;  // gamepad: countersteer assist, 0-1 (#564, #774)
  float pad_range = .052f;        // gamepad: margin past a 1.2 g turn at full stick (rad, #774)
  std::array<double, 4> factor{}, center_x{};
};
SteeringGeometry steering_geometry(const Record& rec) {
  SteeringGeometry out;
  out.max_steer = rec.config->max_steer;
  out.ackermann = rec.ackermann;
  out.ackermann_length = rec.config->ackermann_length;
  out.help = rec.steering_help;
  out.speed_sensitivity = std::clamp(host_input_tuning().steer_speed_sensitivity, 0, 100) / 100.f;
  out.pad_countersteer_assist = std::clamp(host_input_tuning().pad_countersteer_assist, 0, 100) / 100.f;
  out.pad_range = std::clamp(host_input_tuning().pad_steering_margin, 1, 8) * .0174533f;
  for (size_t corner = 0; corner < 4; ++corner) {
    const auto& wheel = rec.wheels[corner];
    out.factor[corner] = wheel.steer_set ? wheel.steer
        : corner < rec.config->wheel_steering.size() ? rec.config->wheel_steering[corner] : 0;
    out.center_x[corner] = rec.dynamics.wheels[corner].center.x;
  }
  return out;
}
double steered_wheel_angle(const SteeringGeometry& geometry, float input, float correction,
                           size_t corner) {
  const double max_steer = std::max(0.f, geometry.max_steer);
  const double angle = std::clamp(input * max_steer + correction, -max_steer, max_steer);
  const double factor = geometry.factor[corner];
  const double length = geometry.ackermann != 0 ? geometry.ackermann : geometry.ackermann_length;
  if (std::abs(angle) < 1e-7 || length <= 0) return angle * factor;
  const double radius = length / std::tan(angle);
  const double x = geometry.center_x[corner];
  return (radius <= 0 ? -std::atan2(length, -radius - x)
                      : std::atan2(length, radius + x)) * factor;
}
double wheel_steering_angle(const Record& rec, size_t corner) {
  return steered_wheel_angle(steering_geometry(rec), rec.steering_input,
                             rec.steering_correction, corner);
}

// The hinge of a parent slot's CFG `flap` line, in the authored parent frame.
bool flap_hinge_authored(const PartSlot &mount, physics::FlapGeometry &out) {
  return mount.has_flap && !corner_gear(mount.type) &&
         physics::flap_geometry_from_cfg(mount.flap_pivot, mount.flap_axis,
                                         mount.flap_dir, mount.flap_lo,
                                         mount.flap_hi, out);
}
// Moves a hinge from the authored slot frame to the slot's current setSlotPos
// or damage pose, like the mount itself.
void flap_follow_slot(const Record &parent, const PartSlot &mount,
                      physics::FlapGeometry &hinge) {
  if (parent.slot_pose.find(mount.id) == parent.slot_pose.end()) return;
  PartMatrix authored, moved;
  if (!part_slot_matrix(*parent.config, mount, authored) ||
      !part_slot_matrix(*parent.config, posed_slot(parent, mount), moved))
    return;
  const auto delta = part_matrix_multiply(moved, part_matrix_inverse_rigid(authored));
  physics::flap_transform(hinge, delta.data());
}
bool flap_hinge(const Record &parent, const PartSlot &mount,
                physics::FlapGeometry &out) {
  if (!flap_hinge_authored(mount, out)) return false;
  flap_follow_slot(parent, mount, out);
  return true;
}
void place_child(Object *parent, int slot_id, bool refresh_links = true) {
  auto *p = record(parent);
  if (!p)
    return;
  auto found = p->children.find(slot_id);
  if (found == p->children.end())
    return;
  auto *c = record(found->second);
  if (!c)
    return;
  const PartSlot *mount = nullptr;
  const PartSlot *mate = nullptr;
  for (const auto &s : p->config->slots)
    if (s.id == slot_id)
      mount = &s;
  for (const auto &s : c->config->slots)
    if (s.id == c->state.own_slot)
      mate = &s;
  if (!mount || !mate)
    return;
  PartMatrix parent_frame, child_frame;
  if (!mount_matrix(*p->config, posed_slot(*p, *mount), parent_frame) ||
      !part_slot_matrix(*c->config, posed_slot(*c, *mate), child_frame))
    return;
  auto transform = part_matrix_multiply(parent_frame,
                                        part_matrix_inverse_rigid(child_frame));
  const int type = mount->type;
  const bool gear = corner_gear(type);
  if (gear && p->dynamic_frames) {
    const int corner = type % 100 - 1;
    // The arm anchor follows travel; the wheel/hub also follows steering.
    const auto &delta = type >= 301   ? p->travel_frame[corner]
                        : type >= 201 ? p->steered_frame[corner]
                                      : p->rolling_frame[corner];
    transform = part_matrix_multiply(delta, transform);
    parent_frame = part_matrix_multiply(
        type < 201 ? p->steered_frame[corner] : delta, parent_frame);
  }
  auto *node = gameref_get(found->second);
  if (!node)
    return;
  // A part on a `flap` slot turns about that hinge by its simulated angle
  // (advance_flaps). Closed and latched is the CFG pose.
  physics::FlapGeometry hinge;
  if (c->flap.angle != 0 && c->flap_parent == canonical(parent) &&
      c->flap_slot == slot_id && flap_hinge(*p, *mount, hinge)) {
    PartMatrix turn;
    physics::flap_matrix(hinge, c->flap.angle, turn.data());
    transform = part_matrix_multiply(turn, transform);
  }
  if (p->deformation && !gear && c->config->category == 2)
    transform = p->deformation->carry_frame(transform);
  node->render_pose = false;
  std::copy(transform.begin(), transform.end(), node->local_matrix);
  node->matrix_override = true;
  if (type >= 101 && type <= 104) {
    auto &w = p->wheels[type - 101];
    w.pos[0] = parent_frame[12];
    w.pos[1] = parent_frame[13];
    w.pos[2] = parent_frame[14];
    w.has_pos = true;
    w.live = true;
  } else if (slot_id >= 101 && slot_id < 109) {
    auto &w = p->wheels[slot_id - 101];
    w.pos[0] = parent_frame[12];
    w.pos[1] = parent_frame[13];
    w.pos[2] = parent_frame[14];
    w.has_pos = true;
    w.live = true;
  }
  if (refresh_links)
    relink_assembly(parent);
}
void seed_wheel(Record &rec, int id) {
  if (id < 0 || id >= 8)
    return;
  auto &w = rec.wheels[id];
  w.live = true;
  w.contact = true;
  if (!w.has_pos && static_cast<size_t>(id) < rec.config->wheels.size()) {
    const auto &pose = rec.config->wheels[static_cast<size_t>(id)];
    std::copy(pose.position.begin(), pose.position.end(), w.pos);
    std::copy(pose.rotation.begin(), pose.rotation.end(), w.ypr);
    w.has_pos = true;
    w.has_ypr = true;
  }
}
int wheel_count(Object *self) {
  auto *p = record(self);
  if (!p)
    return 0;
  int n = field_int(self, "wheels");
  if (n <= 0)
    n = static_cast<int>(p->config->wheels.size());
  if (n <= 0 && p->config->native_kind == "car")
    n = 4;
  return std::clamp(n, 0, 8);
}
WheelPhys *wheel_of(Object *wr) {
  if (!wr)
    return nullptr;
  auto ch = wr->fields.find("chassis");
  if (ch == wr->fields.end() || ch->second.tag != ValueTag::Obj)
    return nullptr;
  const int i = field_int(wr, "wheel_id", -1);
  auto *rec = record(ch->second.v.o);
  if (!rec || i < 0 || i >= 8)
    return nullptr;
  return &rec->wheels[static_cast<size_t>(i)];
}
void name_pacejka(WheelPhys &w, int i, float val) {
  if (i == 0)
    w.sliction = val;
  else if (i == 2)
    w.friction = val;
  else if (i == 4)
    w.stiffness = val;
  else if (i == 11)
    w.max_load = val;
  else if (i == 12)
    w.frictn_x = val;
  else if (i == 14)
    w.load_smooth = val;
}
Object *vec3(float x, float y, float z) {
  auto *v = runtime ? runtime->new_object("java.lang.Vector3") : nullptr;
  if (!v)
    return nullptr;
  v->fields["x"] = Value::make_float(x);
  v->fields["y"] = Value::make_float(y);
  v->fields["z"] = Value::make_float(z);
  return v;
}
Object *ypr_obj(float y, float p, float r) {
  auto *v = runtime ? runtime->new_object("java.lang.Ypr") : nullptr;
  if (!v)
    return nullptr;
  v->fields["y"] = Value::make_float(y);
  v->fields["p"] = Value::make_float(p);
  v->fields["r"] = Value::make_float(r);
  return v;
}
bool corner_gear(int type) {
  return (type >= 101 && type <= 104) || (type >= 201 && type <= 204) ||
         (type >= 301 && type <= 304);
}
// One CFG `body` line as a solid in its part's frame. The line's mass is
// spread over its own shape: a box or sphere as written, a phys SCX hull
// when it is a closed surface, else that hull's bounds as a box, else a point.
// The stock game only sums the masses at the body poses (EXTERNAL_RESEARCH
// §4); the inertia this yields is the host model of ENGINE_CONTRACT §11.
physics::MassProperties body_mass_properties(const PartBody &body,
                                            const std::string &game_root) {
  physics::MassProperties shape;
  if (body.shape == PartBodyShape::Box) {
    shape = physics::box_mass(body.mass, {},
                              {body.box_half[0], body.box_half[1], body.box_half[2]});
  } else if (body.shape == PartBodyShape::Sphere) {
    shape = physics::sphere_mass(body.mass, {}, body.sphere_radius);
  } else if (body.shape == PartBodyShape::Mesh && !body.collision_mesh.empty() &&
             !game_root.empty()) {
    const auto mesh = load_scx_geometry(
        (std::filesystem::path(game_root) / body.collision_mesh).string());
    if (mesh.info.ok &&
        !physics::mesh_mass(body.mass, mesh.positions.data(), mesh.positions.size(),
                            mesh.position_scale, mesh.indices.data(), mesh.indices.size(),
                            shape)) {
      const double s = mesh.position_scale;
      const physics::Vec3 lo{mesh.info.bbox_min[0] * s, mesh.info.bbox_min[1] * s,
                             mesh.info.bbox_min[2] * s};
      const physics::Vec3 hi{mesh.info.bbox_max[0] * s, mesh.info.bbox_max[1] * s,
                             mesh.info.bbox_max[2] * s};
      if (lo.finite() && hi.finite())
        shape = physics::box_mass(body.mass, (lo + hi) * .5, (hi - lo) * .5);
    }
  }
  if (shape.empty())
    shape = physics::point_mass(body.mass, {});
  return physics::transformed(shape, part_pose_matrix(body.pose));
}
physics::MassProperties body_mass_properties(const PartBody &body) {
  return body_mass_properties(body, index ? index->game_root() : std::string{});
}
// A slot as a parent mounts a child on it (#555). After loading a part the
// executable re-expresses its slots against its main body (0x0046E400) and
// places children with them (0x00472E80). Measured in the original game with
// pose dumps on the MC's grill frame B at body pitches 0, -0.262 and -0.524
// (resources/notes.md): its children turn by twice the main body's rotation,
// in the body's sense, about the main body's centre (its position plus its
// shape's centre, the body's own rotation left out), within about 1.5 cm.
// Only that frame has a tilted main body and children in the game.
bool mount_matrix(const PartConfig &config, const PartSlot &slot, PartMatrix &matrix) {
  if (!part_slot_matrix(config, slot, matrix))
    return false;
  if (config.main_body < 0 || static_cast<size_t>(config.main_body) >= config.bodies.size())
    return true;
  const PartBody &body = config.bodies[static_cast<size_t>(config.main_body)];
  const auto &r = body.pose.rotation;
  if (r[0] == 0.f && r[1] == 0.f && r[2] == 0.f)
    return true;
  if (!config.mount_turn_ready) {
    PartPose spin;
    spin.rotation = r;
    PartBody upright = body;
    upright.pose.rotation = {};
    const physics::Vec3 centre = body_mass_properties(upright).center;
    PartPose to;
    to.position = {static_cast<float>(centre.x), static_cast<float>(centre.y),
                   static_cast<float>(centre.z)};
    PartPose back;
    back.position = {-to.position[0], -to.position[1], -to.position[2]};
    const PartMatrix turn = part_pose_matrix(spin);
    config.mount_turn = part_matrix_multiply(
        part_pose_matrix(to),
        part_matrix_multiply(part_matrix_multiply(turn, turn), part_pose_matrix(back)));
    config.mount_turn_ready = true;
  }
  matrix = part_matrix_multiply(config.mount_turn, matrix);
  return true;
}
// A part's own mass distribution in its frame, from its bodies only. Cached
// per configuration; the entry keeps the configuration alive so its address
// cannot be reused by another one.
struct CachedMass {
  std::shared_ptr<const PartConfig> config;
  physics::MassProperties local;
};
std::unordered_map<const PartConfig *, CachedMass> part_masses;
physics::MassProperties config_mass(const PartConfig &config,
                                    const std::string &game_root) {
  physics::MassProperties sum;
  for (const auto &body : config.bodies)
    if (body.mass > 0.f)
      physics::accumulate(sum, body_mass_properties(body, game_root));
  return sum;
}
// A mesh body's first mass loads its collision SCX from disk and integrates
// it: about 0.2 ms of file reading per body. Streamed traffic parks a dozen
// car models of about 30 parts each in the first tick entering a city (#699,
// #707). A batch per car on the shared pool barely helped on four E-cores,
// where the workers drain the submission thread's older batches first and the
// game thread read most files alone (~80 ms). So a configuration with a mesh
// body queues its mass when it is loaded, which a script does while it builds
// the car, before parking it; two mass threads read the files meanwhile, and
// the game thread takes queued ones itself when it needs them before they
// start. The result and its log lines are published on the game thread.
struct MassJob {
  std::shared_ptr<const PartConfig> config;
  std::string game_root;
  std::atomic<int> state{0};  // 0 queued, 1 running, 2 done
  physics::MassProperties local;
  std::string log;
  // True when this thread took the job and computed it.
  bool run() {
    int queued = 0;
    if (!state.compare_exchange_strong(queued, 1))
      return false;
    {
      JobLogCapture capture(log);
      local = config_mass(*config, game_root);
    }
    state.store(2);
    state.notify_all();
    return true;
  }
};
class MassThreads {
public:
  void push(std::shared_ptr<MassJob> job) {
    std::call_once(started_, [this] {
      for (int i = 0; i < 2; ++i)
        threads_.emplace_back(mu_, wake_, [this](const WorkerStop& stop) { work(stop); });
    });
    {
      std::lock_guard lock(mu_);
      queue_.push_back(std::move(job));
    }
    wake_.notify_one();
  }
  ~MassThreads() {
    for (auto &thread : threads_)
      thread.request_stop();
  }

private:
  void work(const WorkerStop& stop) {
    while (true) {
      std::shared_ptr<MassJob> job;
      {
        std::unique_lock lock(mu_);
        stop.wait(lock, [this] { return !queue_.empty(); });
        if (queue_.empty()) return;
        job = std::move(queue_.front());
        queue_.pop_front();
      }
      job->run();
    }
  }
  std::once_flag started_;
  std::mutex mu_;
  std::condition_variable wake_;
  std::deque<std::shared_ptr<MassJob>> queue_;
  std::vector<WorkerThread> threads_;
};
MassThreads &mass_threads() {
  static MassThreads instance;
  return instance;
}
std::unordered_map<const PartConfig *, std::shared_ptr<MassJob>> mass_jobs;
void queue_part_mass(const std::shared_ptr<const PartConfig> &config) {
  if (!config || !index || index->game_root().empty() ||
      std::none_of(config->bodies.begin(), config->bodies.end(),
                   [](const PartBody &body) {
                     return body.shape == PartBodyShape::Mesh && body.mass > 0.f &&
                            !body.collision_mesh.empty();
                   }))
    return;
  auto job = std::make_shared<MassJob>();
  job->config = config;
  job->game_root = index->game_root();
  mass_jobs.emplace(config.get(), job);
  mass_threads().push(std::move(job));
}
// Takes `config`'s queued job if no thread started it yet.
void help_part_mass(const PartConfig *config) {
  if (auto found = mass_jobs.find(config); found != mass_jobs.end())
    found->second->run();
}
const physics::MassProperties &
part_mass_properties(const std::shared_ptr<const PartConfig> &config) {
  static const physics::MassProperties none;
  if (!config)
    return none;
  const auto found = part_masses.find(config.get());
  if (found != part_masses.end())
    return found->second.local;
  physics::MassProperties local;
  if (auto job = mass_jobs.find(config.get()); job != mass_jobs.end()) {
    auto &queued = *job->second;
    queued.run();
    for (int state = queued.state.load(); state != 2; state = queued.state.load())
      queued.state.wait(state);
    if (!queued.log.empty())
      std::fputs(queued.log.c_str(), stdout);
    local = queued.local;
    mass_jobs.erase(job);
  } else {
    local = config_mass(*config, index ? index->game_root() : std::string{});
  }
  return part_masses.emplace(config.get(), CachedMass{config, local}).first->second.local;
}
// Mass distribution of `root`'s installed subtree in root's frame. When no
// installed part has a positive body mass, each body-less part with a CFG
// mass counts as a point mass at its origin, as the previous point-mass sum
// did (PartConfig::mass is currently the sum of the body masses, so this
// only matters if a configuration ever carries a mass of its own).
physics::MassProperties subtree_mass_properties(Object *root) {
  physics::MassProperties sum;
  const PartMatrix inverse = part_matrix_inverse_rigid(world_matrix(root));
  const auto tree = part_installed_tree(root);
  // Take every queued mass of the tree first, then wait for the running ones.
  for (const auto &part : tree)
    if (const auto *rec = record(part.object); rec && rec->config &&
                                                !part_masses.count(rec->config.get()))
      help_part_mass(rec->config.get());
  for (const auto &part : tree) {
    auto *rec = record(part.object);
    if (!rec)
      continue;
    const auto &local = part_mass_properties(rec->config);
    if (local.empty())
      continue;
    physics::accumulate(sum, physics::transformed(
        local, part_matrix_multiply(inverse, world_matrix(part.object))));
  }
  if (!sum.empty())
    return sum;
  for (const auto &part : tree) {
    auto *rec = record(part.object);
    if (!rec || !rec->config || !rec->config->bodies.empty() || !(rec->config->mass > 0.f))
      continue;
    const PartMatrix frame = part_matrix_multiply(inverse, world_matrix(part.object));
    physics::accumulate(sum, physics::point_mass(rec->config->mass,
                                                 {frame[12], frame[13], frame[14]}));
  }
  return sum;
}
// Mass properties of the assembled car in the chassis frame: total mass,
// centre of mass, and the principal moments about that centre along the
// chassis axes (kg m^2; the products of inertia are dropped). All zero when
// the installed parts carry no mass at all; a moment is zero (unknown) when
// the fallback point masses leave that axis without spread.
void assembly_mass_properties(Object *chassis, float &mass, float com[3],
                              float inertia[3]) {
  const auto sum = subtree_mass_properties(chassis);
  const auto moments = sum.moments();
  mass = static_cast<float>(sum.mass);
  com[0] = static_cast<float>(sum.center.x);
  com[1] = static_cast<float>(sum.center.y);
  com[2] = static_cast<float>(sum.center.z);
  inertia[0] = static_cast<float>(moments.x);
  inertia[1] = static_cast<float>(moments.y);
  inertia[2] = static_cast<float>(moments.z);
  if (!(mass > 0.f)) {
    mass = 0.f;
    com[0] = com[1] = com[2] = 0.f;
    inertia[0] = inertia[1] = inertia[2] = 0.f;
  }
}
void assembly_mass_center(Object *chassis, float &mass, float com[3]) {
  float inertia[3];
  assembly_mass_properties(chassis, mass, com, inertia);
}
// How far the chassis cage currently moves a corner's wheel centre or strut
// top (the CFG spring base plus travel above the centre), in metres.
double corner_hardpoint_shift(const Record &rec, size_t corner) {
  if (!rec.deformation || corner >= rec.config->wheels.size())
    return 0;
  const auto &position = rec.config->wheels[corner].position;
  const physics::Vec3 center{position[0], position[1], position[2]};
  const auto &wheel = rec.dynamics.wheels[corner];
  const physics::Vec3 up =
      wheel.down.length() > .5 ? -wheel.down.normalized() : physics::Vec3{0, 1, 0};
  const physics::Vec3 hardpoint =
      center + up * (wheel.anchor_length() > 0 ? wheel.anchor_length() : .39);
  return std::max(rec.deformation->displacement(center).length(),
                  rec.deformation->displacement(hardpoint).length());
}
// The five points round a corner's wheel centre whose cage displacement bends
// it (#574): the centre, 20 cm ahead and behind, 15 cm above and below.
std::array<physics::Vec3, 5> corner_bend_points(const Record &rec, size_t corner) {
  const auto &position = rec.config->wheels[corner].position;
  const physics::Vec3 c{position[0], position[1], position[2]};
  return {c, c + physics::Vec3{0, 0, -.2}, c + physics::Vec3{0, 0, .2}, c + physics::Vec3{0, .15, 0},
          c + physics::Vec3{0, -.15, 0}};
}
std::array<physics::Vec3, 5> corner_cage_displacement(const Record &rec, size_t corner) {
  std::array<physics::Vec3, 5> out{};
  if (!rec.deformation || corner >= rec.config->wheels.size()) return out;
  const auto points = corner_bend_points(rec, corner);
  for (size_t k = 0; k < points.size(); ++k) out[k] = rec.deformation->displacement(points[k]);
  return out;
}
// Bent corners (#574). The dented body carries each corner's mounts: the
// wheel centre moves with the cage (at most 25 cm), the difference between
// the cage's sideways displacement ahead of and behind the hub turns its toe
// (at most 0.15 rad), above and below it its camber (0.2 rad). A direct hit
// adds its own bend, and a failing mount (below 10 % of its strength) lets
// the wheel lean in by up to 0.4 rad (SLRR_rev suspension-3d.ts deform,
// 77b0fb6). Before, the body dented while the wheels kept their places: a
// crushed rear rose off the ground on wheels that stayed down (Elias). Each
// corner's bend goes to its WheelConfig (wheel_pose applies it).
void update_wheel_bend(Record &rec) {
  for (size_t corner = 0; corner < 4 && corner < rec.config->wheels.size(); ++corner) {
    const auto d = corner_cage_displacement(rec, corner);
    std::array<physics::Vec3, 5> rel;
    for (size_t k = 0; k < 5; ++k) rel[k] = d[k] - rec.wheel_bend_base[corner][k];
    const double inward = rec.config->wheels[corner].position[0] < 0 ? 1.0 : -1.0;
    auto &bend = rec.wheel_bend[corner];
    bend.offset = rel[0];
    const double length = bend.offset.length();
    if (length > .25) bend.offset = bend.offset * (.25 / length);
    bend.toe = std::clamp((rel[1].x - rel[2].x) * inward / .4, -.15, .15);
    bend.camber = std::clamp((rel[3].x - rel[4].x) * -inward / .3, -.2, .2);
    const auto &hit = rec.wheel_bend_hit[corner];
    bend.offset += hit.offset;
    bend.toe += hit.toe;
    bend.camber += hit.camber;
    const double health = std::min(rec.wheel_mount[corner], rec.wheel_strut[corner]);
    bend.camber -= std::max(0.0, 1 - health / .1) * .4;
    auto &cfg = rec.dynamics.wheels[corner];
    const bool changed = (cfg.bend_offset - bend.offset).length() > .005 ||
                         std::abs(cfg.bend_toe - bend.toe) > .002 || std::abs(cfg.bend_camber - bend.camber) > .002;
    cfg.bend_offset = bend.offset;
    cfg.bend_toe = bend.toe;
    cfg.bend_camber = bend.camber;
    if (changed && std::getenv("SLRR_BEND_LOG"))
      std::fprintf(stderr, "[bend] corner %zu offset %.3f %.3f %.3f m, toe %.2f deg, camber %.2f deg\n", corner,
                   bend.offset.x, bend.offset.y, bend.offset.z, bend.toe * 57.2958, bend.camber * 57.2958);
  }
}
// The parts on a corner's wheel slots: the rim and any other wheel of the
// corner (an outer dually wheel). Each subtree breaks off with its tyre.
void corner_wheel_parts(const Record &rec, size_t corner, std::vector<Object *> &out) {
  for (const auto &slot : rec.config->slots)
    if (slot.type == 101 + static_cast<int>(corner))
      if (const auto child = rec.children.find(slot.id); child != rec.children.end())
        out.push_back(child->second);
}
// A corner's tyre (#461): the Tyre in its first wheel slot's assembly. The
// cached one stands while its parent is still that rim.
Object *corner_tyre(Record &rec, size_t corner) {
  if (corner >= rec.tyre_part.size()) return nullptr;
  std::vector<Object *> rims;
  corner_wheel_parts(rec, corner, rims);
  Object *&cached = rec.tyre_part[corner];
  if (rims.empty()) return cached = nullptr;
  if (cached)
    if (auto *p = record(cached); p && p->state.parent == rims.front()) return cached;
  cached = nullptr;
  if (runtime)
    for (const auto &installed : part_installed_tree(rims.front()))
      if (runtime->tree_instance_of(installed.object,
                                    "java.game.parts.rgearpart.reciprocatingrgearpart.Tyre")) {
        cached = installed.object;
        break;
      }
  return cached;
}
// A tyre part this torn is punctured (#461): the puncture sets its tear to
// 0.05, a crash that tears it this far flattens it too, and a repair that
// brings the tear back inflates it.
constexpr float kFlatTear = .1f;
// Punctures (#461, OpenSLRR): a tyre squashed to its rim while closing fast
// pinches and leaks; one worn to its cords, ground flat to them in one place
// or with its carcass past 160 deg C blows out. A flat tyre comes off its rim when it is pushed sideways (more
// than half its load) or after 3 km run flat: it breaks off as a loose part
// with the next collision pass, and the rim runs on as metal.
void update_punctures(Record &rec, double dt) {
  for (size_t i = 0; i < rec.dynamics.state.size() && i < rec.tyre_part.size(); ++i) {
    const auto &s = rec.dynamics.state[i];
    int &seen = rec.strikes_seen[i];
    const bool struck = s.rim_strikes > seen;
    seen = s.rim_strikes;
    auto *p = rec.tyre_part[i] ? record(rec.tyre_part[i]) : nullptr;
    if (!p || !(p->max_wear > 1e6)) continue;
    if (p->state.tear <= kFlatTear) {
      const bool flat = s.deflation > .9 && s.contact && s.force > 0;
      if (flat) rec.flat_distance[i] += std::abs(s.spin) * rec.dynamics.wheels[i].radius * dt;
      const bool pushed = flat && std::abs(s.tire_force.lateral) > .5 * s.force;
      if (!rec.debeaded[i] && (pushed || rec.flat_distance[i] > 3000)) {
        rec.debeaded[i] = true;
        rec.lost_tyre[i] = rec.tyre_part[i];
        settled_wheel_releases.push_back(rec.tyre_part[i]);
        std::fprintf(stderr, "[tyre] corner %zu came off its rim\n", i);
      }
      continue;
    }
    rec.flat_distance[i] = 0;
    const bool blowout = p->state.wear <= 0 || s.tyre_temperature.carcass > 160 ||
                         s.flat_spot >= physics::kFlatSpotCords;
    // A rim strike pinches the tyre only sometimes (#559): no chance below
    // 4.5 m/s of closing (a 15 cm kerb at about 20 km/h), certain from 9 m/s
    // (about 40 km/h); before, every strike above 2.5 m/s punctured it.
    bool pinched = false;
    if (struck) {
      const double chance = std::clamp((s.rim_strike_speed - 4.5) / 4.5, 0.0, 1.0);
      static std::minstd_rand pinch_dice(5559);
      pinched = std::uniform_real_distribution<double>(0, 1)(pinch_dice) < chance;
      std::fprintf(stderr, "[tyre] corner %zu rim strike at %.1f m/s, pinch chance %.0f%%%s\n", i,
                   s.rim_strike_speed, chance * 100, pinched ? ": pinched" : "");
    }
    if (!blowout && !pinched) continue;
    p->state.tear = .05f;
    rec.puncture[i] = blowout ? 2 : 1;
    std::fprintf(stderr, "[tyre] corner %zu %s\n", i,
                 blowout ? "blew out" : "pinched on its rim and leaks");
  }
}
// The flat spots the solver ground go into each Tyre's fields, which the
// Tyre saves and its repair clears (#461).
void store_flat_spots(Record &rec) {
  for (size_t i = 0; i < rec.dynamics.state.size() && i < rec.tyre_part.size(); ++i) {
    Object *tyre = rec.tyre_part[i];
    const auto &s = rec.dynamics.state[i];
    if (!tyre || tyre != rec.flat_tyre[i] || s.flat_tyre != reinterpret_cast<std::uintptr_t>(tyre))
      continue;
    const float spot = static_cast<float>(s.flat_spot);
    if (spot == rec.flat_seen[i]) continue;
    tyre->fields["flat_spot"] = Value::make_float(spot);
    tyre->fields["flat_spot_angle"] = Value::make_float(static_cast<float>(s.flat_spot_angle));
    rec.flat_seen[i] = spot;
  }
}
// The sliding work since the last charge wears each corner's tyre (#461):
// Tyre.SetInflation sets its life with setMaxWear (kWearJoulesPerUnit
// joules per unit; parts that never call it keep 1 and do not wear). The
// part's wear is a float: small charges wait until they show.
void update_tyre_wear(Record &rec) {
  for (size_t i = 0; i < rec.dynamics.state.size() && i < rec.tyre_part.size(); ++i) {
    const double work = rec.dynamics.state[i].wear_work;
    double &charged = rec.wear_charged[i];
    if (work < charged) charged = work;  // the solver state was reset
    auto *p = rec.tyre_part[i] ? record(rec.tyre_part[i]) : nullptr;
    if (!p || !(p->max_wear > 1e6)) {
      charged = work;
      continue;
    }
    const double used = (work - charged) / (double(p->max_wear) * physics::kWearJoulesPerUnit);
    if (used < 1e-5) continue;
    p->state.wear = static_cast<float>(std::max(0.0, p->state.wear - used));
    charged = work;
  }
}
// The chassis's engine: the direct child carrying the DynoData, as
// configure_drive finds it (stock Chassis.updatevariables takes the child that
// is a Block). Everything installed on it goes with it.
Object *chassis_engine(const Record &rec) {
  for (const auto &[slot, child] : rec.children) {
    const auto dyno = child->fields.find("dynodata");
    if (dyno != child->fields.end() && dyno->second.tag == ValueTag::Obj && dyno->second.v.o)
      return child;
  }
  return nullptr;
}
// The chassis cage has settled after an impact, so its node positions are the
// plastic shape rather than the transient crush peak. SLRR_rev 77b0fb6 ends a
// mount at 0.3 m of hardpoint travel (vehicle-3d.ts moveMounts,
// suspension-3d.ts deform); only travel beyond the dent the corner already had
// when its wheel was fitted counts.
void settle_wheel_mounts(Record &rec, std::vector<Object *> &released) {
  for (size_t corner = 0; corner < 4 && corner < rec.config->wheels.size(); ++corner) {
    const double shift =
        std::max(0.0, corner_hardpoint_shift(rec, corner) - rec.wheel_shift_base[corner]);
    auto &condition = rec.wheel_mount[corner];
    condition = physics::wheel_mount_condition(condition, shift, 0, 0);
    if (condition <= 0)
      corner_wheel_parts(rec, corner, released);
  }
}
// The exe calls Chassis.updatevariables from forceUpdate when the script
// has not set suspend_update. That walk is what fills dynodata and runs
// calcDyno. A part install asks for the same pass once the car is live.
int refresh_depth = 0;
void refresh_chassis(Object *chassis) {
  if (!runtime || !chassis || refresh_depth)
    return;
  chassis = canonical(chassis);
  auto *rec = record(chassis);
  if (!rec) return;
  configure_anti_roll(*rec);
  if (field_int(chassis, "suspend_update")) return;
  ++refresh_depth;
  // Only installed parts write spring and damper settings during this pass.
  // Clear the old contributions so removing a part cannot leave it active.
  for (auto& wheel : rec->wheels) {
    wheel.force = wheel.rest = wheel.min_len = wheel.max_len = 0.f;
    wheel.damp_bound = wheel.damp_rebound = 0.f;
    wheel.has_damping_curve = false;
    wheel.bump_stop_length = wheel.bump_stop_rate = 0.f;
    wheel.diff = wheel.center_diff = {};
    wheel.motion_ratio = -1;
    wheel.ride_frequency = -1;
  }
  runtime->invoke_by_name(chassis->class_name, "updatevariables",
                          {Value::make_obj(chassis)}, false);
  record(chassis)->physics_dirty = true;
  tree_changed(chassis);
  clamp_nitro(chassis, *record(chassis));
  configure_anti_roll(*record(chassis));
  --refresh_depth;
}
// A native car with no script (traffic, fake racers) is finished by its cfg:
// the stock parts, closed, in the create string's colour. A scripted chassis
// builds itself through addStockParts and must not be filled twice.
void install_cfg_stock(Jvm &jvm, Object *part, int depth = 0) {
  if (depth > 48 || records.size() > 2000)
    return;
  auto *current = record(part);
  if (!current)
    return;
  std::string params;
  if (current->colour_set)
    params = "0,0,0,0,0,0," + std::to_string(current->colour_index);
  auto *parent = gameref_get(part);
  for (uint32_t resource : current->config->stock) {
    Object *child = part_create(
        jvm, *index, parent ? static_cast<Object *>(parent->parent) : nullptr,
        resource, "stockpart", params);
    if (!child)
      continue;
    if (!part_install(child, part)) {
      part_destroy(child);
      continue;
    }
    install_cfg_stock(jvm, child, depth + 1);
  }
}

} // namespace

int32_t part_controlled_vehicle() { return controlled_vehicle; }

namespace {
void detach_panel(Object* part, Record& rec, Object* chassis, Record& vehicle);
} // namespace

float part_lamp_power(float condition) {
  if (!(condition > kLampBrokenCondition))
    return 0.f;
  const float t = std::min(1.f, (condition - kLampBrokenCondition) /
                                    (kLampFullCondition - kLampBrokenCondition));
  return .4f + .6f * t;
}

bool part_tear_off(Object *part) {
  part = canonical(part);
  auto *rec = record(part);
  Object *chassis = rec ? car(part) : nullptr;
  auto *vehicle = chassis && chassis != part ? record(chassis) : nullptr;
  if (!vehicle)
    return false;
  detach_panel(part, *rec, chassis, *vehicle);
  return !rec->state.parent;
}

namespace {
bool outlet_pose(Object *part, const PartMatrix &l, const physics::Vec3 &centre,
                 physics::Vec3 &p, physics::Vec3 &d);
}  // namespace
std::string part_flame_texture() {
  const uint16_t cloud = index ? surface_backfire_cloud(*index) : uint16_t(0xffff);
  return cloud != 0xffff ? particle_clouds()[cloud].texture : std::string{};
}
std::vector<FlameJetView> part_flame_jets() {
  std::vector<FlameJetView> out;
  if (!g_flame_jet_bound) return out;
  size_t live = 0;
  for (auto &[key, rec] : records) {
    live += rec.flame_jets.size();
    for (const auto &jet : rec.flame_jets) {
      if (jet.age < 0 || !(jet.life > 0)) continue;
      physics::Vec3 p, d;
      if (!outlet_pose(jet.part, jet.pose, rec.dynamics.body.position, p, d)) continue;
      const float t = std::clamp(jet.age / jet.life, 0.f, 1.f);
      // It shoots out in the first quarter of its life, then shortens by a
      // third as it goes out.
      const float grow = std::clamp(t / .25f, 0.f, 1.f);
      const float shrink = 1.f - .35f * std::clamp((t - .5f) / .5f, 0.f, 1.f);
      FlameJetView view;
      view.root = {float(p.x), float(p.y), float(p.z)};
      view.direction = {float(d.x), float(d.y), float(d.z)};
      view.length = jet.length * (.3f + .7f * grow * (2.f - grow)) * shrink;
      view.width = jet.width;
      view.age = t;
      view.seed = jet.seed;
      view.strength = jet.strength;
      out.push_back(view);
    }
  }
  g_flame_jet_bound = live;
  return out;
}

namespace {
bool city_lamps_on();

// Sample once for all the light resources on the part. The lens meshes
// use the same channels. Gear 7 is the engaged reverse ratio, including
// during an automatic shift or an AI manoeuvre.
uint32_t active_lamp_flags(const Record *chassis, bool city, uint32_t requested) {
  if (!chassis || !chassis->engine_running) return 0;
  const auto &dyn = chassis->dynamics;
  uint32_t flags = city ? 4u : 0u;
  if (dyn.drive.brake > kBrakeLampMin) flags |= 1u;
  if (dyn.gear == 7) flags |= 2u;
  if ((requested & chassis->signals) && dyn.ticks >= chassis->signal_start &&
      (dyn.ticks - chassis->signal_start) % physics::VehicleDynamics::frequency <
          physics::VehicleDynamics::frequency / 2)
    flags |= chassis->signals;
  if ((requested & 256u) && chassis->physics_released && !chassis->physics_suspended &&
      chassis->nitro_flame && contact_visible(chassis->state.object))
    flags |= 256u;
  return flags;
}

// The same interpolated pose and script-to-render Z reflection for
// road lights, nitrous and traffic lenses.
template <typename Light>
void place_car_lamp(Light &light, const float *m, const std::array<float, 3> &p,
                    const std::array<float, 3> &d) {
  for (int i = 0; i < 3; ++i) {
    light.position[i] = m[i] * p[0] + m[4 + i] * p[1] + m[8 + i] * p[2] + m[12 + i];
    light.direction[i] = m[i] * d[0] + m[4 + i] * d[1] + m[8 + i] * d[2];
  }
  light.position[2] = -light.position[2];
  light.direction[2] = -light.direction[2];
  const float length = std::sqrt(light.direction[0] * light.direction[0] +
                                 light.direction[1] * light.direction[1] +
                                 light.direction[2] * light.direction[2]);
  if (length > 1e-6f)
    for (auto &v : light.direction) v /= length;
}
}  // namespace

std::vector<CarLight> part_car_lights(bool lit_only) {
  std::vector<CarLight> out;
  const bool city = lit_only && runtime && city_lamps_on();
  if (light_list_dirty) {
    light_list.clear();
    for (auto &[part, rec] : records)
      if (!rec.lamps.empty() || (rec.flame_light > 0 && rec.flame_light_duration > 0))
        light_list.emplace_back(part, &rec);
    light_list_dirty = false;
  }
  for (auto [part, rec_ptr] : light_list) {
    auto &rec = *rec_ptr;
    // A backfire's flash (#528): one omnidirectional light per car at its
    // outlets, fading over the flame's life.
    if (rec.flame_light > 0 && rec.flame_light_duration > 0) {
      CarLight light;
      light.part = light.car = part;
      light.kind = CarLightKind::Flame;
      light.position = {rec.flame_light_position[0], rec.flame_light_position[1],
                        -rec.flame_light_position[2]};
      light.direction = {0, 0, 0};
      light.diffuse = {1.f, .55f, .2f};
      light.power = std::clamp(rec.flame_light_strength, 0.f, 1.25f) *
                    std::clamp(rec.flame_light / rec.flame_light_duration, 0.f, 1.f);
      out.push_back(light);
    }
    if (rec.lamps.empty())
      continue;
    const auto *vehicle = installed_chassis(&rec);
    if (!vehicle || vehicle == &rec) continue;
    Object *chassis = vehicle->state.object;
    const float power = part_lamp_power(rec.state.wear * rec.state.tear);
    if (lit_only && power <= 0.f)
      continue;
    // Which lamps are lit before the render matrix (#676): in daylight
    // most parts have none, and the matrix lookup was most of the cost.
    const uint32_t active = lit_only ? active_lamp_flags(vehicle, city, 0x137u) : ~0u;
    if (!active || std::none_of(rec.lamps.begin(), rec.lamps.end(),
                               [active](const auto &lamp) { return lamp.flags & active; }))
      continue;
    float m[16];
    if (!scene_instances_render_matrix(part, m))
      continue;
    for (const auto &lamp : rec.lamps) {
      if (!(lamp.flags & active)) continue;
      CarLight light;
      light.part = part;
      light.car = chassis;
      light.kind = lamp.kind;
      light.resource = lamp.resource;
      place_car_lamp(light, m, lamp.position, lamp.direction);
      if (lamp.profile) {
        // Orthogonalise the mount's right vector against the actual beam.
        // It follows body roll and moving headlight parts, even at rest.
        const auto &x = lamp.right;
        float axial = 0;
        for (int j = 0; j < 3; ++j) {
          light.right[j] = m[j]*x[0] + m[4 + j]*x[1] + m[8 + j]*x[2];
          if (j == 2) light.right[j] = -light.right[j];
          axial += light.right[j] * light.direction[j];
        }
        float length2 = 0;
        for (int j = 0; j < 3; ++j) {
          light.right[j] -= axial * light.direction[j];
          length2 += light.right[j] * light.right[j];
        }
        if (length2 > 1e-6f && std::isfinite(length2)) {
          const float inv = 1.f / std::sqrt(length2);
          for (float &v : light.right) v *= inv;
          light.profile = lamp.profile;
        }
      }
      light.diffuse = lamp.light.diffuse;
      light.attenuation = lamp.light.attenuation;
      light.range = lamp.light.range;
      light.theta = lamp.light.theta;
      light.phi = lamp.light.phi;
      light.power = power;
      light.light = lamp.light;
      out.push_back(light);
    }
  }
  // Records are a hash map: a stable order keeps the renderer's light budget
  // from shuffling between frames.
  std::sort(out.begin(), out.end(), [](const CarLight &a, const CarLight &b) {
    return std::tie(a.car, a.part, a.kind) < std::tie(b.car, b.part, b.kind);
  });
  return out;
}

namespace {
bool city_lamps_on() {
  static const std::string kGameLogic = "java.game.GameLogic", kTime = "time";
  Value time = runtime->get_static(kGameLogic, kTime);
  float sec = 0.f;
  if (time.tag == ValueTag::Float)
    sec = time.v.f;
  else if (time.tag == ValueTag::Int)
    sec = static_cast<float>(time.v.i);
  sec = std::fmod(sec, 86400.f);
  if (sec < 0.f)
    sec += 86400.f;
  // Headlights from 17:00 to 6:00 (#313). The stock night starts at 21:00,
  // but dusk is already dark on the default sun cycle. The selector starts at
  // midnight and LIGHTS ON/OFF adds twelve hours.
  constexpr float kLampOn = 17 * 3600.f, kLampOff = 6 * 3600.f;
  return sec < kLampOff || sec >= kLampOn;
}
}  // namespace

void part_traffic_flares(std::vector<TrafficFlare> &out) {
  out.clear();
  if (!runtime) return;
  const bool city = city_lamps_on();
  const auto *player = part_controlled_chassis();
  for (auto *chassis : race_visible_traffic()) {
    // Lane cars can be stopped or kinematic with engine_running cleared.
    // Their registration, not the engine flag, owns these optical effects.
    const auto *rec = record(chassis);
    if (chassis == player || !rec || rec->state.parent || rec->markers.empty() ||
        rec->renders.empty())
      continue;
    uint32_t active = city ? 4u : 0u;
    if (rec->traffic_phase < .5) active |= rec->traffic_side;
    if (!rec->external_motion && rec->physics_released) {
      if (rec->dynamics.drive.brake > kBrakeLampMin) active |= 1u;
      if (rec->dynamics.drive.throttle < 0) active |= 2u;
    }
    if (!active) continue;
    auto *render = rec->renders.front();
    const auto *node = gameref_get(render);
    float power = part_lamp_power(rec->state.wear * rec->state.tear);
    if (!node || !node->type_id || node->light_flags || node->parent != chassis ||
        !contact_visible(render, &power) || !(power > 0.f) || !std::isfinite(power))
      continue;
    float m[16];
    if (!scene_instances_render_matrix(chassis, m))
      continue;
    for (const auto &local : rec->markers) {
      if (!(local.flags & active)) continue;
      auto lens = local;
      lens.render = render;
      lens.power = std::min(power, 1.f);
      place_car_lamp(lens, m, local.position, local.direction);
      out.push_back(lens);
    }
  }
}

bool part_lamp_lit(void *part, uint32_t flags, bool preview) {
  if (!(flags & 0x137u) || (flags & 0x40u) || !runtime)
    return false;
  if (preview) return (flags & 4u) && city_lamps_on();
  auto *own = record(static_cast<Object *>(part));
  if (!own || part_lamp_power(own->state.wear * own->state.tear) <= 0.f) return false;
  const auto *chassis = installed_chassis(own);
  if (!chassis || !chassis->engine_running) return false;
  return (active_lamp_flags(chassis, (flags & 4u) && city_lamps_on(), flags) & flags) != 0;
}

Object *part_create(Jvm &jvm, RpkIndex &resources, Object *parent,
                    uint32_t resource, const std::string &alias,
                    const std::string &params, bool native_only) {
  index = &resources;
  auto cfg = configuration(resource);
  if (!cfg->valid) {
    for (const auto &error : cfg->errors)
      std::fprintf(stderr, "[part] invalid 0x%x %s: %s\n", resource,
                   cfg->source.c_str(), error.c_str());
    return nullptr;
  }
  std::string script =
      native_only ? std::string{} : resources.payload_prop(resource, "script");
  std::replace(script.begin(), script.end(), '\\', '/');
  std::string class_name = "java.game.parts.Part";
  if (!script.empty()) {
    // `script java.game.parts.accessories.stock_Battery_black` is the
    // class name. stem() would cut it at the last dot.
    const bool fqn = script.find('/') == std::string::npos &&
                     script.find('.') != std::string::npos &&
                     (script.size() < 6 ||
                      script.compare(script.size() - 6, 6, ".class") != 0);
    const std::string lookup =
        fqn ? script : std::filesystem::path(script).stem().string();
    if (!jvm.find_class(lookup) &&
        !jvm.load_class(
            fqn ? script
                : (std::filesystem::path(resources.game_root()) / script)
                      .string()))
      return nullptr;
    auto *cls = jvm.find_class(lookup);
    if (!cls)
      return nullptr;
    class_name = cls->name();
  }
  Object *part = jvm.new_object(class_name);
  if (!part)
    return nullptr;
  Record rec;
  rec.state.object = part;
  rec.state.resource = resource;
  rec.config = cfg;
  rec.native_vehicle = script.empty() && cfg->native_kind == "car";
  if (cfg->native_kind == "car")
    rec.nitro_sfx = RpkIndex::make_full_id(resources.open_lib("sound.rpk"), 0x25);
  if (cfg->native_kind == "car")
    rec.starter_sfx = RpkIndex::make_full_id(resources.open_lib("sound.rpk"), 0x0A);
  // PE copies the cfg `texture` line onto the part at create. Catalog
  // shows that id on the color chip: cars:0x0025 is default_white.
  rec.state.texture = cfg->texture;
  float pos[3] = {}, ypr[3] = {};
  int got = 0;
  if (!params.empty()) {
    int colour = 0;
    got = std::sscanf(params.c_str(), "%f,%f,%f,%f,%f,%f,%d", &pos[0], &pos[1],
                      &pos[2], &ypr[0], &ypr[1], &ypr[2], &colour);
    if (got >= 7) {
      rec.colour_set = true;
      rec.colour_index = colour;
    }
  }
  rec.created = ++records_created;
  records.emplace(part, std::move(rec));
  car_list_dirty = light_list_dirty = true;
  auto *node = gameref_upsert(part, GameRefKind::GameType);
  gameref_set_type(*node, resource);
  node->script = part;
  node->class_name = class_name;
  node->alias = alias;
  if (got >= 6) {
    std::copy(pos, pos + 3, node->pos);
    std::copy(ypr, ypr + 3, node->ypr);
  }
  int id = gameref_make_live(part);
  if (parent)
    gameref_make_live(parent);
  gameref_set_parent(part, parent);
  jvm.invoke_by_name(class_name, "<init>",
                     {Value::make_obj(part), Value::make_int(id)}, false);
  node = gameref_get(part);
  gameref_set_type(*node, resource);
  node->script = part;
  node->flags &= ~kWorldTreeRoot;
  node->empty = false;
  gameref_set_parent(part, parent);
  render_part(jvm, part, records.at(part));
  if (script.empty() && cfg->native_kind == "car")
    install_cfg_stock(jvm, part);
  std::printf(
      "[part] create id=0x%x type=0x%x class=%s slots=%zu renders=%zu\n", id,
      resource, class_name.c_str(), cfg->slots.size(),
      records.at(part).renders.size());
  return part;
}
bool part_install(Object *child, Object *root, int own, int target,
                   const float *hint) {
  child = canonical(child);
  root = canonical(root);
  auto *c = record(child);
  if (!c || c->state.parent)
    return false;
  auto selected = select(child, root, own, target, true, hint);
  if (!selected.parent) {
    std::fprintf(
        stderr, "[part] no compatible free slot child=0x%x root=0x%x\n",
        c->state.resource, record(root) ? record(root)->state.resource : 0);
    return false;
  }
  for (Object *ancestor = selected.parent; ancestor;) {
    if (ancestor == child)
      return false;
    auto *p = record(ancestor);
    ancestor = p ? p->state.parent : nullptr;
  }
  auto *p = record(selected.parent);
  PartMatrix parent_frame, child_frame;
  if (!mount_matrix(*p->config, *selected.mount, parent_frame) ||
      !part_slot_matrix(*c->config, *selected.mate, child_frame)) {
    std::fprintf(
        stderr,
        "[part] unsupported slot frame child=0x%x parent=%d/%d own=%d/%d\n",
        c->state.resource, selected.mount->id, selected.mount->type,
        selected.mate->id, selected.mate->type);
    return false;
  }
  auto transform = part_matrix_multiply(parent_frame,
                                        part_matrix_inverse_rigid(child_frame));
  gameref_set_parent(child, selected.parent);
  auto *node = gameref_get(child);
  std::copy(transform.begin(), transform.end(), node->local_matrix);
  node->matrix_override = true;
  c->state.parent = selected.parent;
  c->state.parent_slot = selected.mount->id;
  c->state.own_slot = selected.mate->id;
  p->children[selected.mount->id] = child;
  tree_changed(child);
  // A wheel fitted to a corner whose mount failed starts on a sound mount; a
  // corner that is still dented keeps that dent as its new baseline.
  if (selected.mount->type >= 101 && selected.mount->type <= 104) {
    const auto corner = static_cast<size_t>(selected.mount->type - 101);
    p->wheel_mount[corner] = p->wheel_strut[corner] = 1.f;
    p->wheel_shift_base[corner] = corner_hardpoint_shift(*p, corner);
    p->wheel_bend_base[corner] = corner_cage_displacement(*p, corner);
    p->wheel_bend_hit[corner] = {};
    update_wheel_bend(*p);
  }
  // An engine fitted again starts on a sound mount.
  if (p->config->native_kind == "car" && chassis_engine(*p) == child) {
    p->engine_mount = 1.f;
    p->engine_lost = false;
  }
  loose_panels.erase(c->created);
  if (runtime)
    if (auto *chassis = car(child)) {
      // A rim put back on the car still carries its tyre. Register the
      // whole assembly, not only the part that was clicked into the slot.
      for (const auto &installed : part_installed_tree(child))
        runtime->invoke_by_name(
            chassis->class_name, "addpart",
            {Value::make_obj(chassis), Value::make_obj(installed.object)},
            false);
      refresh_chassis(chassis);
    }
  relink_assembly(child);
  return true;
}
// `filter <category> <mode>`: 1 engine, 2 body (the chassis), 3 running
// gear. Mode 2 hides that category's meshes; 0 and 1 show them again.
void apply_part_filter(Object *part, int category, int mode) {
  auto *rec = record(part);
  if (!rec || !rec->config)
    return;
  if (category == 0 || rec->config->category == category) {
    const bool hide = mode == 2;
    for (Object *render : rec->renders)
      if (auto *node = gameref_get(render))
        if (node->type_id)
          node->empty = hide;
  }
  for (const auto &child : rec->children)
    apply_part_filter(child.second, category, mode);
}
void paint_one(Object *part, uint32_t texture) {
  auto *rec = record(part);
  if (!rec || !rec->config->texture)
    return;
  assign_texture(canonical(part), *rec, texture);
}
void paint_tree(Object *root, uint32_t texture) {
  std::vector<Object *> pending{root};
  std::unordered_set<Object *> seen;
  for (size_t i = 0; i < pending.size() && i < 512; ++i) {
    if (!seen.insert(pending[i]).second)
      continue;
    paint_one(pending[i], texture);
    if (auto *rec = record(pending[i]))
      for (const auto &child : rec->children)
        pending.push_back(child.second);
  }
}
static void apply_driving_options(Record& rec) {
  const auto& options = host_game_options().driving;
  rec.transmission = options.transmission;
  rec.steering_help = std::clamp(options.steering_help, 0.f, 1.f);
  rec.abs_strength = std::clamp(options.abs, 0.f, 1.f);
  rec.asr_strength = std::clamp(options.asr, 0.f, 1.f);
  rec.driving_options_revision = host_driving_options_revision();
}

namespace {
void play_ignition_key();
} // namespace

namespace { void settle_coolant(Record &rec); }
namespace {
void seat_occupant_set(Object* chassis, Object* render);
// The figure each Controller drives with (`renderinstance`, #748).
std::unordered_map<Object*, Object*> controller_renders;
}

namespace {
// 0 for a warm engine, 1 for a cold one (#553): coolant at 20 C or below.
double engine_coldness(const Record &rec) {
  const double coolant = rec.dynamics.coolant();
  return coolant > -100 ? std::clamp((70 - coolant) / 50, 0.0, 1.0) : 1.0;
}

// Idle speed in rpm: the engine's engine_rpm_idle, at least 400. A cold
// engine (#553) idles 250 rpm higher until its coolant is at 70 C.
double engine_idle_rpm(const Record &rec, Object *chassis) {
  return std::max(400.f, comp(chassis, "engine_rpm_idle")) + 250 * engine_coldness(rec);
}
} // namespace

bool part_command(Object *part, const std::string &command) {
  if (Object* body = as_part(part)) part = body;
  else part = canonical(part);
  std::istringstream input(command);
  std::string verb;
  input >> verb;
  if (verb == "sethorn") {
    auto* rec = record(as_part(part));
    int slot = 0;
    if (!rec || !(input >> slot)) return false;
    slot = (slot % 4 + 4) % 4;
    if (slot != rec->horn_slot && slot && index) {
      const auto horn = rec->horns.find(slot);
      if (horn != rec->horns.end() && horn->second.sfx) {
        auto path = index->payload_prop(horn->second.sfx, "sourcefile");
        if (!path.empty()) {
          std::replace(path.begin(), path.end(), '\\', '/');
          host_sfx_play_file((std::filesystem::path(index->game_root()) / path).string(),
                              horn->second.pitch);
        }
      }
    }
    rec->horn_slot = slot;
    return true;
  }
  if (part && part->class_name == "java.io.Controller" &&
      (verb == "controllable" || verb == "leave")) {
    int32_t id = 0;
    if (!(input >> id)) return false;
    if (auto* target = gameref_find_live(id); target && target->kind == GameRefKind::Camera) {
      target->camera_free = verb == "controllable";
      target->cam_pose_init = false;
      target->follow_hold = false;
      return true;
    }
    if (verb == "controllable") {
      controlled_vehicle = id;
      auto* vehicle = gameref_find_live(id);
      Object* chassis = vehicle ? as_part(static_cast<Object*>(vehicle->key)) : nullptr;
      auto* car = record(chassis);
      if (car) {
        apply_driving_options(*car);
        car->cockpit_offset = {};
      }
      const auto* node = gameref_get(chassis);
      const auto* parent = node ? gameref_get(node->parent) : nullptr;
      // Track.lockCar resets the chassis before attaching the controller.
      // A map with a ground shell is driveable. The garage engine test
      // attaches the same controller to a car on the lift.
      if (car && parent && static_cast<Object*>(parent->key)->fields.contains("_ground_shell")) {
        settle_coolant(*car);  // the time it stood parked, before it drives
        car->physics_suspended = false;
        car->physics_released = true;
      }
    } else if (controlled_vehicle == id) {
      if (auto *target = gameref_find_live(id))
        if (auto *rec = record(as_part(static_cast<Object *>(target->key)))) {
          stop_nitro(*rec);
          rec->signals = rec->signal_buttons = 0;
        }
      controlled_vehicle = 0;
    }
    return true;
  }
  if (part && part->class_name == "java.io.Controller" && verb == "renderinstance") {
    // Stock 0x0042E15A stores the Controller's figure (controller+0x2194);
    // the car it controls seats it.
    int32_t id = 0;
    if (!(input >> id)) return false;
    const auto* render = gameref_find_live(id);
    if (render && render->kind == GameRefKind::RenderRef)
      controller_renders[part] = static_cast<Object*>(render->key);
    else
      controller_renders.erase(part);
    return true;
  }
  if (part && part->class_name == "java.io.Controller" && verb == "camera") {
    int id;
    if (!(input >> id)) return false;
    if (auto* cam = gameref_find_live(id); cam && cam->kind == GameRefKind::Camera &&
        controlled_vehicle)
      gameref_follow_vehicle(*cam, controlled_vehicle);
    return true;
  }
  if (verb == "render" || verb == "hide") {
    Object* chassis = as_part(part);
    const auto* car = record(chassis);
    int viewport_id;
    if (car && input >> viewport_id) {
      auto* viewport = gameref_find_live(viewport_id);
      if (viewport && viewport->kind == GameRefKind::Viewport &&
          viewport->vp_w >= .99f && viewport->vp_h >= .99f) {
        auto existing = chassis->fields.find("_hostCockpitCamera");
        Object* camera = existing != chassis->fields.end() ? existing->second.v.o : nullptr;
        if (verb == "hide") {
          if (auto* state = gameref_get(camera)) state->cam_active = false;
          return true;
        }
        int controller_id, camera_index;
        if (!(input >> controller_id >> camera_index) || camera_index < 0 ||
            static_cast<size_t>(camera_index) >= car->config->cameras.size()) return true;
        if (!camera) {
          camera = runtime->new_object("java.render.Camera");
          chassis->fields["_hostCockpitCamera"] = Value::make_obj(camera);
        }
        auto* state = gameref_upsert(camera, GameRefKind::Camera);
        state->cockpit_index = camera_index;
        state->follow_vehicle = gameref_make_live(chassis);
        state->half_aov = 42.f;
        state->dmin = .03f;
        state->dmax = 3000.f;
        gameref_camera_set_fog(*state, 0x0091badb, 1500.f, 3000.f);
        gameref_activate_camera(*state, *viewport, 1);
        return true;
      }
    }
  }
  if (verb == "transmission") {
    auto* rec = record(as_part(part));
    int mode;
    if (!rec || !(input >> mode)) return false;
    rec->transmission = mode;
    return true;
  }
  if (verb == "engine") {
    // Engine state (#504): "off", "ignition", "starter", "start" (ignition
    // + starter) or "auto" (ignition on, cranks on the accelerator, as the
    // driverless cars), or the numbers 0-4 in that order. Every mode but
    // auto gives the car back to the IGNITION and STARTER controls.
    auto* rec = record(as_part(part));
    std::string mode;
    if (!rec || !(input >> mode)) return false;
    static constexpr const char* modes[] = {"off", "ignition", "starter", "start", "auto"};
    int index = -1;
    for (int i = 0; i < 5; ++i)
      if (mode == modes[i] || mode == std::to_string(i)) index = i;
    if (index < 0) return false;
    rec->engine_auto = index == 4;
    if (index != 2 && rec->ignition != (index != 0)) {
      rec->ignition = index != 0;
      if (index != 4) play_ignition_key();
    }
    // A crank lasts until the engine fires, at most 3 s.
    rec->starter_command = index == 2 || index == 3 ? 3.0 : 0.0;
    return true;
  }
  if (verb == "gearbox") {
    // Gearbox (#526): "synchro", "dog" or "sequential", then any of "cut"
    // (ignition cut), "blip" (auto-blip) and "straight" (straight-cut
    // whine); "part" gives the car back its part's box.
    auto* rec = record(as_part(part));
    std::string type;
    if (!rec || !(input >> type)) return false;
    if (type == "part") {
      rec->box_override.reset();
      return true;
    }
    using T = physics::Gearbox::Type;
    physics::Gearbox box;
    if (type == "synchro") box.type = T::Synchro;
    else if (type == "dog") box.type = T::Dog;
    else if (type == "sequential") box.type = T::Sequential;
    else return false;
    bool straight = false;
    for (std::string flag; input >> flag;) {
      if (flag == "cut") box.ignition_cut = true;
      else if (flag == "blip") box.auto_blip = true;
      else if (flag == "straight") straight = true;
      else return false;
    }
    rec->box_override = box;
    rec->box_override_straight = straight;
    return true;
  }
  if (verb == "damage_multiplier") {
    auto* rec = record(as_part(part));
    float value;
    if (!rec || !(input >> value) || !std::isfinite(value)) return false;
    rec->damage_multiplier = std::max(0.f, value);
    return true;
  }
  if (verb == "difflock") {
    auto* chassis = as_part(part);
    float value;
    if (!record(chassis) || !(input >> value) || !std::isfinite(value)) return false;
    chassis->fields["diff_lock"] = Value::make_float(std::clamp(value, 0.f, 1.f));
    return true;
  }
  if (verb == "steerhelp" || verb == "abs" || verb == "asr") {
    auto* rec = record(as_part(part));
    float value;
    if (!rec || !(input >> value) || !std::isfinite(value)) return false;
    (verb == "abs" ? rec->abs_strength : verb == "asr" ? rec->asr_strength :
                                                       rec->steering_help) = std::clamp(value, 0.f, 1.f);
    return true;
  }
  if (verb == "texture") {
    // Catalog and the car selector send this on the Vehicle, which is the
    // chassis's owner. The second number, 1, repaints every painted part.
    Object *root = part;
    if (!record(root) && part) {
      auto it = part->fields.find("chassis");
      if (it != part->fields.end() && it->second.tag == ValueTag::Obj &&
          it->second.v.o)
        root = canonical(it->second.v.o);
    }
    if (!record(root))
      return false;
    unsigned long id = 0;
    int mode = 1;
    if (!(input >> id))
      return false;
    input >> mode;
    if (mode)
      paint_tree(root, static_cast<uint32_t>(id));
    else
      paint_one(root, static_cast<uint32_t>(id));
    return true;
  }
  auto *rec = record(part);
  if (!rec && verb == "corpse") {
    // Bot.enterCar empties the seat ("corpse 0 0") before the car has its
    // state; an empty seat needs none (#748).
    int seat_index = -1, render_id = -1;
    if (!(input >> seat_index >> render_id) || seat_index != 0 || render_id) return false;
    seat_occupant_set(part, nullptr);
    return true;
  }
  if (!rec)
    return false;
  if (verb == "reload" && rec->config->native_kind == "car") {
    // MWM 45A244; Track.lockCar calls this explicitly. forceUpdate, reset,
    // repair and installing a bottle must not silently refill the aggregate.
    rec->nitro_remaining = nitro_capacity(part);
    return true;
  }
  if (verb == "repair") {
    repair_part(part, *rec);
    return true;
  }
  if (verb == "setsteer" && rec->config->native_kind == "car") {
    float value = 0;
    if (!(input >> value) || !std::isfinite(value))
      return false;
    rec->steering_input = std::clamp(value, -1.f, 1.f);
    rec->wheel_draw.reset();
    rec->steering_request = rec->steering_input;
    rec->steering_correction = 0.f;
    if (rec->dynamic_frames) {
      // A parked chassis already has suspension/hub frames. Rebuild them
      // with the new steering before placing parts, not at the next repair.
      pose_wheels(part, *rec);
      return true;
    }
    for (const auto &slot : rec->config->slots)
      if (slot.type >= 101 && slot.type <= 304)
        place_child(part, slot.id, false);
    relink_assembly(part);
    return true;
  }
  if (verb == "install") {
    // `install <cursor> <root> <ownSlot> <target> <slot> [x y z]`.
    // Loading a car names the exact parent slot. A drop also sends the
    // point, and the nearest free slot there wins. The own slot is unused,
    // as in the original command.
    int cursor = 0, root_id = 0, own_slot = 0, target_id = 0, slot = 0;
    if (!(input >> cursor >> root_id))
      return true;
    const bool have_own = static_cast<bool>(input >> own_slot);
    (void)own_slot;
    const bool have_target = have_own && static_cast<bool>(input >> target_id);
    const bool have_slot = have_target && static_cast<bool>(input >> slot);
    float hint[3];
    const bool have_hint = have_slot && (input >> hint[0] >> hint[1] >> hint[2]);
    const int object_id = have_target && target_id ? target_id : root_id;
    if (auto *node = gameref_find_live(object_id))
      part_install(part, static_cast<Object *>(node->key), 0,
                   have_slot ? slot : 0, have_hint ? hint : nullptr);
    return true;
  }
  if (verb == "remove") {
    int unused = 0, target = 0;
    if (!(input >> unused >> target))
      return true;
    auto *node = gameref_find_live(target);
    if (!node)
      return true;
    Object *chassis = runtime ? car(part) : nullptr;
    if (chassis) {
      for (const auto &descendant : part_installed_tree(part))
        runtime->invoke_by_name(
            chassis->class_name, "rempart",
            {Value::make_obj(chassis), Value::make_obj(descendant.object)},
            false);
    }
    tree_changed(part);
    if (auto *parent = record(rec->state.parent))
      parent->children.erase(rec->state.parent_slot);
    rec->state.parent = nullptr;
    rec->state.parent_slot = rec->state.own_slot = 0;
    gameref_set_parent(part, node->key);
    gameref_set_matrix(part, 0, 0, 0, 0, 0, 0);
    relink_assembly(part);
    refresh_chassis(chassis);
    return true;
  }
  if (verb == "reset" && rec->config->native_kind == "car") {
    // Stock reset zeroes the velocities and the steer, then sleeps the body.
    // It does not move the chassis. start is what releases it.
    rec->physics_suspended = true;
    rec->physics_pending_placement = false;
    rec->physics_released = false;
    rec->steering_input = 0.f;
    rec->steering_request = rec->steering_correction = 0.f;
    rec->dynamics.body.velocity = {};
    rec->dynamics.body.momentum = {};
    rec->dynamics.reset_drive();
    rec->engine_running = false;
    stop_nitro(*rec);
    part_park_chassis(part, false);
    for (const auto &slot : rec->config->slots)
      if (slot.type >= 101 && slot.type <= 304)
        place_child(part, slot.id, false);
    relink_assembly(part);
    return true;
  }
  if (verb == "start" && rec->config->native_kind == "car") {
    rec->brake_hold = false;
    rec->physics_suspended = false;
    rec->physics_released = true;
    return true;
  }
  if (verb == "stop" && rec->config->native_kind == "car") {
    rec->physics_released = false;
    stop_nitro(*rec);
    return true;
  }
  if (verb == "idle" && rec->config->native_kind == "car") {
    // Stock idle (0x0045A279) sets the engine speed (car+0x1E18) to the
    // engine's idle speed (engine+0xEC) and does nothing else; City sends it
    // on a start grid after reset and stop, CarSelect on its show car.
    // OpenSLRR adds "idle ignition" (#748): the ignition goes on with the
    // engine running, so the car waits at idle for start. Plain idle leaves
    // the ignition as it is, so an engine that is off spins down again.
    std::string flag;
    input >> flag;
    const bool ignition = flag == "ignition";
    if (!flag.empty() && !ignition) return false;
    if (rec->native_vehicle || comp(part, "maxRPM") <= 0) return true;
    rec->dynamics.engine_omega = engine_idle_rpm(*rec, part) / 9.54929658551372;
    if (ignition) {
      rec->ignition = true;
      rec->starter_command = 0;
      rec->dynamics.engine_running = true;
      rec->engine_running = true;
    }
    return true;
  }
  if (verb == "corpse" && rec->config->native_kind == "car") {
    // Stock corpse (0x004593F9, "%*s %d %d"): seat index, then the live id
    // of a RenderRef to seat there, 0 to empty it. Bot leaves its figure in
    // a car it gets out of; TestTrack seats a policeman. The cfg has one
    // seat, the driver's, which is all stock uses.
    int seat_index = -1, render_id = 0;
    if (!(input >> seat_index >> render_id) || seat_index != 0) return false;
    Object* render = nullptr;
    if (render_id) {
      const auto* node = gameref_find_live(render_id);
      if (!node || node->kind != GameRefKind::RenderRef) return false;
      render = static_cast<Object*>(node->key);
    }
    seat_occupant_set(part, render);
    return true;
  }
  if (verb == "brake" && rec->config->native_kind == "car") {
    // Stock brake (0x00459DD2) sets flag 0x40000; while it is set the drive
    // step (0x0044EB24) zeroes the throttle, holds the brake and selects
    // neutral, until start (or a change of driver) clears it. City sends it
    // at a race finish, and a street race sends no start afterwards, so like
    // SLRR_rev java-car-brake.ts the hold ends once the car has stopped.
    rec->brake_hold = true;
    return true;
  }
  if (verb == "cruise") {
    // Stock cruise (0x004598E9): "cruise <f>" with f > 0 sets the speed
    // limiter flag (car+0x70 bit 0x1000), otherwise clears it. Vehicle.java
    // sends 0 or 1 from setCruiseControl. configure_drive applies it.
    float value = 0;
    if (!(input >> value)) return false;
    rec->cruise = value > 0;
    return true;
  }
  if (verb == "suspend" && rec->config->native_kind == "car") {
    rec->physics_suspended = true;
    rec->physics_released = false;
    stop_nitro(*rec);
    return true;
  }
  if (verb == "wakeup" && rec->config->native_kind == "car") {
    rec->physics_suspended = false;
    return true;
  }
  if (verb == "flap_toggle") {
    // Mechanic's tuning click. Same hinge as Part.flap(1) and a hit.
    flap_geometry_for(part, *rec);
    physics::flap_toggle(rec->flap);
    return true;
  }
  if (verb == "filter") {
    int category = 0, mode = 0;
    if (input >> category >> mode)
      apply_part_filter(part, category, mode);
    return true;
  }
  return false;
}
PartRenderOwner part_render_link(void *key, PartRenderOwner parent) {
  const auto found = records.find(static_cast<Object *>(key));
  if (found == records.end()) return parent;
  auto &part = found->second;
  if (part.state.parent && part.state.parent == parent.part)
    return {part.state.object, parent.chassis};
  const auto *root = installed_chassis(&part);
  return {part.state.object, root ? root->state.object : nullptr};
}

Object *part_render_owner(void *key) {
  for (int depth = 0; key && depth < 32; ++depth) {
    auto *node = gameref_get(key);
    auto *owner = static_cast<Object *>(node ? node->key : key);
    if (records.contains(owner)) return owner;
    if (!node)
      return nullptr;
    key = node->parent;
  }
  return nullptr;
}
bool part_destroy(Object *part) {
  // A running batch may read the shells of installed parts.
  part_physics_join();
  part = canonical(part);
  auto *rec = record(part);
  if (!rec)
    return false;
  // A promoted map prop that is removed any other way (world change, lost
  // ground shell) reappears as scenery where it last rested.
  if (rec->config->native_kind == "native_dynamic") scene_instances_settle_dynamic(part, nullptr);
  if (auto* chassis = car(part); chassis && chassis != part)
    if (auto* vehicle = record(chassis)) {
      vehicle->physics_dirty = true;
      vehicle->body_support_dirty = true;
      ++tree_revision;
      ++vehicle->tree_revision;
    }
  loose_panels.erase(rec->created);
  repair_relink_pending.erase(part);
  pending_damage.erase(part);
  if (auto camera = part->fields.find("_hostCockpitCamera"); camera != part->fields.end())
    gameref_remove(camera->second.v.o);
  auto children = rec->children;
  for (auto entry : children)
    part_destroy(entry.second);
  if (runtime)
    if (auto *chassis = car(part); chassis && chassis != part)
      runtime->invoke_by_name(chassis->class_name, "rempart",
                              {Value::make_obj(chassis), Value::make_obj(part)},
                              false);
  tree_changed(part);
  if (auto *parent = record(rec->state.parent))
    parent->children.erase(rec->state.parent_slot);
  for (auto *render : rec->renders)
    gameref_remove(render);
  for (const auto &needle : rec->needles)
    gameref_remove(needle.node);
  release_side(*rec);
  records.erase(part);
  car_list_dirty = light_list_dirty = true;
  gameref_remove(part);
  return true;
}
bool part_paint_textures(Object *part, uint32_t *current, uint32_t *source) {
  auto *rec = record(part);
  if (!rec)
    return false;
  if (current)
    *current = rec->state.texture;
  if (source)
    *source = rec->config->texture;
  return true;
}
bool part_set_paint_texture(Object *part, uint32_t texture) {
  auto *rec = record(part);
  if (!rec || !rec->config->texture)
    return false;
  assign_texture(canonical(part), *rec, texture);
  return true;
}
bool part_paint_texture_shared(uint32_t texture, Object *part) {
  return texture_in_use(texture, canonical(part));
}
Object *part_showing_texture(uint32_t texture) {
  for (const auto &[part, rec] : records)
    if (texture && rec.state.texture == texture)
      return part;
  return nullptr;
}
std::vector<InstalledPart> part_installed_tree(Object *root) {
  std::vector<InstalledPart> out;
  std::unordered_set<Object *> seen;
  auto visit = [&](auto &&visit, Object *p) -> void {
    auto *rec = record(p);
    if (!rec || !seen.insert(p).second)
      return;
    out.push_back(rec->state);
    for (auto entry : rec->children)
      visit(visit, entry.second);
  };
  visit(visit, canonical(root));
  return out;
}

namespace {
bool finite_frame(const PartMatrix& frame) {
  return std::all_of(frame.begin(),frame.end(),[](float value){return std::isfinite(value);});
}
// Validate script-width motion before publishing any node fields. A finite
// double solver value can still overflow the GameRef's float representation.
std::array<float, 6> script_motion(const physics::RigidBody& body, const PartMatrix& parent) {
  const std::array motion{body.velocity, body.omega()};
  std::array<float, 6> out{};
  for (size_t kind = 0; kind < motion.size(); ++kind)
    for (int axis = 0; axis < 3; ++axis) {
      const double value = parent[axis * 4] * motion[kind].x +
          parent[axis * 4 + 1] * motion[kind].y + parent[axis * 4 + 2] * motion[kind].z;
      if (!std::isfinite(value) || std::fabs(value) > std::numeric_limits<float>::max())
        throw std::runtime_error("unrepresentable script rigid motion");
      out[kind * 3 + axis] = static_cast<float>(value);
    }
  return out;
}
// Zero moments (no shaped body) keep the solid box of the bounds.
bool initialize_loose_body(physics::RigidBody& body,double mass,
                           physics::Vec3 lo,physics::Vec3 hi,physics::Vec3 center,
                           const PartMatrix* frame,uint32_t resource,
                           physics::Vec3 moments = {}) {
  try {
    auto candidate = body;
    candidate.configure(mass,lo,hi,center,moments);
    if (frame) candidate.set_frame(*frame);
    body = candidate;
    return true;
  } catch (const std::exception& error) {
    std::fprintf(stderr,"[phys] rejected loose body type=0x%x: %s\n",resource,error.what());
    return false;
  }
}

void invalidate_body_support(Object* part) {
  if (auto* chassis = car(part))
    if (auto* rec = record(chassis)) {
      rec->body_support_dirty = true;
      rec->hud_revision = 0;
    }
}

void lift_scrape_points(Object* chassis, Record& rec);
void rebuild_body_support(Object* chassis, Record& rec) {
  using physics::Vec3;
  auto& dynamics = rec.dynamics;
  dynamics.body_support_count = 0;
  dynamics.scrape_count = 0;
  dynamics.scrape_lift = {};
  std::array<Vec3, 8> lowest{}, hanging{}, highest{}, widest{};
  std::array<double, 8> height, hanging_height, top, width;
  top.fill(-std::numeric_limits<double>::infinity());
  width.fill(-std::numeric_limits<double>::infinity());
  dynamics.hull_count = 0;
  height.fill(std::numeric_limits<double>::infinity());
  hanging_height.fill(std::numeric_limits<double>::infinity());
  const auto to_chassis = part_matrix_inverse_rigid(world_matrix(chassis));
  const auto transform = [](const PartMatrix& m, Vec3 p) {
    return Vec3{m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12],
                m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
  };
  for (const auto& item : part_installed_tree(chassis)) {
    auto* part = record(item.object);
    if (!part) continue;
    bool scrapes = false;
    if (item.object != chassis) {
      auto* branch = part;
      int depth = 0;
      while (branch && branch->state.parent != chassis && ++depth < 64)
        branch = record(branch->state.parent);
      if (!branch || branch->state.parent != chassis) continue;
      const auto mount = std::find_if(rec.config->slots.begin(), rec.config->slots.end(),
          [&](const auto& slot) { return slot.id == branch->state.parent_slot; });
      // Running gear already has its wheel contact. Hinged panels keep their
      // existing no-floor-contact policy; do not freeze a swinging door here.
      if (mount != rec.config->slots.end() && (corner_gear(mount->type) || mount->has_flap))
        continue;
      // Engine hardware (exhaust pipes, tips and mufflers, sumps) hangs below
      // the floor and scrapes; it does not hold the car up. Counted as body
      // supports, a lowered car's exhaust carried up to 1.5 kN at rest and
      // dragged on the road at 0.4 friction: the rear lost its load and the
      // car went sideways under power (Baiern GT III). Its low points are
      // scrape points instead (#467).
      scrapes = runtime && runtime->tree_instance_of(item.object, "java.game.parts.EnginePart");
    }
    const auto part_frame = world_matrix(item.object);
    const auto from_part = part_matrix_multiply(to_chassis, part_frame);
    for (auto* render : part->renders) {
      const auto* node = gameref_get(render);
      if (!node || node->light_flags) continue;
      const auto mesh = scene_instances_geometry(static_cast<uint32_t>(node->type_id));
      if (!mesh) continue;
      // RenderRefs are already local to their owning part. world_matrix
      // only follows native Part records, not a RenderRef's scene parent.
      const auto mesh_to_part = node_local(render);
      for (size_t v = 0; v + 2 < mesh->positions.size(); v += 3) {
        Vec3 p = transform(mesh_to_part, {mesh->positions[v] * mesh->position_scale,
            mesh->positions[v + 1] * mesh->position_scale,
            mesh->positions[v + 2] * mesh->position_scale});
        if (part->deformation) p += part->deformation->displacement(p);
        p = transform(from_part, p);
        if (!p.finite()) continue;
        const double z = (p.z - dynamics.body.minimum.z) /
            std::max(.01, dynamics.body.maximum.z - dynamics.body.minimum.z);
        const size_t sector = (p.x >= dynamics.body.center.x ? 4 : 0) +
            static_cast<size_t>(std::clamp(z * 4, 0.0, 3.0));
        auto& low = scrapes ? hanging_height : height;
        if (p.y < low[sector]) {
          low[sector] = p.y;
          (scrapes ? hanging : lowest)[sector] = p;
        }
        if (!scrapes) {
          if (p.y > top[sector]) {
            top[sector] = p.y;
            highest[sector] = p;
          }
          const double out = std::abs(p.x - dynamics.body.center.x);
          if (out > width[sector]) {
            width[sector] = out;
            widest[sector] = p;
          }
        }
      }
    }
  }
  for (size_t i = 0; i < lowest.size(); ++i)
    if (std::isfinite(height[i])) dynamics.body_supports[dynamics.body_support_count++] = lowest[i];
  for (size_t i = 0; i < hanging.size(); ++i)
    if (std::isfinite(hanging_height[i])) dynamics.scrape_points[dynamics.scrape_count++] = hanging[i];
  for (size_t i = 0; i < highest.size(); ++i) {
    if (std::isfinite(top[i])) dynamics.hull_points[dynamics.hull_count++] = highest[i];
    if (std::isfinite(width[i])) dynamics.hull_points[dynamics.hull_count++] = widest[i];
  }
  lift_scrape_points(chassis, rec);
  rec.body_support_dirty = false;
}

// The world's wind (part_set_wind) and the driving-world time that carries
// its gusts. The host advances it as it prepares each physics batch, which
// takes a copy of both.
physics::Wind world_wind;
double wind_clock = 0;

// The car body gets real-life drag and lift; installed parts' CFG `wing`
// lines authored as wings act as airfoils in their current mount pose, as the
// EXE's per-part wing nodes follow their parts (0x44B48C, 0x48E880). Body
// surface lines only describe the shape the body model already covers.
void rebuild_aerodynamics(Object* chassis, Record& rec) {
  auto& aero = rec.dynamics.aero;
  aero.wings.clear();
  aero.panels.clear();
  aero.body = !rec.native_vehicle;
  if (rec.native_vehicle) return;
  const auto to_chassis = part_matrix_inverse_rigid(world_matrix(chassis));
  for (const auto& item : part_installed_tree(chassis)) {
    const auto* part = record(item.object);
    if (!part || !part->config || part->config->wings.empty()) continue;
    const auto m = part_matrix_multiply(to_chassis, world_matrix(item.object));
    for (const auto& line : part->config->wings) {
      // A body surface line (#549): the Invictus Aero calculator's panels,
      // type 4 with exponent 0.666, each a face of the installed body.
      const bool panel = !part_wing_is_airfoil(line) && line.type == 4 &&
                         std::abs(line.exponent - .666f) < .002f;
      if (!part_wing_is_airfoil(line) && !panel) continue;
      const auto& p = line.position;
      const auto& n = line.normal;
      physics::AeroWing wing;
      wing.position = {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12],
                       m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
                       m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
      wing.normal = physics::Vec3{m[0] * n[0] + m[4] * n[1] + m[8] * n[2],
                                  m[1] * n[0] + m[5] * n[1] + m[9] * n[2],
                                  m[2] * n[0] + m[6] * n[1] + m[10] * n[2]}.normalized();
      wing.area = part_wing_area(line);
      if (!(wing.position.finite() && wing.normal.length() > .5 &&
            std::isfinite(wing.area) && wing.area > (panel ? .005 : 0)))
        continue;
      if (panel)
        aero.panels.push_back({wing.position, wing.normal, wing.area});
      else
        aero.wings.push_back(wing);
    }
  }
}

bool dynamics_configure(Object *chassis, Record &rec, const PartMatrix &frame,
                        bool preserve_parked_wheels = false) {
  rec.walk_revision = 0;
  auto unavailable = [&](const char *reason) {
    if (!rec.physics_reported) {
      std::printf("[phys] unavailable type=0x%x: %s\n", rec.state.resource,
                  reason);
      std::fflush(stdout);
      rec.physics_reported = true;
    }
    return false;
  };
  float mass = 0, com[3]{}, inertia[3]{};
  assembly_mass_properties(chassis, mass, com, inertia);
  if (!(mass > 0))
    return unavailable("missing positive CFG body mass");
  const uint32_t render = rec.render_set ? rec.render_id : rec.config->render;
  auto model = index->model_for_resource(RpkIndex::pack_from_full(render),
                                         render & 0xffff);
  if (!model.ok)
    return unavailable("missing chassis render");
  std::replace(model.source.begin(), model.source.end(), '\\', '/');
  auto path = game_path(std::filesystem::path(index->game_root()) / model.source);
  auto ext = path.extension().string();
  for (char &c : ext)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (ext == ".scy") {
    auto scx = path;
    scx.replace_extension(".scx");
    scx = game_path(scx);
    if (std::filesystem::exists(scx))
      path = scx;
  }
  // The chassis render's bounds, read once per file (#620: every traffic car
  // configures a contact body; reading the mesh each time cost a disk load).
  static std::unordered_map<std::string, std::pair<physics::Vec3, physics::Vec3>> bounds_cache;
  auto cached = bounds_cache.find(path.string());
  if (cached == bounds_cache.end()) {
    auto geometry = load_scx_geometry(path.string());
    if (!geometry.info.ok)
      return unavailable("unreadable chassis geometry");
    const double scale = geometry.position_scale;
    cached = bounds_cache
                 .emplace(path.string(),
                          std::pair{physics::Vec3{geometry.info.bbox_min[0] * scale, geometry.info.bbox_min[1] * scale,
                                                  geometry.info.bbox_min[2] * scale},
                                    physics::Vec3{geometry.info.bbox_max[0] * scale, geometry.info.bbox_max[1] * scale,
                                                  geometry.info.bbox_max[2] * scale}})
                 .first;
  }
  const physics::Vec3 lo = cached->second.first, hi = cached->second.second;
  // A changed assembly (a part broke off) keeps the body's velocity and spin,
  // not its angular momentum, as SLRR_rev 77b0fb6 does after a detach
  // (vehicle-3d.ts advance: setMass, then setAngularVelocity(omega)).
  const auto velocity = rec.dynamics.body.velocity;
  const auto omega = rec.dynamics.body.omega();
  // The installed parts' own mass distribution. A few point masses (a car
  // whose parts lack body shapes) can leave an axis nearly free, so no axis
  // drops below 30 % of the solid box of the chassis render bounds, which also
  // remains the fallback for any axis the parts cannot give.
  const physics::Vec3 size = hi - lo;
  const double box[3] = {mass * (size.y * size.y + size.z * size.z) / 12,
                         mass * (size.x * size.x + size.z * size.z) / 12,
                         mass * (size.x * size.x + size.y * size.y) / 12};
  physics::Vec3 moments;
  double* axes[3] = {&moments.x, &moments.y, &moments.z};
  for (int axis = 0; axis < 3; ++axis)
    *axes[axis] = inertia[axis] > 0 ? std::max<double>(inertia[axis], box[axis] * .3) : 0;
  // Configure a candidate: a bad bound/frame cannot poison the existing body.
  auto candidate = rec.dynamics.body;
  try {
    candidate.configure(mass, lo, hi, {com[0], com[1], com[2]}, moments);
    candidate.set_frame(frame);
  } catch (const std::exception& error) {
    rec.physics_ready = false;
    rec.physics_suspended = true;
    rec.physics_pending_placement = false;
    if (!rec.physics_fault_reported) {
      std::fprintf(stderr,"[phys] suspended chassis type=0x%x: %s\n",rec.state.resource,error.what());
      rec.physics_fault_reported = true;
    }
    return false;
  }
  const bool held = rec.physics_ready;
  rec.dynamics.body = candidate;
  if (held) {
    rec.dynamics.body.velocity = velocity;
    rec.dynamics.body.set_omega(omega);
  } else {
    // A passive body's first configuration must keep park_chassis's loaded
    // suspension. It will not step to seed wheel lengths before publication.
    if (!preserve_parked_wheels) rec.dynamics.release_wheels();
    rec.dynamics.reset_clock();
  }
  rec.physics_ready = true;
  rec.physics_dirty = false;
  rec.body_support_dirty = true;
  // A successful explicit placement/reconfiguration retry restores contact
  // eligibility too; the diagnostic latch must not make a recovered car ghost.
  rec.physics_fault_reported = false;
  rec.physics_parent = gameref_get(chassis)->parent;
  if (!rec.physics_reported) {
    std::printf("[phys] dynamic type=0x%x mass=%.2f fixed=%uHz\n",
                rec.state.resource, mass, physics::VehicleDynamics::frequency);
    std::fflush(stdout);
    rec.physics_reported = true;
  }
  return true;
}
// How far the hardware left on a corner reaches below the wheel centre, in
// the CFG wheel frame: the parts on its wheel slots (type 101-104, such as an
// outer dually wheel) and on its hub (201-204: rotor, caliper and what they
// carry). These follow the hub, so the reach does not depend on the
// suspension travel. Zero when nothing is mounted there.
double corner_hardware_reach(Record &rec, size_t corner) {
  const auto to_wheel =
      part_matrix_inverse_rigid(part_pose_matrix(rec.config->wheels[corner]));
  double reach = 0;
  for (const auto &slot : rec.config->slots) {
    if (slot.type != 101 + static_cast<int>(corner) &&
        slot.type != 201 + static_cast<int>(corner))
      continue;
    const auto child = rec.children.find(slot.id);
    auto *hub = child == rec.children.end() ? nullptr : record(child->second);
    if (!hub)
      continue;
    const PartSlot *mate = nullptr;
    for (const auto &own : hub->config->slots)
      if (own.id == hub->state.own_slot)
        mate = &own;
    PartMatrix mount_frame, mate_frame;
    if (!mate || !mount_matrix(*rec.config, posed_slot(rec, slot), mount_frame) ||
        !part_slot_matrix(*hub->config, posed_slot(*hub, *mate), mate_frame))
      continue;
    // The same rest transform place_child applies before the hub motion.
    const auto hub_frame = part_matrix_multiply(
        to_wheel, part_matrix_multiply(mount_frame, part_matrix_inverse_rigid(mate_frame)));
    const auto from_hub = part_matrix_inverse_rigid(world_matrix(child->second));
    for (const auto &item : part_installed_tree(child->second)) {
      const auto *part = record(item.object);
      if (!part)
        continue;
      const auto frame = part_matrix_multiply(
          hub_frame, part_matrix_multiply(from_hub, world_matrix(item.object)));
      for (auto *render : part->renders) {
        const auto *node = gameref_get(render);
        if (!node || node->light_flags)
          continue;
        const auto mesh = scene_instances_geometry(static_cast<uint32_t>(node->type_id));
        if (!mesh)
          continue;
        const auto m = part_matrix_multiply(frame, node_local(render));
        const double scale = mesh->position_scale;
        for (size_t v = 0; v + 2 < mesh->positions.size(); v += 3) {
          const double y = (m[1] * mesh->positions[v] + m[5] * mesh->positions[v + 1] +
                            m[9] * mesh->positions[v + 2]) * scale + m[13];
          reach = std::max(reach, -y);
        }
      }
    }
  }
  return reach;
}
// Stock differentials (#506, #513). A stock road car understeers: every
// stock box with a fixed lock rate (no tuning slider) has open axle
// differentials, as most of the real road cars had. The race and sport
// boxes whose "Limited slip differential lock rate" slider moves have a
// 1.5-way clutch pack on their driven axles, its power locking the slider's
// value (diff_lock) and its coast half of it (`slider`). The AWD boxes'
// centre extensions keep a viscous centre. Values are typical figures, not
// data from the game.
struct StockAxleDiff {
  physics::Differential::Type type = physics::Differential::Type::Open;
  double preload = 0, power = 0, coast = 0, viscous = 0;
  bool slider = false;
  // A race box's slider spans race locking (#519): power = base + (1 -
  // base) x slider.
  double base = 0;
};
struct StockDiff {
  const char *transmission;
  StockAxleDiff front, rear, center;
  bool has_center = false;
};
const StockDiff *stock_diff(const std::string &class_name) {
  using T = physics::Differential::Type;
  constexpr StockAxleDiff open{};
  // A 1.5-way clutch pack on the slider, with its preload (Nm).
  constexpr auto slider = [](double preload) {
    return StockAxleDiff{T::ClutchPack, preload, 0, .5, 0, true};
  };
  // The race boxes' (#519, Mark: the GT III, a full-grip GT car, spun its
  // wheels): their slider's default is its minimum (the RaceMan6's 0.10),
  // which left the pack nearly open; it now spans 0.35 to 1 under power.
  constexpr auto race = [](double preload) {
    return StockAxleDiff{T::ClutchPack, preload, 0, .5, 0, true, .35};
  };
  static const StockDiff table[] = {
      // Street boxes: open.
      {"Baiern_Tourist_transmission", open, open},
      {"Baiern_Devils_Tourist6_transmission", open, open},
      {"Emer_StreetGT_transmission", open, open},
      {"Duhen_D15V_transmission", open, open},
      {"Duhen_D20CV_transmission", open, open},
      {"Duhen_D22V_transmission", open, open},
      {"Einvagen_110_GT_transmission", open, open},
      {"Einvagen_110_GTK_transmission", open, open},
      {"Shimutshibu_RC_T5600R1_transmission", open, open},
      {"MC_GT_transmission", open, open},
      {"MC_GTLE_transmission", open, open},
      {"SuperDuty_500_transmission", open, open},
      {"SuperDuty_Extra_750_transmission", open, open},
      // Race and sport boxes: the slider's clutch pack.
      {"Baiern_Devils_RaceMan6_transmission", open, race(80)},
      {"Emer_MotorSport_GT2_transmission", open, race(100)},
      {"Einvagen_PerPro_GTA_transmission", slider(30), open},
      {"MC_Prime_SuperDuty_transmission", open, slider(60)},
      {"Faktun_Group_Tran6_transmission", open, slider(40)},
      // Centre extensions of the AWD boxes: a viscous centre; the rear they
      // drive keeps the main box's unit (a slider box's on the slider).
      {"Duhen_D20CV_transmission_RWD_extension", open, open, {T::Viscous, 0, 0, 0, 30}, true},
      {"Einvagen_PerPro_GTA_transmission_RWD_extension", open, open, {T::Viscous, 0, 0, 0, 25},
       true},
      {"Faktun_Group_Tran6_transmission_RWD_extension", open, slider(40),
       {T::Viscous, 0, 0, 0, 35}, true},
      {"Shimutshibu_RC_X8550SR5_transmission_RWD_extension", open, open,
       {T::Viscous, 0, 0, 0, 30}, true},
  };
  // A view, not a copy: this runs for every installed part (#636).
  const auto dot = class_name.rfind('.');
  const std::string_view name = dot == std::string::npos
                                    ? std::string_view(class_name)
                                    : std::string_view(class_name).substr(dot + 1);
  for (const auto &entry : table)
    if (name == entry.transmission) return &entry;
  return nullptr;
}

// Stock gearboxes (#526). Every stock box is a synchromesh box but the race
// ones: the RaceMan6's straight-cut gears (its description) make a dog H
// box, the Emer GT2 a sequential with ignition cut and auto-blip (a GT
// car's), the Faktun Group Tran6 (the Enula WR SuperTurizmo's) a rally
// sequential with ignition cut. Typical figures, not data from the game.
struct StockGearbox {
  const char *transmission;
  physics::Gearbox gearbox;
  bool straight_cut = false;
};
const StockGearbox *stock_gearbox(const std::string &class_name) {
  using T = physics::Gearbox::Type;
  static const StockGearbox table[] = {
      {"Baiern_Devils_RaceMan6_transmission", {T::Dog, 0, 0, false, false}, true},
      {"Emer_MotorSport_GT2_transmission", {T::Sequential, 0, 0, true, true}, true},
      {"Faktun_Group_Tran6_transmission", {T::Sequential, 0, 0, true, false}, true},
  };
  // A view, not a copy: this runs for every installed part (#636).
  const auto dot = class_name.rfind('.');
  const std::string_view name = dot == std::string::npos
                                    ? std::string_view(class_name)
                                    : std::string_view(class_name).substr(dot + 1);
  for (const auto &entry : table)
    if (name == entry.transmission) return &entry;
  return nullptr;
}

void dynamics_wheels(Record &rec) {
  static auto& t_walk = dbg::stat("Physics/Sync/Prepare batch/Cars/Drive and wheel setup/Wheels/Part tree walks", dbg::Kind::Time, {},
                                  "Clutch, flywheel, differential and gearbox lookups over the installed parts");
  const int64_t walk_start = dbg::now_ns();
  // The stock transmission and centre extension (#506), for their
  // differentials; parts only change while the car is parked. Every active
  // car runs this on every frame: the walk is kept while the parts are
  // unchanged (#636).
  if (rec.walk_revision == tree_revision && rec.walk_age < 64) {
    ++rec.walk_age;
  } else if (runtime && rec.state.object) {
    rec.walk_revision = tree_revision;
    rec.walk_age = 0;
    rec.stock_axle_diff = rec.stock_center_diff = nullptr;
    rec.stock_box = nullptr;
    // One walk of the installed parts (#636; there were two, and the class
    // names were built for every part).
    float clutch = 1, flywheel = 1;
    static const std::string kClutch =
        "java.game.parts.enginepart.slidingenginepart.reciprocatingenginepart.Clutch";
    static const std::string kFlywheel =
        "java.game.parts.enginepart.slidingenginepart.reciprocatingenginepart.Flywheel";
    for (const auto &installed : part_installed_tree(rec.state.object)) {
      if (runtime->tree_instance_of(installed.object, kClutch)) {
        const float force = comp(installed.object, "maxF");
        if (force > 0) clutch = force / 500;
      } else if (runtime->tree_instance_of(installed.object, kFlywheel)) {
        const float roughness = comp(installed.object, "surface_roughness");
        if (roughness > 0) flywheel = roughness;
      }
      if (const auto *spec = stock_diff(installed.object->class_name))
        (spec->has_center ? rec.stock_center_diff : rec.stock_axle_diff) = spec;
      if (const auto *box = stock_gearbox(installed.object->class_name))
        rec.stock_box = box;
    }
    rec.clutch_grip = std::clamp(clutch * flywheel, .2f, 5.f);
  } else {
    rec.stock_axle_diff = rec.stock_center_diff = nullptr;
    rec.stock_box = nullptr;
    rec.clutch_grip = 1;
  }
  t_walk.add(double(dbg::now_ns() - walk_start) * 1e-6);
  for (size_t i = 0; i < 4; ++i) {
    auto &cfg = rec.dynamics.wheels[i];
    const auto &live = rec.wheels[i];
    cfg.enabled = false;
    cfg.rigid_contact = false;
    cfg.metal_contact = false;
    if (i >= rec.config->wheels.size())
      continue;
    // The scripts size the wheel of the stock rim slot (Chassis.updatevariables
    // uses partOnSlot(101 + i)). Other wheel-type slots, such as an outer
    // dually wheel, carry no radius of their own.
    const int rim_slot = 101 + static_cast<int>(i);
    bool has_rim_slot = false, has_any_rim = false;
    const PartSlot *mount = nullptr;
    for (const auto &slot : rec.config->slots)
      if (slot.type == rim_slot) {
        has_rim_slot = has_rim_slot || slot.id == rim_slot;
        has_any_rim = has_any_rim || rec.children.count(slot.id);
        if (!mount && rec.children.count(slot.id))
          mount = &slot;
      }
    if (has_rim_slot && !rec.children.count(rim_slot))
      mount = nullptr;
    // Without its rim the corner keeps a wheel the size of the hardware still
    // on it, so the car rests on the brake instead of passing through the
    // floor, or on an outer dually wheel.
    const bool inline_wheel = rec.native_vehicle ||
        std::any_of(rec.inline_wheels.begin(), rec.inline_wheels.end(),
                    [&](const auto &w) { return w.corner == i; });
    const double reach = mount ? 0 : corner_hardware_reach(rec, i);
    if (!mount && !inline_wheel && !(reach > 0))
      continue;
    const auto fallback = i < rec.config->wheel_springs.size()
                              ? rec.config->wheel_springs[i]
                              : PartWheelSpring{};
    // CFG wheel is the physical centre. setSlotPos edits the attachment
    // hardware frame; adding that offset here incorrectly widens the track.
    // Explicit WheelRef.setPos remains an authored physical override.
    const auto &physical = rec.config->wheels[i].position;
    cfg.center =
        live.authored_position
            ? physics::Vec3{live.input_position[0], live.input_position[1],
                            live.input_position[2]}
            : physics::Vec3{physical[0], physical[1], physical[2]};
    PartPose alignment;
    alignment.rotation = rec.config->wheels[i].rotation;
    if (live.has_ypr)
      std::copy(live.ypr, live.ypr + 3, alignment.rotation.begin());
    auto orient = part_pose_matrix(alignment);
    cfg.down = {-orient[4], -orient[5], -orient[6]};
    const auto& ypr = alignment.rotation;
    cfg.hub_alignment =
        (physics::wheel_steering(ypr[0]) *
         physics::Quaternion{std::sin(ypr[1] * .5), 0, 0, std::cos(ypr[1] * .5)} *
         physics::Quaternion{0, 0, std::sin(ypr[2] * .5), std::cos(ypr[2] * .5)}).normalized();
    cfg.radius = inline_wheel ? fallback.radius : !mount ? reach : live.radius > 0 ? live.radius : fallback.radius;
    // A rim whose tyre came off runs on its metal (#461) until a tyre is
    // fitted to that corner again.
    if (rec.debeaded[i]) {
      Object *tyre = corner_tyre(rec, i);
      if (!mount || (tyre && tyre != rec.lost_tyre[i])) {
        rec.debeaded[i] = false;
        rec.lost_tyre[i] = nullptr;
        rec.flat_distance[i] = 0;
      }
    }
    cfg.metal_contact = (!inline_wheel && !has_any_rim) || (rec.debeaded[i] && mount);
    // Anti-dive / anti-lift / anti-squat (#469): what the suspension's
    // script sets with WheelRef.setAnti (the patched stock corners give their
    // real car's typical shares); otherwise typical shares by suspension
    // type: linked fronts 15 % anti-dive braking and 10 % anti-lift driving,
    // independent rear arms 30 % anti-lift and 40 % anti-squat, live axles
    // (the #456 25 m arm) 30 % and 80 %. A corner without arms (the generic
    // kernel) has none unless its script sets it.
    cfg.anti_brake = cfg.anti_drive = 0;
    if (live.anti_brake >= 0) {
      cfg.anti_brake = live.anti_brake;
      cfg.anti_drive = live.anti_drive;
    } else if (cfg.arm_length > 0) {
      const bool front = i < 2;
      const bool live_axle = cfg.arm_length >= 20;
      cfg.anti_brake = front ? .15 : .30;
      cfg.anti_drive = front ? .10 : live_axle ? .80 : .40;
    }
    // Camber gain (#481): the curve the suspension's script sets with
    // WheelRef.setCamberGain (the patched stock corners give their real
    // car's); otherwise typical by suspension type: a front strut fit
    // -0.5 deg per 25 mm, fading by 0.1 per 25 mm of bump; other front arms
    // and the independent rear arms their geometry's gain (clamped to
    // -1.5..-0.2), fronts growing by 0.1 per 25 mm of bump. Live axles (the
    // #456 25 m arm) and corners without arms keep their geometry.
    {
      constexpr double per_25mm = std::numbers::pi / 180 / .025;
      const bool front = i < 2;
      cfg.camber_curve = false;
      if (live.has_camber_gain) {
        cfg.camber_curve = true;
        cfg.camber_gain = live.camber_gain * per_25mm;
        cfg.camber_progression = live.camber_progression * per_25mm / .025;
      } else if (cfg.arm_length > 0 && cfg.arm_length < 20) {
        const bool strut_fit = cfg.has_hub && cfg.hub[0] == 0;
        cfg.camber_curve = true;
        cfg.camber_gain = front && strut_fit ? -.5 * per_25mm : std::numeric_limits<double>::quiet_NaN();
        cfg.camber_progression = (front ? strut_fit ? .1 : -.1 : 0) * per_25mm / .025;
      }
      // Bump steer (#484): WheelRef.setBumpSteer, or typical values: linked
      // fronts toe out by 0.05 deg per 25 mm of bump (the track rod a little
      // off the arm's line), independent rear arms toe in by 0.1 (laid out
      // for understeer as the outer wheel compresses). Live axles and
      // corners without arms keep their geometry.
      cfg.toe_curve = false;
      if (live.has_bump_steer) {
        cfg.toe_curve = true;
        cfg.bump_steer = live.bump_steer * per_25mm;
        cfg.bump_steer_progression = live.bump_steer_progression * per_25mm / .025;
      } else if (cfg.arm_length > 0 && cfg.arm_length < 20) {
        cfg.toe_curve = true;
        cfg.bump_steer = (front ? -.05 : .1) * per_25mm;
        cfg.bump_steer_progression = 0;
      }
      if (!cfg.camber_curve && !cfg.toe_curve) cfg.static_length = 0;
      // Compliance steer (#484): WheelRef.setComplianceSteer, or typical
      // rubber bushings: linked fronts toe out by 0.10 deg per kN of
      // cornering force and 0.03 per kN of braking (understeer, and a pull
      // against a split), independent rear arms toe in by 0.03 and 0.05.
      // Live axles and corners without arms stay rigid.
      constexpr double per_kn = std::numbers::pi / 180 / 1000;
      if (live.has_compliance) {
        cfg.compliance_lateral = live.compliance_lateral * per_kn;
        cfg.compliance_braking = live.compliance_braking * per_kn;
      } else if (cfg.arm_length > 0 && cfg.arm_length < 20) {
        cfg.compliance_lateral = (front ? -.10 : .03) * per_kn;
        cfg.compliance_braking = (front ? -.03 : .05) * per_kn;
      } else {
        cfg.compliance_lateral = cfg.compliance_braking = 0;
      }
      // The bushings' give (#484): WheelRef.setBushingCompliance, or typical
      // rubber: linked fronts 0.3 mm per kN sideways and 1.0 fore and aft
      // (soft for the ride), independent rear arms 0.2 and 0.8. Live axles
      // and corners without arms stay rigid.
      constexpr double mm_per_kn = 1e-6;
      if (live.has_bushing) {
        cfg.bushing_lateral = live.bushing_lateral * mm_per_kn;
        cfg.bushing_longitudinal = live.bushing_longitudinal * mm_per_kn;
      } else if (cfg.arm_length > 0 && cfg.arm_length < 20) {
        cfg.bushing_lateral = (front ? .3 : .2) * mm_per_kn;
        cfg.bushing_longitudinal = (front ? 1.0 : .8) * mm_per_kn;
      } else {
        cfg.bushing_lateral = cfg.bushing_longitudinal = 0;
      }
      // Live axle (#490): WheelRef.setLiveAxle marks the corner as one end
      // of a rigid beam and gives its roll steer; otherwise the #456 25 m
      // arm corners are one, with 0.08 deg of roll understeer per degree.
      if (std::isfinite(live.roll_steer)) {
        cfg.live_axle = true;
        cfg.roll_steer = live.roll_steer;
      } else {
        cfg.live_axle = cfg.arm_length >= 20;
        cfg.roll_steer = cfg.live_axle ? .08 : 0;
      }
      // Roll centre (#490): WheelRef.setRollCenterHeight, or typical: linked
      // fronts 7 cm, independent rear arms 10 cm, live axles 38 cm (a
      // Panhard rod or the leaf springs' axle seats). Corners without arms:
      // at the ground, as before.
      if (live.roll_center_height >= 0)
        cfg.roll_center_height = live.roll_center_height;
      else if (cfg.live_axle)
        cfg.roll_center_height = .38;
      else if (cfg.arm_length > 0)
        cfg.roll_center_height = front ? .07 : .10;
      else
        cfg.roll_center_height = 0;
      // Its migration (#496): WheelRef.setRollCenterMigration, or typical: a
      // front strut fit drops 2 m per metre of bump, other front arms 1,
      // independent rear arms 1.5, a live axle 0.5 (a Panhard rod's centre
      // halfway between body and axle). A Panhard rod only from
      // WheelRef.setPanhardRod.
      if (std::isfinite(live.roll_center_migration))
        cfg.roll_center_migration = live.roll_center_migration;
      else if (cfg.live_axle)
        cfg.roll_center_migration = -.5;
      else if (cfg.arm_length > 0)
        cfg.roll_center_migration = front ? (cfg.has_hub && cfg.hub[0] == 0 ? -2.0 : -1.0) : -1.5;
      else
        cfg.roll_center_migration = 0;
      cfg.panhard_length = cfg.live_axle ? live.panhard_length : 0;
      cfg.panhard_side = live.panhard_side;
    }
    // WheelRef.setWidth: the tyre width in metres (Tyre.java), stored halved.
    cfg.half_width = cfg.metal_contact ? 0. : std::clamp(double(live.width), 0., .25);
    cfg.rest = live.rest;
    cfg.anchor = fallback.base + fallback.travel;
    cfg.minimum = std::max(0.f, live.min_len);
    cfg.maximum = std::max(cfg.minimum, double(live.max_len > 0 ? live.max_len : live.rest));
    cfg.spring = live.force;
    cfg.bump_damping = live.damp_bound;
    cfg.rebound_damping = live.damp_rebound;
    // Damper curve (#502): WheelRef.setDampingCurve, or a typical digressive
    // valving for the corner's shock absorber: a gas monotube (every stock
    // shock) bends to 0.45 of its slope past 0.10 m/s in bump and to 0.55
    // past 0.13 m/s in rebound; an oil twin-tube less (0.6 / 0.7 past 0.15 /
    // 0.18 m/s), a gas-oil one more (0.4 / 0.5). Body motions stay below the
    // knees, so the stock coefficient keeps controlling roll and pitch.
    // Bump stop (#502): WheelRef.setBumpStop, or none.
    cfg.bump_stop_length = live.bump_stop_length;
    cfg.bump_stop_rate = live.bump_stop_rate * 1000.0;
    if (live.has_damping_curve) {
      cfg.bump_knee = live.damp_knee_bound;
      cfg.bump_high = live.damp_high_bound;
      cfg.rebound_knee = live.damp_knee_rebound;
      cfg.rebound_high = live.damp_high_rebound;
    } else {
      int inside = 0;  // ShockAbsorber.WI_GAS
      for (int base : {301, 311})
        if (const auto shock = rec.children.find(base + static_cast<int>(i));
            shock != rec.children.end() && runtime &&
            runtime->tree_instance_of(shock->second, "java.game.parts.rgearpart.ShockAbsorber")) {
          inside = static_cast<int>(comp(shock->second, "whats_inside"));
          break;
        }
      if (inside == 1) cfg.bump_knee = .15, cfg.bump_high = .6, cfg.rebound_knee = .18, cfg.rebound_high = .7;
      else if (inside == 2) cfg.bump_knee = .10, cfg.bump_high = .4, cfg.rebound_knee = .13, cfg.rebound_high = .5;
      else cfg.bump_knee = .10, cfg.bump_high = .45, cfg.rebound_knee = .13, cfg.rebound_high = .55;
    }
    // Unsprung mass (#494): WheelRef.setUnsprungMass, or the parts on the
    // corner: the wheels (rim and tyre) and the brake whole, the arms and
    // upright (the suspension part) six tenths (a live axle's half all of
    // it), the damper, spring and lower arm half. The CFG's `type` mass (10
    // kg on every stock car) only when the corner has none of them; zero
    // stays the massless ray.
    cfg.unsprung = fallback.mass;
    if (cfg.unsprung > 0) {
      double parts = 0;
      std::vector<Object *> rims;
      corner_wheel_parts(rec, i, rims);
      for (Object *rim : rims) parts += subtree_mass_properties(rim).mass;
      const int corner = static_cast<int>(i);
      const auto part_mass = [&](int id) {
        const auto child = rec.children.find(id + corner);
        return child != rec.children.end() ? subtree_mass_properties(child->second).mass : 0.0;
      };
      parts += part_mass(111) + (cfg.live_axle ? 1.0 : .6) * (part_mass(121) + part_mass(131)) +
               .5 * (part_mass(301) + part_mass(311) + part_mass(351));
      if (live.unsprung_mass > 0) cfg.unsprung = live.unsprung_mass;
      else if (parts > 1) cfg.unsprung = parts;
    }
    // Spin inertia (#497): the tyre an annulus from the bead (taken at 0.65
    // of its radius) to the tread, the rim's mass near the bead, the brake
    // rotor (six tenths of the brake, a disc of the patched spec's diameter,
    // 28 cm without it) and 0.03 for the hub. A 205/55 R16 on a 8 kg rim:
    // about 0.9 kg m^2. Without a rim the generic 1.6.
    cfg.spin_inertia = 0;
    {
      std::vector<Object *> rims;
      corner_wheel_parts(rec, i, rims);
      double total = 0;
      for (Object *rim : rims) total += subtree_mass_properties(rim).mass;
      Object *tyre = corner_tyre(rec, i);
      const double tyre_mass = tyre ? std::min(total, subtree_mass_properties(tyre).mass) : 0.0;
      const double outer = cfg.radius > .1 ? cfg.radius : .3, bead = .65 * outer;
      if (total > 1) {
        const auto brake = rec.children.find(111 + static_cast<int>(i));
        const double brake_mass =
            brake != rec.children.end() ? subtree_mass_properties(brake->second).mass : 0.0;
        const double rotor = .5 * (live.brake_diameter > .1 ? live.brake_diameter : .28);
        cfg.spin_inertia = .95 * tyre_mass * (outer * outer + bead * bead) / 2 +
                           .55 * (total - tyre_mass) * bead * bead +
                           .6 * (.6 * brake_mass) * rotor * rotor + .03;
      }
    }
    // A live axle's beam (#494): WheelRef.setAxleMass, or a typical 50 kg
    // housing and differential; its wrap on the springs or links,
    // WheelRef.setAxleWrap, or a typical 0.4 kN per mm at 15 % damping.
    cfg.axle_mass = cfg.live_axle ? (live.axle_mass >= 0 ? live.axle_mass : 50.0) : 0.0;
    cfg.axle_wrap_rate = cfg.live_axle ? (live.axle_wrap_rate >= 0 ? live.axle_wrap_rate : .4) * 1e6 : 0.0;
    cfg.axle_wrap_damping = live.axle_wrap_damping >= 0 ? live.axle_wrap_damping : .15;
    if (inline_wheel) {
      // TrafficVehicle's .25m spring with .1m static sag (1.6 Hz, .65
      // damping) and 40 cm of travel let bodies bounce and pitch like
      // hydraulics (#324). The car keeps the same loaded ride height (.15 m
      // spring length) on a firmer road-car spring: 5 cm sag (2.2 Hz), .8
      // damping, 7 cm of bump and droop travel.
      cfg.rest = .20;
      cfg.anchor = .25;
      cfg.minimum = .08;
      cfg.maximum = .22;
      double mass = rec.config->mass > 0 ? rec.config->mass : 1400;
      cfg.spring = mass * 9.81 / 4 / .05;
      cfg.bump_damping = cfg.rebound_damping =
          2 * std::sqrt(cfg.spring * mass / 4) * .8;
      cfg.bump_high = cfg.rebound_high = 1;  // TrafficVehicle's linear damper
      cfg.unsprung = 0;
    }
    cfg.arm_length = 0;
    cfg.has_hub = false;
    cfg.hub = {};
    if (live.has_arm && live.opp < 0 && live.arm[0] > 0) {
      cfg.arm_length = live.arm[0];
      cfg.arm_pivot =
          cfg.center + physics::Vec3{live.arm[1], live.arm[2], live.arm[3]};
      cfg.arm_axis = {live.arm[4], live.arm[5], live.arm[6]};
      if (live.has_hub) {
        cfg.has_hub = true;
        for (int k = 0; k < 10; ++k)
          cfg.hub[static_cast<size_t>(k)] = live.hub[k];
      }
    }
    // Suspension.setRollCenter writes the front-view centre into the first
    // three values (x, y) and the side-view centre into the last three (y, z).
    const auto finite_center = [](float a, float b) {
      return std::isfinite(a) && std::isfinite(b) && std::abs(a) < 100.f && std::abs(b) < 100.f;
    };
    cfg.front_instant_center = finite_center(live.ic_offset[0], live.ic_offset[1]);
    cfg.front_center_offset = {live.ic_offset[0], live.ic_offset[1], 0};
    cfg.side_instant_center = finite_center(live.ic_offset[4], live.ic_offset[5]);
    cfg.side_center_offset = {0, live.ic_offset[4], live.ic_offset[5]};
    cfg.enabled = cfg.radius > 0;
    // A bent corner keeps its bend through a refresh (#574).
    cfg.bend_offset = rec.wheel_bend[i].offset;
    cfg.bend_toe = rec.wheel_bend[i].toe;
    cfg.bend_camber = rec.wheel_bend[i].camber;
    // SLRR_WHEEL_LOG=1 (#551): each corner's static camber and toe as the
    // geometry fit gives them, with the strut's top mount.
    if (std::getenv("SLRR_WHEEL_LOG") && cfg.enabled) {
      const auto pose = physics::wheel_pose(cfg, cfg.rest);
      const physics::Vec3 up = pose.hub_rotation.rotate({0, 1, 0});
      const physics::Vec3 fwd = pose.hub_rotation.rotate({0, 0, -1});
      std::fprintf(stderr,
                   "[wheel] %zu camber %.2f toe %.2f deg ypr roll %.2f top (%.3f %.3f %.3f) hub %d\n", i,
                   std::asin(std::clamp(up.x, -1.0, 1.0)) * 57.2958,
                   std::atan2(fwd.x, -fwd.z) * 57.2958, live.ypr[2] * 57.2958, live.hub[7],
                   live.hub[8], live.hub[9], cfg.has_hub ? 1 : 0);
    }
    cfg.rigid_contact =
        cfg.enabled &&
        !(cfg.rest > 0 && cfg.maximum > cfg.minimum && cfg.spring > 0);
    if (cfg.rigid_contact) {
      // A mounted wheel without a working spring rests at its bump stop.
      const double stop = live.min_len > 0 ? live.min_len :
          std::max(0.0, double(fallback.base - fallback.travel));
      cfg.minimum = cfg.maximum = cfg.rest = stop;
      cfg.spring = 0;
    }
  }
}
void pose_wheels(Object *chassis, Record &rec);
void finish_dynamics_sync(Object *chassis, Record &rec);
void dynamics_sync(Object *chassis, Record &rec,
                   const PartMatrix &parent_frame, bool visuals = true) {
  auto *node = gameref_get(chassis);
  const auto world = rec.dynamics.body.frame();
  const auto local =
      part_matrix_multiply(part_matrix_inverse_rigid(parent_frame), world);
  if (!finite_frame(local)) throw std::runtime_error("non-finite chassis publication frame");
  const auto motion = script_motion(rec.dynamics.body, parent_frame);
  std::copy(local.begin(), local.end(), node->local_matrix);
  node->matrix_override = true;
  std::copy(local.begin() + 12, local.begin() + 15, node->pos);
  const double pitch = std::asin(std::clamp(-double(local[9]), -1.0, 1.0));
  node->ypr[1] = static_cast<float>(pitch);
  if (std::fabs(std::cos(pitch)) > 1e-6) {
    node->ypr[0] = std::atan2(local[8], local[10]);
    node->ypr[2] = std::atan2(local[1], local[5]);
  } else {
    node->ypr[0] = std::atan2(-local[2], local[0]);
    node->ypr[2] = 0;
  }
  std::copy(motion.begin(), motion.begin() + 3, node->vel);
  std::copy(motion.begin() + 3, motion.end(), node->angular_vel);
  rec.published_frame = local;
  if (visuals) {
    pose_wheels(chassis, rec);
    finish_dynamics_sync(chassis, rec);
  }
}
// The solver and the interpolated pose use exactly the same steering axis,
// compliance, arm geometry and wheel sign. Only the solver writes contact.
void wheel_frames(const Record& rec, size_t i, const physics::WheelState& state, double steer,
                  PartMatrix& travel, PartMatrix& steered, PartMatrix& rolling, bool& fitted) {
  const auto inverse = part_matrix_inverse_rigid(part_pose_matrix(rec.config->wheels[i]));
  const auto frames = physics::state_pose(rec.dynamics.wheels[i], state, state.length, steer, &fitted);
  const auto hub = frames.hub_rotation *
      physics::wheel_steering(frames.steer_axis, physics::steer_total(state, steer));
  travel = part_matrix_multiply(
      physics::corner_matrix(frames.arm_origin, fitted ? frames.arm_rotation : frames.hub_rotation), inverse);
  steered = part_matrix_multiply(physics::corner_matrix(frames.hub_origin, hub), inverse);
  // Forward is hub -Z. Apply left/right mesh orientation after the shared hub motion.
  const double spin = rec.physics_released ? -state.rotation : 0;
  const physics::Quaternion turn{std::sin(spin * .5), 0, 0, std::cos(spin * .5)};
  rolling = part_matrix_multiply(physics::corner_matrix(frames.hub_origin, hub * turn), inverse);
}

void pose_wheels(Object *chassis, Record &rec) {
  if (rec.wheel_draw) rec.wheel_draw->active = rec.wheel_draw->drawn = false;
  rec.dynamic_frames = true;
  for (size_t i = 0; i < 4; ++i) {
    const auto &cfg = rec.dynamics.wheels[i];
    const auto &state = rec.dynamics.state[i];
    rec.travel_frame[i] = rec.steered_frame[i] = rec.rolling_frame[i] =
        eye_matrix();
    rec.geometry_solved[i] = false;
    rec.wheels[i].contact = cfg.enabled && state.contact;
    if (!cfg.enabled) continue;
    wheel_frames(rec, i, state, wheel_steering_angle(rec, i), rec.travel_frame[i],
                 rec.steered_frame[i], rec.rolling_frame[i], rec.geometry_solved[i]);
  }
  for (auto &wheel : rec.inline_wheels) {
    auto local =
        part_matrix_multiply(rec.rolling_frame[wheel.corner],
                             part_matrix_multiply(wheel.base, wheel.mesh));
    if (auto *n = gameref_get(wheel.node)) {
      n->render_pose = false;
      std::copy(local.begin(), local.end(), n->local_matrix);
      n->matrix_override = true;
    }
  }
  for (const auto &slot : rec.config->slots)
    if (corner_gear(slot.type))
      place_child(chassis, slot.id, false);
  relink_assembly(chassis);
}
void finish_dynamics_sync(Object *chassis, Record &rec) {
  auto *node = gameref_get(chassis);
  int contacts = 0;
  double support = 0;
  for (const auto &state : rec.dynamics.state) {
    contacts += state.contact;
    support += state.force;
  }
  if (contacts != rec.reported_contacts && rec.physics_status_lines < 8) {
    std::printf("[phys] contacts=%d/4 y=%.3f vy=%.3f support=%.1fN\n", contacts,
                node->pos[1], rec.dynamics.body.velocity.y, support);
    std::fflush(stdout);
    rec.reported_contacts = contacts;
    ++rec.physics_status_lines;
  }
}
bool chassis_rest_contact(const Record& rec, physics::Vec3& contact) {
  float low, high, x, z;
  const uint32_t render = rec.render_set ? rec.render_id : rec.config->render;
  if (!mesh_span(render, low, high, x, z)) return false;
  contact = {x, low, z};
  return true;
}
// setMatrix of a car puts the midpoint of the four static tyre contacts on
// the given point and writes the loaded spring length. The body stays asleep.
float parked_wheel_load(const Record& rec, size_t i, float mass, const float (&com)[3],
                        int count) {
  if (count != 4) return mass / static_cast<float>(std::max(1, count));
  const auto& wheels = rec.dynamics.wheels;
  const auto fraction = [](double a, double b, double center) {
    return std::abs(b - a) > 1e-6 ? std::clamp((b - center) / (b - a), 0., 1.) : .5;
  };
  const double front = fraction((wheels[0].center.z + wheels[1].center.z) * .5,
                                (wheels[2].center.z + wheels[3].center.z) * .5, com[2]);
  const size_t axle = i & ~size_t{1};
  const double left = fraction(wheels[axle].center.x, wheels[axle + 1].center.x, com[0]);
  return static_cast<float>(mass * (i < 2 ? front : 1 - front) * (i % 2 ? 1 - left : left));
}

// Wheel rates and travel (#512). The scripts' setForce / setDamping are the
// spring's and damper's own rates; the wheel moves 1 / ratio as far as they
// do, so the wheel feels them times ratio^2 (WheelRef.setMotionRatio, or a
// typical coil-over installation ratio of 0.71, ratio^2 0.5, for every stock
// spring: their rates gave 2.3 to 3.3 Hz of body frequency taken at the
// wheel, where road cars run 1.2 to 1.8 Hz). The free length grows so the
// car keeps its parked ride height. Without a scripted ratio the corner also
// gets at least 65 mm of bump and 55 mm of droop travel from that height
// (the stock springs gave as little as 24 mm of bump).
// A spring part may ask for a body frequency instead (Spring.rideFrequency,
// WheelRef.setRideFrequency, #778): the corner's ratio^2 is then
// (2 pi f)^2 m / k for its parked share m of the car's mass, between 0.09
// and 1.44 (ratios 0.3 to 1.2), with the stock corner's treatment
// otherwise. The stock springs do not set it: 0.71 is a calibration of
// their rates, not a measured geometry (#747).
constexpr float kStockMotionRatio2 = .5f;
constexpr double kMinimumBump = .065, kMinimumDroop = .055;
// Stock corners (#518, Mark: the suspension knocked): as none has a bump
// stop, they get a typical progressive one over the last 25 mm of bump, 1.5
// times the wheel rate as it touches (#502's law, 3 times that fully
// squashed), instead of reaching the rigid limit. Their dampers keep the
// whole scripted rate while the springs act at half theirs (#776: #518 kept
// 0.7 of it, which left the Duhen's roll at about 0.2 of critical, under
// the 0.3-0.5 of road cars; the stops now take the knocks).
constexpr double kStockDamperShare = 1., kStockBumpStopLength = .025, kStockBumpStopRate = 1.5;
// With `com` (the assembly's, as park_chassis places the car) the parked
// lengths are computed and kept (Record::rate_parked); without it (each
// tick, after dynamics_wheels re-reads the scripts) the kept ones are used,
// so the ride height cannot drift with a different centre of mass.
void apply_wheel_rates(Record &rec, float mass, const float (*com)[3], int count) {
  for (size_t i = 0; i < 4 && i < rec.wheels.size(); ++i) {
    auto &cfg = rec.dynamics.wheels[i];
    if (!cfg.enabled || !(cfg.spring > 0)) continue;
    const float ratio = rec.wheels[i].motion_ratio, frequency = rec.wheels[i].ride_frequency;
    const bool scripted = ratio > 0;
    double share = scripted ? double(ratio) * ratio : kStockMotionRatio2;
    float parked = static_cast<float>(cfg.rest);
    if (com) {
      const float load = parked_wheel_load(rec, i, mass, *com, count);
      if (!part_parked_spring_length(static_cast<float>(cfg.rest), static_cast<float>(cfg.minimum),
                                     static_cast<float>(cfg.maximum), static_cast<float>(cfg.spring),
                                     load, parked))
        parked = static_cast<float>(cfg.rest);
      rec.rate_parked[i] = parked;
      rec.rate_share[i] = 0;
      if (!scripted && frequency > 0 && load > 0) {
        const double omega = 2 * 3.14159265358979 * frequency;
        rec.rate_share[i] = static_cast<float>(std::clamp(omega * omega * load / cfg.spring, .09, 1.44));
      }
    } else if (rec.rate_parked[i] > 0) {
      parked = rec.rate_parked[i];
    } else {
      continue;  // not parked yet: the stock rates until it is
    }
    if (!scripted && frequency > 0 && rec.rate_share[i] > 0) share = rec.rate_share[i];
    cfg.rest = parked + (cfg.rest - parked) / share;
    cfg.spring *= share;
    const double damper_share = scripted ? share : kStockDamperShare;
    cfg.bump_damping *= damper_share;
    cfg.rebound_damping *= damper_share;
    if (!scripted) {
      cfg.minimum = std::max(.03, std::min(cfg.minimum, parked - kMinimumBump));
      cfg.maximum = std::max(cfg.maximum, parked + kMinimumDroop);
      if (!(cfg.bump_stop_length > 0 && cfg.bump_stop_rate > 0)) {
        cfg.bump_stop_length = kStockBumpStopLength;
        cfg.bump_stop_rate = kStockBumpStopRate * cfg.spring;
      }
    }
  }
}

// Scrape points the parked car would push into level ground (#467) are
// raised to 5 mm above it: the plane through the tyre contacts at the parked
// spring lengths (park_chassis) and the tyres' static deflection under
// their load (250 kN/m).
void lift_scrape_points(Object* chassis, Record& rec) {
  auto& d = rec.dynamics;
  float mass = 0.f, com[3]{};
  assembly_mass_center(chassis, mass, com);
  int count = 0;
  for (const auto& wheel : d.wheels) count += wheel.enabled;
  if (!(mass > 0.f) || count < 3) return;
  // Least squares plane y = a + b x + c z through the contacts.
  double sx = 0, sz = 0, sy = 0, sxx = 0, szz = 0, sxz = 0, sxy = 0, szy = 0, n = 0;
  for (size_t i = 0; i < 4 && i < d.wheels.size(); ++i) {
    const auto& w = d.wheels[i];
    if (!w.enabled) continue;
    const float load = parked_wheel_load(rec, i, mass, com, count);
    float length = static_cast<float>(w.rest);
    if (!part_parked_spring_length(static_cast<float>(w.rest), static_cast<float>(w.minimum),
                                   static_cast<float>(w.maximum), static_cast<float>(w.spring),
                                   load, length))
      length = static_cast<float>(w.rest);
    const physics::Vec3 p = physics::wheel_pose(w, length).hub_origin -
                            physics::Vec3{0, w.radius - load * 9.81 / 250000.0, 0};
    sx += p.x; sz += p.z; sy += p.y; sxx += p.x * p.x; szz += p.z * p.z; sxz += p.x * p.z;
    sxy += p.x * p.y; szy += p.z * p.y; ++n;
  }
  // Solve the 3x3 normal equations (Cramer).
  const double m[3][3] = {{n, sx, sz}, {sx, sxx, sxz}, {sz, sxz, szz}}, r[3] = {sy, sxy, szy};
  const auto det3 = [](const double a[3][3]) {
    return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) -
           a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
           a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
  };
  const double det = det3(m);
  if (std::abs(det) < 1e-12) return;
  double coef[3];
  for (int k = 0; k < 3; ++k) {
    double t[3][3];
    for (int a = 0; a < 3; ++a)
      for (int b = 0; b < 3; ++b) t[a][b] = b == k ? r[a] : m[a][b];
    coef[k] = det3(t) / det;
  }
  for (size_t i = 0; i < d.scrape_count; ++i) {
    const auto& p = d.scrape_points[i];
    const double ground = coef[0] + coef[1] * p.x + coef[2] * p.z;
    d.scrape_lift[i] = std::max(0.0, ground + .005 - p.y);
  }
}

void park_chassis(Object *chassis, bool shift) {
  chassis = canonical(chassis);
  auto *rec = record(chassis);
  auto *node = chassis ? gameref_get(chassis) : nullptr;
  if (!rec || !node || rec->config->native_kind != "car")
    return;
  // Where parking goes (#636): streamed traffic parks every car it moves on
  // every frame.
  using K = dbg::Kind;
  static auto& t_park = dbg::stat("Physics/Park chassis", K::Time, {},
                                  "setMatrix parking: wheels, mass centre, loaded springs, wheel poses");
  static auto& t_wheels = dbg::stat("Physics/Park chassis/Wheels", K::Time);
  static auto& t_mass = dbg::stat("Physics/Park chassis/Mass centre", K::Time);
  static auto& t_poses = dbg::stat("Physics/Park chassis/Wheel poses", K::Time);
  dbg::Timer park_timer(t_park);
  rec->park_contact_valid = false;
  {
    dbg::Timer timer(t_wheels);
    dynamics_wheels(*rec);
  }
  float mass = 0.f, com[3]{};
  {
    dbg::Timer timer(t_mass);
    assembly_mass_center(chassis, mass, com);
  }
  int count = 0;
  for (const auto &wheel : rec->dynamics.wheels)
    if (wheel.enabled)
      ++count;
  if (mass > 0.f) apply_wheel_rates(*rec, mass, &com, count);
  if (!(mass > 0.f))
    return;
  physics::Vec3 contact;
  int used = 0;
  if (!count) {
    // Bare shells have no tyre contact frame. Use their own bottom instead
    // of returning with the model origin (often inside the shell) on the floor.
    if (!chassis_rest_contact(*rec, contact)) return;
    used = 1;
  }
  for (size_t i = 0; i < 4; ++i) {
    auto &cfg = rec->dynamics.wheels[i];
    auto &state = rec->dynamics.state[i];
    if (!cfg.enabled)
      continue;
    float length = static_cast<float>(cfg.rest);
    if (!part_parked_spring_length(static_cast<float>(cfg.rest),
                                   static_cast<float>(cfg.minimum),
                                   static_cast<float>(cfg.maximum),
                                   static_cast<float>(cfg.spring),
                                   parked_wheel_load(*rec, i, mass, com, count),
                                   length))
      length = static_cast<float>(cfg.rest);
    state.length = length;
    state.speed = 0;
    state.seeded = true;
    state.contact = false;
    state.force = 0;
    // Parked, no tyre force loads the bushings (#484) or winds up an axle
    // (#494).
    state.compliance_steer = 0;
    state.compliance_offset = {};
    state.wrap = state.wrap_rate = 0;
    state.wrap_offset = state.wrap_velocity = {};
    contact += physics::wheel_pose(cfg, state.length).hub_origin -
               physics::Vec3{0, cfg.radius, 0};
    ++used;
  }
  if (!used)
    return;
  contact = contact * (1.0 / used);
  rec->park_contact = contact;
  rec->park_contact_valid = true;
  if (shift) {
    PartPose pose;
    std::copy(node->ypr, node->ypr + 3, pose.rotation.begin());
    const auto turned = part_pose_matrix(pose);
    const double cx = turned[0] * contact.x + turned[4] * contact.y +
                      turned[8] * contact.z;
    const double cy = turned[1] * contact.x + turned[5] * contact.y +
                      turned[9] * contact.z;
    const double cz = turned[2] * contact.x + turned[6] * contact.y +
                      turned[10] * contact.z;
    node->pos[0] -= static_cast<float>(cx);
    node->pos[1] -= static_cast<float>(cy);
    node->pos[2] -= static_cast<float>(cz);
    node->matrix_override = false;
  }
  rec->physics_suspended = true;
  rec->physics_pending_placement = false;
  rec->physics_released = false;
  dbg::Timer timer(t_poses);
  pose_wheels(chassis, *rec);
}
bool script_pos(void *key, float *x, float *y, float *z) {
  if (!key || !x || !y || !z)
    return false;
  Object *chassis = canonical(static_cast<Object *>(key));
  auto *rec = record(chassis);
  auto *node = chassis ? gameref_get(chassis) : nullptr;
  if (!rec || !node || rec->config->native_kind != "car")
    return false;
  dynamics_wheels(*rec);
  float mass = 0.f, com[3]{};
  assembly_mass_center(chassis, mass, com);
  int count = 0;
  for (const auto &wheel : rec->dynamics.wheels)
    if (wheel.enabled)
      ++count;
  if (mass > 0.f) apply_wheel_rates(*rec, mass, &com, count);
  if (!(mass > 0.f))
    return false;
  physics::Vec3 contact;
  int used = 0;
  if (!count) {
    if (!chassis_rest_contact(*rec, contact)) return false;
    used = 1;
  }
  for (size_t i = 0; i < 4; ++i) {
    const auto &cfg = rec->dynamics.wheels[i];
    const auto &state = rec->dynamics.state[i];
    if (!cfg.enabled)
      continue;
    float length = static_cast<float>(cfg.rest);
    if (state.seeded)
      length = static_cast<float>(state.length);
    else if (!part_parked_spring_length(static_cast<float>(cfg.rest),
                                        static_cast<float>(cfg.minimum),
                                        static_cast<float>(cfg.maximum),
                                        static_cast<float>(cfg.spring),
                                        parked_wheel_load(*rec, i, mass, com, count),
                                        length))
      length = static_cast<float>(cfg.rest);
    // A running wheel's hub where its bushings hold it (#484).
    contact += physics::wheel_pose(cfg, length).hub_origin +
               (state.seeded ? state.compliance_offset + state.wrap_offset : physics::Vec3{}) -
               physics::Vec3{0, cfg.radius, 0};
    ++used;
  }
  if (!used)
    return false;
  contact = contact * (1.0 / used);
  PartPose pose;
  std::copy(node->ypr, node->ypr + 3, pose.rotation.begin());
  const auto turned = part_pose_matrix(pose);
  const double cx = turned[0] * contact.x + turned[4] * contact.y +
                    turned[8] * contact.z;
  const double cy = turned[1] * contact.x + turned[5] * contact.y +
                    turned[9] * contact.z;
  const double cz = turned[2] * contact.x + turned[6] * contact.y +
                    turned[10] * contact.z;
  *x = node->pos[0] + static_cast<float>(cx);
  *y = node->pos[1] + static_cast<float>(cy);
  *z = node->pos[2] + static_cast<float>(cz);
  return true;
}
} // namespace
void part_park_chassis(Object *car, bool shift) { park_chassis(car, shift); }
bool part_park_contact(Object *car, double contact[3]) {
  auto *rec = record(canonical(car));
  if (!rec || !rec->park_contact_valid) return false;
  contact[0] = rec->park_contact.x;
  contact[1] = rec->park_contact.y;
  contact[2] = rec->park_contact.z;
  return true;
}
// park_chassis' shift and flags with a known contact, the same arithmetic.
// The wheels keep the poses the full park gave them.
void part_park_shift(Object *car, const double contact[3]) {
  Object *chassis = canonical(car);
  auto *rec = record(chassis);
  auto *node = chassis ? gameref_get(chassis) : nullptr;
  if (!rec || !node) return;
  static auto& t_shift = dbg::stat("Physics/Park chassis (known contact)", dbg::Kind::Time, {},
                                   "Streamed traffic: the shift alone, parts unchanged (#636)");
  dbg::Timer timer(t_shift);
  PartPose pose;
  std::copy(node->ypr, node->ypr + 3, pose.rotation.begin());
  const auto turned = part_pose_matrix(pose);
  const double cx = turned[0] * contact[0] + turned[4] * contact[1] + turned[8] * contact[2];
  const double cy = turned[1] * contact[0] + turned[5] * contact[1] + turned[9] * contact[2];
  const double cz = turned[2] * contact[0] + turned[6] * contact[1] + turned[10] * contact[2];
  node->pos[0] -= static_cast<float>(cx);
  node->pos[1] -= static_cast<float>(cy);
  node->pos[2] -= static_cast<float>(cz);
  node->matrix_override = false;
  rec->physics_suspended = true;
  rec->physics_pending_placement = false;
  rec->physics_released = false;
}
uint64_t part_tree_revision() { return tree_revision; }
uint64_t part_tree_revision(Object *object) {
  const auto *rec = record(as_part(object));
  return rec ? rec->tree_revision : tree_revision;
}
bool part_launch(Object *car, const float *velocity) {
  auto *rec = record(as_part(car));
  if (!rec || !rec->physics_ready) return false;
  rec->dynamics.body.velocity = {velocity[0], velocity[1], velocity[2]};
  rec->physics_suspended = false;
  rec->physics_released = true;
  return true;
}
void part_set_free_rolling(Object *car, bool rolling) {
  if (auto *rec = record(as_part(car))) {
    rec->free_rolling = rolling;
    rec->dynamics.drive.free_rolling = rolling;
  }
}
void part_apply_state(Object *object, const float* velocity, const float* angular) {
  if (auto* state = gameref_get(object)) {
    std::copy_n(velocity, 3, state->vel);
    std::copy_n(angular, 3, state->angular_vel);
    // An ordinary GameRef can own the same positive-mass native CFG as a
    // map prop. Only opt it in on an explicit setState, and keep it out of
    // the static world once the free-body solver takes ownership.
    if ((state->kind == GameRefKind::Generic || state->kind == GameRefKind::GameType) &&
        state->physics_shape == PhysicsShape::None && !state->dynamic_native &&
        state->parent && state->type_id > 0 && state->trigger_shape == TriggerShape::None &&
        !record(static_cast<Object*>(state->key)) &&
        scene_instances_dynamic_type(static_cast<uint32_t>(state->type_id))) {
      state->physics_shape = PhysicsShape::Resource;
      state->physics_static = false;
      gameref_set_physics_simulated(state->key, true);
    }
    if (state->physics_shape != PhysicsShape::None) {
      state->state_velocity = true;
      return;
    }
  }
  Object* chassis = as_part(object);
  auto* rec = record(chassis);
  auto* node = gameref_get(chassis);
  if (!rec || !node || rec->config->native_kind != "car") return;
  // Preserve the setMatrix tyre-contact placement convention, then release
  // the actual body with the supplied world velocities (SLRR_rev setState).
  park_chassis(chassis, true);
  PartMatrix frame;
  if (!scene_instances_script_matrix(chassis, frame.data()) ||
      !dynamics_configure(chassis, *rec, frame)) return;
  rec->dynamics.body.set_frame(frame);
  rec->dynamics.body.velocity = {velocity[0], velocity[1], velocity[2]};
  rec->dynamics.body.set_omega({angular[0], angular[1], angular[2]});
  rec->dynamics.reset_clock();
  rec->physics_suspended = false;
  rec->physics_pending_placement = false;
  rec->physics_released = true;
  rec->published_frame = node_local(chassis);
  std::copy(velocity, velocity + 3, node->vel);
  std::copy(angular, angular + 3, node->angular_vel);
}
bool part_car_script_pos(void *key, float *x, float *y, float *z) {
  static auto& time = dbg::stat("Scripts/Natives/GameRef.getPos on a car", dbg::Kind::Time, {},
                                "script_pos: wheels, mass centre and parked springs of the car");
  dbg::Timer timer(time);
  return script_pos(key, x, y, z);
}
namespace {
Object *part_field(Object *part, const char *name) {
  auto value = part->fields.find(name);
  return value != part->fields.end() && value->second.tag == ValueTag::Obj
             ? value->second.v.o : nullptr;
}

// The driver's steering inputs for one host tick.
struct SteeringInput {
  float steer = 0;
  bool analog = false, handbrake = false, controls = false;
  bool pad = false;  // a gamepad stick: the assisted path (#564)
};
SteeringInput steering_input(bool controls) {
  const auto &in = host_input();
  // A partly pulled lever counts: the slide correction would fight it.
  return {in.drive_steer, in.drive_steer_analog, in.drive_handbrake > .05f, controls,
          in.drive_steer_kind == InputKind::Pad};
}
// Gamepad steering (#564, #774): the stick is geared like a road car's
// wheel (about 900 degrees lock to lock) folded into a stick's few
// centimetres of travel. Sent to the wheels as is, a flick put 23 degrees on
// at 90 km/h within 0.1 s and the rear let go (physics_lab pad slalom). It
// is not a stability control: the stick sets the wheel angle, centred is
// straight ahead, and the driver catches and holds a slide. Here:
// - full stick reaches what a 1.2 g turn needs plus PAD STEERING RANGE
//   (option 37, 3 degrees by default): full lock below about 20 km/h, 5
//   degrees at 100 km/h, 4 at 160. Past a car's grip, as a real wheel
//   turned hard; half stick is about the limit at speed (#564's 7 degrees,
//   meant as front slip around the travel direction, spun the physics_lab
//   car at a third of the stick at 160 km/h once the centre stayed put);
// - towards a slide that range opens up to the direction the front axle
//   travels in, plus the same slip, so full opposite stick holds a drift;
// - the wheels follow at 6 rad/s towards the centre and more slowly away
//   from it as speed rises (6 rad/s at rest, 2.3 at 90 km/h), as a hand
//   turns a geared wheel: a flick builds the slip angle instead of snapping
//   it on;
// - PAD COUNTERSTEER ASSIST (option 36, off by default) moves the centre
//   towards the slide, as the aligning torque turns a wheel the driver lets
//   go of: the turn's geometry, and the rear's slip past 8 degrees (fully
//   from 18). Before #774 the centre followed the whole slide at 100 % and
//   returned at 8 rad/s: it snapped the car straight, allowed no drift and
//   stopped it rotating at speed.
// The handbrake keeps the same steering.
void pad_steering(const SteeringGeometry &geometry, float steer, const physics::RigidBody &body,
                  bool grounded, float wheelbase, float &steering_input, double dt) {
  const double max_steer = std::max(.01f, geometry.max_steer);
  const auto velocity = body.velocity;
  const double speed = std::hypot(velocity.x, velocity.z);
  const auto local_velocity = body.orientation.inverse_rotate(velocity);
  const auto local_spin = body.orientation.inverse_rotate(body.omega());
  const double length = wheelbase > 0 ? wheelbase : 2.6;
  const physics::Vec3 front_axle{0, 0, -.5 * length}, rear_axle{0, 0, .5 * length};
  const auto front = local_velocity + local_spin.cross(front_axle);
  const auto rear = local_velocity + local_spin.cross(rear_axle);
  // Positive steer points towards local -X; forward is local -Z. Reversing
  // or parked, the wheels have no travel to follow.
  double travel = 0, slide = 0;
  if (grounded && -front.z > 1 && -rear.z > 1) {
    travel = std::clamp(-std::atan2(front.x, -front.z), -max_steer, max_steer);
    slide = -std::atan2(rear.x, -rear.z);
  }
  // Faded in from 3 to 8 m/s: at walking pace the travel direction wobbles.
  const double fade = std::clamp((speed - 3) / 5, 0., 1.);
  travel *= fade;
  slide *= fade;
  // The stick's range at this speed, each side.
  constexpr double grip = 1.2 * 9.81;
  const double slip = geometry.pad_range;
  const double limit =
      speed > 1 ? std::min(max_steer, std::atan(length * grip / (speed * speed)) + slip) : max_steer;
  const double high = std::min(max_steer, std::max(limit, travel + slip));
  const double low = std::min(max_steer, std::max(limit, -travel + slip));
  // The optional assist (option 36).
  constexpr double kFreeSlide = .14, kCatchRamp = .17;
  const double catch_share = std::clamp((std::abs(slide) - kFreeSlide) / kCatchRamp, 0., 1.);
  const double centre = std::clamp((travel - slide + slide * catch_share) *
                                       double(geometry.pad_countersteer_assist),
                                   -max_steer, max_steer);
  // The stick spans from the centre to each side's end.
  const double wheel = steer > 0 ? std::lerp(centre, high, double(steer))
                                 : std::lerp(centre, -low, -double(steer));
  const float target = static_cast<float>(wheel / max_steer);
  const float centre_n = static_cast<float>(centre / max_steer);
  const bool returning = std::abs(target - centre_n) < std::abs(steering_input - centre_n);
  const double normalized_speed = speed / 20;
  const double rate =
      returning ? 6. : std::max(2., 6. / (1 + normalized_speed * normalized_speed));
  const float max_delta = static_cast<float>(rate * dt / max_steer);
  steering_input += std::clamp(target - steering_input, -max_delta, max_delta);
}

// One host tick of the steering filter on explicit state (update_steering).
void steering_filter(const SteeringGeometry &geometry, const SteeringInput &in,
                     const physics::RigidBody &body, bool grounded, float &steering_input,
                     float &steering_request, float &steering_correction, double dt) {
  const bool controls = in.controls;
  const float steer = controls ? std::clamp(in.steer, -1.f, 1.f) : 0.f;
  steering_request = steer;
  const float max_steer = std::max(.01f, geometry.max_steer);
  const auto velocity = body.velocity;
  const double speed = std::hypot(velocity.x, velocity.z);
  const float help = in.analog ? 0.f : geometry.help;
  float target = steer;
  const float wheelbase = geometry.ackermann > 0 ? geometry.ackermann : geometry.ackermann_length;
  if (in.pad && in.analog) {
    pad_steering(geometry, steer, body, grounded, wheelbase, steering_input, dt);
    steering_correction = 0.f;
    return;
  }
  // An analog wheel or stick gets the same window, blended by the steering
  // speed sensitivity option (0: full lock at any speed).
  const float narrowing = in.analog ? geometry.speed_sensitivity : 1.f;
  if (narrowing > 0 && wheelbase > 0 && speed > 1) {
    // Keyboard steering, with or without the game's steering help (#383): a
    // key is all or nothing, so full lock at speed is a slide. Cap the wheel
    // angle at what a turn at 1.2 g needs plus 8 degrees of tyre slip, about
    // the tyre's peak: at 50 km/h 17 degrees, at 72 km/h 12.5, at 144 km/h
    // 9.1; full lock below about 27 km/h on a 2.65 m wheelbase.
    constexpr double grip = 1.2 * 9.81, slip_margin = .14;
    const double limit = std::atan(wheelbase * grip / (speed * speed)) + slip_margin;
    // The window follows the slide: countersteer may reach the direction the
    // front axle travels in, plus the same margin. Capped around the body
    // alone, it stopped near 9 degrees at 72 km/h, and a rear sliding at 20
    // degrees could not be caught.
    const auto local_velocity = body.orientation.inverse_rotate(velocity);
    const auto local_spin = body.orientation.inverse_rotate(body.omega());
    const physics::Vec3 front_axle{0, 0, -.5 * wheelbase};
    const auto front = local_velocity + local_spin.cross(front_axle);
    // Positive steer points towards local -X; forward is local -Z.
    const double travel =
        -front.z > 1 ? std::clamp(-std::atan2(front.x, -front.z), -double(max_steer),
                                  double(max_steer))
                     : 0.;
    const double high = std::min(double(max_steer), std::max(0., travel) + limit);
    const double low = std::min(double(max_steer), std::max(0., -travel) + limit);
    const double window = std::lerp(double(max_steer), target > 0 ? high : low, double(narrowing));
    target *= static_cast<float>(window / max_steer);
  }
  if (help > 0 && wheelbase > 0 && speed > 0) {
    // For keyboard steering, bound the requested curvature as speed rises.
    // A rate limit alone still asks for full lock after a short button hold.
    constexpr double lateral_acceleration = .85 * 9.81;
    const double limit = std::atan(wheelbase * lateral_acceleration / (speed * speed * help));
    target *= static_cast<float>(std::min(1., limit / max_steer));
  }
  const bool unwinding = target == 0.f || target * steering_input < 0 ||
                         std::abs(target) < std::abs(steering_input);
  const double normalized_speed = speed / 15;
  const float helped_rate = static_cast<float>(
      std::max(.2, 2. / (1 + normalized_speed * normalized_speed)));
  // Keyboard steering turns in more slowly as speed rises and always
  // returns at 2 rad/s; an analog wheel or stick follows the hand (6 rad/s).
  const float rate = in.analog ? 6.f : unwinding ? 2.f : helped_rate;
  const float max_delta = static_cast<float>(rate * dt / max_steer);
  steering_input += std::clamp(target - steering_input, -max_delta, max_delta);

  const auto local_velocity = body.orientation.inverse_rotate(velocity);
  const double forward_speed = -local_velocity.z;
  if (!controls || geometry.help <= 0.f || in.handbrake ||
      !grounded || forward_speed <= 0.) {
    steering_correction = 0.f;
    return;
  }
  // Positive steer points towards local -X. Align the tyres slightly with
  // the direction of travel during a slide, through the normal tyre forces.
  const double slip = -std::atan2(local_velocity.x, forward_speed);
  const double blend = std::clamp((forward_speed - 5.) / 10., 0., 1.);
  const double excess_slip = std::max(0., std::abs(slip) - .07);
  const double limit = std::min(.12, excess_slip * .55);
  const double requested = steering_input * max_steer;
  const double already_correcting = std::max(0., std::copysign(1., slip) * requested);
  const float correction = static_cast<float>(geometry.help * blend *
      std::copysign(std::max(0., limit - already_correcting), slip));
  constexpr float response = 12.f;
  const float alpha = 1.f - std::exp(-response * static_cast<float>(dt));
  steering_correction = std::lerp(steering_correction, correction, alpha);
}
bool steering_grounded(const physics::VehicleDynamics &dynamics) {
  return dynamics.state[0].contact || dynamics.state[1].contact;
}
void update_steering(Record &rec, bool controls) {
  steering_filter(steering_geometry(rec), steering_input(controls), rec.dynamics.body,
                  steering_grounded(rec.dynamics), rec.steering_input, rec.steering_request,
                  rec.steering_correction, kPhysicsTick);
}

// What configure_drive leaves for the later host ticks of a physics batch:
// everything else it sets holds for the whole frame (#203).
struct DriveRefresh {
  enum class Mode : uint8_t { Parked, Steering, Engine, EngineLost } mode = Mode::Parked;
  bool autonomous = false, controls = false;
  float ai_steer = 0;
};
// The OpenSLRR sounds the patch's sound.rpk adds under "vehicles", next to
// the stock engine sounds (scripts/build_patch_rpks.py, #526).
constexpr uint32_t kSoundWhineAcc = 0x2c, kSoundWhineDec = 0x2d, kSoundGrind = 0x2e,
                   kSoundIgnitionKey = 0x2f, kSoundBackfire = 0x30;  // backfires 0x30-0x33
constexpr uint32_t kSoundBackfires = 4;
// The WAV a sound.rpk entry names (empty without the entry, as with the
// stock sound.rpk, or without its file).
std::string sound_rpk_wav(uint32_t local) {
  static std::unordered_map<uint32_t, std::string> cache;
  auto [it, fresh] = cache.try_emplace(local);
  if (fresh && index) {
    auto path =
        index->payload_prop(RpkIndex::make_full_id(index->open_lib("sound.rpk"), local), "sourcefile");
    std::replace(path.begin(), path.end(), '\\', '/');
    const auto full = game_path(std::filesystem::path(index->game_root()) / path);
    std::error_code error;
    if (!path.empty() && std::filesystem::exists(full, error)) it->second = full.string();
  }
  return it->second;
}
// The ignition key turned (#504): sound.rpk's ignition_key.
void play_ignition_key() {
  const auto path = sound_rpk_wav(kSoundIgnitionKey);
  if (!path.empty()) host_sfx_play_file(path);
}

// Speed limit in m/s of the zone the car is in, or -1 (Vehicle.hasCrime, PE
// 0x440BF0 reads car+0x2104). The original zone producers are not
// recovered; like SLRR_rev vehicle-crime-native.ts, the host zone is the
// speed band of the road the car is on (RoadRoutes::speed_limit). An
// explicit crime_speed field takes precedence.
float zone_speed_limit(Object *chassis) {
  const auto *node = gameref_get(chassis);
  if (!node || node->empty) return -1.f;
  const auto found = chassis->fields.find("crime_speed");
  if (found != chassis->fields.end()) {
    const float limit = found->second.tag == ValueTag::Float ? found->second.v.f :
        found->second.tag == ValueTag::Int ? float(found->second.v.i) : -1.f;
    return std::isfinite(limit) && limit >= 0.f ? limit : -1.f;
  }
  PartMatrix frame;
  if (!index || !scene_instances_script_matrix(chassis, frame.data())) return -1.f;
  const auto graph = race_ground_roads(*index, race_car_ground(*index, chassis));
  return graph ? graph->speed_limit({frame[12], frame[13], frame[14]}) : -1.f;
}

// Stock speed limiter (0x0044E92A, flag 0x1000 set by `cruise`): below half
// the zone limit the throttle is untouched; from there it falls linearly to
// zero at the limit, and stays zero above it. No zone, no limit.
double limit_throttle(Object *chassis, const Record &rec, double throttle) {
  if (!rec.cruise || throttle <= 0) return throttle;
  const double limit = zone_speed_limit(chassis);
  if (limit <= 0) return throttle;
  const double speed = rec.dynamics.body.velocity.length();
  if (speed > limit) return 0;
  if (speed > .5 * limit) return throttle * (limit - speed) / (.5 * limit);
  return throttle;
}

DriveRefresh configure_drive(Object *chassis, Record &rec, bool controlled) {
  DriveRefresh refresh;
  // Chassis.updatevariables leaves C_drag (fully_stripped_drag less the
  // drag_reduction of each body part on its slots) and drag_center for the
  // EXE's quadratic drag (read at 0x448CD2, applied at 0x456A83). It acts
  // on every scripted car, driven or not.
  auto &aero = rec.dynamics.aero;
  aero.drag = 0;
  aero.drag_center = {};
  if (!rec.native_vehicle) {
    const float drag = comp(chassis, "C_drag");
    aero.drag = std::isfinite(drag) ? std::max(0.f, drag) : 0.f;
    if (auto *center = part_field(chassis, "drag_center")) {
      const physics::Vec3 point{comp(center, "x"), comp(center, "y"), comp(center, "z")};
      if (point.finite()) aero.drag_center = point;
    }
  }
  auto &drive = rec.dynamics.drive;
  drive.torque = {};
  drive.nitro_torque = {};
  drive.torque_na = {};
  drive.boost_target = {};
  drive.turbo_spool_rpm = 0;
  drive.cooling_model = false;
  drive.radiator_cooling = 0;
  drive.nitro = 0;
  rec.nitro_requested = false;
  clamp_nitro(chassis, rec);
  drive.native_traffic = false;
  drive.free_rolling = rec.free_rolling;
  RaceDriveInput ai;
  const auto forward = rec.dynamics.body.orientation.rotate({0,0,-1});
  const auto position = rec.dynamics.body.position;
  static auto& t_ai = dbg::stat("Physics/Sync/Prepare batch/Cars/Drive and wheel setup/Drive/AI input", dbg::Kind::Time, {},
                                "race_drive_input: the race AI's steering, throttle and brake");
  static auto& t_engine = dbg::stat("Physics/Sync/Prepare batch/Cars/Drive and wheel setup/Drive/Engine curves", dbg::Kind::Time, {},
                                    "Torque, nitro and turbo curve copies, peak torque, boost and power scans");
  const int64_t ai_start = dbg::now_ns();
  // A car beyond kCoarseDistance keeps its last input for a frame, beyond
  // kFarDistance for three (#647); the next call gets the time since the
  // last one. Steering held for 1/30 or 1/15 s is not visible that far.
  bool autonomous = false;
  if (!controlled && rec.ai_wait > 0 && rec.ai_last_valid && rec.ai_stride > 1) {
    --rec.ai_wait;
    rec.ai_elapsed += 1.f / 60.f;
    ai = rec.ai_last;
    autonomous = true;
  } else {
    autonomous = !controlled && race_drive_input(chassis,
        {float(position.x),float(position.y),float(position.z)},
        float(std::atan2(-forward.x,-forward.z)),
        float(rec.dynamics.body.velocity.dot(forward)),rec.ai_elapsed + 1.f/60.f,ai);
    rec.ai_elapsed = 0;
    rec.ai_last = ai;
    rec.ai_last_valid = autonomous;
    rec.ai_wait = rec.ai_stride >= 16 ? 3 : rec.ai_stride > 1 ? 1 : 0;
  }
  t_ai.add(double(dbg::now_ns() - ai_start) * 1e-6);
  if (!controlled && !autonomous) {
    if (rec.steering_correction != 0.f) {
      rec.steering_correction = 0.f;
      for (size_t i = 0; i < drive.wheels.size(); ++i)
        drive.wheels[i].steer = wheel_steering_angle(rec, i);
    }
    return refresh;
  }
  refresh.mode = DriveRefresh::Mode::Steering;
  refresh.autonomous = autonomous;
  refresh.ai_steer = ai.steer;
  if (rec.driving_options_revision != host_driving_options_revision())
    apply_driving_options(rec);
  const bool controls = autonomous || !osd_has_modal();
  refresh.controls = controls;
  // Manual signals blink on the solver clock. A held key must not
  // retrigger on each host tick. A different button switches sides.
  const uint8_t buttons = controlled && controls ? host_input().drive_signals : 0;
  if (buttons & ~rec.signal_buttons) {
    rec.signals = buttons == rec.signals ? 0 : buttons;
    rec.signal_start = rec.dynamics.ticks;
  }
  rec.signal_buttons = buttons;
  if (autonomous) {
    rec.steering_input = rec.steering_request = ai.steer;
    rec.steering_correction = 0;
  } else update_steering(rec, controls);
  for (size_t i = 0; i < drive.wheels.size(); ++i)
    drive.wheels[i].steer = wheel_steering_angle(rec, i);
  // A native stock template may carry mounted CFG wheels rather than inline
  // wheel meshes. It has no Java ratios/engine and still uses TrafficVehicle.
  if (rec.native_vehicle) {
    drive.native_traffic = true;
    traffic_turn(rec, chassis_steering_angle(rec), rec.dynamics.body.velocity.dot(forward),
                 1. / physics::VehicleDynamics::update_frequency);
    drive.throttle = autonomous ? (ai.reverse ? -ai.throttle : ai.throttle)
                     : controls ? host_input().drive_throttle
                                : 0;
    drive.brake = autonomous ? ai.brake
                  : controls ? host_input().drive_brake
                             : 1;
    return refresh;
  }
  auto *ratios = part_field(chassis, "ratio");
  Object *dyno = nullptr;
  for (const auto &[slot, child] : rec.children) {
    if ((dyno = part_field(child, "dynodata")))
      break;
  }
  const bool engine = ratios && ratios->slots.size() >= 8 &&
                      field_int(chassis, "gears") >= 1 && dyno && comp(chassis, "maxRPM") > 0;
  // A car whose engine was torn off still rolls on its tyres and brakes;
  // without a drive it would get the parked-tyre friction that stops it.
  if (!engine && !rec.engine_lost) return refresh;
  refresh.mode = engine ? DriveRefresh::Mode::Engine : DriveRefresh::Mode::EngineLost;
  const auto &in = host_input();
  drive.throttle = limit_throttle(chassis, rec, autonomous ? ai.throttle : controls ? in.drive_throttle : 0.f);
  drive.brake = autonomous ? ai.brake : controls ? in.drive_brake : 0.f;
  // `brake` (#748): below 0.5 m/s the car has stopped and the hold ends.
  if (rec.brake_hold && rec.dynamics.body.velocity.length() < .5) rec.brake_hold = false;
  if (rec.brake_hold) {
    drive.throttle = 0;
    drive.brake = 1;
  }
  // The handbrake is analog: a lever or axis pulls in proportion, up to the
  // 0.3 a key always gave.
  const double handbrake_pull =
      std::isfinite(in.drive_handbrake) ? std::clamp(in.drive_handbrake, 0.f, 1.f) : 0.f;
  drive.handbrake = !autonomous && controls ? kHandbrakeFull * handbrake_pull : 0;
  drive.abs_strength = rec.abs_strength;
  drive.asr_strength = rec.asr_strength;
  // Differentials (#506). A wheel's setDifferential (patched WheelRef) sets
  // its axle's, setCenterDifferential the centre's. Without them a stock
  // transmission gives its unit (stock_diff; a centre extension the
  // centre's and the rear's). Any other transmission's diff_lock (its
  // tuning slider) gives a 1.5-way clutch pack on the driven axles, preload
  // 50 Nm, power / coast locking 1 / 0.5 times the lock (1: locked); the
  // centre stays open.
  {
    const float lock = std::clamp(comp(chassis, "diff_lock"), 0.f, 1.f);
    const auto from_stock = [](const StockAxleDiff &spec, float lock) {
      physics::Differential out;
      out.type = spec.type;
      out.preload = spec.preload;
      const double slid = spec.base + (1 - spec.base) * lock;
      out.power = spec.slider ? slid : spec.power;
      out.coast = spec.slider ? slid * spec.coast : spec.coast;
      out.viscous = spec.viscous;
      return out;
    };
    const auto convert = [](const WheelPhys::Diff &d) {
      physics::Differential out;
      out.type = static_cast<physics::Differential::Type>(d.type);
      out.preload = d.preload;
      out.power = d.power;
      out.coast = d.coast;
      out.viscous = d.viscous;
      return out;
    };
    for (size_t axle = 0; axle < 2; ++axle) {
      const WheelPhys::Diff *set = nullptr;
      for (size_t i = axle * 2; i < axle * 2 + 2 && i < rec.wheels.size(); ++i)
        if (!set && rec.wheels[i].diff.type >= 0) set = &rec.wheels[i].diff;
      physics::Differential diff;
      const StockDiff *stock = rec.stock_axle_diff ? rec.stock_axle_diff : rec.stock_center_diff;
      if (set) {
        diff = convert(*set);
      } else if (stock) {
        // A centre extension's rear unit wins for the rear axle it drives.
        const StockAxleDiff &spec = axle == 1 && rec.stock_center_diff ? rec.stock_center_diff->rear
                                    : axle == 0                        ? stock->front
                                                                       : stock->rear;
        diff = from_stock(spec, lock);
      } else if (lock >= 1.f) {
        diff.type = physics::Differential::Type::Locked;
      } else if (lock > 0.f) {
        // A mod's box (#513): the slider's value is the clutch pack's
        // locking under power, half of it on the coast (it was doubled).
        diff.type = physics::Differential::Type::ClutchPack;
        diff.preload = 50.0 * lock;
        diff.power = lock;
        diff.coast = .5 * lock;
      }
      drive.axle_differential[axle] = diff;
    }
    drive.center_differential = {};
    if (rec.stock_center_diff)
      drive.center_differential = from_stock(rec.stock_center_diff->center, lock);
    for (const auto &wheel : rec.wheels)
      if (wheel.center_diff.type >= 0) {
        drive.center_differential = convert(wheel.center_diff);
        break;
      }
  }
  drive.clutch = autonomous ? (ai.start ? 1.f : 0.f) : controls ? 1.f - std::clamp(in.drive_clutch, 0.f, 1.f) : 0.f;
  const double cold = engine_coldness(rec);
  drive.idle = engine_idle_rpm(rec, chassis);
  drive.limit = std::max(drive.idle + 100.0, double(comp(chassis, "RPM_limit")));
  // Crank + flywheel + clutch, kg m^2. Chassis.engine_inertia sums the parts
  // (0.09 per kg, 5.6-7.6 on stock engines). 0.02 x that gives 0.11-0.15,
  // the range of a road-car engine. The old 0.28 floor made every engine
  // about 2-3x heavier than a real one, and hid flywheel changes. The 0.10
  // floor is the lowest inertia the stability fixtures cover.
  drive.inertia = std::max(.10, .02 * std::max(0.f, comp(chassis, "engine_inertia")));
  const int64_t engine_start = dbg::now_ns();
  if (engine) {
    // Immutable curve copies: the physics thread samples them while scripts
    // may recalculate or release the dyno session.
    drive.torque = dyno_torque_function(dyno, 0);
    drive.nitro_torque = dyno_torque_function(dyno, 1);
    // Turbo lag (#547): the naturally aspirated curve and the static boost.
    {
      auto turbo = dyno_turbo(dyno);
      drive.torque_na = std::move(turbo.na_torque);
      drive.boost_target = std::move(turbo.boost);
      drive.turbo_spool_rpm = turbo.spool_rpm;
      // Coolant (#553): the installed radiator's cooling (none: the engine
      // overheats), by its condition; the engine's heat capacity from its
      // displacement (35 kJ/K and 15 per litre: block, head and coolant).
      drive.cooling_model = true;
      for (const auto &[slot, child] : rec.children)
        if (runtime && runtime->tree_instance_of(child, "java.game.parts.enginepart.Radiator")) {
          const auto *radiator = record(child);
          const double health = radiator ? std::clamp(radiator->state.wear, 0.f, 1.f) *
                                               std::clamp(radiator->state.tear, 0.f, 1.f)
                                         : 1.0;
          drive.radiator_cooling = std::max(drive.radiator_cooling,
                                            double(comp(child, "cooling")) * health);
        }
      drive.heat_capacity = 35 + 15 * std::max(.5, comp(dyno, "Displacement") * 1000.0);
      rec.boost_peak = 0;
      if (drive.boost_target)
        for (double r = drive.idle; r <= drive.limit; r += 250)
          rec.boost_peak = std::max(rec.boost_peak, static_cast<float>(drive.boost_target(r)));
    }
    // The clutch and the driveline (#508): DynoData.clutch_torque,
    // driveline_stiffness and driveline_damping when a part sets them;
    // otherwise a clutch good for 1.6 times the engine's peak torque
    // (a typical road clutch's margin) times the stock clutch's and
    // flywheel's grip, about 10 kNm/rad of windup at the driven wheels
    // (half-shafts, propshaft and gearbox in series) and a damping ratio
    // of 0.2, which settles the shuffle in two or three swings.
    double peak = 0;
    for (double r = drive.idle; r <= drive.limit; r += 250) peak = std::max(peak, drive.torque(r));
    const float clutch_torque = comp(dyno, "clutch_torque");
    const float stiffness = comp(dyno, "driveline_stiffness");
    const float damping = comp(dyno, "driveline_damping");
    drive.clutch_capacity = clutch_torque > 0 ? clutch_torque
                                              : std::max(50.0, 1.6 * peak * rec.clutch_grip);
    drive.driveline_stiffness = stiffness > 0 ? stiffness : 10000.0;
    drive.driveline_damping = damping > 0 ? std::clamp(damping, .02f, 2.f) : .2;
    // Backfire proneness (#528): 1 for a stock engine; a turbo adds 2 (its
    // exhaust runs rich and hot), a supercharger 0.7, a specific output past
    // 55 kW per litre up to 2 more (at 125), a nitrous kit 0.5; at most 5.
    {
      double power = 0;
      for (double r = drive.idle; r <= drive.limit; r += 250)
        power = std::max(power, drive.torque(r) * r * (2 * std::numbers::pi / 60));
      const double litres = comp(dyno, "Displacement") * 1000.0;
      float tune = 1;
      if (comp(dyno, "P_turbo_max") > 0) tune += comp(dyno, "charger_type") >= 1 ? .7f : 2.f;
      if (litres > .3)
        tune += static_cast<float>(std::clamp((power / 1000 / litres - 55) / 35, 0.0, 2.0));
      if (nitro_capacity(chassis) > 0) tune += .5f;
      rec.backfire_tune = std::min(tune, 5.f);
    }
    t_engine.add(double(dbg::now_ns() - engine_start) * 1e-6);
    // The gearbox (#526): DynoData.gearbox_type (1 synchromesh, 2 dog H,
    // 3 sequential) with its shift times, ignition cut, auto-blip and
    // straight-cut gears when a part sets it; otherwise the stock box's
    // (stock_gearbox), a synchromesh box for every other.
    const float type = comp(dyno, "gearbox_type");
    if (type >= 1 && type < 4) {
      using T = physics::Gearbox::Type;
      auto &box = drive.gearbox;
      box.type = type >= 3 ? T::Sequential : type >= 2 ? T::Dog : T::Synchro;
      box.upshift_time = std::max(0.f, comp(dyno, "upshift_time"));
      box.downshift_time = std::max(0.f, comp(dyno, "downshift_time"));
      box.ignition_cut = comp(dyno, "ignition_cut") > 0;
      box.auto_blip = comp(dyno, "auto_blip") > 0;
      rec.straight_cut = comp(dyno, "straight_cut") > 0;
    } else {
      drive.gearbox = rec.stock_box ? rec.stock_box->gearbox : physics::Gearbox{};
      rec.straight_cut = rec.stock_box && rec.stock_box->straight_cut;
    }
    if (rec.box_override) {
      drive.gearbox = *rec.box_override;
      rec.straight_cut = rec.box_override_straight;
    }
    rec.nitro_input = std::isfinite(in.drive_nitro) ? std::clamp(in.drive_nitro, 0.f, 1.f) : 0.f;
    rec.nitro_requested = controlled && controls && rec.nitro_input > .1f && rec.physics_released;
  } else {
    drive.torque = [](double) { return 0.0; };
    rec.dynamics.engine_running = false;
    rec.dynamics.engine_omega = 0;
  }
  drive.engaged = rec.physics_released;
  drive.reverse = autonomous ? ai.reverse : controls && in.drive_reverse;
  drive.shift = autonomous || !controls ? 0 : in.drive_shift > .5f ? 1 : in.drive_shift < -.5f ? -1 : 0;
  // The benchmark drive shifts automatically whatever the player's saved
  // transmission, so every run covers the same street (#358).
  const bool bench = controls && in.bench_throttle >= 0.f;
  drive.automatic_shift = autonomous || bench || rec.transmission == 1;
  drive.automatic_first = autonomous || rec.transmission == 5;
  drive.auto_clutch = autonomous || bench || rec.transmission != 2;
  // Ignition and starter (#504). The player turns the ignition on with the
  // IGNITION control (a toggle) and cranks with STARTER (held). Driverless
  // cars, the benchmark and the `engine auto` command keep the ignition on
  // and crank on the accelerator, as every car did before.
  const bool engine_auto = autonomous || bench || rec.engine_auto;
  if (engine_auto) {
    rec.ignition = true;
    rec.ignition_down = false;
  } else {
    const bool key = controls && in.drive_ignition;
    if (key && !rec.ignition_down) {
      rec.ignition = !rec.ignition;
      play_ignition_key();
    }
    rec.ignition_down = key;
  }
  drive.ignition = rec.ignition;
  drive.auto_start = engine_auto;
  // The player's starter turns the engine at about 250 rpm and the engine
  // catches after a second of cranking, a typical warm start; the old
  // drivers keep the instant start.
  drive.crank_rpm = engine_auto ? 0 : 250;
  // Cold (#553), it cranks up to 2.5 s before it catches.
  drive.crank_time = engine_auto ? 0 : 1 + 1.5 * cold;
  drive.cranking = rec.starter_command > 0 || (!engine_auto && controls && in.drive_starter);
  rec.starter_command = rec.dynamics.engine_running
                            ? 0
                            : std::max(0.0, rec.starter_command - 1.0 / 60);
  drive.starter = engine ? std::max(0.f, comp(chassis, "starter_torque")) : 0.f;
  const double brake_inertia = std::max(.01f, rec.config->brake_inertia);
  drive.bearing_scale = .1 / brake_inertia;
  // The patched DiscBrake (#446) sends each wheel its real torque at full
  // pedal and its hardware (setBrakeSpec): the pedal is then the line
  // pressure. Mark's test (#511): at full pedal (100 bar) a floating 54 mm
  // caliper on a 300 mm rotor makes about 2.3 kNm, so a road tyre's front
  // (about 1.4-1.7 kNm) locked at about 60 % of the pedal. 0.8 of it
  // (kPhysicalBrakeGain), with #510's grip, locks near 80-85 %. The
  // handbrake (the rear discs' torque) keeps a gain of 2: it is meant to
  // lock the rears at once.
  const bool physical_brakes = std::any_of(rec.wheels.begin(), rec.wheels.end(),
                                           [](const WheelPhys &w) { return w.brake_diameter > 0; });
  // The stock scripts supply torques about twice too high, divided by the
  // engine CFG's `brake_inertia`. kBrakeGain (#400) sets where the pedal
  // locks the wheels. With 50 the stock Baiern CoupeSport (brake_inertia 32)
  // locked its rears at 40 % pedal and all four at 50 %, so the upper half of
  // the travel did nothing. With 25 and the 70 % front split
  // (brake_balance.hpp) the deceleration follows the pedal and the wheels
  // lock near full pedal. The handbrake keeps 50.
  constexpr double kBrakeGain = 25, kHandbrakeGain = 50, kPhysicalHandbrakeGain = 2;
  constexpr double kPhysicalBrakeGain = .8;
  drive.brake_scale = (physical_brakes ? kPhysicalBrakeGain : kBrakeGain / brake_inertia) *
                      std::max(0.f, rec.config->brake_power) / 1000;
  drive.handbrake_scale = (physical_brakes ? kPhysicalHandbrakeGain : kHandbrakeGain / brake_inertia) *
                          std::max(0.f, rec.config->handbrake_power) / 2000;
  // Real rear hardware needs the rear proportioning valve every car without
  // electronic distribution has, or the rears lock first: full rear pressure
  // up to 30 bar (30 % pedal), then 0.3 of the rise.
  drive.rear_valve_knee = physical_brakes ? .3 : 0;
  drive.rear_valve_slope = physical_brakes ? .3 : 1;
  // Opponents and other driverless cars with real brakes get ABS, as cars of
  // that power had (#446); the player's comes from the Options slider.
  if (autonomous && physical_brakes) drive.abs_strength = 1;
  // Without an engine there is no gearbox either: neutral, wheels roll free.
  drive.gears = engine ? std::clamp(field_int(chassis, "gears"), 1, 6) : 0;
  const double final_drive = comp(chassis, "rearend_ratio");
  drive.ratios = {};
  for (int i = 1; engine && i < 8; ++i)
    drive.ratios[i] = scalar(ratios->slots, i, 0) * final_drive;
  const bool horn = !autonomous && controls && in.drive_horn;
  if (horn && !rec.horn_down && index) {
    auto it = rec.horns.find(1);
    if (it != rec.horns.end()) {
      auto path = index->payload_prop(it->second.sfx, "sourcefile");
      if (!path.empty()) {
        std::replace(path.begin(), path.end(), '\\', '/');
        host_sfx_play_file((std::filesystem::path(index->game_root()) / path).string(),
                           it->second.pitch);
      }
    }
  }
  rec.horn_down = horn;
  for (size_t i = 0; i < drive.wheels.size(); ++i) {
    auto &out = drive.wheels[i];
    const auto &wheel = rec.wheels[i];
    out.weight = std::max(0.f, wheel.drive);
    out.brake = std::max(0.f, wheel.brake);
      out.handbrake = std::max(0.f, wheel.hbrake);
    // A brake class without a spec (DrumBrake, a mod's own) on a car with
    // physical brakes keeps the stock law's gain (#446).
    if (physical_brakes && !(wheel.brake_diameter > 0)) {
      out.brake *= kBrakeGain / brake_inertia;
      out.handbrake *= kHandbrakeGain / brake_inertia / kPhysicalHandbrakeGain;
    }
    out.bearing = std::max(0.f, wheel.bearing);
    out.hardware = physics::brake_hardware(wheel.brake_pad, wheel.brake_rotor, wheel.brake_diameter);
    out.tyre_heat = wheel.tyre_compound >= 0
        ? physics::tyre_thermal_spec(wheel.tyre_compound, rec.dynamics.wheels[i].radius,
                                     2 * rec.dynamics.wheels[i].half_width)
        : physics::TyreThermalSpec{};
    out.rolling_resistance = std::max(0.f, wheel.roll_res);
    out.tyre.friction = wheel.friction;
    out.tyre.stiffness = wheel.stiffness;
    out.tyre.sliction = wheel.sliction;
    out.tyre.maximum_load = wheel.max_load;
    out.tyre.load_smoothing = wheel.load_smooth;
    out.tyre.longitudinal_grip = wheel.frictn_x;
    out.tyre.relaxation_length = std::clamp(wheel.relaxation, .05f, 2.f);
    out.tyre.longitudinal_relaxation =
        wheel.relaxation_longitudinal > 0 ? std::clamp(wheel.relaxation_longitudinal, .02f, 1.f) : 0.f;
    // setCPatch stores the sine of the scripted patch angle.
    out.tyre.patch_angle = std::asin(std::clamp(wheel.cpatch_ang, 0.f, 1.f));
    out.tyre.patch_half_width = std::clamp(wheel.cpatch_hw, 0.f, .5f);
    out.tyre.patch_offset = std::isfinite(wheel.cpatch_off) ? std::clamp(wheel.cpatch_off, -.2f, .2f) : 0.f;
    // The Tyre's cold pressure and its part's wear (#461).
    out.inflation = 0;
    out.tread_wear = 1;
    out.puncture = 0;
    out.tyre_id = 0;
    if (Object *tyre = corner_tyre(rec, i); tyre && !rec.debeaded[i]) {
      out.tyre_id = reinterpret_cast<std::uintptr_t>(tyre);
      out.inflation = std::max(0.f, comp(tyre, "inflation"));
      // The Tyre's flat spot: a new tyre, a loaded game or a repair changes
      // it behind the solver's back (#461).
      const float spot = comp(tyre, "flat_spot");
      if (tyre != rec.flat_tyre[i] || spot != rec.flat_seen[i]) {
        rec.flat_tyre[i] = tyre;
        rec.flat_seen[i] = spot;
        ++rec.flat_serial[i];
      }
      out.flat_spot = spot;
      out.flat_spot_angle = comp(tyre, "flat_spot_angle");
      out.flat_serial = rec.flat_serial[i];
      if (auto *part = record(tyre)) {
        out.tread_wear = std::clamp(part->state.wear, 0.f, 1.f);
        // Flat, or sound again once repaired or replaced.
        if (part->max_wear > 1e6 && part->state.tear <= kFlatTear)
          out.puncture = rec.puncture[i] ? rec.puncture[i] : 1;
        else
          rec.puncture[i] = 0;
      }
    }
    if (rec.dynamics.wheels[i].metal_contact) {
      // The missing rim's script no longer refreshes its tyre parameters.
      // Do not copy them into a contact on the remaining disc/caliper.
      out.tyre = {};
      out.tyre_heat = {};
      out.rolling_resistance = .04;
    }
  }
  // The chassis brake balance as a front share (brake_balance.hpp). The
  // patched Brake applies the balance itself, on real front/rear hardware.
  if (physical_brakes) return refresh;
  std::array<double, 4> brakes{};
  for (size_t i = 0; i < brakes.size(); ++i) brakes[i] = drive.wheels[i].brake;
  const auto balance = chassis->fields.find("brake_balance");
  distribute_brakes(brakes, 2,
                    balance == chassis->fields.end() ? .5 : comp(chassis, "brake_balance"));
  for (size_t i = 0; i < brakes.size(); ++i) drive.wheels[i].brake = brakes[i];
  return refresh;
}

// A car's sounds in the world (#390): placed at its body with its velocity,
// for the listener pan, Doppler and environment reverb. `attenuate` false
// keeps a gain the caller already scales by distance.
HostSfxPlace car_place(const physics::Vec3 &position, const physics::Vec3 &velocity,
                       float reference, float maximum, bool attenuate = true) {
  HostSfxPlace place;
  place.position[0] = float(position.x); place.position[1] = float(position.y); place.position[2] = float(position.z);
  place.velocity[0] = float(velocity.x); place.velocity[1] = float(velocity.y); place.velocity[2] = float(velocity.z);
  place.reference = reference;
  place.maximum = maximum;
  // SLRR_rev vehicle-audio.ts panners: inverse model, rolloff .25.
  place.rolloff = .25f;
  place.attenuate = attenuate;
  return place;
}
// Engine, exhaust and nitro: the player's car is inside the reference
// distance in the cockpit and chase views, so it stays centred at full gain.
HostSfxPlace engine_place(const Record &rec) {
  return car_place(rec.dynamics.body.position, rec.dynamics.body.velocity, 6.f, 400.f);
}

void update_engine_audio(Record &rec, bool active) {
  // The Options ENGINE volume scales every sound below (#526).
  const float engine_volume = host_sfx_engine_volume();
  // MWM 452103: one trigger per press, not an injection loop. Holding an
  // empty kit through a refill is not a new press.
  const bool nitro_down = active && rec.nitro_requested &&
      comp(rec.state.object, "consumption_nitro") > 0;
  if (nitro_down && !rec.nitro_sound_down && rec.nitro_remaining > 0 && index) {
    auto path = index->payload_prop(rec.nitro_sfx, "sourcefile");
    if (!path.empty()) {
      std::replace(path.begin(), path.end(), '\\', '/');
      host_sfx_stop(rec.nitro_voice);
      rec.nitro_voice = host_sfx_play_at(
          (std::filesystem::path(index->game_root()) / path).string(), engine_place(rec), rec.nitro_pitch,
          engine_volume);
    }
  }
  rec.nitro_sound_down = nitro_down;
  const float rpm = static_cast<float>(rec.dynamics.engine_omega * 9.54929658551372);
  // The starter motor (#504): the chassis' SFX_ignition (stock sound:0x0A,
  // engine/ignition.wav) loops while the starter turns the engine, its
  // pitch following the crank speed about sfx_starter_rpm (stock 200).
  if (rec.dynamics.starter_turning && index) {
    const float base = std::max(50.f, comp(rec.state.object, "sfx_starter_rpm"));
    const float pitch = std::clamp(.8f + .2f * rpm / base, .8f, 1.4f);
    if (!rec.starter_voice) {
      const int id = field_int(rec.state.object, "SFX_ignition");
      auto path = id ? index->payload_prop(static_cast<uint32_t>(id), "sourcefile") : std::string{};
      if (path.empty())
        path = index->payload_prop(static_cast<uint32_t>(rec.starter_sfx), "sourcefile");      if (!path.empty()) {
        std::replace(path.begin(), path.end(), '\\', '/');
        rec.starter_voice = host_sfx_play_at(
            (std::filesystem::path(index->game_root()) / path).string(), engine_place(rec), pitch,
            engine_volume, true);
      }
    } else {
      host_sfx_update_loop(rec.starter_voice, pitch, engine_volume);
      host_sfx_set_place(rec.starter_voice, engine_place(rec));
    }
  } else if (rec.starter_voice) {
    host_sfx_stop(rec.starter_voice);
    rec.starter_voice = 0;
  }
  // The gearbox (#526): a grind for each shift the box refused (sound.rpk's
  // gear_grind), and straight-cut gears whine while a gear is in: the
  // gear_whine_acc loop under power, gear_whine_dec on the overrun, mixed by
  // the throttle and pitched on the input shaft's speed (their mesh tones,
  // about 1.3 kHz, at 4400 rpm).
  const auto &dyn = rec.dynamics;
  if (dyn.shift_grinds != rec.grinds_heard && active) {
    const auto path = sound_rpk_wav(kSoundGrind);
    if (!path.empty()) host_sfx_play_at(path, engine_place(rec), 1.f, .8f * engine_volume);
  }
  rec.grinds_heard = dyn.shift_grinds;
  // The ignition cut's bang is a backfire (update_backfires, #528).
  double input_rpm = 0;
  if (rec.straight_cut && active && dyn.gear != 0) {
    double spin = 0, weights = 0;
    for (size_t i = 0; i < 4; ++i)
      if (dyn.wheels[i].enabled && dyn.drive.wheels[i].weight > 0) {
        spin += dyn.drive.wheels[i].weight * dyn.state[i].spin;
        weights += dyn.drive.wheels[i].weight;
      }
    if (weights > 0)
      input_rpm = std::abs(spin / weights * dyn.drive.ratios[dyn.gear]) * 9.54929658551372;
  }
  const float pitch = std::clamp(static_cast<float>(input_rpm / 4400), .2f, 3.f);
  const float load = static_cast<float>(std::clamp(dyn.drive.throttle, 0.0, 1.0));
  const float speed_gain =
      std::clamp(static_cast<float>(input_rpm / 1500), 0.f, 1.f) * engine_volume;
  const auto whine = [&](int &voice, uint32_t sound, float volume) {
    if (input_rpm > 150) {
      if (!voice) {
        const auto path = sound_rpk_wav(sound);
        if (!path.empty()) voice = host_sfx_play_at(path, engine_place(rec), pitch, volume, true);
      } else {
        host_sfx_update_loop(voice, pitch, volume);
        host_sfx_set_place(voice, engine_place(rec));
      }
    } else if (voice) {
      host_sfx_stop(voice);
      voice = 0;
    }
  };
  whine(rec.whine_voice, kSoundWhineAcc, .45f * load * speed_gain);
  whine(rec.whine_dec_voice, kSoundWhineDec, .3f * (1 - load) * speed_gain);
  // Switched off (#504), the engine is heard spinning down, quieter without
  // combustion, instead of the loops stopping at once.
  const bool spinning = !active && !rec.dynamics.starter_turning && rec.dynamics.drive.torque &&
                        rpm > 100;
  const float fading =
      active ? 1.f
             : .5f * std::clamp(rpm / static_cast<float>(std::max(400.0, rec.dynamics.drive.idle)),
                                0.f, 1.f);
  // The load the items' windows follow (#532): the throttle, smoothed over
  // 0.1 s, nothing while the engine is off.
  const float target_load =
      active ? static_cast<float>(std::clamp(rec.dynamics.drive.throttle, 0.0, 1.0)) : 0.f;
  rec.sound_load += (target_load - rec.sound_load) * (1.f - std::exp(-1.f / 60.f / .1f));
  // A prepped engine (#532): the backfire criterion (turbo, supercharger or
  // a high output per litre).
  const bool prepped = rec.backfire_tune >= 2.f;
  // Tables 0-2 (#532): the engine under load, off load and the exhaust. As
  // in the original game, table 0 holds the "on" loops and table 1 the
  // idle, deceleration and blow-off ones (Mark's FMOD tables): with table 1
  // filled, table 0 fades in with the throttle and table 1 out. The stock
  // blocks leave table 1 empty, and their table 0 plays at any load.
  const auto filled = [&](size_t i) {
    const auto it = sfx_items.find(rec.sfx[i]);
    return it != sfx_items.end() && !it->second.empty();
  };
  const float on_load = std::clamp((rec.sound_load - .05f) / .2f, 0.f, 1.f);
  // SLRR_AERO_LOG=1 (#549): speed, drag, lift and pitch moment, 4 Hz.
  {
    static const bool aero_log = std::getenv("SLRR_AERO_LOG") != nullptr;
    static int aero_frame = 0;
    if (aero_log && rec.dynamics.aero.body && ++aero_frame % 15 == 0) {
      const auto &body = rec.dynamics.body;
      const auto load = physics::aero_load(rec.dynamics.aero, body, 1.0 / 120);
      const physics::Vec3 v = body.velocity;
      const double speed = v.length();
      const physics::Vec3 up = body.orientation.rotate({0, 1, 0});
      const physics::Vec3 right = body.orientation.rotate({1, 0, 0});
      double under = 0;  // the underbody panels' height over the ground
      for (const auto &panel : rec.dynamics.aero.panels)
        if (panel.normal.y < -.5 && rec.dynamics.aero.ground)
          under = (body.position + body.orientation.rotate(panel.position - body.center) -
                   rec.dynamics.aero.ground_point)
                      .dot(rec.dynamics.aero.ground_normal);
      std::fprintf(stderr,
                   "[aero] %.0f km/h drag %.0f N lift %.0f N pitch %.0f Nm panels %zu underbody %.3f m\n",
                   speed * 3.6, speed > .1 ? -load.force.dot(v / speed) : 0.0, load.force.dot(up),
                   load.torque.dot(right), rec.dynamics.aero.panels.size(), under);
    }
  }
  // SLRR_COOLANT_LOG=1 (#553): coolant, radiator, speed and rpm, once a second.
  static const bool coolant_log = std::getenv("SLRR_COOLANT_LOG") != nullptr;
  static int coolant_frame = 0;
  if (coolant_log && rec.dynamics.drive.cooling_model && ++coolant_frame % 60 == 0)
    std::fprintf(stderr, "[coolant] %.1f C radiator %.2f kW/K capacity %.0f kJ/K %.0f rpm throttle %.2f%s\n",
                 rec.dynamics.coolant(), rec.dynamics.drive.radiator_cooling,
                 rec.dynamics.drive.heat_capacity, rpm, rec.dynamics.drive.throttle,
                 rec.dynamics.overheated() ? " OVERHEATED" : "");
  // Turbo sounds follow the live boost (#547): the whistle its share of the
  // peak boost; the blow-off, on a lift, the share it dumps, fading in 0.5 s.
  const bool turbo = rec.dynamics.drive.boost_target && rec.boost_peak > .05f;
  if (turbo) {
    const float share = active ? std::clamp(static_cast<float>(rec.dynamics.boost()) / rec.boost_peak,
                                            0.f, 1.f) : 0.f;
    rec.blowoff_level *= std::exp(-1.f / 60.f / .5f);
    if (share < rec.boost_share - .02f && rec.dynamics.drive.throttle < .3)
      rec.blowoff_level = std::max(rec.blowoff_level, std::min(1.f, rec.boost_share * 1.2f));
    rec.boost_share = share;
    // SLRR_BOOST_LOG=1 (#547): rpm, throttle, live and static boost, 4 Hz.
    static const bool boost_log = std::getenv("SLRR_BOOST_LOG") != nullptr;
    static int boost_frame = 0;
    if (boost_log && active && ++boost_frame % 15 == 0)
      std::fprintf(stderr, "[boost] rpm %.0f throttle %.2f boost %.2f bar (full %.2f)\n", rpm,
                   rec.dynamics.drive.throttle, rec.dynamics.boost(), rec.dynamics.boost_full());
  }
  const bool split = filled(1);
  for (size_t i : {0u, 1u, 2u}) {
    const auto table = sfx_items.find(rec.sfx[i]);
    if (table == sfx_items.end()) continue;
    auto &items = table->second;
    const auto fx = sfx_effects.find(rec.sfx[i]);
    for (size_t j = 0; j < items.size(); ++j) {
      auto &item = items[j];
      float gain = 0;
      const bool variant_ok = item.variant == 0 || (item.variant == 2) == prepped;
      if (variant_ok && (active || spinning) && rpm >= item.pmin && rpm <= item.pmax) {
        const float t = (rpm - item.pmin) / (item.pmax - item.pmin);
        gain = std::lerp(item.vmin, item.vmax, t);
        // Cross-fade with the neighbouring items of the same layer (load
        // window and variant), in the table's order, when they form a
        // series of rising pitch references (#538): a turbo whistle or a
        // blow-off listed after the engine loops is a layer of its own, and
        // used to fade the last loop out under it.
        const SfxItem *previous = nullptr, *next = nullptr;
        for (size_t k = j; k-- > 0;)
          if (items[k].same_layer(item)) {
            if (items[k].pitch < item.pitch) previous = &items[k];
            break;
          }
        for (size_t k = j + 1; k < items.size(); ++k)
          if (items[k].same_layer(item)) {
            if (items[k].pitch > item.pitch) next = &items[k];
            break;
          }
        if (previous && previous->pmax > item.pmin)
          gain *= std::clamp((rpm - item.pmin) / (previous->pmax - item.pmin), 0.f, 1.f);
        if (next && next->pmin < item.pmax)
          gain *= std::clamp((item.pmax - rpm) / (item.pmax - next->pmin), 0.f, 1.f);
        // The load window, faded over 0.1 at its edges.
        if (item.load_min > 0.f)
          gain *= std::clamp((rec.sound_load - item.load_min) / .1f + 1.f, 0.f, 1.f);
        if (item.load_max < 1.f)
          gain *= std::clamp((item.load_max - rec.sound_load) / .1f + 1.f, 0.f, 1.f);
        if (i == 2)
          gain *= std::lerp(std::clamp(rec.exhaust_min, 0.f, 1.f), 1.f,
                            active ? static_cast<float>(rec.dynamics.drive.throttle) : 0.f);
        // A layer (#538, a whistle or a blow-off listed after the loops)
        // on a turbo engine follows the live boost (#547).
        if (turbo && i < 2) {
          bool layer = false;
          for (size_t k = 0; k < j; ++k)
            if (items[k].same_layer(item) && items[k].pitch >= item.pitch) layer = true;
          if (layer) gain *= i == 0 ? rec.boost_share : rec.blowoff_level;
        }
        if (split && i == 0) gain *= on_load;
        if (split && i == 1) gain *= active ? 1.f - on_load : 1.f;
        gain *= fading * engine_volume;
      }
      if (gain > .001f) {
        const float pitch = std::clamp(rpm / item.pitch, .58f, 3.f);
        if (!item.voice) {
          item.voice = host_sfx_play_at(item.path, engine_place(rec), pitch, gain, true);
        } else {
          host_sfx_update_loop(item.voice, pitch, gain);
          host_sfx_set_place(item.voice, engine_place(rec));
        }
        if (item.voice && fx != sfx_effects.end()) host_sfx_set_effects(item.voice, fx->second);
      } else if (item.voice) {
        host_sfx_stop(item.voice);
        item.voice = 0;
      }
    }
  }
}

// Exhaust backfires (#528). Unburnt fuel reaching the hot exhaust burns
// there with a bang: on each ignition-cut shift, when the throttle is
// snapped shut at high rpm, now and then on the overrun while the exhaust is
// hot, and on the rev limiter. Every engine can pop; a tuned one (turbo,
// high specific output, nitrous: backfire_tune) pops far more. Each pop
// plays one of sound.rpk's backfires, throws a flame from the exhaust
// outlets and flashes their light (part_car_lights).
uint16_t flame_cloud() {
  // The patch's particles.rpk backfire cloud (#528): its cfg gives the
  // embers, its texture the jets' flame atlas.
  return index ? surface_backfire_cloud(*index) : uint16_t(0xffff);
}

struct FlameEmitter {
  physics::Vec3 position, direction;
  // The part and the child's pose, to follow the outlet while a jet burns.
  Object *part = nullptr;
  PartMatrix pose{};
};
// An outlet's position and flame direction now, in script world space: the
// child's z axis, pointing away from the car centre and never above 0.05
// upward (the stock NOS flame children are tilted about 15 deg, which threw
// the backfire up; the hot gas rises by itself).
bool outlet_pose(Object *part, const PartMatrix &l, const physics::Vec3 &centre,
                 physics::Vec3 &p, physics::Vec3 &d) {
  float m[16];
  if (!part || !scene_instances_render_matrix(part, m)) return false;
  double pw[3], dw[3];
  for (int i = 0; i < 3; ++i) {
    pw[i] = m[i] * l[12] + m[4 + i] * l[13] + m[8 + i] * l[14] + m[12 + i];
    dw[i] = m[i] * l[8] + m[4 + i] * l[9] + m[8 + i] * l[10];
  }
  p = {pw[0], pw[1], pw[2]};
  d = {dw[0], dw[1], dw[2]};
  if (!p.finite() || !d.finite() || d.length() < 1e-6) return false;
  d = d.normalized();
  if ((p - centre).dot(d) < 0) d = d * -1.0;
  d.y = std::min(d.y, .05);
  d = d.normalized();
  return true;
}
// The exhaust outlets: the cfg render children of the car's parts with
// `mask` (512 engine backfires, 1024 ignition cut), else those with the NOS
// flame (256), in script world space from the parts' drawn matrices. The
// flame leaves along the child's z axis, pointing away from the car.
std::vector<FlameEmitter> flame_emitters(Record &rec, uint32_t mask) {
  std::vector<FlameEmitter> own, nitro;
  const auto centre = rec.dynamics.body.position;
  for (const auto &item : part_installed_tree(rec.state.object)) {
    const auto *part = record(item.object);
    if (!part) continue;
    for (const auto &r : part->config->renders) {
      if (!(r.flags & (mask | 256u))) continue;
      FlameEmitter e;
      e.part = item.object;
      e.pose = part_pose_matrix(r.pose);
      if (!outlet_pose(e.part, e.pose, centre, e.position, e.direction)) continue;
      ((r.flags & mask) ? own : nitro).push_back(e);
    }
  }
  return own.empty() ? nitro : own;
}

std::mt19937 &backfire_random() {
  static std::mt19937 rng(0x528u);
  return rng;
}
float backfire_unit() {
  return std::uniform_real_distribution<float>(0.f, 1.f)(backfire_random());
}

// One bang of `strength` (about 0.3 a crackle, 1 a hard lift-off, 1.25 an
// ignition cut) at the outlets of `mask`.
// The bang's sound (#532): the ignition cut always plays one sound, the
// first of the car's SfxTable 4, else sound.rpk's backfire_4; the other
// pops pick at random among SfxTable 3's sounds, else among the six other
// backfires of sound.rpk. Java overrides both by filling those tables.
constexpr uint32_t kSoundCutBackfire = 0x33;
std::string backfire_sound(Record &rec, bool cut) {
  if (const auto table = sfx_items.find(rec.sfx[cut ? 4 : 3]);
      table != sfx_items.end() && !table->second.empty()) {
    const auto &items = table->second;
    return items[cut ? 0 : backfire_random()() % items.size()].path;
  }
  if (cut) return sound_rpk_wav(kSoundCutBackfire);
  uint32_t pick = backfire_random()() % (kSoundBackfires - 1);
  if (kSoundBackfire + pick >= kSoundCutBackfire) ++pick;
  return sound_rpk_wav(kSoundBackfire + pick);
}

void backfire_pop(Record &rec, float strength, uint32_t mask) {
  const auto &dyn = rec.dynamics;
  const bool cut = mask == 1024u;
  const auto path = backfire_sound(rec, cut);
  if (!path.empty()) {
    const float volume = std::clamp(.35f + .55f * strength, 0.f, 1.f) * host_sfx_engine_volume();
    // The cut's bang keeps one pitch; the pops vary a little.
    const float jitter = cut ? 0.f : .12f * (backfire_unit() - .5f);
    const float pitch = std::clamp(1.18f - .2f * strength + jitter, .8f, 1.3f);
    host_sfx_play_at(path, car_place(dyn.body.position, dyn.body.velocity, 15.f, 600.f), pitch,
                     volume);
  }
  const auto outlets = flame_emitters(rec, mask);
  const uint16_t cloud = flame_cloud();
  if (outlets.empty() || cloud == 0xffff) return;
  if (!rec.flames.ready()) rec.flames.init(cloud);
  physics::Vec3 centre{};
  for (const auto &outlet : outlets) {
    centre = centre + outlet.position;
    // A jet of fire out of the pipe, of random length: most are tongues of
    // 0.25 to 0.9 m times the strength, a quarter short round puffs. Half
    // the time a second, shorter tongue follows 30-80 ms later. Elias found
    // the first ones too thin and too long.
    const int jets = backfire_unit() < .5f ? 2 : 1;
    for (int j = 0; j < jets; ++j) {
      Record::FlameJet jet;
      jet.part = outlet.part;
      jet.pose = outlet.pose;
      jet.strength = strength;
      jet.seed = backfire_unit();
      const bool puff = backfire_unit() < .25f;
      const float reach = puff ? .16f + .14f * backfire_unit()
                               : (.25f + .65f * backfire_unit()) * std::min(strength, 1.2f);
      jet.length = j ? reach * (.45f + .3f * backfire_unit()) : reach;
      jet.width = puff ? .16f + .07f * backfire_unit() : .1f + .08f * std::min(strength, 1.2f);
      jet.life = .07f + .09f * backfire_unit();
      jet.age = j ? -(.03f + .05f * backfire_unit()) : 0.f;
      rec.flame_jets.push_back(jet);
      ++g_flame_jet_bound;
    }
    // Embers: a few burning bits thrown out of the pipe.
    const int count = static_cast<int>(2 + 6 * strength);
    for (int n = 0; n < count; ++n) {
      const double speed = 6 + 10 * strength * backfire_unit();
      const physics::Vec3 v = dyn.body.velocity + outlet.direction * speed;
      const physics::Vec3 at = outlet.position + outlet.direction * (.06 * backfire_unit());
      ParticleSpawn spawn;
      spawn.position = {float(at.x), float(at.y), float(at.z)};
      spawn.velocity = {float(v.x), float(v.y), float(v.z)};
      spawn.ground_normal = {0, 0, 0};  // flames do not settle on the road
      rec.flames.emit(spawn);
    }
  }
  centre = centre * (1.0 / outlets.size());
  if (!(rec.flame_light > 0 && rec.flame_light_duration > 0)) light_list_dirty = true;
  rec.flame_light_duration = rec.flame_light = .05f + .07f * strength;
  rec.flame_light_strength = std::max(rec.flame_light_strength * (rec.flame_light > 0), strength);
  rec.flame_light_position = {float(centre.x), float(centre.y), float(centre.z)};
}

void update_backfires(Record &rec, bool active, double dt) {
  auto &dyn = rec.dynamics;
  const double rpm = dyn.engine_omega * 9.54929658551372;
  const double limit = std::max(1000.0, dyn.drive.limit);
  const float throttle = static_cast<float>(std::clamp(dyn.drive.throttle, 0.0, 1.0));
  // A cold engine runs rich (#553): up to 2.5 times the pops until 70 C.
  const double coolant = dyn.coolant();
  const float tune = rec.backfire_tune *
                     (1.f + 1.5f * static_cast<float>(coolant > -100 ? std::clamp((70 - coolant) / 50, 0.0, 1.0) : 0.0));
  // The exhaust heats under load in a second and cools in a few.
  const float load =
      active ? throttle * static_cast<float>(std::clamp(rpm / limit, 0.0, 1.0)) : 0.f;
  rec.exhaust_heat += (load - rec.exhaust_heat) *
                      static_cast<float>(-std::expm1(-dt / (load > rec.exhaust_heat ? .8 : 2.5)));
  // Every ignition-cut shift bangs.
  if (dyn.ignition_cuts != rec.backfires_heard && active) backfire_pop(rec, 1.25f, 1024u);
  rec.backfires_heard = dyn.ignition_cuts;
  if (active && dyn.engine_running) {
    // The time since the throttle was past half: the controls smooth a
    // released key over a second or more (#532).
    rec.backfire_open_age = throttle > .5f ? 0.f : rec.backfire_open_age + static_cast<float>(dt);
    const bool high = rpm > .55 * limit;
    // Snapped shut at high rpm: 7 % of the lifts on a stock engine, about
    // a third on a tuned one, sometimes a short volley.
    if (throttle < .15f && rec.backfire_open_age < 1.5f && high && !rec.lift_seen) {
      rec.lift_seen = true;
      if (backfire_unit() < std::clamp(.07f * tune, 0.f, .65f)) {
        backfire_pop(rec, .7f + .3f * backfire_unit(), 512u);
        const int extra = backfire_unit() < .1f * tune ? 1 + static_cast<int>(backfire_unit() * 2) : 0;
        for (int i = 0; i < extra; ++i)
          rec.pending_pops.push_back({.06f + .2f * backfire_unit(), .35f + .4f * backfire_unit()});
      }
    }
    if (throttle > .3f) rec.lift_seen = false;
    // Crackle on the overrun while the exhaust is hot, and on the limiter.
    double hazard = 0;
    if (throttle < .05f && rpm > .45 * limit && rec.exhaust_heat > .25f)
      hazard += .15 * tune * rec.exhaust_heat;
    if (throttle > .5f && dyn.engine_limit_fraction() < .95) hazard += .4 * tune;
    if (backfire_unit() < hazard * dt) backfire_pop(rec, .3f + .4f * backfire_unit(), 512u);
  } else {
    rec.lift_seen = false;
  }
  for (size_t i = 0; i < rec.pending_pops.size();) {
    auto &[delay, strength] = rec.pending_pops[i];
    delay -= static_cast<float>(dt);
    if (delay <= 0) {
      if (active) backfire_pop(rec, strength, 512u);
      rec.pending_pops.erase(rec.pending_pops.begin() + static_cast<std::ptrdiff_t>(i));
    } else {
      ++i;
    }
  }
  for (auto &jet : rec.flame_jets) jet.age += static_cast<float>(dt);
  const size_t out = std::erase_if(rec.flame_jets, [](const Record::FlameJet &jet) { return jet.age >= jet.life; });
  g_flame_jet_bound -= std::min(out, g_flame_jet_bound);
  rec.flame_light = std::max(0.f, rec.flame_light - static_cast<float>(dt));
  if (rec.flame_light <= 0) rec.flame_light_strength = 0;
}

// Tyre slide and collision sounds, after SLRR_rev 4ca11c2 vehicle-audio.ts.
// The stock clips are sound.rpk `surface/slide` (SLIP3.WAV), `surface`'s
// sharp-skid chirp skid_ok.wav and `collision` (Collision.wav), layered
// with two objects.rpk metal hits for harder impacts. The Web Audio panner's
// inverse distance model (ref, max, rolloff .25) is the host's placed-voice
// model (#390); distance_gain only gates work for far cars.
struct StockSound {
  std::string path;
  float volume = 1;
};
// A sound resource by its full id: its file and RSD volume.
const StockSound &sound_resource(uint32_t id) {
  static std::unordered_map<uint32_t, StockSound> cache;
  auto [it, fresh] = cache.try_emplace(id);
  if (fresh && index) {
    auto path = index->payload_prop(id, "sourcefile");
    if (!path.empty()) {
      std::replace(path.begin(), path.end(), '\\', '/');
      it->second.path = (std::filesystem::path(index->game_root()) / path).string();
    }
    const auto volume = index->payload_prop(id, "volume");
    if (!volume.empty()) it->second.volume = std::clamp(std::strtof(volume.c_str(), nullptr), 0.f, 1.f);
  }
  return it->second;
}
const StockSound &stock_sound(uint32_t local) {
  static const StockSound none;
  return index ? sound_resource(RpkIndex::make_full_id(index->open_lib("sound.rpk"), local)) : none;
}
std::string game_sound(const char *relative) {
  return index ? (std::filesystem::path(index->game_root()) / relative).string() : std::string{};
}
// `collision/chassis` (0x13) has an empty payload; its parent `collision`
// (0x0b) carries the Collision.wav entry.
constexpr uint32_t kSoundCollision = 0x0b, kSoundSurfaceSlide = 0x06;
// Gain of a source `distance` metres from the camera; 0 beyond `maximum`.
float distance_gain(const physics::Vec3 &position, float reference, float maximum) {
  float eye[3]{}, at[3]{}, up[3] = {0.f, 1.f, 0.f};
  if (!gameref_world_camera(eye, at, nullptr, nullptr, nullptr, up)) return 1.f;
  const float dx = float(position.x) - eye[0], dy = float(position.y) - eye[1],
              dz = float(position.z) - eye[2];
  const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
  if (!std::isfinite(distance)) return 0.f;
  if (distance > maximum) return 0.f;
  return reference / (reference + .25f * std::max(0.f, distance - reference));
}
// SLRR_rev audio-settings.ts skidLoudness: quieter squeal at speed.
float skid_loudness(double speed) {
  return 1.f - .55f * static_cast<float>(std::clamp((std::abs(speed) - 8) / 22, 0.0, 1.0));
}

void update_slide_audio(Record &rec, bool active) {
  const auto &body = rec.dynamics.body;
  const double speed = body.velocity.length();
  double slip = 0, sideways = 0;
  GroundSurface ground;  // under the most slipping wheel (#452)
  for (size_t i = 0; i < rec.dynamics.state.size(); ++i) {
    const auto &s = rec.dynamics.state[i];
    // A hub on the road scrapes metal; it does not squeal.
    if (!s.contact || s.force <= 0 || rec.dynamics.wheels[i].metal_contact) continue;
    const double wheel_slip = std::hypot(s.slip_speed, s.lateral_speed);
    if (wheel_slip > slip) ground = s.surface;
    slip = std::max(slip, wheel_slip);
    sideways = std::max(sideways, std::abs(s.lateral_speed));
  }
  const float place = active ? distance_gain(body.position, 2.f, 55.f) : 0.f;
  const float level = skid_loudness(speed);
  // One loop for the car, from its most slipping wheel: four wheel loops per
  // car would take the mixer's loop budget from the engines.
  // The ground material's skid_SFX, at its scale against the default 0.6.
  const auto &slide = ground.slide_sound && !sound_resource(ground.slide_sound).path.empty()
                          ? sound_resource(ground.slide_sound)
                          : stock_sound(kSoundSurfaceSlide);
  const float gain = (place > 0 ? 1.f : 0.f) *
                     static_cast<float>(std::clamp((slip - 2) / 10, 0.0, 1.0)) * .3f * level *
                     slide.volume * std::clamp(ground.slide_volume / .6f, 0.f, 3.f);
  const HostSfxPlace where = car_place(body.position, body.velocity, 2.f, 55.f);
  // SLRR_rev keeps the clip's pitch; a host addition raises it slightly with
  // the slip so a long slide is not one flat tone.
  const float pitch = static_cast<float>(std::clamp(.92 + (slip - 2) / 60, .92, 1.15));
  if (gain > .001f && !slide.path.empty()) {
    // Another ground's loop restarts the voice with its clip.
    if (rec.slide_voice && rec.slide_path != slide.path) {
      host_sfx_stop(rec.slide_voice);
      rec.slide_voice = 0;
    }
    rec.slide_path = slide.path;
    if (!rec.slide_voice || !host_sfx_is_playing(rec.slide_voice))
      rec.slide_voice = host_sfx_play_at(slide.path, where, pitch, gain, true);
    else {
      host_sfx_update_loop(rec.slide_voice, pitch, gain);
      host_sfx_set_place(rec.slide_voice, where);
    }
  } else if (rec.slide_voice) {
    host_sfx_stop(rec.slide_voice);
    rec.slide_voice = 0;
  }
  // The sharp chirp of a car snapping sideways, once per slide.
  const bool sharp = place > 0 && speed > 14 && sideways > 3.4;
  if (sharp && !rec.sharp_skid)
    host_sfx_play_at(game_sound("sound/wav/surface/skid_ok.wav"), where, 1.f, .62f * level);
  rec.sharp_skid = sharp || (rec.sharp_skid && speed > 9 && sideways > 1.6);
}

// Feeds a wheel's emitter (#454) with the ground's skid_PS cloud, from the
// tyre's own state rather than a slip threshold:
// - How much: the friction power at the patch, |Fx slip| + |Fy lateral|
//   (the heat the tyre thermal model takes from sliding), the cfg's rate per
//   20 kW (30 kW of dust for loose ground). Rubber smoke
//   also needs a hot tread: a tenth of it cold, full from 200 deg C of
//   the tread surface (ramp from 80 deg C). Dust, gravel and grass (a ground with rolling
//   drag) rise from the power alone.
// - Where: round the tyre, from the patch up the side the tread runs to
//   (the back of a spinning wheel, the front of a locked one), across the
//   tread width. The particles leave with the tread's surface speed, turn
//   about the axle while young (Particle::swirl) and drift out of the arch
//   to the car's outside, carried at first by the car's own speed.
void emit_tyre_dust(Record &rec, size_t i, const SkidWheelSample &sample,
                    const GroundSurface &ground, double dt) {
  const uint16_t cloud = surface_particle_cloud(*index, ground.skid_particles);
  if (cloud == 0xffff) return;
  auto &emitter = rec.tyre_dust[i];
  if (rec.tyre_cloud[i] != cloud) {
    emitter = ParticleSystem{};
    emitter.init(cloud);
    rec.tyre_cloud[i] = cloud;
  }
  if (!sample.contact || !(sample.force > 0) || i >= rec.dynamics.state.size()) return;
  const auto &s = rec.dynamics.state[i];
  const auto &wheel = rec.dynamics.wheels[i];
  const auto &body = rec.dynamics.body;
  const auto &config = particle_clouds()[cloud];
  const double power = std::abs(s.tire_force.longitudinal * s.slip_speed) +
                       std::abs(s.tire_force.lateral * s.lateral_speed);
  const bool soft = ground.rolling > 0 || config.type == 1;
  double rate = 0;
  if (soft) {
    // Loose ground gives way to a light slide and is thrown up by a fast
    // wheel even when it grips.
    const double roll = std::clamp((std::abs(s.spin * wheel.radius) - 3) / 17, 0.0, 1.0);
    rate = power / 16000.0 + (config.type == 1 ? .15 : .4) * roll;
  } else {
    const double hot = std::clamp((s.tyre_temperature.surface - 80.0) / 120.0, 0.0, 1.0);
    rate = power / 20000.0 * (.1 + .9 * hot * hot * (3 - 2 * hot));
  }
  // Throws `config`'s particles from this wheel through `emitter` (#568:
  // also a companion cloud, sand's grains with its dust).
  const auto throw_cloud = [&](ParticleSystem &emitter, const ParticleCloudConfig &config,
                               double rate) {
    // Tyre smoke density (option 33, percent): the part above 100 % shrinks
    // for big long-lived clouds by their size squared times their lifetime
    // against asphalt.cfg's (sand.cfg's 3-6 m puffs would bury the car).
    const double density = std::clamp(host_enhanced_graphics().tyre_smoke_density, 0, 400) * .01;
    const double share = std::min(
        1.0, particle_cloud_coverage_reference() / std::max(particle_cloud_coverage(config), .01));
    rate *= config.type == 1 ? 1.0 : std::max(0.0, 1 + (density - 1) * share);
    emitter.set_freq(static_cast<float>(std::min(rate, 12.0)));
    const int count = emitter.due(dt);
    if (count <= 0) return;
    static std::mt19937 rng(0x454u);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    const physics::Vec3 axle = body.orientation.rotate({1, 0, 0});
    const physics::Vec3 forward = body.orientation.rotate({0, 0, -1});
    const physics::Vec3 down = s.normal * -1.0;
    // The tread leaves the patch backwards when it spins faster than the road
    // (and forwards when it is held back): the side the smoke wraps round.
    const double tread = s.spin * wheel.radius;  // tread speed at the hub's frame
    const physics::Vec3 run = forward * (sample.slip_speed >= 0 ? -1.0 : 1.0);
    // Outside of the car: the arch's open side.
    const double side = (s.center - body.position).dot(axle) >= 0 ? 1.0 : -1.0;
    const double half_width = wheel.half_width > 0 ? wheel.half_width : .1;
    const double radius = std::max(.15, wheel.radius);
    for (int n = 0; n < count; ++n) {
      // Mostly at the patch, some up the back of the tyre to the arch.
      const double angle = 1.7 * std::pow(unit(rng), 1.6);
      const double across = (unit(rng) * 2 - 1) * half_width;
      const physics::Vec3 at = s.center + down * (radius * std::cos(angle)) +
                               run * (radius * 1.05 * std::sin(angle)) + axle * across;
      // The tread surface's direction at that angle, and its speed (capped).
      const physics::Vec3 along = run * std::cos(angle) - down * std::sin(angle);
      const double surface = std::min(std::abs(sample.slip_speed), 18.0) * .3;
      const physics::Vec3 v = body.velocity * .6 + along * surface +
                              axle * (side * (.4 + unit(rng) * 1.4)) + s.normal * (.3 + unit(rng) * .5);
      ParticleSpawn spawn;
      spawn.position = {float(at.x), float(at.y), float(at.z)};
      spawn.velocity = {float(v.x), float(v.y), float(v.z)};
      spawn.ground = {float(s.patch.x), float(s.patch.y), float(s.patch.z)};
      spawn.ground_normal = {float(s.normal.x), float(s.normal.y), float(s.normal.z)};
      // Smoke and dust hang in the air; only debris keeps the cfg's gravity.
      spawn.buoyancy = config.type == 1 ? 1.f : .15f;
      if (soft && ground.dust_color) {
        // The ground's own colour: Dead_Island's orange sand, a brown lawn.
        spawn.tint = {float((ground.dust_color >> 16) & 255) / 255.f,
                      float((ground.dust_color >> 8) & 255) / 255.f,
                      float(ground.dust_color & 255) / 255.f};
        // A detailed sprite atlas (#568) keeps most of its own colours.
      spawn.tint_weight = config.atlas_cols ? .2f : config.type == 1 ? .5f : .8f;
        spawn.min_size = config.type == 1 ? 0.f : static_cast<float>(radius * 1.2);
      }
      if (!soft) {
        // Turning with the tyre, about the axle through the hub.
        spawn.swirl_center = {float(s.center.x), float(s.center.y), float(s.center.z)};
        spawn.swirl_axis = {float(axle.x), float(axle.y), float(axle.z)};
        spawn.swirl = static_cast<float>(std::clamp(-tread / radius * .12, -10.0, 10.0));
        // Born as big as the tyre that makes it: thick at the wheel, not a
        // spray of small balls.
        spawn.min_size = static_cast<float>(radius * 1.6);
      }
      emitter.emit(spawn);
    }
  };
  throw_cloud(emitter, particle_clouds()[cloud], rate);
  // The companion cloud (#568): the debris thrown with a dust.
  const uint16_t companion = particle_clouds()[cloud].companion_cloud;
  if (companion != 0xffff && i < rec.tyre_debris.size()) {
    auto &debris = rec.tyre_debris[i];
    if (rec.tyre_debris_cloud[i] != companion) {
      debris = ParticleSystem{};
      debris.init(companion);
      rec.tyre_debris_cloud[i] = companion;
    }
    throw_cloud(debris, particle_clouds()[companion], rate);
  }
}

// Sparks (#454): the stock spark.cfg (particles:0x106) from a hit, along the
// contact normal and the slide, as many as the hit is hard.
void emit_impact_sparks(Record &rec, const physics::VehicleDynamics::Impact &hit) {
  if (!index || hit.speed < 4) return;
  const uint16_t cloud = surface_spark_cloud(*index);
  if (cloud == 0xffff) return;
  if (!rec.sparks.ready()) rec.sparks.init(cloud);
  static std::mt19937 rng(0x5a4u);
  std::uniform_real_distribution<double> unit(-1.0, 1.0);
  const auto &body = rec.dynamics.body;
  const int count = static_cast<int>(std::clamp((hit.speed - 4) * 5, 0.0, 60.0));
  for (int n = 0; n < count; ++n) {
    const physics::Vec3 scatter{unit(rng), unit(rng), unit(rng)};
    const physics::Vec3 v = body.velocity * .7 + hit.normal * (1 + hit.speed * .25) +
                            scatter * (hit.speed * .3);
    ParticleSpawn spawn;
    spawn.position = {float(hit.point.x), float(hit.point.y), float(hit.point.z)};
    spawn.velocity = {float(v.x), float(v.y), float(v.z)};
    spawn.ground = spawn.position;
    spawn.ground[1] -= 2.f;  // land on the road below, not the hit point
    spawn.ground_normal = {0, 1, 0};
    rec.sparks.emit(spawn);
  }
}

// A wheel without its tyre grinding the road sprays sparks, more with speed;
// a wheel in water throws spray (water.cfg, particles:0x105).
void emit_wheel_sparks_and_spray(Record &rec, size_t i, double dt) {
  if (!index || i >= rec.dynamics.state.size()) return;
  const auto &s = rec.dynamics.state[i];
  const auto &wheel = rec.dynamics.wheels[i];
  const auto &body = rec.dynamics.body;
  static std::mt19937 rng(0x5b4u);
  std::uniform_real_distribution<double> unit(0.0, 1.0);
  const double speed = body.velocity.length();
  if (wheel.metal_contact && s.contact && speed > 2) {
    const uint16_t cloud = surface_spark_cloud(*index);
    if (cloud != 0xffff) {
      if (!rec.sparks.ready()) rec.sparks.init(cloud);
      rec.sparks.set_freq(static_cast<float>(std::clamp(speed / 15, 0.0, 2.0) * .3));
      const int count = rec.sparks.due(dt);
      for (int n = 0; n < count; ++n) {
        const physics::Vec3 v = body.velocity * .85 + s.normal * (1 + unit(rng) * 2.5);
        ParticleSpawn spawn;
        spawn.position = {float(s.patch.x), float(s.patch.y + .02), float(s.patch.z)};
        spawn.velocity = {float(v.x), float(v.y), float(v.z)};
        spawn.ground = {float(s.patch.x), float(s.patch.y), float(s.patch.z)};
        spawn.ground_normal = {float(s.normal.x), float(s.normal.y), float(s.normal.z)};
        rec.sparks.emit(spawn);
      }
    }
  }
  // The water goes with the map ground that set it.
  if (water_owner() && !gameref_get(const_cast<void *>(water_owner()))) water_clear();
  if (!water_present()) return;
  const double radius = std::max(.15, wheel.radius);
  const double depth = water_depth({s.center.x, s.center.y - radius, s.center.z});
  if (!(depth > 0) || speed < 1) return;
  const uint16_t cloud = surface_water_cloud(*index);
  if (cloud == 0xffff) return;
  if (!rec.splash.ready()) rec.splash.init(cloud);
  rec.splash.set_freq(static_cast<float>(std::clamp(speed / 8, 0.0, 3.0) *
                                         std::clamp(depth / radius, .3, 1.0)));
  const int count = rec.splash.due(dt);
  const double above = std::min(depth, 2 * radius);  // the water's surface over the tyre bottom
  for (int n = 0; n < count; ++n) {
    const physics::Vec3 at = s.center + physics::Vec3{0, above - radius, 0};
    const physics::Vec3 v = body.velocity * .4 + physics::Vec3{0, 1 + unit(rng) * 2, 0};
    ParticleSpawn spawn;
    spawn.position = {float(at.x), float(at.y), float(at.z)};
    spawn.velocity = {float(v.x), float(v.y), float(v.z)};
    spawn.ground = spawn.position;
    spawn.ground_normal = {0, 1, 0};
    spawn.buoyancy = .15f;
    spawn.min_size = static_cast<float>(radius);
    rec.splash.emit(spawn);
  }
}

// Skid marks from the wheel state this frame published (not per solver
// step, so the free-running 1000 Hz clock adds no work). Cars past `range`
// metres of the camera skip it.
void move_car_top_surface(const Record &car);
void refresh_car_top_surface(Record &car);
void update_skid_marks(Record &rec, double dt, float range = 120.f) {
  const auto &body = rec.dynamics.body;
  refresh_car_top_surface(rec);
  move_car_top_surface(rec);
  if (!(distance_gain(body.position, 1.f, range) > 0)) return;
  const physics::Vec3 forward = body.orientation.rotate({0, 0, -1});
  const double speed = body.velocity.length();
  const auto key = reinterpret_cast<uintptr_t>(rec.state.object);
  for (size_t i = 0; i < rec.dynamics.state.size(); ++i) {
    const auto &s = rec.dynamics.state[i];
    const auto &wheel = rec.dynamics.wheels[i];
    SkidWheelSample sample;
    sample.contact = s.contact && s.force > 0 && wheel.radius > 0 && !wheel.metal_contact;
    sample.force = s.force;
    sample.slip_speed = s.slip_speed;
    const double road = s.spin * wheel.radius - s.slip_speed;
    sample.slip_ratio = s.slip_speed / std::max(.5, std::abs(road));
    sample.lateral_speed = s.lateral_speed;
    sample.point = {s.patch.x, s.patch.y, s.patch.z};
    sample.normal = {s.normal.x, s.normal.y, s.normal.z};
    sample.forward = {forward.x, forward.y, forward.z};
    sample.mark_color = s.surface.mark_color;
    // The exe's combined slip and the load fraction of its mark alpha (the
    // nominal load: half the tyre's maximum, 4000 N when unset).
    sample.sigma = tyre_combined_slip(s.slip_speed, s.lateral_speed, road);
    const double max_load = rec.dynamics.drive.wheels[i].tyre.maximum_load;
    sample.load_fraction = std::min(1.0, s.force / (max_load > 0 ? max_load * .5 : 4000.0));
    if (index) sample.style = surface_skid_style(*index, s.surface.skid_mark);
    skid_marks_update(key, i, sample, dt, speed);
    if (i < rec.tyre_dust.size() && index) emit_tyre_dust(rec, i, sample, s.surface, dt);
    emit_wheel_sparks_and_spray(rec, i, dt);
  }
}

void play_impact_audio(Record &rec, const physics::VehicleDynamics::Impact &hit) {
  const auto now = std::chrono::steady_clock::now();
  if (now - rec.last_impact_sound < std::chrono::milliseconds(160)) return;
  const float place = distance_gain(hit.point, 3.f, 70.f);
  if (!(place > 0)) return;
  rec.last_impact_sound = now;
  const float speed = static_cast<float>(hit.speed);
  const float strength = std::clamp((speed - 2) / 18, 0.f, 1.f);
  const float pitch = std::clamp(.9f + speed / 90, .9f, 1.12f);
  const HostSfxPlace where = car_place(hit.point, rec.dynamics.body.velocity, 3.f, 70.f);
  const auto &chassis = stock_sound(kSoundCollision);
  if (!chassis.path.empty())
    host_sfx_play_at(chassis.path, where, pitch, (.32f + strength * .48f) * chassis.volume);
  if (speed > 7)
    host_sfx_play_at(game_sound("sound/wav/collision/MetalHit2.WAV"), where, pitch * .93f,
                     .15f + strength * .3f);
  if (speed > 14)
    host_sfx_play_at(game_sound("sound/wav/collision/Metal_plane_hit_04.WAV"), where, pitch * 1.05f,
                     strength * .25f);
}

// Native stock cars (traffic, fake racers) have no Java engine or SfxTables, so
// their loop is a host model: the three diesel samples shipped with the traffic
// pack, cross-faded by an RPM derived from speed through a stepped gearbox,
// attenuated by the distance to the world camera and panned by its side. Pitch
// follows the car's mass plus a fixed per-car offset, so a bus and a hatchback,
// or two identical cars, do not sound the same. A CFG `sfx_loop` is the car's
// radio. Only the nearest few cars hold voices because the host mixer has a
// small loop budget.
void update_traffic_engine_audio() {
  constexpr size_t kNearest = 4;
  constexpr float kRange = 80.f, kRefDistance = 5.f, kVolume = .5f, kRadioRange = 40.f;
  constexpr std::array<float, 3> kSampleRpm = {1000.f, 2200.f, 3300.f};
  constexpr std::array<const char *, 3> kSampleFile = {"1000rpm.wav", "2200rpm.wav", "3300rpm.wav"};
  constexpr std::array<float, 4> kGearTop = {8.f, 14.f, 22.f, 34.f}; // m/s
  static std::array<std::string, 3> paths;
  static bool resolved = false;
  static uint32_t epoch = 0;
  if (!resolved && index) {
    resolved = true;
    const auto dir = std::filesystem::path(index->game_root()) / "cars" / "traffic" / "sounds" /
                     "engines" / "diesel_5.0L";
    std::error_code ec;
    bool all = true;
    for (size_t i = 0; i < paths.size(); ++i) {
      const auto file = game_path(dir / kSampleFile[i]);
      all = all && std::filesystem::is_regular_file(file, ec);
      paths[i] = file.string();
    }
    if (!all) paths = {};
  }
  float eye[3]{}, at[3]{}, up[3] = {0.f, 1.f, 0.f}, right[3]{};
  bool listener = !paths[0].empty() && gameref_world_camera(eye, at, nullptr, nullptr, nullptr, up);
  if (listener) {
    // The renderer flips Z and uses a left-handed look-at, so script-space
    // right is forward x up (ped_view's up x forward only uses |side|).
    float f[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    const float fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    right[0] = f[1] * up[2] - f[2] * up[1];
    right[1] = f[2] * up[0] - f[0] * up[2];
    right[2] = f[0] * up[1] - f[1] * up[0];
    const float rl = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    listener = fl > 1e-4f && rl > 1e-4f;
    if (listener)
      for (float &c : right) c /= rl;
  }
  struct Candidate {
    float distance_squared;
    Record *rec;
  };
  std::array<Candidate, kNearest> chosen;
  size_t count = 0;
  // Traffic voices and radios belong to native cars (#652).
  const auto cars = car_records();
  if (listener)
    for (auto [key, rec_ptr] : *cars) {
      auto &rec = *rec_ptr;
      if (!rec.native_vehicle || !rec.engine_running || rec.state.parent) continue;
      const auto &p = rec.dynamics.body.position;
      const float dx = float(p.x) - eye[0], dy = float(p.y) - eye[1], dz = float(p.z) - eye[2];
      const float d2 = dx * dx + dy * dy + dz * dz;
      if (!std::isfinite(d2) || d2 > kRange * kRange) continue;
      if (count < kNearest) {
        chosen[count++] = {d2, &rec};
      } else {
        auto farthest = std::max_element(chosen.begin(), chosen.end(), [](const auto &a, const auto &b) {
          return a.distance_squared < b.distance_squared;
        });
        if (d2 < farthest->distance_squared) *farthest = {d2, &rec};
      }
    }
  ++epoch;
  for (size_t n = 0; n < count; ++n) {
    Record &rec = *chosen[n].rec;
    rec.traffic_audio_epoch = epoch;
    const auto &body = rec.dynamics.body;
    const auto forward = body.orientation.rotate({0, 0, -1});
    const float speed = std::abs(static_cast<float>(body.velocity.dot(forward)));
    size_t gear = 0;
    while (gear + 1 < kGearTop.size() && speed >= kGearTop[gear]) ++gear;
    const float low = gear ? kGearTop[gear - 1] : 0.f;
    const float fraction = std::clamp((speed - low) / (kGearTop[gear] - low), 0.f, 1.f);
    const float throttle = std::clamp(std::abs(static_cast<float>(rec.dynamics.drive.throttle)), 0.f, 1.f);
    const float target = std::clamp(
        std::lerp(gear ? 1900.f : 1000.f, 3100.f, fraction) + throttle * 200.f, 1000.f, 3300.f);
    rec.traffic_rpm = rec.traffic_rpm > 0 ? std::lerp(rec.traffic_rpm, target, .2f) : target;
    const float rpm = rec.traffic_rpm;
    const float distance = std::sqrt(chosen[n].distance_squared);
    const float level = scene_ambience_gain(kVolume * (.7f + .3f * throttle), kRefDistance, kRange,
                                            distance);
    // The traffic gain law stays; the host pans the car and adds Doppler.
    const HostSfxPlace where = car_place(body.position, body.velocity, kRefDistance, kRange, false);
    // Heavier cars run lower; the offset is stable per car, within about +-6 %.
    const float mass = rec.config->mass > 100.f ? rec.config->mass : 1300.f;
    const uint32_t hash = static_cast<uint32_t>(
        (reinterpret_cast<uintptr_t>(&rec) >> 4) * 2654435761u + rec.state.resource * 40503u);
    const float character = std::clamp(std::pow(1300.f / mass, .2f), .75f, 1.25f) *
                            (.94f + .12f * float((hash >> 8) & 255u) / 255.f);
    for (size_t i = 0; i < paths.size(); ++i) {
      float weight = 0;
      if (i == 0 && rpm <= kSampleRpm[0]) weight = 1;
      else if (i + 1 == paths.size() && rpm >= kSampleRpm[i]) weight = 1;
      else if (rpm >= kSampleRpm[i] && i + 1 < paths.size() && rpm < kSampleRpm[i + 1])
        weight = (kSampleRpm[i + 1] - rpm) / (kSampleRpm[i + 1] - kSampleRpm[i]);
      else if (i > 0 && rpm >= kSampleRpm[i - 1] && rpm < kSampleRpm[i])
        weight = (rpm - kSampleRpm[i - 1]) / (kSampleRpm[i] - kSampleRpm[i - 1]);
      const float gain = level * weight * host_sfx_engine_volume();
      auto &voice = rec.traffic_voice[i];
      if (gain > .002f) {
        const float pitch = rpm / kSampleRpm[i] * character;
        if (voice && host_sfx_is_playing(voice)) {
          host_sfx_update_loop(voice, pitch, gain);
          host_sfx_set_place(voice, where);
        } else {
          voice = host_sfx_play_at(paths[i], where, pitch, gain, true);
        }
      } else if (voice) {
        host_sfx_stop(voice);
        voice = 0;
      }
    }
    // The car's own radio, only close by.
    const uint32_t radio = rec.config->sfx_loop;
    const float radio_gain = radio && index
        ? scene_ambience_gain(.35f, 3.f, kRadioRange, distance) : 0.f;
    if (radio_gain > .005f && distance < kRadioRange) {
      if (!rec.radio_voice || !host_sfx_is_playing(rec.radio_voice)) {
        auto file = index->payload_prop(radio, "sourcefile");
        std::replace(file.begin(), file.end(), '\\', '/');
        rec.radio_voice = file.empty() ? 0 : host_sfx_play_at(
            (std::filesystem::path(index->game_root()) / file).string(), where, 1.f, radio_gain, true);
      } else {
        host_sfx_update_loop(rec.radio_voice, 1.f, radio_gain);
        host_sfx_set_place(rec.radio_voice, where);
      }
    } else if (rec.radio_voice) {
      host_sfx_stop(rec.radio_voice);
      rec.radio_voice = 0;
    }
  }
  // Cars that left the nearest set, went out of range or stopped.
  for (auto [key, rec_ptr] : *cars) {
    auto &rec = *rec_ptr;
    if (rec.traffic_audio_epoch == epoch) continue;
    for (auto &voice : rec.traffic_voice)
      if (voice) {
        host_sfx_stop(voice);
        voice = 0;
      }
    if (rec.radio_voice) {
      host_sfx_stop(rec.radio_voice);
      rec.radio_voice = 0;
    }
    rec.traffic_rpm = 0;
  }
}

// The corner probe points of collide_chassis in the chassis frame, before the
// crush cage moves them.
std::array<physics::Vec3, 4> chassis_probe_points(const physics::RigidBody& body, double radius) {
  std::array<physics::Vec3, 4> points;
  size_t i = 0;
  for (double x : {body.minimum.x + radius, body.maximum.x - radius})
    for (double z : {body.minimum.z + radius, body.maximum.z - radius})
      points[i++] = {x, std::lerp(body.minimum.y, body.maximum.y, .35), z};
  return points;
}
using WakeBox = std::array<float, 6>;  // lower and upper world corners
// `probe_shift` is the crush cage's displacement of each probe point, taken
// when the batch was prepared. Props to wake are queued for the host, with a
// reach that covers `ticks` host ticks of travel before it can promote them.
// Where a wall or another car stops the body (#574): the hit's point, but no
// higher than the centre of mass when the push is mostly horizontal. A car's
// crush load goes through its rails and bumper, about at that height; the
// probes stand above the lowest 30 % of the body (so kerbs do not stop it),
// and an instant stop applied there pitched the car onto its nose at 85 km/h
// into a wall and threw it up in a head-on.
physics::Vec3 crush_point(const physics::RigidBody &body, physics::Vec3 point, physics::Vec3 normal) {
  if (std::abs(normal.normalized().y) < .5 && point.y > body.position.y) point.y = body.position.y;
  return point;
}
physics::VehicleDynamics::Impact collide_chassis(physics::RigidBody& body,
                                                 const std::array<physics::Vec3, 4>& probe_shift,
                                                 physics::Vec3 before, unsigned ticks,
                                                 std::vector<WakeBox>& wake) {
  using physics::Vec3;
  const Vec3 delta = body.position - before;
  const float movement[] = {float(delta.x), float(delta.y), float(delta.z)};
  constexpr float radius = .18f;
  struct SweepContact {
    SceneSphereHit hit;
    Vec3 arm;
  };
  std::array<SweepContact, 4> contacts;
  size_t contact_count = 0;
  SceneSphereHit closest;
  Vec3 closest_arm;
  const auto probes = chassis_probe_points(body, radius);
  for (size_t probe = 0; probe < probes.size(); ++probe) {
    const Vec3 point = probes[probe] + probe_shift[probe];
    const Vec3 offset = body.orientation.rotate(point - body.center);
    const Vec3 position = before + offset;
    const float start[] = {float(position.x), float(position.y), float(position.z)};
    SceneSphereHit hit;
    if (scene_instances_sweep_sphere(start, movement, radius, hit, .65f)) {
      contacts[contact_count++] = {hit, offset};
      if (hit.fraction < closest.fraction) {
        closest = hit;
        closest_arm = offset;
      }
    }
  }
  // Evaluate primitive contacts independently: a triangle hit elsewhere must
  // not hide an earlier native box/sphere impact or a thin trunk between probes.
  PartMatrix frame = body.frame();
  const Vec3 bounds_center = (body.minimum + body.maximum) * .5;
  const Vec3 world_center = body.position +
                            body.orientation.rotate(bounds_center - body.center);
  frame[12] = static_cast<float>(world_center.x);
  frame[13] = static_cast<float>(world_center.y);
  frame[14] = static_cast<float>(world_center.z);
  const float half[3] = {float((body.maximum.x - body.minimum.x) * .5),
                         float((body.maximum.y - body.minimum.y) * .5),
                         float((body.maximum.z - body.minimum.z) * .5)};
  {
    // Props that are still plain scenery become loose bodies before the car
    // reaches them; the margin covers the next tick of travel.
    const float reach = std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]) +
                        3.f + static_cast<float>(delta.length()) * 2.f * std::max(1u, ticks);
    wake.push_back({float(world_center.x) - reach, float(world_center.y) - reach,
                    float(world_center.z) - reach, float(world_center.x) + reach,
                    float(world_center.y) + reach, float(world_center.z) + reach});
  }
  const int samples = static_cast<int>(
      std::clamp(std::ceil(delta.length() / .2), 1.0, 8.0));
  // The box above the lowest 30 % of the chassis, the band the corner probes
  // also start at, so kerbs, steps and road seams do not stop the car.
  const float wall_half[3] = {half[0], half[1] * .7f, half[2]};
  const float wall_lift = half[1] * .3f;
  const auto probe_at = [&](double fraction, SceneBodyContact& out) {
    PartMatrix probe = frame;
    for (int axis = 0; axis < 3; ++axis)
      probe[12 + axis] -= static_cast<float>(movement[axis] * (1.0 - fraction));
    // Shapes and walls both use the box above the kerb band; a lower obstacle
    // is support for the wheels, not a wall.
    PartMatrix raised = probe;
    for (int axis = 0; axis < 3; ++axis) raised[12 + axis] += probe[4 + axis] * wall_lift;
    SceneBodyContact shape, wall;
    const bool shape_hit = scene_instances_contact_box(raised.data(), wall_half, shape);
    const bool wall_hit = scene_instances_contact_walls(raised.data(), wall_half, wall);
    if (!shape_hit && !wall_hit) return false;
    out = shape_hit && (!wall_hit || shape.penetration >= wall.penetration) ? shape : wall;
    return true;
  };
  SceneBodyContact primitive;
  double primitive_fraction = 1.0;
  bool has_primitive = false;
  double clear_fraction = 0.0;
  for (int sample = 1; sample <= samples; ++sample) {
    const double fraction = static_cast<double>(sample) / samples;
    if (!probe_at(fraction, primitive)) {
      clear_fraction = fraction;
      continue;
    }
    primitive_fraction = fraction;
    has_primitive = true;
    break;
  }
  // Narrow the first overlap down between the last clear sample and the hit,
  // so the car is put back close to where it touched instead of up to one
  // sample spacing deep. A car that starts the tick already overlapping (pushed
  // out of one wall into another) keeps its first-sample response, so it is
  // not rewound to a standstill every tick.
  SceneBodyContact start;
  if (has_primitive && (clear_fraction > 0.0 || !probe_at(0.0, start))) {
    for (int step = 0; step < 5 && primitive_fraction - clear_fraction > 1e-3; ++step) {
      const double middle = (clear_fraction + primitive_fraction) * .5;
      SceneBodyContact earlier;
      if (probe_at(middle, earlier)) {
        primitive_fraction = middle;
        primitive = earlier;
      } else {
        clear_fraction = middle;
      }
    }
  }
  // An impact rewinds the body along this tick's movement to where it first
  // touched, so a fast car cannot pass through. A slow approach (a car held
  // against a wall by its tyres, or resting on it) is pushed straight out of
  // the overlap instead, keeping its movement along the surface, and only a
  // quarter-millimetre off it. Rewinding every tick stalled a car sliding
  // along a wall, and the old 2 mm gap took two ticks to drive back across,
  // so a car pushing against a wall shook at half the tick rate.
  constexpr double resting_speed = 1.0;  // m/s towards the surface
  const auto standoff = [](double speed) { return speed < resting_speed ? .00025 : .002; };
  if (has_primitive &&
      (closest.fraction >= 1.f || primitive_fraction < closest.fraction)) {
    const Vec3 normal{primitive.normal[0], primitive.normal[1], primitive.normal[2]};
    const Vec3 point{primitive.point[0], primitive.point[1], primitive.point[2]};
    const double speed = -body.point_velocity(point).dot(normal);
    SceneBodyContact end;
    if (speed < resting_speed && probe_at(1.0, end)) {
      const Vec3 out{end.normal[0], end.normal[1], end.normal[2]};
      body.position += out * (end.penetration + standoff(speed));
    } else {
      body.position = before + delta * primitive_fraction +
                      normal * (primitive.penetration + standoff(speed));
    }
    body.contact(crush_point(body, point, normal), normal, .12, .35);
    return {point, normal, speed};
  }
  if (closest.fraction >= 1.f) return {};
  const Vec3 normal{closest.normal[0], closest.normal[1], closest.normal[2]};
  Vec3 arm;
  size_t simultaneous = 0;
  for (size_t i = 0; i < contact_count; ++i) {
    const auto& [hit, offset] = contacts[i];
    const Vec3 hit_normal{hit.normal[0], hit.normal[1], hit.normal[2]};
    if (normal.dot(hit_normal) > .95 &&
        (hit.fraction - closest.fraction) * -delta.dot(normal) < .035) {
      arm += offset;
      ++simultaneous;
    }
  }
  arm = simultaneous ? arm / static_cast<double>(simultaneous) : closest_arm;
  const Vec3 touch = before + delta * closest.fraction;
  const double speed = -body.point_velocity(touch + arm - normal * radius).dot(normal);
  if (speed < resting_speed) {
    // The part of this tick's movement into the surface after the touch.
    const double depth = (1.0 - closest.fraction) * std::max(0.0, -delta.dot(normal));
    body.position = before + delta + normal * (depth + closest.penetration + standoff(speed));
  } else {
    body.position = touch + normal * standoff(speed);
  }
  const Vec3 point = body.position + arm - normal * radius;
  body.contact(crush_point(body, point, normal), normal, .12, .35);
  return {point, normal, speed};
}

void update_collision_bounds(ScxGeometry& mesh) {
  if (mesh.positions.empty()) return;
  for (int axis = 0; axis < 3; ++axis) {
    mesh.info.bbox_min[axis] = mesh.info.bbox_max[axis] = mesh.positions[axis];
    for (size_t i = axis + 3; i < mesh.positions.size(); i += 3) {
      mesh.info.bbox_min[axis] = std::min(mesh.info.bbox_min[axis], mesh.positions[i]);
      mesh.info.bbox_max[axis] = std::max(mesh.info.bbox_max[axis], mesh.positions[i]);
    }
  }
}

// SLRR_rev part-collision.ts. Bake the original CFG body poses into metres.
const ScxGeometry& part_collision_mesh(Record& rec) {
  if (!rec.collision) {
    rec.collision = std::make_unique<ScxGeometry>();
    auto& mesh = *rec.collision;
    mesh.position_scale = 1.f;
    for (const auto& body : rec.config->bodies) {
      if (!body.collision) continue;
      const auto frame = part_pose_matrix(body.pose);
      ScxGeometry source;
      PartMatrix primitive_frame{};
      primitive_frame[0] = primitive_frame[5] = primitive_frame[10] = primitive_frame[15] = 1.f;
      if (body.shape == PartBodyShape::Box)
        source = collision::make_box_mesh(
            primitive_frame, {body.box_half[0], body.box_half[1], body.box_half[2]});
      else if (body.shape == PartBodyShape::Sphere)
        source = collision::make_sphere_mesh(primitive_frame, body.sphere_radius, 12, 6);
      else if (body.shape == PartBodyShape::Mesh && !body.collision_mesh.empty())
        source = load_scx_geometry(
            (std::filesystem::path(index->game_root()) / body.collision_mesh).string());
      else
        continue;
      if (!source.info.ok || source.indices.empty()) continue;
      const auto first = static_cast<uint32_t>(mesh.positions.size() / 3);
      for (size_t i = 0; i + 2 < source.positions.size(); i += 3) {
        for (int axis = 0; axis < 3; ++axis)
          mesh.positions.push_back(frame[12 + axis] + source.position_scale *
              (frame[axis] * source.positions[i] +
               frame[4 + axis] * source.positions[i + 1] +
               frame[8 + axis] * source.positions[i + 2]));
      }
      for (uint32_t i : source.indices) mesh.indices.push_back(first + i);
    }
    update_collision_bounds(mesh);
  }
  return rec.deformed_collision ? *rec.deformed_collision : *rec.collision;
}

// Publishing a cage's shape moves every vertex of the part's collision mesh
// and render meshes (#654). The gather and the results touch host state; the
// vertex work between them only reads the cage and the source meshes, so the
// publishes of a frame run it on the worker pool, in chunks of vertices.
namespace {
struct DeformRender {
  GameRefState* node;
  std::shared_ptr<const ScxGeometry> mesh;
  PartMatrix local;
  std::shared_ptr<ScxGeometry> deformed;
  double maximum = 0;
};
struct DeformPublish {
  Object* part;
  Record* rec;
  size_t first_render, render_count;
};
struct DeformChunk {
  size_t publish;
  size_t render;  // SIZE_MAX: the collision mesh
  size_t begin, end;  // vertices
  double maximum = 0;
};
constexpr size_t kDeformChunk = 2048;

double deform_render_vertices(const physics::DeformationCage& cage, const DeformRender& job,
                              size_t begin, size_t end) {
  using physics::Vec3;
  const auto& m = job.local;
  const auto& mesh = *job.mesh;
  auto& deformed = *job.deformed;
  const Vec3 x{m[0], m[1], m[2]}, y{m[4], m[5], m[6]}, z{m[8], m[9], m[10]};
  const Vec3 origin{m[12], m[13], m[14]};
  const double scale = mesh.position_scale;
  double maximum = 0;
  for (size_t i = begin * 3; i < end * 3; i += 3) {
    const Vec3 p = origin + (x * mesh.positions[i] + y * mesh.positions[i + 1] +
                             z * mesh.positions[i + 2]) * scale;
    const Vec3 movement = cage.displacement(p);
    maximum = std::max(maximum, movement.dot(movement));
    const Vec3 delta = movement / scale;
    deformed.positions[i] += float(delta.dot(x));
    deformed.positions[i + 1] += float(delta.dot(y));
    deformed.positions[i + 2] += float(delta.dot(z));
    if (movement.dot(movement) > 1e-10 && i + 2 < mesh.normals.size()) {
      const Vec3 n = (x * mesh.normals[i] + y * mesh.normals[i + 1] +
                      z * mesh.normals[i + 2]).normalized();
      const Vec3 u = n.cross(std::abs(n.y) < .9 ? Vec3{0, 1, 0}
                                               : Vec3{1, 0, 0}).normalized();
      const Vec3 v = n.cross(u);
      constexpr double offset = .005;
      const Vec3 du = u * offset + cage.displacement(p + u * offset) - movement;
      const Vec3 dv = v * offset + cage.displacement(p + v * offset) - movement;
      const Vec3 normal = du.cross(dv).normalized();
      if (normal.dot(normal) > .5) {
        deformed.normals[i] = float(normal.dot(x));
        deformed.normals[i + 1] = float(normal.dot(y));
        deformed.normals[i + 2] = float(normal.dot(z));
      }
    }
  }
  return maximum;
}

void deform_collision_vertices(const physics::DeformationCage& cage, const ScxGeometry& mesh,
                               ScxGeometry& deformed, size_t begin, size_t end) {
  using physics::Vec3;
  const auto& source = mesh.positions;
  auto& target = deformed.positions;
  for (size_t i = begin * 3; i < end * 3; i += 3) {
    const Vec3 point{source[i], source[i + 1], source[i + 2]};
    const Vec3 moved = point + cage.displacement(point);
    target[i] = float(moved.x);
    target[i + 1] = float(moved.y);
    target[i + 2] = float(moved.z);
  }
}

void add_deform_chunks(std::vector<DeformChunk>& chunks, size_t publish, size_t render,
                       size_t vertices) {
  for (size_t begin = 0; begin < vertices; begin += kDeformChunk)
    chunks.push_back({publish, render, begin, std::min(vertices, begin + kDeformChunk)});
}
}  // namespace

void publish_deformations(const std::vector<std::pair<Object*, Record*>>& parts) {
  static auto& gather_time = dbg::stat("Physics/Sync/Commit batch/Crush cages/Publish", dbg::Kind::Time,
                                       {}, "Cage shapes moved onto the collision and render meshes");
  dbg::Timer timer(gather_time);
  static std::vector<DeformPublish> publishes;
  static std::vector<DeformRender> renders;
  static std::vector<DeformChunk> chunks;
  publishes.clear();
  renders.clear();
  chunks.clear();
  for (const auto& [part, rec_ptr] : parts) {
    auto& rec = *rec_ptr;
    // The car's shape changed: its shard surface follows (#587).
    if (auto* chassis = car(part))
      if (auto* vehicle = record(chassis)) vehicle->glass_surface_dirty = true;
    invalidate_body_support(part);
    part_collision_mesh(rec);
    const size_t index = publishes.size();
    publishes.push_back({part, &rec, renders.size(), 0});
    if (!rec.collision->indices.empty()) {
      if (!rec.deformed_collision)
        rec.deformed_collision = std::make_unique<ScxGeometry>(*rec.collision);
      add_deform_chunks(chunks, index, SIZE_MAX, rec.collision->positions.size() / 3);
    }
    for (auto* render : rec.renders) {
      auto* node = gameref_get(render);
      if (!node || node->light_flags) continue;
      auto mesh = scene_instances_geometry(static_cast<uint32_t>(node->type_id));
      if (!mesh || !(mesh->position_scale > 0)) continue;
      renders.push_back({node, std::move(mesh), node_local(render)});
    }
    publishes.back().render_count = renders.size() - publishes.back().first_render;
  }
  // The copies first, one render each, then the vertices in chunks.
  jobs_parallel_for(renders.size(), [](size_t i) {
    renders[i].deformed = std::make_shared<ScxGeometry>(*renders[i].mesh);
  });
  for (size_t p = 0; p < publishes.size(); ++p)
    for (size_t r = 0; r < publishes[p].render_count; ++r) {
      const size_t index = publishes[p].first_render + r;
      add_deform_chunks(chunks, p, index, renders[index].mesh->positions.size() / 3);
    }
  jobs_parallel_for(chunks.size(), [](size_t i) {
    auto& chunk = chunks[i];
    auto& rec = *publishes[chunk.publish].rec;
    if (chunk.render == SIZE_MAX)
      deform_collision_vertices(*rec.deformation, *rec.collision, *rec.deformed_collision,
                                chunk.begin, chunk.end);
    else
      chunk.maximum = deform_render_vertices(*rec.deformation, renders[chunk.render],
                                             chunk.begin, chunk.end);
  });
  for (const auto& chunk : chunks)
    if (chunk.render != SIZE_MAX)
      renders[chunk.render].maximum = std::max(renders[chunk.render].maximum, chunk.maximum);
  for (const auto& publish : publishes) {
    auto& rec = *publish.rec;
    if (rec.deformed_collision && !rec.collision->indices.empty())
      update_collision_bounds(*rec.deformed_collision);
    for (size_t r = 0; r < publish.render_count; ++r) {
      auto& job = renders[publish.first_render + r];
      job.node->deformed_geometry = job.maximum > 1e-6 ? std::move(job.deformed) : nullptr;
      job.node->deformed_type = job.node->type_id;
    }
    for (const auto& [slot, child] : rec.children)
      if (const auto* installed = record(child); installed && installed->config->category == 2)
        place_child(publish.part, slot, false);
  }
  // Release the source meshes and leftover copies until the next publish.
  renders.clear();
}

void publish_deformation(Object* part, Record& rec) {
  publish_deformations({{part, &rec}});
}

void restore_deformation(Object* part, Record& rec) {
  invalidate_body_support(part);
  // Repair must also clear stale render/collision data if the cage is already gone.
  rec.deformation.reset();
  rec.deformed_collision.reset();
  rec.deformation_upload_ticks = 0;
  // Lamp glass keeps its lens snap (#284): deformation never moves it.
  for (auto* render : rec.renders)
    if (auto* node = gameref_get(render); node && !node->light_flags) node->deformed_geometry.reset();
  for (const auto& [slot, child] : rec.children)
    if (const auto* installed = record(child); installed && installed->config->category == 2)
      place_child(part, slot, false);
}

bool scripted_parts_contain(Object* owner, Object* child) {
  if (!owner) return false;
  const auto attached = owner->fields.find("attachedParts");
  if (attached == owner->fields.end() || attached->second.tag != ValueTag::Obj ||
      !attached->second.v.o)
    return false;
  Object* vector = attached->second.v.o;
  const auto data = vector->fields.find("elementData");
  if (data == vector->fields.end() || data->second.tag != ValueTag::Obj ||
      !data->second.v.o || !data->second.v.o->is_array)
    return false;
  const auto& slots = data->second.v.o->slots;
  const int count = std::clamp(field_int(vector, "elementCount",
                                         static_cast<int>(slots.size())),
                               0, static_cast<int>(slots.size()));
  for (int i = 0; i < count; ++i)
    if (slots[static_cast<size_t>(i)].tag == ValueTag::Obj &&
        slots[static_cast<size_t>(i)].v.o &&
        canonical(slots[static_cast<size_t>(i)].v.o) == canonical(child))
      return true;
  return false;
}

// A windscreen is laminated: it crazes and stays in. The rear "windshield"
// (R_windshield) and the side windows are tempered.
bool glass_laminated(std::string file) {
  std::transform(file.begin(), file.end(), file.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return file.find("windshield") != std::string::npos && !file.starts_with("r_") &&
         file.find("rear") == std::string::npos;
}

// Hands a part's glass state (#577) to its render nodes: the impact in each
// mesh's uploaded vertex space (scaled, Z flipped) and the amount the shader
// draws (0 intact, to 1 cracked, 2 shattered).
void show_glass(Record& rec) {
  using physics::Vec3;
  const float amount = rec.glass_shattered ? 2.f : rec.glass_crack;
  const bool laminated = rec.config && glass_laminated(std::filesystem::path(rec.config->source).stem().string());
  for (auto* render : rec.renders) {
    auto* node = gameref_get(render);
    if (!node || node->light_flags) continue;
    if (!(amount > 0)) {
      node->glass_crack = {};
      continue;
    }
    const auto m = node_local(render);
    const Vec3 x{m[0], m[1], m[2]}, y{m[4], m[5], m[6]}, z{m[8], m[9], m[10]};
    const Vec3 d = rec.glass_impact - Vec3{m[12], m[13], m[14]};
    node->glass_crack = {float(d.dot(x)), float(d.dot(y)), float(-d.dot(z)), amount};
    // A windscreen is laminated: the shader draws stars, not fragments.
    node->glass_seed = laminated ? -(rec.glass_seed + 1) : rec.glass_seed;
    // No glass group: the lens is the opaque texture itself.
    bool has_glass = false;
    if (const auto mesh = scene_instances_geometry(static_cast<uint32_t>(node->type_id)))
      for (const auto& group : mesh->groups)
        has_glass |= (group.material_flags & 0x40000000u) && group.material_type == 0x33u;
    node->glass_opaque = !has_glass;
  }
}

// The car's top surface (#581) follows its body: the grid is in the chassis
// frame, world = position + R (local - centre).
void move_car_top_surface(const Record &car) {
  if (car.glass_surface == 0xffff) return;
  const auto &body = car.dynamics.body;
  const physics::Vec3 x = body.orientation.rotate({1, 0, 0}), y = body.orientation.rotate({0, 1, 0}),
                      z = body.orientation.rotate({0, 0, 1});
  const physics::Vec3 origin = body.position - body.orientation.rotate(body.center);
  particle_surface_move(car.glass_surface,
                        {float(x.x), float(x.y), float(x.z), float(y.x), float(y.y), float(y.z), float(z.x),
                         float(z.y), float(z.z)},
                        {float(origin.x), float(origin.y), float(origin.z)});
}

// The car's top as it is now (#581): the highest render vertex of its
// installed parts over 8 cm cells in the chassis frame, gaps filled from
// their neighbours, so broken glass lands on the hood, the roof and the
// trunk instead of falling through to the road.
bool build_car_top_surface(Record &car, ParticleSurface &surface);
uint16_t car_top_surface(Record &car) {
  ParticleSurface surface;
  if (!build_car_top_surface(car, surface)) return 0xffff;
  const uint16_t id = particle_surface_add(std::move(surface));
  if (id != 0xffff) {
    car.glass_surface = id;
    car.glass_surface_dirty = false;
    car.glass_surface_built = std::chrono::steady_clock::now();
    move_car_top_surface(car);
  }
  return id;
}

// The surface again, after a dent (#587): at most four times a second while
// the dents move.
void refresh_car_top_surface(Record &car) {
  if (car.glass_surface == 0xffff || !car.glass_surface_dirty) return;
  const auto now = std::chrono::steady_clock::now();
  if (now - car.glass_surface_built < std::chrono::milliseconds(250)) return;
  ParticleSurface surface;
  if (build_car_top_surface(car, surface)) particle_surface_reshape(car.glass_surface, std::move(surface));
  car.glass_surface_dirty = false;
  car.glass_surface_built = now;
}

bool build_car_top_surface(Record &car, ParticleSurface &surface) {
  Object *chassis = car.state.object;
  if (!chassis) return false;
  const auto inverse = part_matrix_inverse_rigid(world_matrix(chassis));
  std::vector<std::array<float, 3>> points;
  for (const auto &item : part_installed_tree(chassis)) {
    const auto *part = record(item.object);
    if (!part || !part->config) continue;
    // Not the glass: it is what breaks, and the shards start on it.
    std::string file = std::filesystem::path(part->config->source).stem().string();
    std::transform(file.begin(), file.end(), file.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (file.find("window") != std::string::npos || file.find("windshield") != std::string::npos ||
        file.find("light") != std::string::npos)
      continue;
    const auto relative = part_matrix_multiply(inverse, world_matrix(item.object));
    for (auto *render : part->renders) {
      const auto *node = gameref_get(render);
      if (!node || node->light_flags || node->empty) continue;
      const auto mesh = node->deformed_geometry && node->deformed_type == node->type_id
                            ? node->deformed_geometry
                            : scene_instances_geometry(static_cast<uint32_t>(node->type_id));
      if (!mesh) continue;
      const auto m = part_matrix_multiply(relative, node_local(render));
      const double scale = mesh->position_scale;
      for (size_t i = 0; i + 2 < mesh->positions.size(); i += 3) {
        const double px = mesh->positions[i] * scale, py = mesh->positions[i + 1] * scale,
                     pz = mesh->positions[i + 2] * scale;
        points.push_back({float(m[0] * px + m[4] * py + m[8] * pz + m[12]),
                          float(m[1] * px + m[5] * py + m[9] * pz + m[13]),
                          float(m[2] * px + m[6] * py + m[10] * pz + m[14])});
      }
    }
  }
  if (points.empty()) return false;
  surface = {};
  surface.cell = .08f;
  float x1 = -1e9f, z1 = -1e9f;
  surface.x0 = surface.z0 = 1e9f;
  for (const auto &p : points) {
    surface.x0 = std::min(surface.x0, p[0]);
    surface.z0 = std::min(surface.z0, p[2]);
    x1 = std::max(x1, p[0]);
    z1 = std::max(z1, p[2]);
  }
  surface.nx = std::clamp(int((x1 - surface.x0) / surface.cell) + 1, 1, 64);
  surface.nz = std::clamp(int((z1 - surface.z0) / surface.cell) + 1, 1, 96);
  surface.top.assign(size_t(surface.nx) * surface.nz, std::nanf(""));
  for (const auto &p : points) {
    const int ix = std::clamp(int((p[0] - surface.x0) / surface.cell), 0, surface.nx - 1);
    const int iz = std::clamp(int((p[2] - surface.z0) / surface.cell), 0, surface.nz - 1);
    float &top = surface.top[size_t(iz) * surface.nx + ix];
    top = std::isnan(top) ? p[1] : std::max(top, p[1]);
  }
  // A big flat panel has few vertices: fill a gap from two or more filled
  // neighbours, a few passes.
  for (int pass = 0; pass < 4; ++pass) {
    auto next = surface.top;
    for (int z = 0; z < surface.nz; ++z)
      for (int x = 0; x < surface.nx; ++x) {
        if (!std::isnan(surface.top[size_t(z) * surface.nx + x])) continue;
        float sum = 0;
        int count = 0;
        for (int dz = -1; dz <= 1; ++dz)
          for (int dx = -1; dx <= 1; ++dx) {
            const int a = x + dx, b = z + dz;
            if ((dx || dz) && a >= 0 && b >= 0 && a < surface.nx && b < surface.nz &&
                !std::isnan(surface.top[size_t(b) * surface.nx + a])) {
              sum += surface.top[size_t(b) * surface.nx + a];
              ++count;
            }
          }
        if (count >= 3) next[size_t(z) * surface.nx + x] = sum / count;
      }
    surface.top = std::move(next);
  }
  if (std::getenv("SLRR_CRASH_LOG")) {
    size_t filled = 0;
    float high = -1e9f;
    for (float t : surface.top)
      if (!std::isnan(t)) {
        ++filled;
        high = std::max(high, t);
      }
    std::fprintf(stderr, "[glass-surface] %d x %d cells from x %.2f z %.2f, %zu filled, top %.2f\n", surface.nx,
                 surface.nz, surface.x0, surface.z0, filled, high);
  }
  return true;
}

// Broken glass thrown from a shattering window or light (#577): shards
// from over its shell, out along the hit and down, a light's in its lens
// colour. A crack only sheds a few from the hit.
void throw_glass(Record& car, Object* object, Record& part, const physics::VehicleDynamics::Impact& hit,
                 bool shatter, const std::string& file) {
  using physics::Vec3;
  if (!index) return;
  const uint16_t cloud = surface_glass_cloud(*index);
  if (cloud == 0xffff) return;
  if (!car.glass.ready()) car.glass.init(cloud);
  if (car.glass_surface == 0xffff) car.glass_surface = car_top_surface(car);
  // The shell's vertices in the world, to spread the shards over the pane.
  std::vector<Vec3> points;
  const auto world = world_matrix(object);
  for (auto* render : part.renders) {
    const auto* node = gameref_get(render);
    if (!node || node->light_flags || node->empty) continue;
    const auto mesh = node->deformed_geometry && node->deformed_type == node->type_id
                          ? node->deformed_geometry
                          : scene_instances_geometry(static_cast<uint32_t>(node->type_id));
    if (!mesh) continue;
    const auto m = part_matrix_multiply(world, node_local(render));
    for (size_t i = 0; i + 2 < mesh->positions.size(); i += 3) {
      const double px = mesh->positions[i] * mesh->position_scale, py = mesh->positions[i + 1] * mesh->position_scale,
                   pz = mesh->positions[i + 2] * mesh->position_scale;
      points.push_back({m[0] * px + m[4] * py + m[8] * pz + m[12], m[1] * px + m[5] * py + m[9] * pz + m[13],
                        m[2] * px + m[6] * py + m[10] * pz + m[14]});
    }
  }
  if (points.empty()) points.push_back(hit.point);
  Vec3 lo = points.front(), hi = lo;
  for (const auto& p : points) {
    lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
    hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
  }
  const Vec3 size = hi - lo;
  const double area = std::max({size.x * size.y, size.y * size.z, size.x * size.z});
  const int count = shatter ? int(std::clamp(area * 600, 60.0, 400.0)) : int(std::clamp(hit.speed * 2, 6.0, 16.0));
  // Tail lights shed red, indicators amber, the rest clear.
  std::array<float, 3> tint{1, 1, 1};
  float tint_weight = 0;
  if (file.find("taillight") != std::string::npos) {
    tint = {.85f, .08f, .06f};
    tint_weight = .75f;
  } else if (file.find("indicator") != std::string::npos || file.find("blinker") != std::string::npos) {
    tint = {1.f, .55f, .08f};
    tint_weight = .7f;
  }
  static std::mt19937 rng(0x6a5u);
  std::uniform_real_distribution<double> unit(0.0, 1.0);
  const auto& body = car.dynamics.body;
  // The road under the pane (the map's floor below it), else its tyres'
  // contact patches, else 1 m below the pane.
  double ground = lo.y - 1.0;
  SceneFloorHit floor;
  const Vec3 middle = (lo + hi) * .5;
  if (scene_instances_sample_floor(float(middle.x), float(middle.z), float(lo.y), car.state.object, floor)) {
    ground = floor.height;
  } else {
    bool on_road = false;
    for (const auto &state : car.dynamics.state)
      if (state.contact) {
        ground = on_road ? std::min(ground, state.patch.y) : state.patch.y;
        on_road = true;
      }
  }
  for (int n = 0; n < count; ++n) {
    const Vec3 at = shatter ? points[size_t(unit(rng) * double(points.size())) % points.size()]
                            : hit.point + Vec3{unit(rng) - .5, unit(rng) - .5, unit(rng) - .5} * .1;
    const Vec3 scatter{unit(rng) * 2 - 1, unit(rng) * 1.5 - .3, unit(rng) * 2 - 1};
    const Vec3 v = body.velocity * (.75 + .2 * unit(rng)) + hit.normal * (.5 + unit(rng) * (1 + hit.speed * .12)) +
                   scatter * (.6 + hit.speed * .08);
    ParticleSpawn spawn;
    spawn.position = {float(at.x), float(at.y), float(at.z)};
    spawn.velocity = {float(v.x), float(v.y), float(v.z)};
    spawn.ground = {float(at.x), float(ground), float(at.z)};
    spawn.ground_normal = {0, 1, 0};
    spawn.buoyancy = 1;  // the cfg's full gravity: glass falls
    spawn.tint = tint;
    spawn.tint_weight = tint_weight;
    spawn.surface = car.glass_surface;
    car.glass.emit(spawn);
  }
  if (std::getenv("SLRR_CRASH_LOG"))
    std::fprintf(stderr, "[glass-shards] %s: %d shards, road %.2f, pane %.2f..%.2f, pool %zu\n", file.c_str(), count,
                 ground, lo.y, hi.y, particles().size());
}

void repair_part(Object* part, Record& rec) {
  // SLRR_rev 77b0fb6 repairDamage: clear deformation and slot/wheel damage.
  // Stock Part.repair already visits the installed tree, so keep this reset local.
  restore_deformation(part, rec);
  for (const auto& entry : rec.slot_damage) {
    const int slot_index = entry.first;
    if (slot_index < 0 || static_cast<size_t>(slot_index) >= rec.config->slots.size())
      continue;
    const int slot = rec.config->slots[static_cast<size_t>(slot_index)].id;
    if (const auto scripted = rec.slot_script_pose.find(slot);
        scripted != rec.slot_script_pose.end())
      rec.slot_pose[slot] = scripted->second;
    else
      rec.slot_pose.erase(slot);
    if (rec.state.parent && slot == rec.state.own_slot)
      place_child(rec.state.parent, rec.state.parent_slot, false);
    else
      place_child(part, slot, false);
  }
  rec.slot_damage.clear();
  for (auto& damage : rec.wheel_damage) damage.clear();
  rec.wheel_mount.fill(1.f);
  rec.wheel_strut.fill(1.f);
  rec.wheel_shift_base.fill(0.0);
  rec.wheel_bend_base = {};
  rec.wheel_bend_hit = {};
  rec.wheel_bend = {};
  rec.crash_crushed.clear();
  rec.glass_crack = 0;
  rec.glass_shattered = false;
  show_glass(rec);
  for (auto &cfg : rec.dynamics.wheels) {
    cfg.bend_offset = {};
    cfg.bend_toe = cfg.bend_camber = 0;
  }
  rec.engine_mount = 1.f;
  // Avoid relink_assembly here: stock repair can visit descendants before their
  // parents. Queue each affected part once and flush after the scripted walk.
  if (!rec.links.empty()) repair_relink_pending.insert(part);

  // The chassis's attachedParts is flat and covers normal whole-car repair.
  // A detached non-chassis assembly has no such script list in this host, so
  // fill only those uncovered children instead of traversing them twice.
  Object* chassis = car(part);
  for (const auto& [slot, child] : rec.children) {
    const bool scripted = scripted_parts_contain(part, child) ||
        (chassis && chassis != part && scripted_parts_contain(chassis, child));
    if (!scripted && runtime && record(child))
      runtime->invoke_by_name(child->class_name, "repair",
                              {Value::make_obj(child)}, false);
  }
}

struct PanelContact {
  physics::Vec3 minimum, maximum, point;
  double distance = 1e9;
};

// The crush zone of a part is its visible shell: the cage bounds and the
// impact distance come from the render vertices, as SLRR_rev 77b0fb6 builds
// its cages over render samples (vehicle-3d.ts register, viewer.ts
// localPositions). The phys SCX bodies carry the mass and the collision, not
// the crush zone; only a part with no render geometry falls back to them.
PanelContact panel_contact(Record& rec, physics::Vec3 impact) {
  using physics::Vec3;
  PanelContact result;
  result.minimum = {1e9, 1e9, 1e9};
  result.maximum = -result.minimum;
  const auto grow = [&](Vec3 p) {
    result.minimum = {std::min(result.minimum.x, p.x), std::min(result.minimum.y, p.y),
                      std::min(result.minimum.z, p.z)};
    result.maximum = {std::max(result.maximum.x, p.x), std::max(result.maximum.y, p.y),
                      std::max(result.maximum.z, p.z)};
  };
  bool shell = false;
  for (auto* render : rec.renders) {
    const auto* node = gameref_get(render);
    if (!node || node->light_flags || node->empty) continue;
    const auto mesh = node->deformed_geometry && node->deformed_type == node->type_id
                          ? node->deformed_geometry
                          : scene_instances_geometry(static_cast<uint32_t>(node->type_id));
    if (!mesh) continue;
    const auto m = node_local(render);
    const Vec3 x{m[0], m[1], m[2]}, y{m[4], m[5], m[6]}, z{m[8], m[9], m[10]};
    const Vec3 origin{m[12], m[13], m[14]};
    for (size_t i = 0; i + 2 < mesh->positions.size(); i += 3) {
      const Vec3 p = origin + (x * mesh->positions[i] + y * mesh->positions[i + 1] +
                               z * mesh->positions[i + 2]) * mesh->position_scale;
      grow(p);
      shell = true;
      const Vec3 difference = p - impact;
      const double distance = difference.dot(difference);
      if (distance < result.distance) {
        result.distance = distance;
        result.point = p;
      }
    }
  }
  if (shell) {
    result.distance = std::sqrt(result.distance);
    return result;
  }
  const auto& physical = part_collision_mesh(rec);
  if (!physical.indices.empty()) {
    result.distance = scene_mesh_nearest(physical, impact, result.point);
    const auto& box = physical.info;
    grow({box.bbox_min[0], box.bbox_min[1], box.bbox_min[2]});
    grow({box.bbox_max[0], box.bbox_max[1], box.bbox_max[2]});
  }
  return result;
}

double mount_damage_scale(Object* part) {
  const auto* installed = record(part);
  return installed && installed->config ? installed->config->damage_scale(10.f) : 1.0;
}

// SLRR_rev 77b0fb6 wheel release (physics::wheel_mount_condition), impact
// half: the impact energy reaching a corner's hardware adds up against 55 kJ.
// The impulse is the one that stops the closing speed through the effective
// mass at the contact (restitution 0.12, as collide_chassis). A floor contact
// below 8 m/s is routine chassis support (kerbs, bottoming out) and, as in
// SLRR_rev, does not load the mounts. The hardpoint-travel half waits for the
// chassis cage to settle (settle_wheel_mounts): right after impact() the cage
// shows the transient crush peak, including the elastic part.
// Each corner's wheel takes the energy the crash load path brought to it
// (#576): its strut fails against it (wheel_mount_condition, 55 kJ), and past
// 4 kJ its arms bend (#574): each further kJ pushes the hub 1 cm along the
// hit (at most 8 cm) and turns it, toe out when the front of the wheel is
// pushed in, toe in for the back, and the top in.
void damage_wheel_mounts(Record& rec, const physics::RigidBody& body,
                         const physics::VehicleDynamics::Impact& hit,
                         physics::Vec3 local_hit, const std::array<double, 4>& at_wheel,
                         std::vector<Object*>& released) {
  for (size_t corner = 0; corner < 4 && corner < rec.config->wheels.size(); ++corner) {
    if (!(at_wheel[corner] > 0)) continue;
    auto& condition = rec.wheel_strut[corner];
    const auto& center = rec.config->wheels[corner].position;
    // The strut is the installed suspension (Chassis.updatevariables),
    // distinct from the wheel, spring and damper. Strength scales only its
    // impact loss. Arm bending and cage travel still see the actual crash.
    const auto suspension = rec.children.find(121 + static_cast<int>(corner));
    const double scale = suspension == rec.children.end() ? 1.0 : mount_damage_scale(suspension->second);
    condition = physics::wheel_mount_condition(condition, 0, at_wheel[corner] * scale, 0);
    if (std::getenv("SLRR_CRASH_LOG"))
      std::fprintf(stderr, "[crash-mount] strut %zu %.1f kJ x %.3f condition %.3f\n",
                   corner, at_wheel[corner] / 1000, scale, condition);
    if (condition <= 0) corner_wheel_parts(rec, corner, released);
    if (at_wheel[corner] > 4000) {
      const double excess = (at_wheel[corner] - 4000) / 1000;
      const physics::Vec3 n = body.orientation.inverse_rotate(hit.normal);
      const double inward = center[0] < 0 ? 1.0 : -1.0;
      const double push = std::clamp(n.x * inward, -1.0, 1.0);
      const double ahead = local_hit.z < center[2] ? 1.0 : -1.0;
      auto &bend = rec.wheel_bend_hit[corner];
      bend.offset += n * (.01 * excess);
      const double length = bend.offset.length();
      if (length > .08) bend.offset = bend.offset * (.08 / length);
      bend.toe = std::clamp(bend.toe - ahead * push * excess * .004, -.15, .15);
      bend.camber = std::clamp(bend.camber - push * excess * .003, -.2, .2);
    }
  }
  update_wheel_bend(rec);
}

// Hinge of a part mounted on a `flap` slot. Binds the state to the current
// mount (a part moved or taken off starts closed and latched). The plate is
// sized once per mount, in the authored slot frame, from the panel's
// closed-pose bounds; every use then moves it to the slot's current pose and
// takes the mass of the installed subtree, so the simulated hinge stays the
// drawn one (place_child) after a setSlotPos, a damage pose or an install.
// False when the mount has no usable hinge; `out` may be null to bind only.
bool flap_geometry_for(Object *part, Record &rec, physics::FlapGeometry *out) {
  part = canonical(part);
  Object *parent = rec.state.parent ? canonical(rec.state.parent) : nullptr;
  if (parent != rec.flap_parent || rec.state.parent_slot != rec.flap_slot) {
    rec.flap = {};
    rec.flap_parent = parent;
    rec.flap_slot = rec.state.parent_slot;
    rec.flap_sized = rec.flap_struck = rec.flap_carrier_valid = false;
    rec.flap_box = rec.flap_world_valid = false;
  }
  auto *owner = record(parent);
  if (!owner) return false;
  const PartSlot *mount = nullptr, *mate = nullptr;
  for (const auto &slot : owner->config->slots)
    if (slot.id == rec.state.parent_slot) mount = &slot;
  for (const auto &slot : rec.config->slots)
    if (slot.id == rec.state.own_slot) mate = &slot;
  if (!mount) return false;
  if (!rec.flap_sized) {
    physics::FlapGeometry geometry;
    if (!flap_hinge_authored(*mount, geometry)) return false;
    PartMatrix parent_frame, child_frame;
    const auto bounds = panel_contact(rec, {});
    if (mate && bounds.distance < 1e4 &&
        mount_matrix(*owner->config, *mount, parent_frame) &&
        part_slot_matrix(*rec.config, posed_slot(rec, *mate), child_frame)) {
      const auto closed = part_matrix_multiply(parent_frame,
                                               part_matrix_inverse_rigid(child_frame));
      double corners[8][3];
      for (int i = 0; i < 8; ++i) {
        const double p[3] = {i & 1 ? bounds.maximum.x : bounds.minimum.x,
                             i & 2 ? bounds.maximum.y : bounds.minimum.y,
                             i & 4 ? bounds.maximum.z : bounds.minimum.z};
        for (int r = 0; r < 3; ++r)
          corners[i][r] = closed[r] * p[0] + closed[4 + r] * p[1] +
                          closed[8 + r] * p[2] + closed[12 + r];
      }
      physics::flap_size_from_points(geometry, corners, 8, 0);
    }
    if (bounds.distance < 1e4) {
      rec.flap_box = true;
      rec.flap_box_min = bounds.minimum;
      rec.flap_box_max = bounds.maximum;
    }
    rec.flap_geometry = geometry;
    rec.flap_sized = true;
  }
  if (!out) return true;
  *out = rec.flap_geometry;
  flap_follow_slot(*owner, *mount, *out);
  double mass = 0;
  for (const auto &item : part_installed_tree(part))
    if (const auto *installed = record(item.object)) mass += installed->config->mass;
  out->mass = std::max(2., mass);
  return true;
}

// A chassis impact reaching a hinged panel: a strong enough hit releases its
// latch and swings it (flap_hit). Called from the impact path with the same
// world-frame impact damage_chassis receives; it is independent of the
// damage options, which scale deformation, not latches.
void flap_impact(Object *chassis, Record &rec, const physics::RigidBody &body,
                 const physics::VehicleDynamics::Impact &hit) {
  using physics::Vec3;
  if (!(hit.speed >= 2)) return;
  const Vec3 local_hit = body.center + body.orientation.inverse_rotate(hit.point - body.position);
  const Vec3 normal = body.orientation.inverse_rotate(hit.normal);
  const auto inverse = part_matrix_inverse_rigid(world_matrix(chassis));
  for (const auto &installed : part_installed_tree(chassis)) {
    auto *flap = record(installed.object);
    if (!flap || flap == &rec || !flap->state.parent) continue;
    physics::FlapGeometry geometry;
    if (!flap_geometry_for(installed.object, *flap, &geometry)) continue;
    // Nearest point of the panel as it hangs now, as damage_chassis measures it.
    const auto m = part_matrix_multiply(inverse, world_matrix(installed.object));
    const Vec3 x{m[0], m[1], m[2]}, y{m[4], m[5], m[6]}, z{m[8], m[9], m[10]};
    const Vec3 offset = local_hit - Vec3{m[12], m[13], m[14]};
    const auto contact = panel_contact(*flap, {offset.dot(x), offset.dot(y), offset.dot(z)});
    const double speed = hit.speed * std::clamp(1 - contact.distance / .65, 0., 1.);
    if (speed < 1) continue;
    // Into the parent frame: the part's own local matrix carries the point,
    // the parent's chassis-relative rotation the normal.
    const auto local = node_local(installed.object);
    const auto carrier = part_matrix_multiply(inverse, world_matrix(flap->state.parent));
    const Vec3 q = contact.point;
    const double point[3] = {
        local[0] * q.x + local[4] * q.y + local[8] * q.z + local[12],
        local[1] * q.x + local[5] * q.y + local[9] * q.z + local[13],
        local[2] * q.x + local[6] * q.y + local[10] * q.z + local[14]};
    const double push[3] = {
        carrier[0] * normal.x + carrier[1] * normal.y + carrier[2] * normal.z,
        carrier[4] * normal.x + carrier[5] * normal.y + carrier[6] * normal.z,
        carrier[8] * normal.x + carrier[9] * normal.y + carrier[10] * normal.z};
    if (physics::flap_hit(flap->flap, geometry, point, push, speed))
      flap->flap_struck = true;
  }
}

// The engine flies out on a big impact near it, as SLRR_rev 77b0fb6 frees the
// block at zero condition (vehicle-3d.ts damageImpact, the rigid-part loop):
// the impact energy weighted by 0.5 exp(-(d / 1.1 m)^2) of the horizontal
// distance to the engine adds up against 120 kJ (physics::kEngineMountTuning).
// SLRR_rev tuning, not stock behaviour. As there, the engine leaves with the
// velocity it had before the contact, so it carries on out of the car. Floor
// contacts below 8 m/s do not count.
// The engine takes the energy the crash load path brought to it (#576): only
// a crush that reached the block can tear it from its mounts.
void damage_engine_mount(Object* chassis, Record& rec, const physics::RigidBody& body,
                         const physics::VehicleDynamics::Impact& hit, double energy,
                         std::vector<Object*>& released) {
  Object* engine = chassis_engine(rec);
  if (!engine || rec.engine_release == engine || !(energy > 0)) return;
  const double scale = mount_damage_scale(engine);
  const auto frame = part_matrix_multiply(part_matrix_inverse_rigid(world_matrix(chassis)),
                                          world_matrix(engine));
  rec.engine_mount = physics::wheel_mount_condition(rec.engine_mount, 0, energy * scale, 0,
                                                    physics::kEngineMountTuning);
  if (std::getenv("SLRR_CRASH_LOG"))
    std::fprintf(stderr, "[crash-mount] engine %.1f kJ x %.3f condition %.3f\n",
                 energy / 1000, scale, rec.engine_mount);
  if (rec.engine_mount > 0) return;
  const physics::Vec3 at = body.position + body.orientation.rotate(
      physics::Vec3{frame[12], frame[13], frame[14]} - body.center);
  rec.engine_release = engine;
  rec.engine_release_velocity = hit.has_pre_motion
      ? hit.pre_velocity + hit.pre_omega.cross(at - body.position)
      : physics::pre_contact_velocity(body, hit.point, hit.normal, hit.speed, at);
  released.push_back(engine);
}

// The share of a car's kinetic energy into a wall that crushes it (#582).
constexpr double kWallCrushShare = .85;
// The radiator's crush (#576): a light core, through in 12 cm.
constexpr double kRadiatorForce = 20e3, kRadiatorTravel = .12;

// `body` is the chassis when it was hit; the batch may have moved it since.
void damage_chassis(Object* chassis, Record& rec, const physics::RigidBody& body,
                    const physics::VehicleDynamics::Impact& hit,
                    bool player, std::vector<Object*>& released) {
  using physics::Vec3;
  flap_impact(chassis, rec, body, hit);
  if (hit.speed < 2) return;
  const auto& options = host_game_options();
  const double multiplier = rec.damage_multiplier >= 0 ? rec.damage_multiplier
                            : player ? options.player_damage : 1.f;
  if (multiplier <= 0) return;
  const double deformation = multiplier * options.deformation / 1.6;
  const double internal = multiplier * options.internal_damage;
  Vec3 local_hit = body.center + body.orientation.inverse_rotate(hit.point - body.position);
  const Vec3 normal = body.orientation.inverse_rotate(hit.normal);
  // A wall or a car met head on presses the whole face; its load goes in
  // through the bumper and the rails, about at the centre of mass's height
  // (as crush_point), not at the top of the hood where the contact may lie.
  // The ground (its normal up in the world: a roll, a landing) meets the
  // body where it is, a roof pillar as much as a sill.
  const bool ground_hit = hit.normal_impulse < 0 && hit.normal.normalized().y > .7;
  if (!ground_hit && std::abs(normal.normalized().y) < .5 && local_hit.y > body.center.y)
    local_hit.y = body.center.y;
  rec.state.tear = std::max(0.f, rec.state.tear - float((hit.speed - 2) * .014 * internal));
  // Landing on its floor below 8 m/s (a jump, a kerb) is routine for the
  // underside, as for the wheel mounts: no crush.
  if (ground_hit && normal.normalized().y > .5 && hit.speed < 8) return;
  const auto inverse = part_matrix_inverse_rigid(world_matrix(chassis));

  // The car's crash structure (#576), in the chassis frame: its panels, the
  // front and rear crush zones (the rails), the sides between the axles, the
  // cabin, and the hard parts (the engine, the seats, the wheels).
  using physics::CrashMember;
  std::vector<CrashMember> members;
  const double scale = std::clamp(rec.config->mass > 0 ? body.mass / 1200.0 : 1.0, .5, 3.0);
  const auto box_of = [&](const std::array<float, 16>& m, Vec3 lo, Vec3 hi, Vec3& out_lo, Vec3& out_hi) {
    out_lo = {1e9, 1e9, 1e9};
    out_hi = -out_lo;
    for (int k = 0; k < 8; ++k) {
      const Vec3 c{k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z};
      const Vec3 w{m[0] * c.x + m[4] * c.y + m[8] * c.z + m[12], m[1] * c.x + m[5] * c.y + m[9] * c.z + m[13],
                   m[2] * c.x + m[6] * c.y + m[10] * c.z + m[14]};
      out_lo = {std::min(out_lo.x, w.x), std::min(out_lo.y, w.y), std::min(out_lo.z, w.z)};
      out_hi = {std::max(out_hi.x, w.x), std::max(out_hi.y, w.y), std::max(out_hi.z, w.z)};
    }
  };
  const auto add = [&](CrashMember::Kind kind, Vec3 lo, Vec3 hi, double force, double travel,
                       const std::string& name, int owner) {
    CrashMember m;
    m.kind = kind;
    m.minimum = lo;
    m.maximum = hi;
    m.force = force * scale;
    m.travel = travel;
    m.name = name;
    m.owner = owner;
    const auto found = rec.crash_crushed.find(name);
    if (found != rec.crash_crushed.end()) m.crushed = found->second;
    members.push_back(m);
  };
  struct PanelPart {
    Object* object;
    Record* record;
    std::array<float, 16> matrix;
    int own_slot;
    bool hood, door, rigid;
    bool radiator = false;
    bool trinket = false;
  };
  std::vector<PanelPart> panels;
  std::vector<std::pair<Vec3, Vec3>> seats;
  Vec3 engine_lo, engine_hi;
  bool engine_box = false;
  Object* engine = chassis_engine(rec);
  for (const auto& installed : part_installed_tree(chassis)) {
    auto* part = record(installed.object);
    if (!part || part == &rec) continue;
    std::string file = std::filesystem::path(part->config->source).stem().string();
    std::transform(file.begin(), file.end(), file.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto m = part_matrix_multiply(inverse, world_matrix(installed.object));
    if (installed.object == engine && rec.engine_release != engine) {
      const auto shell = panel_contact(*part, {});
      if (shell.maximum.x >= shell.minimum.x) {
        box_of(m, shell.minimum, shell.maximum, engine_lo, engine_hi);
        engine_box = true;
      }
      continue;
    }
    if (file.find("seat") != std::string::npos) {
      const auto shell = panel_contact(*part, {});
      if (shell.maximum.x >= shell.minimum.x) {
        Vec3 lo, hi;
        box_of(m, shell.minimum, shell.maximum, lo, hi);
        seats.push_back({lo, hi});
      }
      continue;
    }
    // The radiator (#553) sits behind the bumper: it crushes with the nose,
    // cools less as it does, and comes off once crushed through.
    if (runtime && runtime->tree_instance_of(installed.object, "java.game.parts.enginepart.Radiator")) {
      const auto shell = panel_contact(*part, {});
      if (shell.maximum.x >= shell.minimum.x) {
        panels.push_back({installed.object, part, m, installed.own_slot, false, false, false, true});
        Vec3 lo, hi;
        box_of(m, shell.minimum, shell.maximum, lo, hi);
        add(CrashMember::Kind::Panel, lo, hi, kRadiatorForce, kRadiatorTravel, file, int(panels.size() - 1));
      }
      continue;
    }
    if (part->config->category != 2) continue;
    const bool hood = file.find("hood") != std::string::npos;
    const bool bumper = file.find("bumper") != std::string::npos;
    const bool door = file.find("door") != std::string::npos;
    const bool panel = hood || bumper || door || file.find("trunk") != std::string::npos ||
                       file.find("quarterpanel") != std::string::npos ||
                       file.find("sideskirt") != std::string::npos || file.find("fender") != std::string::npos;
    const bool rigid_shell = file.find("headlight") != std::string::npos ||
                             file.find("taillight") != std::string::npos ||
                             file.find("window") != std::string::npos ||
                             file.find("windshield") != std::string::npos;
    // A small exterior part its CFG makes fragile (#793: a mirror, a number
    // plate, a neon, a work light; `damage` below the exe's default 1)
    // breaks off as a light does. One inside the body (a speaker, dice)
    // stays: its shell must reach within 8 cm of the body's bounds.
    bool trinket = false;
    if (!panel && !rigid_shell && part->config->damage > 0 && part->config->damage < 1) {
      const auto shell = panel_contact(*part, {});
      if (shell.maximum.x >= shell.minimum.x) {
        Vec3 part_lo, part_hi;
        box_of(m, shell.minimum, shell.maximum, part_lo, part_hi);
        constexpr double edge = .08;
        trinket = part_lo.x < body.minimum.x + edge || part_hi.x > body.maximum.x - edge ||
                  part_lo.y < body.minimum.y + edge || part_hi.y > body.maximum.y - edge ||
                  part_lo.z < body.minimum.z + edge || part_hi.z > body.maximum.z - edge;
      }
    }
    if (!panel && !rigid_shell && !trinket) continue;
    panels.push_back({installed.object, part, m, installed.own_slot, hood, door, !panel});
    panels.back().trinket = trinket;
    if (!panel) continue;
    const auto shell = panel_contact(*part, {});
    if (!(shell.maximum.x >= shell.minimum.x)) continue;
    Vec3 lo, hi;
    box_of(m, shell.minimum, shell.maximum, lo, hi);
    add(CrashMember::Kind::Panel, lo, hi, bumper ? physics::kBumperForce : physics::kPanelForce,
        bumper ? physics::kBumperTravel : physics::kPanelTravel, file, int(panels.size() - 1));
  }
  // The structure under the panels, from the body's bounds and the axles.
  const Vec3 lo = body.minimum, hi = body.maximum;
  double front = lo.z, rear = hi.z;
  const size_t wheel_count = std::min<size_t>(4, rec.config->wheels.size());
  if (wheel_count >= 4) {
    front = std::min(rec.config->wheels[0].position[2], rec.config->wheels[1].position[2]);
    rear = std::max(rec.config->wheels[2].position[2], rec.config->wheels[3].position[2]);
    if (front > rear) std::swap(front, rear);
  } else {
    front = lo.z + (hi.z - lo.z) * .25;
    rear = lo.z + (hi.z - lo.z) * .75;
  }
  const double sill = std::min(.3, (hi.x - lo.x) * .2);
  const double waist = lo.y + (hi.y - lo.y) * .6;
  add(CrashMember::Kind::Rail, {lo.x + .1, lo.y, lo.z}, {hi.x - .1, waist, front + .15},
      physics::kRailForce, physics::kRailTravel, "front crush zone", -1);
  add(CrashMember::Kind::Rail, {lo.x + .1, lo.y, rear - .15}, {hi.x - .1, waist, hi.z},
      physics::kRailForce, physics::kRailTravel, "rear crush zone", -1);
  add(CrashMember::Kind::Rail, {lo.x, lo.y, front + .3}, {lo.x + sill, waist, rear - .3},
      physics::kSideForce, physics::kSideTravel, "left side", -1);
  add(CrashMember::Kind::Rail, {hi.x - sill, lo.y, front + .3}, {hi.x, waist, rear - .3},
      physics::kSideForce, physics::kSideTravel, "right side", -1);
  // The roof over the cabin, above the waist, gives far sooner than the
  // floor pan (#583): about three times the car's weight, as a roof crush
  // test asks, through 30 cm at most; the seats stop it. The cabin below
  // the waist takes the rest.
  add(CrashMember::Kind::Rail, {lo.x, waist, front + .15}, {hi.x, hi.y, rear - .15},
      physics::kRoofForce, physics::kRoofTravel, "roof", -1);
  add(CrashMember::Kind::Cabin, {lo.x + sill, lo.y, front + .15}, {hi.x - sill, waist, rear - .15},
      physics::kCabinForce, 0, "cabin", -1);
  // Hard parts: they do not crush and stop the dent at their face.
  if (engine_box) add(CrashMember::Kind::Hard, engine_lo, engine_hi, 900e3, .35, "engine", -2);
  for (size_t corner = 0; corner < wheel_count; ++corner) {
    const auto& c = rec.config->wheels[corner].position;
    const double r = rec.dynamics.wheels[corner].radius > 0 ? rec.dynamics.wheels[corner].radius : .31;
    const double w = rec.dynamics.wheels[corner].half_width > 0 ? rec.dynamics.wheels[corner].half_width : .1;
    add(CrashMember::Kind::Hard, {c[0] - w, c[1] - r, c[2] - r}, {c[0] + w, c[1] + r, c[2] + r}, 400e3, .3,
        "wheel " + std::to_string(corner), -10 - int(corner));
  }
  for (size_t k = 0; k < seats.size(); ++k)
    add(CrashMember::Kind::Hard, seats[k].first, seats[k].second, 0, 0, "seat " + std::to_string(k), -3);
  // The wheels where they are now (a bent one has moved), a little larger:
  // the arches and the fenders crush round them, not through them.
  std::vector<std::pair<Vec3, Vec3>> wheel_boxes;
  for (size_t corner = 0; corner < wheel_count && corner < rec.dynamics.wheels.size(); ++corner) {
    if (rec.wheel_mount[corner] <= 0.f) continue;
    const auto& wheel = rec.dynamics.wheels[corner];
    const auto& c = rec.config->wheels[corner].position;
    const Vec3 at = Vec3{c[0], c[1], c[2]} + wheel.bend_offset;
    const double r = (wheel.radius > 0 ? wheel.radius : .31) + .03;
    const double w = (wheel.half_width > 0 ? wheel.half_width : .1) + .03;
    wheel_boxes.push_back({at - Vec3{w, r, r}, at + Vec3{w, r, r}});
  }

  // The hit's energy, from its impulse when the contact gave one, along the
  // push into the car.
  // Against another car, its impulse's energy (|J|^2 / 2m: the pair contact
  // gives the actual impulse). Against the world (a wall, a pole) a share
  // of the car's own kinetic energy along the push (#582): the reconstructed
  // impulse put 40 to 74 % of it into the crush depending on where the
  // contact fell, so cars of the same speed crushed 34 to 81 cm.
  const double energy = deformation * (hit.crush_energy >= 0 ? hit.crush_energy
      : hit.normal_impulse >= 0
      ? hit.normal_impulse * hit.normal_impulse / (2 * body.mass)
      : kWallCrushShare * .5 * body.mass * hit.speed * hit.speed);
  // A push along the car (a wall, another car's front or back) loads its
  // whole end, so the path takes in every member across that face (both
  // rails, both fenders, both wheels); any other push a band 0.3 m round its
  // line. A loose prop (#784) is narrower than the car: always the band.
  const bool lengthwise = hit.crush_energy < 0 && std::abs(normal.normalized().z) > .8;
  // The ground pressing the car's top down (a roll, a landing on the roof)
  // goes through the roof and its pillars into the cabin; the rails and the
  // crush zones carry pushes along the car and from its sides, not this
  // (#583). They sit out this path, their crush kept.
  if (ground_hit && normal.normalized().y < -.3)
    for (auto& member : members)
      if ((member.kind == CrashMember::Kind::Rail && member.name != "roof") || member.kind == CrashMember::Kind::Cabin)
        member.force = 0;
  const double path_radius = lengthwise ? (body.maximum.x - body.minimum.x) * .5 : .3;
  const auto path = physics::crash_load_path(members, local_hit, normal, energy, path_radius,
                                             physics::kGapForce * scale);
  for (const auto& member : members) rec.crash_crushed[member.name] = member.crushed;
  std::array<double, 4> at_wheel{};
  double at_engine = 0;
  for (const auto& share : path.shares) {
    const auto& member = members[share.member];
    // A wheel's strut feels 40 % of what the path hands it (that is all the
    // energy left when the dent reaches the wheel, which the cabin takes
    // too): it is bent at 85 km/h into a wall and fails past about 100.
    if (member.owner <= -10 && member.owner > -14)
      at_wheel[size_t(-10 - member.owner)] += share.energy * .4 * internal;
    // The path hands the engine all the energy left when the dent reaches
    // it, which the cabin then takes too; its mounts feel half of it, so an
    // engine leaves the car only in the hardest hits (about 120 km/h head
    // on), not at 85 km/h into a wall.
    if (member.owner == -2) at_engine += share.energy * .5 * internal;
  }
  if (const char* level = std::getenv("SLRR_CRASH_LOG"); level && std::atoi(level) >= 2)
    for (const auto& member : members)
      std::fprintf(stderr, "[crash-member] %s kind %d box %.2f %.2f %.2f .. %.2f %.2f %.2f force %.0f kN travel %.2f crushed %.2f\n",
                   member.name.c_str(), int(member.kind), member.minimum.x, member.minimum.y, member.minimum.z,
                   member.maximum.x, member.maximum.y, member.maximum.z, member.force / 1000, member.travel,
                   member.crushed);
  if (std::getenv("SLRR_CRASH_LOG")) {
    std::fprintf(stderr, "[crash-path] %.0f kg, %.0f kJ at %.1f m/s at (%.2f %.2f %.2f) along (%.2f %.2f %.2f): depth %.0f mm, cabin %.1f kJ |",
                 body.mass, energy / 1000, hit.speed, local_hit.x, local_hit.y, local_hit.z, normal.x, normal.y, normal.z,
                 path.depth * 1000, path.cabin / 1000);
    for (const auto& share : path.shares)
      std::fprintf(stderr, " %s %.1f kJ %.0f mm @%.2f;", members[share.member].name.c_str(),
                   share.energy / 1000, share.crush * 1000, share.entry);
    std::fprintf(stderr, "\n");
  }

  // The chassis shell dents by the path's depth, round the hit; it cannot go
  // into the engine or the wheels.
  if (deformation > 0 && path.depth > .002) {
    // The chassis shell's own CFG mass, not the assembly's (SLRR_rev
    // vehicle-3d.ts register: mass(root)).
    if (!rec.deformation)
      rec.deformation = std::make_unique<physics::DeformationCage>(
          body.minimum, body.maximum, rec.config->mass);
    std::vector<std::pair<Vec3, Vec3>> obstacles = wheel_boxes;
    if (engine_box) obstacles.push_back({engine_lo, engine_hi});
    rec.deformation->set_obstacles(obstacles);
    // A push along the car (a wall, another car's front or back) presses
    // its whole end in flat; a side or slanted hit dents round the point.
    const Vec3 push = normal.normalized();
    if (lengthwise)
      rec.deformation->crush_flat(local_hit, push, path.depth, (body.maximum.x - body.minimum.x) * .3);
    else
      rec.deformation->crush(local_hit, normal, path.depth, std::clamp(.45 + path.depth, .5, 1.1));
  }
  // Each panel the path went through dents by its own crush; a door stops at
  // the seats, the hood at the engine.
  for (size_t index = 0; index < panels.size(); ++index) {
    auto& p = panels[index];
    auto* part = p.record;
    const auto& m = p.matrix;
    const Vec3 x{m[0], m[1], m[2]}, y{m[4], m[5], m[6]}, z{m[8], m[9], m[10]};
    const Vec3 offset = local_hit - Vec3{m[12], m[13], m[14]};
    const auto contact = panel_contact(*part, {offset.dot(x), offset.dot(y), offset.dot(z)});
    if (p.rigid) {
      // Lights and windows break with the hit's force near them (#577): the
      // glass cracks round the first hit and shatters once its condition is
      // gone, shedding shards; the part stays on (a light's housing, a
      // window's frame) and a broken lamp goes dark (part_lamp_power).
      const bool was_shattered = part->glass_shattered;
      std::string file = std::filesystem::path(part->config->source).stem().string();
      std::transform(file.begin(), file.end(), file.begin(),
                     [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      const bool windscreen = glass_laminated(file);
      const bool lens = file.find("light") != std::string::npos;
      // Each hit takes condition by its speed past 2 m/s near the glass: a
      // lens is gone past about 6 m/s, a window past 8; hits add up. A
      // windscreen is laminated: it crazes but never falls out.
      const double speed = hit.speed * std::clamp(1 - contact.distance / .65, 0., 1.);
      // Its CFG `damage` (#793) divides the loss, against a stock lens's
      // 0.10: a rally lamp (0.33) takes 3.3 times the hit, a mirror (0.20)
      // twice. Without the line (windows) the host's rate stands.
      double take = speed > 2 ? (speed - 2) / (lens || p.trinket ? 4.0 : 6.0) * internal *
                                    part->config->damage_scale(.10f) : 0.0;
      const double struck = take;
      // A pane also breaks when the body round it is bent out of shape: the
      // dent's spread across its corners (its own move taken out), from 1.5
      // cm; 9 cm is all of it. The crack starts at the most bent corner.
      Vec3 crack_at = contact.point;
      double pushed = 0;  // how far the body under it was pushed in
      if (rec.deformation && contact.maximum.x >= contact.minimum.x) {
        std::array<Vec3, 8> corner{}, moved{};
        Vec3 mean;
        for (int k = 0; k < 8; ++k) {
          corner[k] = {k & 1 ? contact.maximum.x : contact.minimum.x, k & 2 ? contact.maximum.y : contact.minimum.y,
                       k & 4 ? contact.maximum.z : contact.minimum.z};
          const Vec3 in_chassis = Vec3{m[12], m[13], m[14]} + x * corner[k].x + y * corner[k].y + z * corner[k].z;
          moved[k] = rec.deformation->displacement(in_chassis);
          mean += moved[k] / 8.0;
          pushed = std::max(pushed, moved[k].length());
        }
        double spread = 0;
        int worst = 0;
        for (int k = 0; k < 8; ++k)
          if ((moved[k] - mean).length() > spread) {
            spread = (moved[k] - mean).length();
            worst = k;
          }
        const double bent = std::clamp((spread - .015) / .075, 0.0, 1.0) * internal;
        if (const char* level = std::getenv("SLRR_CRASH_LOG"); level && std::atoi(level) >= 2)
          std::fprintf(stderr, "[glass-frame] %s spread %.3f m\n", file.c_str(), spread);
        if (bent > 1 - part->state.tear) {
          take = std::max(take, bent - (1 - part->state.tear));
          crack_at = panel_contact(*part, corner[worst]).point;
        }
      }
      // The cabin's glass also breaks when the cabin takes the hit's rest
      // (#576 path): the pillars and the roof buckle. From 15 kJ; 215 kJ
      // is all of it; the windscreen takes it fully, a side window 60 %.
      if (!lens) {
        const double cabin = std::clamp((path.cabin - 15e3) / 200e3, 0.0, 1.0) * internal * (windscreen ? 1.0 : .6);
        if (cabin > 1 - part->state.tear) take = std::max(take, cabin - (1 - part->state.tear));
      }
      // A fragile exterior part has no glass: the hit near it takes its
      // condition, and it comes off at zero or with the body it sits on, as
      // a light.
      if (p.trinket) {
        if (part->state.tear <= 0) continue;
        part->state.tear = float(std::max(0.0, part->state.tear - struck));
        if (part->state.tear <= 0 || pushed > .2) {
          part->state.tear = 0;
          released.push_back(p.object);
        }
        p.object->fields["tear"] = Value::make_float(part->state.tear);
        if (std::getenv("SLRR_CRASH_LOG") && struck > 0)
          std::fprintf(stderr, "[fragile] %s condition %.2f (damage %.2f, hit %.1f m/s)%s\n", file.c_str(),
                       part->state.tear, part->config->damage, speed,
                       part->state.tear <= 0 ? ", torn off" : "");
        continue;
      }
      // A light comes off with the body it sits in: when that is pushed in
      // past 20 cm, or the light itself is struck past 14 m/s. Its glass
      // shatters first.
      if (lens && (pushed > .2 || speed > 14)) {
        if (!part->glass_shattered) {
          if (!(part->glass_crack > 0)) part->glass_impact = crack_at;
          part->glass_crack = 1;
          part->glass_shattered = true;
          part->state.tear = 0;
          p.object->fields["tear"] = Value::make_float(0.f);
          show_glass(*part);
          throw_glass(rec, p.object, *part, hit, true, file);
        }
        released.push_back(p.object);
        if (std::getenv("SLRR_CRASH_LOG"))
          std::fprintf(stderr, "[glass] %s torn off (body pushed in %.2f m, hit %.1f m/s)\n", file.c_str(), pushed,
                       speed);
        continue;
      }
      if (was_shattered || !(take > 0)) continue;
      const float before = part->state.tear;
      part->state.tear = float(std::clamp(before - take, windscreen ? .02 : 0.0, 1.0));
      p.object->fields["tear"] = Value::make_float(part->state.tear);
      const float crack = std::clamp((1.f - part->state.tear) * 1.2f, 0.f, 1.f);
      if (part->state.tear >= before || crack < .08f) continue;
      if (!(part->glass_crack > 0)) {
        part->glass_impact = crack_at;
        part->glass_seed = float(std::fmod(std::abs(crack_at.x * 131.7 + crack_at.y * 71.3 +
                                                    crack_at.z * 17.9), 97.0));
      }
      part->glass_crack = std::max(part->glass_crack, crack);
      part->glass_shattered = part->state.tear <= 0;
      show_glass(*part);
      throw_glass(rec, p.object, *part, hit, part->glass_shattered, file);
      if (std::getenv("SLRR_CRASH_LOG"))
        std::fprintf(stderr, "[glass] %s %s (condition %.2f, crack %.2f)\n", file.c_str(),
                     part->glass_shattered ? "shattered" : "cracked", part->state.tear, part->glass_crack);
      continue;
    }
    double crush = 0, panel_energy = 0;
    for (const auto& share : path.shares)
      if (members[share.member].owner == int(index)) {
        crush += share.crush;
        panel_energy += share.energy;
      }
    if (p.radiator && crush > 0) {
      // Its cooling falls with the share of its depth crushed; crushed
      // through and pushed 15 cm on into the engine bay, it comes off.
      double crushed = 0, entry = 0;
      for (const auto& member : members)
        if (member.owner == int(index)) crushed = member.crushed;
      for (const auto& share : path.shares)
        if (members[share.member].owner == int(index)) entry = share.entry;
      const bool torn = crushed >= kRadiatorTravel * .9 && path.depth > entry + kRadiatorTravel + .15;
      const float before = part->state.tear;
      part->state.tear = std::min(before, float(std::clamp(1 - crushed / kRadiatorTravel, 0.0, 1.0)));
      p.object->fields["tear"] = Value::make_float(part->state.tear);
      if (before > 0 && rec.dynamics.drive.radiator_cooling > 0)
        rec.dynamics.drive.radiator_cooling *= part->state.tear / before;
      if (torn) released.push_back(p.object);
      if (std::getenv("SLRR_CRASH_LOG"))
        std::fprintf(stderr, "[radiator] crushed %.0f mm, condition %.2f%s\n", crushed * 1000, part->state.tear,
                     torn ? ", torn off" : "");
    }
    if (deformation <= 0 || crush < .002) continue;
    if (!part->deformation) {
      Vec3 mount;
      for (const auto& slot : part->config->slots)
        if (slot.id == p.own_slot) {
          mount = {slot.pose.position[0], slot.pose.position[1], slot.pose.position[2]};
          break;
        }
      part->deformation = std::make_unique<physics::DeformationCage>(
          contact.minimum, contact.maximum, std::max(2.f, part->config->mass), mount, p.hood);
    }
    // The hard parts behind it, in the panel's frame.
    std::vector<std::pair<Vec3, Vec3>> obstacles;
    const auto into_panel = [&](Vec3 a, Vec3 b) {
      Vec3 out_lo{1e9, 1e9, 1e9}, out_hi = -out_lo;
      for (int k = 0; k < 8; ++k) {
        const Vec3 c = Vec3{k & 1 ? b.x : a.x, k & 2 ? b.y : a.y, k & 4 ? b.z : a.z} - Vec3{m[12], m[13], m[14]};
        const Vec3 q{c.dot(x), c.dot(y), c.dot(z)};
        out_lo = {std::min(out_lo.x, q.x), std::min(out_lo.y, q.y), std::min(out_lo.z, q.z)};
        out_hi = {std::max(out_hi.x, q.x), std::max(out_hi.y, q.y), std::max(out_hi.z, q.z)};
      }
      obstacles.push_back({out_lo, out_hi});
    };
    if (p.door)
      for (const auto& seat : seats) into_panel(seat.first, seat.second);
    if (p.hood && engine_box) into_panel(engine_lo, engine_hi);
    for (const auto& [lo, hi] : wheel_boxes) into_panel(lo, hi);
    part->deformation->set_obstacles(obstacles);
    const Vec3 panel_normal{normal.dot(x), normal.dot(y), normal.dot(z)};
    panel_cages_pending = true;
    part->deformation->crush(contact.point, panel_normal, crush, std::clamp(.3 + crush, .35, .8));
    // The mounts feel the panel's share of the hit.
    (void)panel_energy;
  }
  damage_wheel_mounts(rec, body, hit, local_hit, at_wheel, released);
  damage_engine_mount(chassis, rec, body, hit, at_engine, released);
}

// Bounds of the visible shells of `root`'s installed subtree, in root's frame.
bool subtree_shell_bounds(Object* root, physics::Vec3& lo, physics::Vec3& hi) {
  using physics::Vec3;
  lo = {1e30, 1e30, 1e30};
  hi = -lo;
  bool any = false;
  const auto inverse = part_matrix_inverse_rigid(world_matrix(root));
  for (const auto& item : part_installed_tree(root)) {
    const auto* part = record(item.object);
    if (!part) continue;
    const auto relative = part_matrix_multiply(inverse, world_matrix(item.object));
    for (auto* render : part->renders) {
      const auto* node = gameref_get(render);
      if (!node || node->light_flags || node->empty) continue;
      const auto mesh = node->deformed_geometry && node->deformed_type == node->type_id
                            ? node->deformed_geometry
                            : scene_instances_geometry(static_cast<uint32_t>(node->type_id));
      if (!mesh) continue;
      const auto m = part_matrix_multiply(relative, node_local(render));
      const double scale = mesh->position_scale;
      for (size_t i = 0; i + 2 < mesh->positions.size(); i += 3) {
        const double px = mesh->positions[i] * scale, py = mesh->positions[i + 1] * scale,
                     pz = mesh->positions[i + 2] * scale;
        const Vec3 p{m[0] * px + m[4] * py + m[8] * pz + m[12],
                     m[1] * px + m[5] * py + m[9] * pz + m[13],
                     m[2] * px + m[6] * py + m[10] * pz + m[14]};
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        any = true;
      }
    }
  }
  return any && lo.finite() && hi.finite();
}

void detach_panel(Object* part, Record& rec, Object* chassis, Record& vehicle) {
  using physics::Vec3;
  const auto* chassis_node = gameref_get(chassis);
  auto* node = gameref_get(part);
  PartMatrix frame, parent_frame;
  if (!chassis_node || !node || !chassis_node->parent ||
      !scene_instances_script_matrix(part, frame.data()) ||
      !scene_instances_script_matrix(chassis_node->parent, parent_frame.data()))
    return;
  // The loose body spans the whole subtree that breaks off (a rim carries its
  // tyre) and keeps that subtree's own mass distribution.
  Vec3 lo, hi;
  if (!subtree_shell_bounds(part, lo, hi)) {
    const auto bounds = panel_contact(rec, {});
    if (bounds.distance > 1e4) return;
    lo = bounds.minimum;
    hi = bounds.maximum;
  }
  bool wheel = false;
  if (const auto* parent = record(rec.state.parent))
    for (const auto& slot : parent->config->slots)
      if (slot.id == rec.state.parent_slot)
        wheel = slot.type >= 101 && slot.type <= 104;
  const auto distribution = subtree_mass_properties(part);
  // SLRR_rev 77b0fb6 vehiclePartMass: a part on a wheel slot weighs at least
  // 14 kg (stock rims and tyres carry no body). Other parts keep the 2 kg floor.
  const double mass = std::max(wheel ? 14. : 2., distribution.mass);
  const Vec3 padding{.005, .005, .005};
  Vec3 center = (lo + hi) * .5, moments;
  if (!distribution.empty()) {
    const Vec3 c = distribution.center;
    center = {std::clamp(c.x, lo.x, hi.x), std::clamp(c.y, lo.y, hi.y),
              std::clamp(c.z, lo.z, hi.z)};
    moments = distribution.moments() * (mass / distribution.mass);
    // Point-like bodies (a 0.1 m sphere on a large part) would leave the loose
    // body spinning on every contact; keep the box of the visible bounds then.
    const Vec3 s = hi - lo;
    if (moments.x < .05 * mass * (s.y * s.y + s.z * s.z) / 12 ||
        moments.y < .05 * mass * (s.x * s.x + s.z * s.z) / 12 ||
        moments.z < .05 * mass * (s.x * s.x + s.y * s.y) / 12)
      moments = {};
  }
  void* const world_parent = chassis_node->parent;
  auto& loose = loose_panels[rec.created];
  loose.part = part;
  loose.vehicle = gameref_make_live(chassis);
  auto& body = loose.body;
  if (!initialize_loose_body(body, mass, lo - padding, hi + padding, center, &frame,
                             rec.state.resource, moments)) {
    loose_panels.erase(rec.created);
    return;
  }
  const auto& carrier = vehicle.dynamics.body;
  loose.carrier_frame = carrier.frame();
  body.velocity = carrier.point_velocity(body.position);
  body.set_omega(carrier.omega());
  if (part == vehicle.engine_release) {
    // A failed engine mount: the engine keeps its pre-impact velocity.
    if (vehicle.engine_release_velocity.finite())
      body.velocity = vehicle.engine_release_velocity;
    vehicle.engine_release = nullptr;
    vehicle.engine_lost = true;
    loose.exit_ticks = physics::VehicleDynamics::frequency;
  }
  if (runtime)
    for (const auto& descendant : part_installed_tree(part))
      runtime->invoke_by_name(chassis->class_name, "rempart",
          {Value::make_obj(chassis), Value::make_obj(descendant.object)}, false);
  ++tree_revision;
  ++vehicle.tree_revision;
  if (auto* parent = record(rec.state.parent))
    parent->children.erase(rec.state.parent_slot);
  rec.state.parent = nullptr;
  rec.state.parent_slot = rec.state.own_slot = 0;
  rec.state.tear = 0;
  part->fields["tear"] = Value::make_float(0);
  gameref_set_parent(part, world_parent);
  const auto local = part_matrix_multiply(part_matrix_inverse_rigid(parent_frame), frame);
  node = gameref_get(part);
  std::copy(local.begin(), local.end(), node->local_matrix);
  node->matrix_override = true;
  relink_assembly(chassis);
  refresh_chassis(chassis);
}

// Static scene response of a loose body after integration: one sphere sweep of
// its travel against walls, then floor support under its eight corners.
struct SceneSupport {
  bool penetrating = false;  // a corner was below the floor and was pushed out
  bool touching = false;     // a corner is within 1 cm of the floor afterwards
};
SceneSupport collide_loose_with_scene(physics::RigidBody& body, physics::Vec3 before,
                                      void* self) {
  using physics::Vec3;
  const Vec3 movement = body.position - before;
  const Vec3 size = body.maximum - body.minimum;
  const float radius = static_cast<float>(std::clamp(std::min({size.x, size.y, size.z}) * .5,
                                                     .03, .2));
  const float from[] = {float(before.x), float(before.y), float(before.z)};
  const float delta[] = {float(movement.x), float(movement.y), float(movement.z)};
  SceneSphereHit wall;
  if (scene_instances_sweep_sphere(from, delta, radius, wall, .65f)) {
    const Vec3 normal{wall.normal[0], wall.normal[1], wall.normal[2]};
    body.position = before + movement * wall.fraction + normal * .002;
    body.contact(body.position - normal * radius, normal);
  }
  double depth = 0;
  double clearance = std::numeric_limits<double>::infinity();
  Vec3 correction;
  for (const auto& point : body.corners()) {
    SceneFloorHit floor;
    if (!scene_instances_sample_floor(float(point.x), float(point.z),
        float(std::max(before.y, body.position.y) + .25), self, floor)) continue;
    const double overlap = floor.height - point.y;
    clearance = std::min(clearance, -overlap);
    if (overlap <= 0) continue;
    const Vec3 normal{floor.normal[0], floor.normal[1], floor.normal[2]};
    body.contact(point, normal, .12, .75);
    if (overlap > depth) {
      depth = overlap;
      correction = normal;
    }
  }
  if (depth > 0) body.position += correction * (depth + .001);
  // The push-out leaves the body 1 mm clear, so it alternates between ticks
  // in and out of contact while it rests.
  return {depth > 0, depth > 0 || clearance < .01};
}

// At the 60 Hz loose-body step gravity alone adds 0.16 m/s per tick, and the
// single-pass corner contacts leave a resting body jittering, rocking and
// creeping at 0.1-0.3 m/s. A car panel tolerates it; a map object or a script
// body would stay awake, and so live, forever. Instead of its instantaneous
// speed, count the ticks it stays on the ground within 5 cm of where it began
// to slow down. Returns the updated quiet tick count.
unsigned map_object_quiet_ticks(const physics::RigidBody& body, bool free, unsigned quiet,
                                physics::Vec3& anchor) {
  if (!free || body.velocity.dot(body.velocity) > .25) return 0;
  if (!quiet) anchor = body.position;
  const auto drift = body.position - anchor;
  return drift.dot(drift) < .0025 ? quiet + 1 : 0;
}

}  // namespace

Object* part_add_dynamic_native(const PartConfig& config,
                                const std::vector<PartRender>& renders,
                                const PartMatrix& world, void* parent, int32_t seed) {
  if (!runtime || !parent || !finite_frame(world) ||
      invalid_dynamic_types.contains(config.resource)) return nullptr;
  // Mass and centre from the collision bodies; nocollision bodies do not move
  // the object.
  double mass = 0.0;
  physics::Vec3 center;
  for (const auto& body : config.bodies) {
    if (!body.collision || !(body.mass > 0.f)) continue;
    mass += body.mass;
    center = center + physics::Vec3{body.pose.position[0], body.pose.position[1],
                                    body.pose.position[2]} * body.mass;
  }
  if (!(mass > 0.0)) return nullptr;
  auto* node = runtime->new_object("java.util.resource.RenderRef");
  if (!node) return nullptr;
  auto& rec = records[node];
  rec.created = ++records_created;
  car_list_dirty = light_list_dirty = true;
  auto dynamic_config = std::make_shared<PartConfig>(config);
  dynamic_config->native_kind = "native_dynamic";
  rec.config = std::move(dynamic_config);
  rec.state.object = node;
  rec.state.resource = config.resource;
  rec.published_frame = world;
  const auto& physical = part_collision_mesh(rec);
  if (physical.indices.empty()) {
    records.erase(node);
    car_list_dirty = light_list_dirty = true;
    std::fprintf(stderr, "[part] dynamic native has no collision geometry: %s\n",
                 config.name.c_str());
    return nullptr;
  }

  std::vector<PartMatrix> offsets;
  std::vector<PartRender> slots = renders;
  if (slots.empty()) {
    PartRender render;
    render.resource = config.render;
    render.pose = config.render_pose;
    slots.push_back(render);
  }
  for (const auto& render : slots) {
    auto* render_node = &render == &slots.front()
                            ? node
                            : runtime->new_object("java.util.resource.RenderRef");
    if (!render_node) continue;
    auto* state = gameref_upsert(render_node, GameRefKind::RenderRef);
    if (!state) continue;
    rec.renders.push_back(render_node);
    offsets.push_back(part_pose_matrix(render.pose));
    state->dynamic_native = true;
    state->script = render_node;
    state->class_name = render_node->class_name;
    state->alias = config.name.empty() ? "dynamic_native" : config.name;
    const uint32_t resource = render.variants.empty()
                                  ? render.resource
                                  : render.variants[static_cast<size_t>(seed) % render.variants.size()];
    gameref_set_type(*state, static_cast<int32_t>(resource));
    if (!render.colors.empty())
      state->color = render.colors[static_cast<size_t>(seed) % render.colors.size()];
    const auto local = part_matrix_multiply(world, part_pose_matrix(render.pose));
    std::copy(local.begin(), local.end(), state->local_matrix);
    state->matrix_override = true;
    state->empty = false;
    render_node->fields["id"] = Value::make_int(static_cast<int32_t>(resource));
    gameref_set_parent(render_node, parent);
  }

  // A flat collision body (a sign board) has no extent on one axis; the
  // rigid body needs some, as detach_panel also pads.
  const physics::Vec3 padding{.005, .005, .005};
  const physics::Vec3 lo = physics::Vec3{physical.info.bbox_min[0], physical.info.bbox_min[1],
                                         physical.info.bbox_min[2]} - padding;
  const physics::Vec3 hi = physics::Vec3{physical.info.bbox_max[0], physical.info.bbox_max[1],
                                         physical.info.bbox_max[2]} + padding;
  if (!lo.finite() || !hi.finite()) {
    for (auto* render : rec.renders)
      if (render != node) gameref_remove(render);
    records.erase(node);
    car_list_dirty = light_list_dirty = true;
    gameref_remove(node);
    return nullptr;
  }
  auto& loose = loose_panels[rec.created];
  loose.part = node;
  if (!initialize_loose_body(loose.body,mass,lo,hi,center/mass,nullptr,config.resource)) {
    invalid_dynamic_types.insert(config.resource);
    loose_panels.erase(rec.created);
    part_destroy(node);
    return nullptr;
  }
  loose.render_offsets = std::move(offsets);
  loose.vehicle = controlled_vehicle;
  loose.quiet_ticks = physics::VehicleDynamics::frequency / 2;
  if (auto* chassis = part_controlled_chassis()) {
    if (auto* vehicle = record(chassis))
      loose.carrier_frame = vehicle->dynamics.body.frame();
    else
      loose.carrier_frame = world;
  } else {
    loose.carrier_frame = world;
  }
  return node;
}

namespace {
// A promoted map prop at rest this far beyond car reach becomes scenery again.
constexpr double kSettleDistance = 40.0;
// A resting body's corner contacts jitter its speed by 0.1-0.3 m/s a step
// (see map_object_quiet_ticks): that is no collision to hear.
constexpr double kSoundSpeedChange = .5;
// One that is still moving out there after this long (fell off the map, keeps
// rolling) goes back to where the map placed it, and so does one below this.
unsigned lost_ticks_limit() { return physics::VehicleDynamics::frequency * 10; }
constexpr double kLostHeight = -500.0;

// A body released from deep inside the car starts overlapping its collision
// shell, where the corner sweeps cannot separate it cleanly: the engine would
// shove the car with its whole momentum. It skips the car contacts while any
// of its corners is still inside the car's bounds, for at most one second.
bool leaving_carrier(const physics::RigidBody& body, const physics::RigidBody& car) {
  for (const auto& corner : body.corners()) {
    const auto p = car.center + car.orientation.inverse_rotate(corner - car.position);
    if (p.x > car.minimum.x && p.x < car.maximum.x && p.y > car.minimum.y &&
        p.y < car.maximum.y && p.z > car.minimum.z && p.z < car.maximum.z)
      return true;
  }
  return false;
}

// ---- Physics thread (#203) ------------------------------------------------
// part_physics_begin prepares one batch with the host ticks owed for the
// frame and hands it to the physics thread, which integrates it while the
// host renders; part_physics_end joins it and commits the results. A batch
// owns a copy of every body it integrates and of the inputs they need, taken
// while the host owns everything. On the physics thread it reads only those
// copies and the scene collision prepared for it: never the VM, GameRef,
// records, audio or bgfx. GameRef publication, damage, scene changes and
// loose-body lifetimes wait for the commit, which applies them in solver order.

bool contact_visible(Object* chassis, float* fade) {
  unsigned depth = 0;
  for (void* key = chassis; key && ++depth <= 128;) {
    const auto* node = gameref_get(key);
    if (!node || node->empty || node->streamed_hidden) return false;
    if (fade) *fade *= node->fade;
    if (key == scene_instances_world()) return true;
    if (node->flags & (kWorldTreeRoot | kWorldTreeLeaf)) return false;
    key = node->parent;
  }
  return false;
}

// A car shell for loose and free body contacts (collide_loose_with_car).
struct SimShell {
  const ScxGeometry* mesh = nullptr;
  PartMatrix relative{};  // the part in its chassis's script frame
};

struct SimCar {
  // A car moved by its owner (traffic on its lane, a replay), #620: a contact
  // body that keeps its pose and velocity, as if of far greater mass, and
  // takes the damage of its hits. The solver never steps it.
  bool kinematic = false;
  Object* chassis = nullptr;
  Record* rec = nullptr;  // for the host only, before and after the batch
  uint64_t incarnation = 0;
  int32_t live_id = 0;
  uint32_t resource = 0;
  bool controlled = false;
  bool configured = false;  // configure_drive ran for the first tick
  PartMatrix parent{}, world{}, local{};  // `local`/`world`: last publication
  physics::VehicleDynamics dynamics;
  // The record fields the solver changes; the commit copies them back.
  bool ready = false, released = false, suspended = false, pending = false;
  bool fault_reported = false, engine_running = false, render_blend = false;
  unsigned quiet_ticks = 0;
  physics::Vec3 render_from_position;
  physics::Quaternion render_from_orientation;
  WheelDraw wheel_draw;
  double nitro_remaining = 0, nitro_capacity = 0, nitro_rate = 0;
  float nitro_input = 0;
  bool nitro_requested = false, nitro_active = false, nitro_flame = false;
  uint32_t nitro_random = 1;
  float steering_input = 0, steering_request = 0, steering_correction = 0;
  physics::Vec3 cockpit_offset;
  float head_steer = 0, head_acceleration = 0, head_velocity = 0;
  DriveRefresh drive;
  SteeringGeometry steering;
  SteeringInput steer;
  std::array<physics::Vec3, 4> probe_shift{};
  std::vector<SimShell> shells;
  std::shared_ptr<SceneFloorPatch> floor_patch;  // the record's
  // Distant traffic (#380): steps once every `stride` solver steps, as one
  // merged step; set by prepare_batch, back to 1 after a car contact.
  unsigned stride = 1;
  // This substep's contact list entry.
  bool listed = false;
  physics::RigidBody previous;
  float mileage = 0;
  // Results.
  unsigned steps = 0;  // solver steps, for the crush cage
  int publish = 0;     // 1: chassis frame, 2: with the running gear (dynamics_sync)
  bool fault = false, fault_was_ready = false;  // stepping failed
  PartMatrix fault_local{};
  bool contact_fault = false;
  std::string message;
};

struct SimImpact {
  size_t car = 0;
  physics::VehicleDynamics::Impact hit;
  physics::RigidBody body;  // the chassis when it was hit
  size_t other = SIZE_MAX;  // the batch car it hit, for car pairs
};

// The CFG `material` collision sound of a loose or free body and its force
// (#336), and the hardest hit of the batch: mass times the speed change of
// one step.
struct SimSound {
  uint32_t id = 0;
  double threshold = 0, impulse = 0;
  physics::Vec3 point;
  void hit(double mass, const physics::Vec3 &change, const physics::Vec3 &at) {
    const double speed = change.length();
    if (!id || speed < kSoundSpeedChange || !(mass * speed > impulse)) return;
    impulse = mass * speed;
    point = at;
  }
};

struct SimLoose {
  BodyPose from;
  Object* part = nullptr;
  uint64_t created = 0;
  uint32_t resource = 0;
  bool native_dynamic = false;
  PartMatrix parent_frame{};
  physics::RigidBody body;
  int32_t vehicle = 0;
  unsigned quiet_ticks = 0, far_awake_ticks = 0, exit_ticks = 0;
  physics::Vec3 rest_anchor;
  // The car a released engine is leaving: a batch car, or its prepared body.
  int carrier = -1;
  bool carrier_fixed = false;
  physics::RigidBody carrier_body;
  enum class End : uint8_t { None, Settle, Lost, Fault } end = End::None;
  bool published = false;
  PartMatrix local{}, end_frame{};
  std::string message;
  // This solver step's start, for the body pair sweep (#336); set when the
  // body was advanced or touched this step.
  physics::RigidBody step_start;
  bool stepped = false;
  SimSound sound;
};

struct SimFree {
  BodyPose from;
  void* key = nullptr;
  int32_t live_id = 0;
  PhysicsShape shape = PhysicsShape::None;
  PartMatrix parent_frame{};
  physics::RigidBody body;
  unsigned quiet_ticks = 0;
  physics::Vec3 rest_anchor;
  std::array<float, 3> pos{}, ypr{};  // last publication
  std::array<float, 6> motion{};
  bool published = false, disabled = false;
  std::string message;
  physics::RigidBody step_start;  // as SimLoose's (#336)
  bool stepped = false;
  SimSound sound;
};

struct ContactSphere {
  physics::Vec3 center;
  double radius = 0;
};

// One loose or free body in sim_body_pairs' sweep (#336).
struct SimPairBody {
  physics::RigidBody* body = nullptr;
  const physics::RigidBody* start = nullptr;
  SimLoose* loose = nullptr;
  SimFree* free = nullptr;
  physics::Vec3 center;
  double radius = 0;
  size_t order = 0;
  bool awake = false, touched = false;
};

// A car's terms for sim_near, computed once (#634).
struct SimReach {
  physics::Vec3 position;
  double extent = 0, speed = 0;
  bool live = false, kinematic = false;
};

struct SimBatch {
  unsigned ticks = 0;
  std::vector<unsigned> step_count, step_base;  // solver steps per host tick (#380)
  unsigned solver_steps = 0;
  // Cursor of simulate_step. An open batch (free-running thread, #380) has no
  // planned length: each host tick is one solver step, appended as it runs.
  bool open = false;
  unsigned tick = 0, substep = 0, steps_done = 0;
  unsigned horizon_steps = 0;  // open batch: steps expected before the next sync
  std::vector<size_t> vehicles;  // listed contacts in live ID order
  bool full_contact_order = false;  // every car listed with a distinct ID
  // The cars a solver step advances, and what each one's step leaves for the
  // batch; merged in car order after the step team returns.
  struct StepOut {
    std::vector<SimImpact> impacts;
    std::vector<WakeBox> wake;
  };
  std::vector<size_t> stepping;
  std::vector<StepOut> step_out;
  std::vector<ContactSphere> spheres;
  std::vector<SimCar> cars;
  std::vector<SimLoose> loose;
  std::vector<SimFree> free;
  std::vector<SimReach> reach;  // sim_loose_bodies' scratch (#634)
  std::vector<SimPairBody> pair_bodies;  // sim_body_pairs' scratch (#336)
  std::vector<SimImpact> impacts;
  std::vector<WakeBox> wake;
  std::vector<size_t> loose_ended;  // loose bodies that left the batch, in order
  int64_t thread_ticks = 0;         // physics-thread time for the frame profiler
  physics::Wind wind;               // world_wind, and wind_clock at the first tick
  double wind_time = 0;
  physics::Water water;             // the map's water (#748), copied at prepare
  // Slipstream (#549): the moving cars at the batch's start, whose wakes
  // drag the air along behind them.
  struct AirWake {
    size_t car = 0;
    physics::Vec3 position, velocity;
    double half_width = 1;
  };
  std::vector<AirWake> slipstream;
};

// The air a car's wake carries (#549): behind a car moving at v the air
// follows it at a share of v, 35 % close behind, fading over 15 m along the
// wake and across a wake as wide as the car, spreading 5 cm per metre. A
// car in it meets slower air: less drag (a third less two lengths behind),
// and less downforce and lift. The strongest wake counts.
physics::Vec3 slipstream_air(const SimBatch& batch, size_t index) {
  const auto& me = batch.cars[index].dynamics.body;
  physics::Vec3 best;
  double best_share = 0;
  for (const auto& wake : batch.slipstream) {
    if (wake.car == index) continue;
    const double speed = wake.velocity.length();
    if (!(speed > 5)) continue;
    const physics::Vec3 direction = wake.velocity / speed;
    const physics::Vec3 offset = wake.position - me.position;
    const double behind = offset.dot(direction);
    if (behind < 1 || behind > 40) continue;
    const double across = (offset - direction * behind).length();
    const double width = wake.half_width + .05 * behind;
    const double share = .35 * std::exp(-behind / 15) * std::exp(-(across * across) / (width * width));
    if (share > best_share) {
      best_share = share;
      best = wake.velocity * share;
    }
  }
  return best;
}

bool sim_live(const SimCar& car) { return car.ready && !car.fault_reported; }

// Multi-rate traffic (#380). In a free-running batch, native traffic farther
// than kCoarseDistance from the controlled car steps at about 125 Hz, and
// beyond kFarDistance at about 60 Hz: one merged VehicleDynamics step every
// `stride` solver steps, its phase spread over the cars. A car contact puts
// both cars back on every step. The Physics Lab gives the same handling at
// 125 Hz and stable, less accurate driving at 60 Hz.
constexpr double kCoarseDistance = 60, kFarDistance = 150;
unsigned traffic_stride(double distance) {
  const unsigned hz = distance > kFarDistance ? 60 : distance > kCoarseDistance ? 125 : 0;
  return hz ? std::max(1u, physics::VehicleDynamics::frequency / hz) : 1;
}
uint64_t solver_step_clock = 0;  // solver steps run, for the coarse phase

// Bounding sphere of a contact car over this step's sweep, for the pair
// broadphase: the box centre, and the box half-diagonal plus the step's travel.
ContactSphere contact_sphere(const SimCar& car) {
  const auto& body = car.dynamics.body;
  const physics::Vec3 local_center = body.minimum * .5 + body.maximum * .5;
  return {body.position + body.orientation.rotate(local_center - body.center),
          (body.maximum * .5 - body.minimum * .5).length() +
              (body.position - car.previous.position).length()};
}

std::string phys_message(const char* what, uint32_t resource, const char* reason) {
  char line[512];
  std::snprintf(line, sizeof(line), "[phys] %s type=0x%x: %s\n", what, resource, reason);
  return line;
}

void sim_suspend_contact(SimCar& car, const char* reason) {
  if (!car.fault_reported)
    car.message += phys_message("suspended contact chassis", car.resource, reason);
  car.fault_reported = true;
  car.suspended = true;
  car.pending = car.ready = false;
  car.engine_running = car.render_blend = false;
  car.dynamics.body.velocity = car.dynamics.body.momentum = {};
  car.dynamics.reset_clock();
  car.dynamics.reset_drive();
  car.contact_fault = true;
}

bool sim_near(const physics::RigidBody& body, const SimCar& vehicle, double padding = 0) {
  const auto& car = vehicle.dynamics.body;
  const auto gap = body.position - car.position;
  const double reach = ((car.maximum - car.minimum).length() +
                         (body.maximum - body.minimum).length()) * .5 + 1 + padding +
      (car.velocity.length() + body.velocity.length()) * physics::VehicleDynamics::timestep * 2;
  return gap.dot(gap) < reach * reach;
}

// sim_near with a car's terms computed once (#634). sim_near takes the
// length of the car's extent and of its velocity on every call; the loose
// bodies of a solver step called it three times per car and body, for every
// car of the batch. The same arithmetic in the same order, so the same
// results.
SimReach sim_reach(const SimCar& car) {
  const auto& body = car.dynamics.body;
  return {body.position, (body.maximum - body.minimum).length(), body.velocity.length(),
          sim_live(car), car.kinematic};
}
bool sim_near(const physics::RigidBody& body, double extent, double speed, const SimReach& car,
              double padding = 0) {
  const auto gap = body.position - car.position;
  const double reach = (car.extent + extent) * .5 + 1 + padding +
      (car.speed + speed) * physics::VehicleDynamics::timestep * 2;
  return gap.dot(gap) < reach * reach;
}

// What dynamics_sync publishes, checked as it checks it.
void sim_publish(SimCar& car, bool running_gear) {
  const auto world = car.dynamics.body.frame();
  const auto local = part_matrix_multiply(part_matrix_inverse_rigid(car.parent), world);
  if (!finite_frame(local)) throw std::runtime_error("non-finite chassis publication frame");
  script_motion(car.dynamics.body, car.parent);
  car.local = local;
  car.world = world;
  car.publish = std::max(car.publish, running_gear ? 2 : 1);
}

physics::VehicleDynamics::Impact body_pair_impact(
    const physics::RigidBody& before, const physics::RigidBody& after,
    physics::Vec3 point, physics::Vec3 normal, double impulse, double closing) {
  // Translate a finite-mass impulse into this body's equivalent wall severity
  // for legacy deformation/wear, while mounts consume the actual impulse.
  const auto arm = point - after.position;
  const double inverse_mass = 1 / before.mass +
      normal.dot(before.inverse_world_inertia(arm.cross(normal)).cross(arm));
  physics::VehicleDynamics::Impact hit{point, normal,
      impulse * inverse_mass / (closing > .8 ? 1.08 : 1)};
  hit.normal_impulse = impulse;
  hit.pre_velocity = before.velocity;
  hit.pre_omega = before.omega();
  hit.has_pre_motion = true;
  return hit;
}

// Damage for the host; impacts below 2 m/s change nothing there.
void sim_impact(SimBatch& batch, size_t car, const physics::VehicleDynamics::Impact& hit,
                size_t other = SIZE_MAX) {
  if (!(hit.speed < 2)) batch.impacts.push_back({car, hit, batch.cars[car].dynamics.body, other});
}

// SLRR_rev triangle-surface.ts. Sweep in the carrier's moving frame so a
// stationary fragment can also be hit by the car.
bool collide_loose_with_car(physics::RigidBody& body,
                            const std::array<physics::Vec3, 8>& previous,
                            physics::Vec3 before, SimCar& vehicle,
                            const PartMatrix& previous_carrier,
                            physics::VehicleDynamics::Impact& car_hit) {
  using physics::Vec3;
  constexpr double radius = .035;
  const auto transform = [](const PartMatrix& frame, Vec3 p, double w) {
    return Vec3{frame[0] * p.x + frame[4] * p.y + frame[8] * p.z + frame[12] * w,
                frame[1] * p.x + frame[5] * p.y + frame[9] * p.z + frame[13] * w,
                frame[2] * p.x + frame[6] * p.y + frame[10] * p.z + frame[14] * w};
  };
  auto& carrier = vehicle.dynamics.body;
  const auto carrier_frame = carrier.frame();
  const auto inverse_carrier = part_matrix_inverse_rigid(carrier_frame);
  const auto inverse_previous = part_matrix_inverse_rigid(previous_carrier);
  const auto corners = body.corners();
  SceneSphereHit hit;
  Vec3 point, normal;
  for (const auto& shell : vehicle.shells) {
    const auto& mesh = *shell.mesh;
    const auto& relative = shell.relative;
    const auto inverse_relative = part_matrix_inverse_rigid(relative);
    const auto frame = part_matrix_multiply(carrier_frame, relative);
    const auto from_frame = part_matrix_multiply(inverse_relative, inverse_previous);
    const auto to_frame = part_matrix_multiply(inverse_relative, inverse_carrier);
    for (size_t i = 0; i < corners.size(); ++i) {
      const auto start = transform(from_frame, previous[i], 1);
      const auto travel = transform(to_frame, corners[i], 1) - start;
      if (!scene_mesh_sweep_sphere(mesh, start, travel, radius, hit)) continue;
      normal = transform(frame, {hit.normal[0], hit.normal[1], hit.normal[2]}, 0);
      point = transform(frame, start + travel * hit.fraction, 1) -
              normal * (radius - hit.penetration);
    }
  }
  if (hit.fraction >= 1) return false;
  body.position = before + (body.position - before) * hit.fraction +
                  normal * (hit.penetration + .002);
  const auto carrier_before = carrier;
  const double closing = std::max(0.0, -(body.point_velocity(point) -
                                        carrier.point_velocity(point)).dot(normal));
  const double impulse = body.contact(point, normal, .08, .55, &carrier);
  car_hit = body_pair_impact(carrier_before, carrier, point, -normal, impulse, closing);
  return true;
}

using SimCarriers = std::vector<std::pair<SimCar*, physics::RigidBody>>;
using SimContacts = std::vector<std::pair<size_t, physics::VehicleDynamics::Impact>>;

void sim_validate_exchange(SimBatch& batch, const physics::RigidBody& body,
                           const SimCarriers& carriers, const SimContacts& impacts) {
  physics::validate_vehicle_contact_body(body);
  for (const auto& carrier : carriers)
    physics::validate_vehicle_contact_body(carrier.first->dynamics.body);
  for (const auto& [index, hit] : impacts) {
    const auto& car = batch.cars[index];
    script_motion(car.dynamics.body, car.parent);
    if (!hit.point.finite() || !hit.normal.finite() || !std::isfinite(hit.speed) ||
        hit.speed < 0 || !std::isfinite(hit.normal_impulse) || hit.normal_impulse < 0 ||
        !hit.pre_velocity.finite() || !hit.pre_omega.finite())
      throw std::runtime_error("non-finite dynamic contact impact");
  }
}

void sim_commit_impacts(SimBatch& batch, const SimContacts& impacts) {
  for (const auto& [index, hit] : impacts) {
    auto& car = batch.cars[index];
    if (!sim_live(car)) continue;
    if (hit.normal_impulse > 1) {
      car.released = true;
      car.suspended = false;
      car.pending = false;
    }
    sim_impact(batch, index, hit);
  }
}

void sim_loose_bodies(SimBatch& batch, const std::vector<size_t>& vehicles) {
  using physics::Vec3;
  std::vector<std::pair<size_t, bool>> settled;  // keep the current pose?
  if (batch.loose.empty()) return;
  // The cars' reach terms, refreshed for the cars a body touched (#634).
  auto& reach = batch.reach;
  reach.resize(batch.cars.size());
  for (size_t vehicle : vehicles) reach[vehicle] = sim_reach(batch.cars[vehicle]);
  for (size_t index = 0; index < batch.loose.size(); ++index) {
    auto& loose = batch.loose[index];
    loose.stepped = false;
    if (loose.end != SimLoose::End::None) continue;
    SimCarriers carrier_backups;
    SimContacts impacts;
    bool completed = false;
    try {
      const unsigned rest_ticks = physics::VehicleDynamics::frequency / 2;
      const bool sleeping = loose.quiet_ticks >= rest_ticks;
      auto& body = loose.body;
      const double extent = (body.maximum - body.minimum).length();
      bool near = false, far = true;
      {
        const double speed = body.velocity.length();
        for (size_t vehicle : vehicles) {
          const auto& car = reach[vehicle];
          if (!car.live) continue;
          near |= sim_near(body, extent, speed, car);
          // Lane traffic keeps a prop loose only while it can reach it within
          // twice the time it wakes props ahead (#336): in a city some lane
          // car is always within 40 m, and the props it woke stayed loose.
          far &= !sim_near(body, extent, speed, car,
                           car.kinematic ? car.speed * .5 : kSettleDistance);
          if (near && !far) break;  // both settled
        }
      }
      if (loose.native_dynamic) {
        loose.far_awake_ticks = far && !sleeping ? loose.far_awake_ticks + 1 : 0;
        if (far && sleeping) {
          settled.push_back({index, true});
          continue;
        }
        if (loose.far_awake_ticks > lost_ticks_limit() || body.position.y < kLostHeight) {
          settled.push_back({index, false});
          continue;
        }
      }
      if (sleeping && !near) continue;
      const Vec3 before = body.position;
      const auto previous_body = body;
      const auto previous = body.corners();
      loose.step_start = previous_body;
      loose.stepped = true;
      if (!sleeping) body.integrate(physics::VehicleDynamics::timestep);
      const Vec3 free_velocity = body.velocity;  // before this step's contacts
      if (loose.exit_ticks) {
        const physics::RigidBody* carrier =
            loose.carrier >= 0 ? &batch.cars[static_cast<size_t>(loose.carrier)].dynamics.body
            : loose.carrier_fixed ? &loose.carrier_body
                                  : nullptr;
        if (!carrier || !leaving_carrier(body, *carrier)) loose.exit_ticks = 0;
        else --loose.exit_ticks;
      }
      bool carrier_contact = false;
      double speed = body.velocity.length();  // changes only on a hit
      for (size_t vehicle : vehicles) {
        if (!reach[vehicle].live || !sim_near(body, extent, speed, reach[vehicle])) continue;
        auto& car = batch.cars[vehicle];
        if (loose.exit_ticks && car.live_id == loose.vehicle) continue;
        carrier_backups.emplace_back(&car, car.dynamics.body);
        physics::VehicleDynamics::Impact hit;
        bool contact = false;
        if (loose.native_dynamic) {
          // A map prop against the chassis OBB, as sim_free_bodies' boxes
          // (#784): the corner sweep below only tests the prop's eight
          // corners against the shells, so a cone or bollard hit mid-face
          // went up to a metre into the car with no impact.
          const auto car_before = car.dynamics.body;
          // Lane traffic answers as a body a thousand times heavier and keeps
          // the motion its owner gave, as in the car pairs (#620, #336).
          if (car.kinematic) car.dynamics.body.mass *= 1000;
          const auto pair = physics::resolve_swept_vehicle_contact(
              body, car.dynamics.body, previous_body, car.previous);
          if (car.kinematic) car.dynamics.body = car_before;
          if (pair) {
            hit = body_pair_impact(car_before, car.dynamics.body, pair->point, -pair->normal,
                                   pair->normal_impulse, pair->speed);
            // Damage from the energy the hit takes out, half the reduced
            // mass times the closing speed squared, and the wall speed that
            // spends it on the car, the closing speed times sqrt(m / (m + M)).
            // The car's own speed change and impulse are a fraction of it
            // against a light prop: a 70 kg hydrant at 50 km/h changed the
            // car's speed by 0.7 m/s, under the 2 m/s damage threshold.
            const double share = body.mass / (body.mass + car_before.mass);
            hit.crush_energy = .5 * car_before.mass * share * pair->speed * pair->speed;
            hit.speed = std::max(hit.speed, pair->speed * std::sqrt(share));
            contact = true;
          }
        } else {
          const auto car_before = car.dynamics.body;
          contact = collide_loose_with_car(body, previous, before, car, car.previous.frame(), hit);
          if (car.kinematic) car.dynamics.body = car_before;
        }
        if (contact) {
          carrier_contact = true;
          impacts.emplace_back(vehicle, hit);
          speed = body.velocity.length();
        }
      }
      if (sleeping && !carrier_contact) continue;
      const auto support = collide_loose_with_scene(body, before, loose.part);
      if (loose.native_dynamic) {
        loose.quiet_ticks = map_object_quiet_ticks(body, !carrier_contact && support.touching,
                                                   loose.quiet_ticks, loose.rest_anchor);
      } else {
        const bool quiet = !carrier_contact && support.penetrating &&
            body.velocity.dot(body.velocity) < .0025 && body.omega().dot(body.omega()) < .01;
        loose.quiet_ticks = quiet ? loose.quiet_ticks + 1 : 0;
      }
      loose.sound.hit(body.mass, body.velocity - free_velocity, body.position);
      if (loose.quiet_ticks >= rest_ticks) body.velocity = body.momentum = {};
      sim_validate_exchange(batch, body, carrier_backups, impacts);
      const auto local =
          part_matrix_multiply(part_matrix_inverse_rigid(loose.parent_frame), body.frame());
      if (!finite_frame(local)) throw std::runtime_error("non-finite loose-body frame");
      loose.local = local;
      loose.published = true;
      completed = true;
    } catch (const std::exception& error) {
      for (const auto& [car, before] : carrier_backups) car->dynamics.body = before;
      loose.message = phys_message("removed loose body", loose.resource, error.what());
      loose.end = SimLoose::End::Fault;
      batch.loose_ended.push_back(index);
    }
    if (completed) sim_commit_impacts(batch, impacts);
    // Only the cars this body was tested against can have changed.
    for (const auto& [car, before] : carrier_backups)
      reach[static_cast<size_t>(car - batch.cars.data())] = sim_reach(*car);
  }
  for (const auto& [index, keep_pose] : settled) {
    auto& loose = batch.loose[index];
    loose.end = keep_pose ? SimLoose::End::Settle : SimLoose::End::Lost;
    loose.end_frame = loose.body.frame();
    batch.loose_ended.push_back(index);
  }
}

// One crush cage advance in three parts (#634): the frame and the wheel
// mounts touch host state; the cage step between them only reads the scene's
// floor, so the cages of a frame can step on the worker pool.
// The floor triangles under a cage (#654). Every node asks for the floor in
// every cage step; the scene-wide query scans all the floor meshes, about
// 2 ms a step for a chassis cage. Built on the host before the step.
void deformation_floor_patch(Object* part, const Record& rec, const PartMatrix& frame,
                             SceneFloorPatch& patch) {
  using physics::Vec3;
  Vec3 lo, hi;
  rec.deformation->node_bounds(lo, hi);
  double x0 = 1e30, x1 = -1e30, z0 = 1e30, z1 = -1e30;
  for (int corner = 0; corner < 8; ++corner) {
    const Vec3 p{corner & 1 ? hi.x : lo.x, corner & 2 ? hi.y : lo.y, corner & 4 ? hi.z : lo.z};
    const double wx = frame[0] * p.x + frame[4] * p.y + frame[8] * p.z + frame[12];
    const double wz = frame[2] * p.x + frame[6] * p.y + frame[10] * p.z + frame[14];
    x0 = std::min(x0, wx);
    x1 = std::max(x1, wx);
    z0 = std::min(z0, wz);
    z1 = std::max(z1, wz);
  }
  // Nodes stay within a metre of where they were in one frame's steps.
  if (!scene_instances_floor_patch_covers(patch, float(x0 - 1), float(z0 - 1), float(x1 + 1),
                                          float(z1 + 1), part))
    scene_instances_floor_patch(float(x0 - 3), float(z0 - 3), float(x1 + 3), float(z1 + 3), part,
                                patch);
}

bool step_deformation(Object* part, Record& rec, unsigned steps, const PartMatrix& frame,
                      const SceneFloorPatch* patch) {
  using physics::Vec3;
  const Vec3 x{frame[0], frame[1], frame[2]}, y{frame[4], frame[5], frame[6]},
             z{frame[8], frame[9], frame[10]}, origin{frame[12], frame[13], frame[14]};
  const bool advanced = rec.deformation->advance(steps, [&](Vec3 position, Vec3& point, Vec3& normal) {
    const Vec3 world = origin + x * position.x + y * position.y + z * position.z;
    SceneFloorHit floor;
    // Use a narrow band so overhead surfaces cannot snap a node through a deck.
    if (!(patch ? scene_instances_sample_floor(*patch, float(world.x), float(world.z),
                                               float(world.y + .12), floor)
                : scene_instances_sample_floor(float(world.x), float(world.z),
                                               float(world.y + .12), part, floor)))
      return false;
    const Vec3 n{floor.normal[0], floor.normal[1], floor.normal[2]};
    const Vec3 surface = Vec3{world.x, floor.height, world.z} + n * .015 - origin;
    point = {surface.dot(x), surface.dot(y), surface.dot(z)};
    normal = {n.dot(x), n.dot(y), n.dot(z)};
    return true;
  });
  return advanced;
}

void deformation_advanced(Record& rec, bool advanced) {
  // A chassis cage that has just settled holds its plastic shape: check the
  // wheel mounts against it. Detaching waits for the end of the records loop.
  if (advanced && !rec.deformation->active() && rec.config->native_kind == "car")
    settle_wheel_mounts(rec, settled_wheel_releases);
  // The mounts follow the dent while it happens (#574), not only once the
  // cage has settled.
  if (advanced && rec.config->native_kind == "car") update_wheel_bend(rec);
}

bool advance_deformation(Object* part, Record& rec, unsigned steps) {
  PartMatrix frame;
  if (!scene_instances_script_matrix(part, frame.data())) return false;
  const bool advanced = step_deformation(part, rec, steps, frame, nullptr);
  deformation_advanced(rec, advanced);
  return advanced;
}

namespace {
// A PhysicsRef primitive has no authored mass; it is given the density of
// wood. CFG resource bodies use their own mass when they have one.
constexpr double kFreeBodyDensity = 500.0;

bool configure_free_body(const GameRefState& state, physics::RigidBody& body) {
  using physics::Vec3;
  Vec3 lo, hi, center;
  double mass = 0;
  const float* size = state.physics_size;
  if (state.physics_shape == PhysicsShape::Box) {
    hi = {size[0], size[1], size[2]};
    lo = hi * -1.0;
    mass = kFreeBodyDensity * 8.0 * size[0] * size[1] * size[2];
  } else if (state.physics_shape == PhysicsShape::Sphere) {
    hi = {size[0], size[0], size[0]};
    lo = hi * -1.0;
    mass = kFreeBodyDensity * 4.0 / 3.0 * 3.14159265358979 * size[0] * size[0] * size[0];
  } else if (state.physics_shape == PhysicsShape::Resource) {
    std::shared_ptr<const ScxGeometry> mesh;
    float authored = 0.f, c[3] = {};
    if (!scene_instances_native_body(static_cast<uint32_t>(state.type_id), mesh, authored, c))
      return false;
    const Vec3 padding{.005, .005, .005};
    lo = Vec3{mesh->info.bbox_min[0], mesh->info.bbox_min[1], mesh->info.bbox_min[2]} - padding;
    hi = Vec3{mesh->info.bbox_max[0], mesh->info.bbox_max[1], mesh->info.bbox_max[2]} + padding;
    const Vec3 extent = hi - lo;
    mass = authored > 0.f ? authored : kFreeBodyDensity * extent.x * extent.y * extent.z;
    center = authored > 0.f ? Vec3{c[0], c[1], c[2]} : (lo + hi) * .5;
  } else {
    return false;
  }
  if (!std::isfinite(mass) || !lo.finite() || !hi.finite()) return false;
  body.configure(std::clamp(mass, 1.0, 50000.0), lo, hi, center);
  return true;
}

// The GameRef pose and script velocities of a free body; throws for a pose a
// GameRef cannot hold.
void free_body_pose(const physics::RigidBody& body, const PartMatrix& parent_frame,
                    std::array<float, 3>& pos, std::array<float, 3>& ypr,
                    std::array<float, 6>& motion) {
  const auto local = part_matrix_multiply(part_matrix_inverse_rigid(parent_frame), body.frame());
  if (!finite_frame(local)) throw std::runtime_error("non-finite PhysicsRef publication frame");
  motion = script_motion(body, parent_frame);
  std::copy(local.begin() + 12, local.begin() + 15, pos.begin());
  // The inverse of local_matrix(): yaw about Y, then pitch, then roll.
  const double pitch = std::asin(std::clamp(-double(local[9]), -1.0, 1.0));
  ypr[1] = static_cast<float>(pitch);
  if (std::fabs(std::cos(pitch)) > 1e-6) {
    ypr[0] = std::atan2(local[8], local[10]);
    ypr[2] = std::atan2(local[1], local[5]);
  } else {
    ypr[0] = std::atan2(-local[2], local[0]);
    ypr[2] = 0;
  }
}

void disable_free_body(GameRefState& state, void* key, const std::array<float, 3>& pos,
                       const std::array<float, 3>& ypr, const char* reason) {
  std::fprintf(stderr, "[phys] disabled PhysicsRef id=%d: %s\n", state.live_id, reason);
  state.matrix_override = false;
  const auto finite = [](float v) { return std::isfinite(v); };
  if (!std::all_of(pos.begin(), pos.end(), finite) || !std::all_of(ypr.begin(), ypr.end(), finite))
    state.empty = true;  // No finite pose exists to render; never publish NaNs.
  std::copy(pos.begin(), pos.end(), state.pos);
  std::copy(ypr.begin(), ypr.end(), state.ypr);
  std::fill(std::begin(state.vel), std::end(state.vel), 0.f);
  std::fill(std::begin(state.angular_vel), std::end(state.angular_vel), 0.f);
  gameref_set_physics_simulated(key, false);
  free_bodies.erase(key);
}
}  // namespace

// Free PhysicsRef bodies share contacts with every active physical car.
// Bodies outside the active world wait; control handoff changes no ownership.
void sim_free_bodies(SimBatch& batch, const std::vector<size_t>& vehicles) {
  using physics::Vec3;
  for (auto& free : batch.free) {
    free.stepped = false;
    if (free.disabled) continue;
    SimCarriers carrier_backups;
    SimContacts impacts;
    bool completed = false;
    try {
      const unsigned rest_ticks = physics::VehicleDynamics::frequency / 2;
      const bool sleeping = free.quiet_ticks >= rest_ticks;
      auto& body = free.body;
      bool near = false;
      for (size_t vehicle : vehicles)
        if (sim_live(batch.cars[vehicle]) && sim_near(body, batch.cars[vehicle])) near = true;
      if (sleeping && !near) continue;
      const Vec3 before = body.position;
      const auto previous_body = body;
      const auto previous = body.corners();
      free.step_start = previous_body;
      free.stepped = true;
      if (!sleeping) body.integrate(physics::VehicleDynamics::timestep);
      const Vec3 free_velocity = body.velocity;  // before this step's contacts
      bool carrier_contact = false;
      for (size_t vehicle : vehicles) {
        auto& car = batch.cars[vehicle];
        if (!sim_live(car) || !sim_near(body, car)) continue;
        auto& car_body = car.dynamics.body;
        const auto car_before = car_body;
        carrier_backups.emplace_back(&car, car_before);
        physics::VehicleDynamics::Impact hit;
        bool contact = false;
        if (free.shape == PhysicsShape::Box || free.shape == PhysicsShape::Sphere) {
          // SLRR_rev v221 vehicle-3d.ts freeContactsCore: unshaped bodies use
          // the chassis OBB. Corner-only mesh probes miss a box whose upper and
          // lower corners straddle the whole car shell.
          if (car.kinematic) car_body.mass *= 1000;  // as in sim_loose_bodies
          const auto pair =
              physics::resolve_swept_vehicle_contact(body, car_body, previous_body, car.previous);
          if (car.kinematic) car_body = car_before;
          if (pair) {
            hit = body_pair_impact(car_before, car_body, pair->point, -pair->normal,
                                   pair->normal_impulse, pair->speed);
            contact = true;
          }
        } else {
          contact = collide_loose_with_car(body, previous, before, car, car.previous.frame(), hit);
          if (car.kinematic) car_body = car_before;
        }
        if (contact) {
          carrier_contact = true;
          impacts.emplace_back(vehicle, hit);
        }
      }
      if (sleeping && !carrier_contact) continue;
      const auto support = collide_loose_with_scene(body, before, free.key);
      free.quiet_ticks = map_object_quiet_ticks(body, !carrier_contact && support.touching,
                                                free.quiet_ticks, free.rest_anchor);
      free.sound.hit(body.mass, body.velocity - free_velocity, body.position);
      if (free.quiet_ticks >= rest_ticks) body.velocity = body.momentum = {};
      const auto frame = body.frame();
      if (!std::all_of(frame.begin(),frame.end(),[](float v){return std::isfinite(v);}))
        throw std::runtime_error("non-finite free-body frame");
      sim_validate_exchange(batch, body, carrier_backups, impacts);
      auto pos = free.pos, ypr = free.ypr;
      auto motion = free.motion;
      free_body_pose(body, free.parent_frame, pos, ypr, motion);
      free.pos = pos;
      free.ypr = ypr;
      free.motion = motion;
      free.published = true;
      completed = true;
    } catch (const std::exception& error) {
      for (const auto& [car, before] : carrier_backups) car->dynamics.body = before;
      free.message = error.what();
      free.disabled = true;
    }
    if (completed) sim_commit_impacts(batch, impacts);
  }
}

// The force read as over a 100 Hz step: 500 is 5 N s, a 4 kg cone hit at
// 1.25 m/s. Resting contacts stay far under it.
SimSound body_sound(const PartConfig &config) {
  SimSound sound;
  sound.id = config.collision_sound;
  sound.threshold = std::max(0.f, config.collision_force) * .01;
  return sound;
}

// A loose or free body's CFG collision sound (#336), once a batch for its
// hardest hit from the CFG force on, at most every 160 ms like a car's.
void play_body_sound(std::chrono::steady_clock::time_point &last, const SimSound &hit,
                     const physics::Vec3 &velocity) {
  if (!hit.id || !(hit.impulse >= std::max(hit.threshold, 1e-3))) return;
  const auto now = std::chrono::steady_clock::now();
  if (now - last < std::chrono::milliseconds(160)) return;
  if (!(distance_gain(hit.point, 3.f, 70.f) > 0)) return;
  const auto &sound = sound_resource(hit.id);
  if (sound.path.empty()) return;
  last = now;
  // Full volume at ten times the threshold.
  const float strength = static_cast<float>(
      std::clamp(hit.impulse / std::max(hit.threshold * 10, 1e-3), 0., 1.));
  host_sfx_play_at(sound.path, car_place(hit.point, velocity, 3.f, 70.f), 1.f,
                   (.35f + .65f * strength) * sound.volume);
}

// Loose bodies against each other (#336): map props, fallen parts and free
// PhysicsRef bodies, with the swept box contact of the car pairs. Each pair
// runs once a solver step, after the car and scene contacts; a pair needs one
// body the step advanced, so two sleeping props cost nothing. The parts that
// fell off one car start inside each other and do not collide.
void sim_body_pairs(SimBatch& batch) {
  using physics::Vec3;
  auto& bodies = batch.pair_bodies;
  bodies.clear();
  const auto add = [&](physics::RigidBody& body, const physics::RigidBody& start, bool stepped,
                       SimLoose* loose, SimFree* free) {
    SimPairBody entry;
    entry.order = bodies.size();
    entry.body = &body;
    entry.start = stepped ? &start : nullptr;
    entry.loose = loose;
    entry.free = free;
    entry.awake = stepped;
    entry.center = body.position + body.orientation.rotate((body.minimum + body.maximum) * .5 -
                                                           body.center);
    entry.radius = (body.maximum - body.minimum).length() * .5 +
                   (stepped ? (body.position - start.position).length() : 0.);
    if (entry.center.finite() && std::isfinite(entry.radius)) bodies.push_back(entry);
  };
  for (auto& loose : batch.loose)
    if (loose.end == SimLoose::End::None) add(loose.body, loose.step_start, loose.stepped, &loose, nullptr);
  for (auto& free : batch.free)
    if (!free.disabled) add(free.body, free.step_start, free.stepped, nullptr, &free);
  if (bodies.size() < 2) return;
  // Sweep along x: a pair whose spheres are apart there cannot touch.
  std::sort(bodies.begin(), bodies.end(), [](const SimPairBody& a, const SimPairBody& b) {
    const double left_a = a.center.x - a.radius, left_b = b.center.x - b.radius;
    return left_a == left_b ? a.order < b.order : left_a < left_b;
  });
  const auto same_car = [](const SimPairBody& a, const SimPairBody& b) {
    return a.loose && b.loose && !a.loose->native_dynamic && !b.loose->native_dynamic &&
           a.loose->vehicle == b.loose->vehicle;
  };
  const auto quiet = [](SimPairBody& entry) -> unsigned& {
    return entry.loose ? entry.loose->quiet_ticks : entry.free->quiet_ticks;
  };
  for (size_t i = 0; i < bodies.size(); ++i) {
    auto& a = bodies[i];
    const double right = a.center.x + a.radius;
    for (size_t j = i + 1; j < bodies.size() && bodies[j].center.x - bodies[j].radius <= right; ++j) {
      auto& b = bodies[j];
      if ((!a.awake && !b.awake) || same_car(a, b)) continue;
      if ((a.center - b.center).length() > a.radius + b.radius) continue;
      const auto before_a = *a.body, before_b = *b.body;
      std::optional<physics::VehicleContact> pair;
      try {
        pair = physics::resolve_swept_vehicle_contact(*a.body, *b.body,
            a.start ? *a.start : before_a, b.start ? *b.start : before_b);
        if (!pair) continue;
        if (!finite_frame(a.body->frame()) || !finite_frame(b.body->frame()))
          throw std::runtime_error("non-finite body pair frame");
      } catch (const std::exception&) {
        // An invalid or failed pair leaves both bodies as they were; their
        // own steps report a body that cannot be simulated.
        *a.body = before_a;
        *b.body = before_b;
        continue;
      }
      // A push that moves a body wakes it; a resting contact keeps its rest.
      for (auto* entry : {&a, &b}) {
        entry->touched = true;
        if (entry->body->velocity.dot(entry->body->velocity) > .0025) {
          quiet(*entry) = 0;
          entry->awake = true;
        }
        const auto& before = entry == &a ? before_a : before_b;
        auto& sound = entry->loose ? entry->loose->sound : entry->free->sound;
        sound.hit(entry->body->mass, entry->body->velocity - before.velocity, pair->point);
      }
    }
  }
  for (auto& entry : bodies) {
    if (!entry.touched) continue;
    if (auto* loose = entry.loose) {
      const auto local =
          part_matrix_multiply(part_matrix_inverse_rigid(loose->parent_frame), loose->body.frame());
      if (!finite_frame(local)) continue;
      loose->local = local;
      loose->published = true;
    } else {
      auto& free = *entry.free;
      auto pos = free.pos, ypr = free.ypr;
      auto motion = free.motion;
      try {
        free_body_pose(free.body, free.parent_frame, pos, ypr, motion);
      } catch (const std::exception&) {
        continue;
      }
      free.pos = pos;
      free.ypr = ypr;
      free.motion = motion;
      free.published = true;
    }
  }
}

void sim_clamp_nitro(SimCar& car) {
  car.nitro_remaining = std::clamp(car.nitro_remaining, 0., car.nitro_capacity);
  if (!(car.nitro_remaining > 0 && std::isfinite(car.nitro_rate) && car.nitro_rate > 0))
    car.nitro_active = car.nitro_flame = false;
}

// The part of configure_drive that changes between the host ticks of one
// batch; it ran in full on the host for the first tick. A parked car woken
// during a batch keeps its drive until the next frame configures it.
void sim_refresh_drive(SimCar& car, double dt) {
  using Mode = DriveRefresh::Mode;
  auto& drive = car.dynamics.drive;
  drive.nitro = 0;
  car.nitro_requested = false;
  sim_clamp_nitro(car);
  const auto steer_wheels = [&] {
    for (size_t i = 0; i < drive.wheels.size(); ++i)
      drive.wheels[i].steer = steered_wheel_angle(car.steering, car.steering_input,
                                                  car.steering_correction, i);
  };
  if (car.drive.mode == Mode::Parked) {
    if (car.steering_correction != 0.f) {
      car.steering_correction = 0.f;
      steer_wheels();
    }
    return;
  }
  if (car.drive.autonomous) {
    car.steering_input = car.steering_request = car.drive.ai_steer;
    car.steering_correction = 0;
  } else {
    steering_filter(car.steering, car.steer, car.dynamics.body, steering_grounded(car.dynamics),
                    car.steering_input, car.steering_request, car.steering_correction, dt);
  }
  steer_wheels();
  if (car.drive.mode == Mode::Steering) return;
  if (car.drive.mode == Mode::EngineLost) {
    car.dynamics.engine_running = false;
    car.dynamics.engine_omega = 0;
  } else {
    car.nitro_requested =
        car.controlled && car.drive.controls && car.nitro_input > .1f && car.released;
  }
  drive.engaged = car.released;
}

// --physics-trace (#380): the controlled car's last 0.6 s of solver steps,
// written out with the next 0.3 s whenever its body takes a vertical
// acceleration over kTraceTrigger (a kerb, a landing). The physics thread
// fills it during a batch; the host writes it at the commit.
constexpr double kTraceTrigger = 1.5 * 9.81;
struct TraceRow {
  int event = 0;
  double time = 0;
  float y = 0, vy = 0, ay = 0, ax = 0, az = 0, speed = 0, wall = 0, ground = 0;
  float length[4]{}, travel[4]{}, force[4]{}, normal_y[4]{}, normal_z[4]{};
  int contact = 0;
  float hit[3]{}, hit_ny = 0, pitch = 0, roll = 0;  // ground impact point (chassis), body spin
};
struct PhysicsTrace {
  std::string path;
  std::array<TraceRow, 600> ring{};
  size_t head = 0, count = 0;
  int after = 0, events = 0;
  double time = 0, quiet_until = 0;
  std::vector<TraceRow> out;
} physics_trace;

void trace_step(const SimCar& car, physics::Vec3 acceleration, double wall, double ground,
                unsigned steps) {
  auto& trace = physics_trace;
  const auto& body = car.dynamics.body;
  trace.time += steps * physics::VehicleDynamics::timestep;
  TraceRow row;
  row.time = trace.time;
  row.y = float(body.position.y);
  row.vy = float(body.velocity.y);
  const auto local = body.orientation.inverse_rotate(acceleration);
  row.ay = float(acceleration.y);
  row.ax = float(local.x);
  row.az = float(local.z);
  row.speed = float(body.velocity.length() * 3.6);
  row.wall = float(wall);
  row.ground = float(ground);
  if (ground > 0) {
    const auto& impact = car.dynamics.ground_impact;
    const auto at = body.orientation.inverse_rotate(impact.point - body.position) + body.center;
    row.hit[0] = float(at.x);
    row.hit[1] = float(at.y);
    row.hit[2] = float(at.z);
    row.hit_ny = float(impact.normal.normalized().y);
  }
  const auto spin = body.orientation.inverse_rotate(body.omega());
  row.pitch = float(spin.x);
  row.roll = float(spin.z);
  for (size_t i = 0; i < 4; ++i) {
    const auto& w = car.dynamics.state[i];
    const auto n = body.orientation.inverse_rotate(w.normal);
    row.length[i] = float(w.length);
    row.travel[i] = float(w.speed);
    row.force[i] = float(w.force);
    row.normal_y[i] = float(n.y);
    row.normal_z[i] = float(n.z);
    row.contact |= w.contact ? 1 << i : 0;
  }
  if (trace.after > 0) {
    row.event = trace.events;
    trace.out.push_back(row);
    --trace.after;
  } else if (std::abs(acceleration.y) > kTraceTrigger && trace.time >= trace.quiet_until) {
    ++trace.events;
    for (size_t k = 0; k < trace.count; ++k) {
      auto old = trace.ring[(trace.head + trace.ring.size() - trace.count + k) % trace.ring.size()];
      old.event = trace.events;
      trace.out.push_back(old);
    }
    row.event = trace.events;
    trace.out.push_back(row);
    trace.after = 300;
    trace.quiet_until = trace.time + 1;
    trace.count = 0;
  }
  trace.ring[trace.head] = row;
  trace.head = (trace.head + 1) % trace.ring.size();
  trace.count = std::min(trace.count + 1, trace.ring.size());
}

void trace_flush() {
  auto& trace = physics_trace;
  if (trace.out.empty() || trace.path.empty()) return;
  const bool header = !std::filesystem::exists(trace.path);
  if (FILE* f = std::fopen(trace.path.c_str(), "a")) {
    if (header) {
      std::fprintf(f, "event,t,y,vy,ay_g,ax_g,az_g,kph,wall,ground,contact,hit_x,hit_y,hit_z,hit_ny,pitch,roll");
      for (int i = 0; i < 4; ++i)
        std::fprintf(f, ",len%d,travel%d,force%d,ny%d,nz%d", i, i, i, i, i);
      std::fputc(10, f);
    }
    for (const auto& r : trace.out) {
      std::fprintf(f, "%d,%.4f,%.4f,%.3f,%.3f,%.3f,%.3f,%.2f,%.2f,%.2f,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f",
                   r.event, r.time, r.y, r.vy, r.ay / 9.81, r.ax / 9.81, r.az / 9.81, r.speed,
                   r.wall, r.ground, r.contact, r.hit[0], r.hit[1], r.hit[2], r.hit_ny, r.pitch,
                   r.roll);
      for (int i = 0; i < 4; ++i)
        std::fprintf(f, ",%.4f,%.3f,%.0f,%.3f,%.3f", r.length[i], r.travel[i], r.force[i],
                     r.normal_y[i], r.normal_z[i]);
      std::fputc(10, f);
    }
    std::fclose(f);
  }
  trace.out.clear();
}

// One shared substep of a stepping car (the records loop of the former
// single-threaded tick). A car that fails restores its pose before the
// substep and is suspended, as before. It runs beside other cars' steps on
// the step team (#627): it writes only this car and `out`, and reads the
// batch's snapshots (slipstream, wind) and the prepared scene collision.
void sim_step_car(SimBatch& batch, size_t index, unsigned tick, unsigned substep,
                  SimBatch::StepOut& out) {
  auto& car = batch.cars[index];
  const auto saved_body = car.dynamics.body;
  const auto saved_local = car.local;
  const bool was_ready = car.ready;
  try {
    // An unreleased chassis (catalog, before start) may drop onto a floor.
    // With no floor the step only applies gravity, and the car leaves the shot.
    if (!car.released && car.pending) {
      SceneFloorHit probe;
      if (!scene_instances_sample_floor(car.world[12], car.world[14], car.world[13] + 4.f,
                                        car.chassis, probe))
        return;
    }
    // The floor under the car for this step's ~40 floor queries (#380): the
    // body's XZ box, its travel over the step and a margin for the wheels,
    // in a patch rebuilt once the car leaves it (3 m of slack).
    auto& patch = *car.floor_patch;
    {
      const auto& body = car.dynamics.body;
      double x0 = 1e30, x1 = -1e30, z0 = 1e30, z1 = -1e30;
      for (const auto& p : body.corners()) {
        x0 = std::min(x0, p.x);
        x1 = std::max(x1, p.x);
        z0 = std::min(z0, p.z);
        z1 = std::max(z1, p.z);
      }
      const double margin = 1 + body.velocity.length() * physics::VehicleDynamics::timestep *
                                    std::max(1u, car.stride);
      x0 -= margin;
      z0 -= margin;
      x1 += margin;
      z1 += margin;
      if (!scene_instances_floor_patch_covers(patch, float(x0), float(z0), float(x1),
                                              float(z1), car.chassis))
        scene_instances_floor_patch(float(x0 - 3), float(z0 - 3), float(x1 + 3),
                                    float(z1 + 3), car.chassis, patch);
    }
    const auto terrain = [&](double x, double z, double ceiling, physics::GroundHit &ground) {
      SceneFloorHit hit;
      if (!scene_instances_sample_floor(patch, static_cast<float>(x), static_cast<float>(z),
                                        static_cast<float>(ceiling), hit))
        return false;
      ground.height = hit.height;
      ground.normal = {hit.normal[0], hit.normal[1], hit.normal[2]};
      ground.surface = hit.surface;
      return true;
    };
    // Wind blows on cars out in the world, not in the garage or a preview.
    const double wind_time =
        batch.wind_time + (batch.step_base[tick] + substep) * physics::VehicleDynamics::timestep;
    car.dynamics.aero.wind =
        car.released ? physics::wind_velocity(batch.wind, car.dynamics.body.position, wind_time) +
                           slipstream_air(batch, index)
                     : physics::Vec3{};
    // Water floats and drags cars out in the world (#748).
    if (car.released) car.dynamics.water = batch.water;
    else car.dynamics.water.present = false;
    // One shared solver substep; controls remain on their 60 Hz host tick.
    const auto before_body = car.dynamics.body;
    const auto before = before_body.position;
    const auto orientation_before = car.dynamics.body.orientation;
    const auto velocity_before = car.dynamics.body.velocity;
    sim_clamp_nitro(car);
    const double nitro_rpm = car.dynamics.engine_omega * 9.54929658551372;
    const double nitro_limiter = car.dynamics.engine_limit_fraction();
    car.nitro_active = car.nitro_requested && car.dynamics.engine_running &&
        car.nitro_remaining > 0 && std::isfinite(car.nitro_rate) && car.nitro_rate > 0;
    car.dynamics.drive.nitro = car.nitro_active ? car.nitro_input : 0.;
    const auto steps =
        car.dynamics.advance(physics::VehicleDynamics::timestep, terrain, car.stride > 1);
    if (steps && car.wheel_draw.active)
      for (size_t i = 0; i < car.wheel_draw.wheels.size(); ++i)
        if (car.dynamics.wheels[i].enabled)
          car.wheel_draw.wheels[i].step(car.dynamics.state[i],
                                        steps * physics::VehicleDynamics::timestep);
    // MWM 454A42: RPM * .0002 * input * limiter * dt * script rate.
    // Consume once per solver step, never from sampling a curve or collecting
    // a camera/reflection. Empty tanks return to the dry bank next step.
    if (car.nitro_active && steps)
      car.nitro_remaining = std::max(0., car.nitro_remaining -
          nitro_rpm * .0002 * car.nitro_input * nitro_limiter * car.nitro_rate *
          steps * physics::VehicleDynamics::timestep);
    if (substep == 0) {
      // Original flag-256 children flicker with a 30% MSVC-rand gate per
      // render update. Sample once per 60-Hz simulation tick instead: all
      // nozzles/cameras agree, and pause freezes both fuel and presentation.
      car.nitro_random = car.nitro_random * 214013u + 2531011u;
      car.nitro_flame = car.nitro_active && nitro_rpm > 1000 &&
          car.dynamics.drive.throttle > .01 &&
          ((car.nitro_random >> 16) & 32767u) < 9830u;
    }
    if (!car.nitro_active || car.nitro_remaining <= 0)
      car.nitro_flame = false;
    // Collision belongs to the released body, not its engine/controller. A
    // coasting car still hits the world after its driver leaves or is removed.
    if (car.released) {
      const auto wall = collide_chassis(car.dynamics.body, car.probe_shift, before,
                                        batch.open ? batch.horizon_steps : batch.ticks - tick,
                                        out.wake);
      const auto& ground = car.dynamics.ground_impact;
      const auto& hit = wall.speed >= ground.speed ? wall : ground;
      if (!(hit.speed < 2)) out.impacts.push_back({index, hit, car.dynamics.body});
      if (ground.speed > .5 && std::getenv("SLRR_GROUND_LOG")) {
        const auto& b = car.dynamics.body;
        const auto at = b.orientation.inverse_rotate(ground.point - b.position) + b.center;
        std::fprintf(stderr, "[ground] %.2f m/s at (%.2f %.2f %.2f) up %.2f\n", ground.speed, at.x, at.y, at.z,
                     b.orientation.rotate({0, 1, 0}).y);
      }
      if (car.controlled && steps) {
        const auto& body = car.dynamics.body;
        const auto local_acceleration = body.orientation.inverse_rotate(
            (body.velocity - velocity_before) / (steps * physics::VehicleDynamics::timestep));
        const physics::Vec3 lean{
            std::clamp(car.steering_input * .045 * car.head_steer -
                           local_acceleration.x * .003 * car.head_acceleration, -.15, .15),
            0,
            std::clamp(body.velocity.length() * .0015 * car.head_velocity -
                           local_acceleration.z * .004 * car.head_acceleration, -.15, .15)};
        car.cockpit_offset += (lean - car.cockpit_offset) *
            -std::expm1(-physics::VehicleDynamics::timestep / .14);
        if (!physics_trace.path.empty())
          trace_step(car, (body.velocity - velocity_before) /
                              (steps * physics::VehicleDynamics::timestep),
                     wall.speed, ground.speed, steps);
      }
      const auto delta = car.dynamics.body.position - before;
      car.mileage += static_cast<float>(std::hypot(delta.x, delta.z) * .1);
    }
    car.engine_running = car.dynamics.drive.native_traffic
                             ? car.released
                             : car.dynamics.drive.torque && car.dynamics.engine_running;
    if (!finite_frame(car.dynamics.body.frame()))
      throw std::runtime_error("non-finite chassis output");
    if (steps) {
      sim_publish(car, false);
      if (substep == 0 || !car.render_blend) {
        // A passive car can first wake in the second substep. Its first drawn
        // interval must start here, never from an uninitialized world origin.
        car.render_from_position = before;
        car.render_from_orientation = orientation_before;
      }
      car.render_blend = true;
    }
    car.steps += steps;
    if (steps && car.pending) {
      if (!car.suspended)
        car.pending = false;
      else {
        bool supported = true;
        double force = 0;
        for (size_t i = 0; i < 4; ++i) {
          if (car.dynamics.wheels[i].enabled)
            supported = supported && car.dynamics.state[i].contact;
          force += car.dynamics.state[i].force;
        }
        const bool quiet = supported &&
                           car.dynamics.body.velocity.length() < .02 &&
                           car.dynamics.body.omega().length() < .02 &&
                           std::fabs(force - car.dynamics.body.mass * 9.81) <
                               car.dynamics.body.mass * 9.81 * .02;
        car.quiet_ticks = quiet ? car.quiet_ticks + steps : 0;
        // Keep the quarter-second settling window across solver frequencies.
        if (car.quiet_ticks >= physics::VehicleDynamics::frequency / 4) {
          car.pending = false;
          car.dynamics.body.velocity = {};
          car.dynamics.body.momentum = {};
        }
      }
    }
    car.previous = before_body;
    car.listed = true;
  } catch (const std::exception& error) {
    if (!car.fault_reported) {
      car.message += phys_message("suspended chassis", car.resource, error.what());
      car.fault_reported = true;
    }
    car.dynamics.body = saved_body;
    car.dynamics.body.velocity = car.dynamics.body.momentum = {};
    car.dynamics.reset_clock();
    car.dynamics.reset_drive();
    car.dynamics.release_wheels();
    car.ready = false;
    car.suspended = true;
    car.pending = false;
    car.engine_running = car.render_blend = false;
    car.nitro_requested = car.nitro_active = car.nitro_flame = false;
    car.nitro_input = 0;
    car.dynamics.drive.nitro = 0;
    car.fault = true;
    car.fault_local = saved_local;
    car.fault_was_ready = was_ready;
  }
}

// Debug menu numbers for the vehicle solver (#632). Thread stats are summed
// over the steps of a frame.
struct PhysicsStats {
  using K = dbg::Kind;
  dbg::Stat& step = dbg::stat("Physics/Thread/Solver steps (sum)", K::Time, {},
      "Physics thread time in solver steps this frame, all phases");
  dbg::Stat& car_steps = dbg::stat("Physics/Thread/Solver steps (sum)/Car steps", K::Time, {},
      "Cars stepped on the step team (#627): wheels, drive, floor and wall probes");
  dbg::Stat& pairs = dbg::stat("Physics/Thread/Solver steps (sum)/Car pairs", K::Time, {},
      "Listing, broadphase and swept car-to-car contacts, serial");
  dbg::Stat& loose = dbg::stat("Physics/Thread/Solver steps (sum)/Loose and free bodies", K::Time, {},
      "Detached parts, woken props and PhysicsRef bodies, serial");
  dbg::Stat& publish = dbg::stat("Physics/Thread/Solver steps (sum)/Publish", K::Time);
  dbg::Stat& slowest_car = dbg::stat("Physics/Thread/Slowest car step", K::Value, "ms",
      "The slowest single car step in the last solver step");
  dbg::Stat& steps = dbg::stat("Physics/Thread/Solver steps", K::Count, "steps");
  dbg::Stat& stepped = dbg::stat("Physics/Cars/Stepped per solver step", K::Value, "cars");
  dbg::Stat& listed = dbg::stat("Physics/Cars/Contact bodies per solver step", K::Value, "cars",
      "Stepped, parked and kinematic cars in the pair broadphase");
  dbg::Stat& pair_tests = dbg::stat("Physics/Contacts/Pair sweeps", K::Count, "pairs",
      "Car pairs whose swept spheres overlap: resolve_swept_vehicle_contact runs");
  dbg::Stat& pair_hits = dbg::stat("Physics/Contacts/Pair contacts", K::Count, "contacts");
  dbg::Stat& impacts = dbg::stat("Physics/Contacts/Impacts committed", K::Count, "impacts");
  dbg::Stat& team = dbg::stat("Physics/Thread/Step team threads", K::Value, "threads",
      "Threads that step the cars, the physics thread included (SLRR_PHYSICS_THREADS)");
  // Host side.
  dbg::Stat& catch_up = dbg::stat("Physics/Sync/Catch-up wait", K::Time, {},
      "Main thread waiting for the free-running thread to run the steps due");
  dbg::Stat& join = dbg::stat("Physics/Sync/Join", K::Time, {},
      "Main thread waiting for the physics thread to pause (or a frame-locked batch to end)");
  dbg::Stat& commit = dbg::stat("Physics/Sync/Commit batch", K::Time, {},
      "Bodies written back, damage, crush cages, loose bodies, collisions");
  dbg::Stat& car_effects = dbg::stat("Physics/Sync/Engine audio, skids, tyres", K::Time);
  dbg::Stat& effects = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles", K::Time);
  dbg::Stat& prepare = dbg::stat("Physics/Sync/Prepare batch", K::Time);
  dbg::Stat& prepare_peers = dbg::stat("Physics/Sync/Prepare batch/AI peers", K::Time);
  dbg::Stat& prepare_cars = dbg::stat("Physics/Sync/Prepare batch/Cars", K::Time, {},
      "Drive, steering, wheels and body copies of every car in the batch");
  dbg::Stat& prepare_bodies = dbg::stat("Physics/Sync/Prepare batch/Loose and free bodies", K::Time);
  dbg::Stat& prepare_shells = dbg::stat("Physics/Sync/Prepare batch/Shells and slipstream", K::Time);
  dbg::Stat& damage = dbg::stat("Physics/Sync/Pending damage and relinks", K::Time);
  dbg::Stat& cars = dbg::stat("Physics/Cars/In batch", K::Value, "cars");
  dbg::Stat& active = dbg::stat("Physics/Cars/Active (solver)", K::Value, "cars");
  dbg::Stat& kinematic = dbg::stat("Physics/Cars/Kinematic (lane traffic)", K::Value, "cars");
  dbg::Stat& coarse = dbg::stat("Physics/Cars/Coarse rate (125 or 60 Hz)", K::Value, "cars",
      "Distant native traffic stepped every few solver steps (#380)");
  dbg::Stat& loose_count = dbg::stat("Physics/Bodies/Loose parts and props", K::Value, "bodies");
  dbg::Stat& free_count = dbg::stat("Physics/Bodies/Free PhysicsRef bodies", K::Value, "bodies");
  dbg::Stat& hz = dbg::stat("Physics/Clock/Solver rate", K::Value, "Hz");
  dbg::Stat& steps_per_second = dbg::stat("Physics/Clock/Steps per second", K::Value, "steps/s");
  dbg::Stat& load = dbg::stat("Physics/Clock/Thread load", K::Value, "%",
      "Share of wall time the physics thread steps");
  dbg::Stat& dropped = dbg::stat("Physics/Clock/Time dropped", K::Value, "ms/s",
      "Game time dropped because the thread fell behind real time");
  dbg::Stat& host_wait = dbg::stat("Physics/Clock/Frames waiting", K::Value, "%",
      "Share of wall time the main thread waits for the thread to catch up");
};
PhysicsStats& pstats() {
  static PhysicsStats s;
  return s;
}

// Helpers that step the cars of a solver step beside the physics thread (#627).
StepTeam& step_team() {
  static StepTeam team(step_team_default_helpers());
  return team;
}

// One solver step of the batch at its cursor (#380): a host tick starts
// when the cursor is at its first substep. The physics thread calls it in a
// loop, for a whole planned batch or, free-running, one real-time step at a time.
void simulate_step(SimBatch& batch) {
  auto& stats = pstats();
  const int64_t step_start = dbg::now_ns();
  if (batch.open && batch.substep == 0) {
    batch.step_base.push_back(batch.steps_done);
    batch.step_count.push_back(1);
  }
  const unsigned tick = batch.tick, substep = batch.substep;
  const unsigned substeps = batch.step_count[tick];
  auto& vehicles = batch.vehicles;
  {
    // SLRR_rev v221 7441a697 vehicle-physics-world.ts: all bodies share
    // substeps and each unordered pair is resolved once.
    // A batch owns a fixed set of cars and live IDs. Reuse a complete
    // sorted list, but still decide participation and validate every step.
    if (!batch.full_contact_order) vehicles.clear();
    auto& stepping = batch.stepping;
    stepping.clear();
    for (size_t i = 0; i < batch.cars.size(); ++i) {
      auto& car = batch.cars[i];
      car.listed = false;
      if (substep == 0) {
        car.engine_running = false;
        car.nitro_active = car.nitro_flame = false;
        car.dynamics.drive.nitro = 0;
        car.render_blend = false;
      }
      if (car.kinematic) {
        // Along its owner's velocity; the pair sweep starts where it was.
        car.previous = car.dynamics.body;
        car.dynamics.body.position = car.dynamics.body.position +
                                     car.dynamics.body.velocity * physics::VehicleDynamics::timestep;
        continue;
      }
      if (car.suspended && !car.pending) continue;
      if (!batch.open && substep == 0 && tick + 1 == batch.ticks) {
        auto& draw = car.wheel_draw;
        // The first tick's controls were sampled by prepare_batch.
        if (tick > 0) {
          draw.input = car.steering_input;
          draw.correction = car.steering_correction;
        }
        draw.active = true;
        for (size_t corner = 0; corner < draw.wheels.size(); ++corner)
          if (car.dynamics.wheels[corner].enabled)
            draw.wheels[corner].start(car.dynamics.state[corner],
                steered_wheel_angle(car.steering, draw.input, draw.correction, corner));
      }
      if (substep == 0 && tick > 0 && car.configured)
        sim_refresh_drive(car, substeps * physics::VehicleDynamics::timestep);
      if (car.stride > 1 && (solver_step_clock + i) % car.stride != 0) {
        // Not this car's phase: it stays put and is listed as a passive body.
        car.dynamics.defer(physics::VehicleDynamics::timestep);
        continue;
      }
      stepping.push_back(i);
    }
    // Each car's step touches only that car (#627): they run on the step team,
    // and their impacts, prop wake boxes and listing are merged in car order,
    // as one thread stepping them in turn would leave them.
    if (batch.step_out.size() < stepping.size()) batch.step_out.resize(stepping.size());
    std::atomic<int64_t> slowest{0};
    const auto step_one = [&](size_t k) {
      auto& out = batch.step_out[k];
      out.impacts.clear();
      out.wake.clear();
      const int64_t start = dbg::now_ns();
      sim_step_car(batch, stepping[k], tick, substep, out);
      const int64_t spent = dbg::now_ns() - start;
      for (int64_t seen = slowest.load(std::memory_order_relaxed);
           spent > seen && !slowest.compare_exchange_weak(seen, spent, std::memory_order_relaxed);) {
      }
    };
    const int64_t cars_start = dbg::now_ns();
    if (stepping.size() >= 4) step_team().run(stepping.size(), step_one);
    else for (size_t k = 0; k < stepping.size(); ++k) step_one(k);
    const int64_t cars_end = dbg::now_ns();
    stats.car_steps.add(double(cars_end - cars_start) * 1e-6);
    stats.slowest_car.set(double(slowest.load()) * 1e-6);
    stats.stepped.set(double(stepping.size()));
    stats.team.set(double(step_team().threads()));
    for (size_t k = 0; k < stepping.size(); ++k) {
      auto& out = batch.step_out[k];
      batch.impacts.insert(batch.impacts.end(), out.impacts.begin(), out.impacts.end());
      batch.wake.insert(batch.wake.end(), out.wake.begin(), out.wake.end());
      if (!batch.full_contact_order && batch.cars[stepping[k]].listed) vehicles.push_back(stepping[k]);
    }
    // Settled parked cars are passive participants. Two parked showroom cars
    // do not collide, but a released car can wake one without inventing a driver.
    for (size_t i = 0; i < batch.cars.size(); ++i) {
      auto& car = batch.cars[i];
      if (car.listed || car.fault_reported || (!car.ready && car.pending)) continue;
      if (!car.kinematic) car.previous = car.dynamics.body;
      try { physics::validate_vehicle_contact_body(car.dynamics.body); }
      catch (const std::exception& error) { sim_suspend_contact(car, error.what()); continue; }
      car.listed = true;
      if (!batch.full_contact_order) vehicles.push_back(i);
    }
    if (batch.full_contact_order) {
      // A fault or pending placement may remove a car. Filtering keeps the
      // order of the survivors, and the next step builds a fresh list.
      std::erase_if(vehicles, [&](size_t i) { return !batch.cars[i].listed; });
      batch.full_contact_order = vehicles.size() == batch.cars.size();
    } else {
      std::sort(vehicles.begin(), vehicles.end(), [&](size_t a, size_t b) {
        return batch.cars[a].live_id < batch.cars[b].live_id;
      });
      // Ties (e.g. an exhausted live ID range) retain the original sort
      // of stepped cars followed by passive ones on every step.
      batch.full_contact_order = vehicles.size() == batch.cars.size() &&
          std::adjacent_find(vehicles.begin(), vehicles.end(), [&](size_t a, size_t b) {
            return batch.cars[a].live_id == batch.cars[b].live_id;
          }) == vehicles.end();
    }
    // Broadphase: a pair whose swept bounding spheres are apart cannot touch
    // (resolve_swept_vehicle_contact rejects it too, after copying and
    // validating both bodies). A contact moves its cars: refresh their spheres.
    auto& spheres = batch.spheres;
    unsigned pair_sweeps = 0, pair_contacts = 0;
    stats.listed.set(double(vehicles.size()));
    spheres.resize(vehicles.size());
    // The step team has finished with its scratch. Reuse it for positions
    // in the sorted list, including parked cars that a contact may wake.
    // Kinematic ownership is fixed at batch preparation, unlike release,
    // suspension and readiness, which must still be tested in pair order.
    auto& non_kinematic = stepping;
    non_kinematic.clear();
    for (size_t i = 0; i < vehicles.size(); ++i) {
      const auto& car = batch.cars[vehicles[i]];
      spheres[i] = contact_sphere(car);
      if (!car.kinematic) non_kinematic.push_back(i);
    }
    size_t physical_seen = 0;
    for (size_t i = 0; i < vehicles.size(); ++i) {
      auto& a = batch.cars[vehicles[i]];
      if (!a.kinematic) ++physical_seen;
      if (!sim_live(a)) continue;
      // Two lane cars never collide. A lane car only needs the later
      // non-kinematic positions, in precisely the original j order.
      const size_t end = a.kinematic ? non_kinematic.size() : vehicles.size();
      for (size_t k = a.kinematic ? physical_seen : i + 1; k < end; ++k) {
        if (!sim_live(a)) break;
        const size_t j = a.kinematic ? non_kinematic[k] : k;
        auto& b = batch.cars[vehicles[j]];
        if (!sim_live(b) || (!a.released && !b.released && !a.kinematic && !b.kinematic))
          continue;
        const double reach = spheres[i].radius + spheres[j].radius;
        if ((spheres[i].center - spheres[j].center).length() > reach * 1.001 + 1e-6) continue;
        ++pair_sweeps;
        auto& body_a = a.dynamics.body;
        auto& body_b = b.dynamics.body;
        const auto before_a = body_a, before_b = body_b;
        // A kinematic body answers as one a thousand times heavier, then keeps
        // the pose and velocity its owner gave (#620).
        if (a.kinematic) body_a.mass *= 1000;
        if (b.kinematic) body_b.mass *= 1000;
        std::optional<physics::VehicleContact> hit;
        try {
          hit = physics::resolve_swept_vehicle_contact(body_a, body_b, a.previous, b.previous);
          if (a.kinematic) body_a = before_a;
          if (b.kinematic) body_b = before_b;
          if (hit) {
            script_motion(body_a, a.parent);
            script_motion(body_b, b.parent);
            if (!finite_frame(body_a.frame()) || !finite_frame(body_b.frame()))
              throw std::runtime_error("unrepresentable vehicle contact frame");
          }
        } catch (const std::exception& error) {
          body_a = before_a;
          body_b = before_b;
          bool bad_a = false, bad_b = false;
          try { physics::validate_vehicle_contact_body(body_a); } catch (...) { bad_a = true; }
          try { physics::validate_vehicle_contact_body(body_b); } catch (...) { bad_b = true; }
          // The kernel is transactional. Isolate a malformed passive car, not
          // its healthy peer. Finite-body arithmetic failure belongs to this
          // pair only; unrelated cars and the host/native pump continue.
          if (bad_a || !bad_b) sim_suspend_contact(a, error.what());
          if (bad_b || !bad_a) sim_suspend_contact(b, error.what());
          continue;
        }
        if (!hit) continue;
        ++pair_contacts;
        spheres[i] = contact_sphere(a);
        spheres[j] = contact_sphere(b);
        if (hit->normal_impulse > 1) {
          a.stride = b.stride = 1;  // an impact: both on every step
          for (auto* car : {&a, &b}) {
            if (car->kinematic) continue;
            car->released = true;
            car->suspended = false;
            car->pending = false;
          }
          if (!a.kinematic) sim_publish(a, false);
          if (!b.kinematic) sim_publish(b, false);
          sim_impact(batch, vehicles[i],
                     body_pair_impact(before_a, body_a, hit->point, hit->normal,
                                      hit->normal_impulse, hit->speed),
                     vehicles[j]);
          sim_impact(batch, vehicles[j],
                     body_pair_impact(before_b, body_b, hit->point, -hit->normal,
                                      hit->normal_impulse, hit->speed),
                     vehicles[i]);
        }
      }
    }
    const int64_t pairs_end = dbg::now_ns();
    stats.pairs.add(double(pairs_end - cars_end) * 1e-6);
    if (pair_sweeps) stats.pair_tests.add(pair_sweeps);
    if (pair_contacts) stats.pair_hits.add(pair_contacts);
    if (!batch.open && substep == 0 && tick + 1 == batch.ticks) {
      // step_start belongs to collision detection and is overwritten at
      // every solver substep. Draw from the start of the last host tick.
      for (auto& item : batch.loose) item.from = {item.body.position, item.body.orientation};
      for (auto& item : batch.free) item.from = {item.body.position, item.body.orientation};
    }
    sim_loose_bodies(batch, vehicles);
    sim_free_bodies(batch, vehicles);
    sim_body_pairs(batch);
    const int64_t loose_end = dbg::now_ns();
    stats.loose.add(double(loose_end - pairs_end) * 1e-6);
    for (size_t index : vehicles) {
      auto& car = batch.cars[index];
      if (!sim_live(car) || car.kinematic) continue;
      try {
        physics::validate_vehicle_contact_body(car.dynamics.body);
        car.dynamics.sync_wheels();
        sim_publish(car, substep + 1 == substeps);
      } catch (const std::exception& error) {
        sim_suspend_contact(car, error.what());
      }
    }
    const int64_t step_end = dbg::now_ns();
    stats.publish.add(double(step_end - loose_end) * 1e-6);
    stats.step.add(double(step_end - step_start) * 1e-6);
    stats.steps.add(1);
  }
  ++solver_step_clock;
  ++batch.steps_done;
  if (++batch.substep == substeps) {
    batch.substep = 0;
    ++batch.tick;
    if (batch.open) {
      batch.ticks = batch.tick;
      batch.solver_steps = batch.steps_done;
    }
  }
}

// The physics thread's part of a frame: every host tick of a planned batch.
void simulate_batch(SimBatch& batch) {
  const auto started = perf::now_ticks();
  batch.vehicles.reserve(batch.cars.size());
  while (batch.tick < batch.ticks) simulate_step(batch);
  batch.thread_ticks = perf::now_ticks() - started;
}

// The pose a failed chassis keeps: the one published before the failure, or
// none when it never had a finite one.
void restore_chassis_pose(GameRefState& node, const Record& rec, const PartMatrix& saved_local,
                          bool was_ready) {
  const auto& safe = finite_frame(saved_local) ? saved_local : rec.published_frame;
  if (finite_frame(saved_local) || (was_ready && finite_frame(safe))) {
    std::copy(safe.begin(),safe.end(),node.local_matrix);
    std::copy(safe.begin()+12,safe.begin()+15,node.pos);
    const double pitch = std::asin(std::clamp(-double(safe[9]),-1.0,1.0));
    node.ypr[1] = static_cast<float>(pitch);
    if (std::fabs(std::cos(pitch)) > 1e-6) {
      node.ypr[0] = std::atan2(safe[8],safe[10]);
      node.ypr[2] = std::atan2(safe[1],safe[5]);
    } else {
      node.ypr[0] = std::atan2(-safe[2],safe[0]);
      node.ypr[2] = 0;
    }
    node.matrix_override = true;
  } else {
    node.empty = true; // No valid pose has ever been published for this body.
  }
  node.render_pose = false;
  std::fill(std::begin(node.vel),std::end(node.vel),0.f);
  std::fill(std::begin(node.angular_vel),std::end(node.angular_vel),0.f);
}

// A chassis that cannot be prepared (non-finite frame or drive) is suspended
// on the host, as a failing solver step is.
void suspend_chassis(Object* chassis, Record& rec, GameRefState& node,
                     const physics::RigidBody& saved_body, const PartMatrix& saved_local,
                     bool was_ready, const char* reason) {
  if (!rec.physics_fault_reported) {
    std::fprintf(stderr,"[phys] suspended chassis type=0x%x: %s\n",rec.state.resource,reason);
    rec.physics_fault_reported = true;
  }
  rec.dynamics.body = saved_body;
  rec.dynamics.body.velocity = rec.dynamics.body.momentum = {};
  rec.dynamics.reset_clock();
  rec.dynamics.reset_drive();
  rec.dynamics.release_wheels();
  rec.physics_ready = false;
  rec.physics_suspended = true;
  rec.physics_pending_placement = false;
  rec.engine_running = rec.render_blend = false;
  stop_nitro(rec);
  (void)chassis;
  restore_chassis_pose(node, rec, saved_local, was_ready);
}

// The host's part before the physics thread runs a batch: everything that
// reads GameRef, scripts, input or options, with the configuration the
// former tick did at its first substep.
SimBatch prepare_batch(unsigned ticks, bool open = false, unsigned horizon_steps = 0) {
  auto& stats = pstats();
  int64_t phase = dbg::now_ns();
  const auto lap = [&](dbg::Stat& stat) {
    const int64_t now = dbg::now_ns();
    stat.add(double(now - phase) * 1e-6);
    phase = now;
  };
  SimBatch batch;
  batch.ticks = open ? 0 : ticks;
  batch.open = open;
  batch.horizon_steps = std::max(1u, horizon_steps);
  if (open) ticks = 0;
  // Solver steps per host tick from one running count, so a rate that 60
  // does not divide (1000 Hz: 16 or 17) keeps exact time (#380).
  batch.step_count.resize(ticks);
  batch.step_base.resize(ticks);
  unsigned base = 0;
  for (unsigned t = 0; t < ticks; ++t) {
    batch.step_base[t] = base;
    batch.step_count[t] = physics::VehicleDynamics::steps_in_host_tick(host_tick_clock + t);
    base += batch.step_count[t];
  }
  batch.solver_steps = base;
  host_tick_clock += ticks;
  batch.wind = world_wind;
  batch.wind_time = wind_clock;  // commit_batch advances wind_clock by the steps run
  {
    const auto water = water_state();
    const auto vec = [](const WaterVec &v) { return physics::Vec3{v[0], v[1], v[2]}; };
    batch.water.present = water.present;
    batch.water.point = vec(water.point);
    batch.water.normal = vec(water.normal);
    batch.water.density = water.density;
    batch.water.viscosity = water.viscosity;
    batch.water.limits.clear();
    for (const auto &[point, normal] : water.limits) batch.water.limits.emplace_back(vec(point), vec(normal));
  }
  const auto* target = gameref_find_live(controlled_vehicle);
  Object* controlled = target ? as_part(static_cast<Object*>(target->key)) : nullptr;
  // AI drivers keep their distance from the cars around them as the tick began.
  {
    std::vector<RacePeer> peers;
    const auto cars = car_records();
    peers.reserve(cars->size());
    for (auto [chassis, rec_ptr] : *cars) {
      auto& rec = *rec_ptr;
      if (rec.state.parent || !contact_visible(chassis))
        continue;
      RacePeer peer;
      peer.car = chassis;
      const auto& body = rec.dynamics.body;
      if (rec.physics_ready && !rec.external_motion) {
        const auto forward = body.orientation.rotate({0, 0, -1});
        const auto half = (body.maximum - body.minimum) * .5;
        peer.position = {float(body.position.x), float(body.position.y), float(body.position.z)};
        peer.velocity = {float(body.velocity.x), float(body.velocity.y), float(body.velocity.z)};
        peer.forward = road_normalize({float(forward.x), 0, float(forward.z)});
        if (half.finite() && half.x > .1 && half.z > .1) {
          peer.half_length = float(half.z);
          peer.half_width = float(half.x);
        }
      } else {
        PartMatrix frame;
        if (!scene_instances_script_matrix(chassis, frame.data())) continue;
        const auto* node = gameref_get(chassis);
        peer.position = {frame[12], frame[13], frame[14]};
        peer.velocity = {node->vel[0], node->vel[1], node->vel[2]};
        peer.forward = road_normalize({-frame[8], 0, -frame[10]});
      }
      peers.push_back(peer);
    }
    race_set_peers(std::move(peers));
  }
  lap(stats.prepare_peers);
  const auto& options = host_game_options();
  std::vector<size_t> stepping, parked;
  // Where the car preparation goes (#634).
  static auto& prep_kinematic = dbg::stat("Physics/Sync/Prepare batch/Cars/Kinematic", dbg::Kind::Time);
  static auto& prep_setup = dbg::stat("Physics/Sync/Prepare batch/Cars/Drive and wheel setup", dbg::Kind::Time, {},
                                      "Active cars: frames, configure, wheels, anti-roll, drive, aero");
  static auto& prep_copy = dbg::stat("Physics/Sync/Prepare batch/Cars/State copies", dbg::Kind::Time, {},
                                     "Active and parked cars: dynamics and state copied into the batch");
  int64_t kinematic_ns = 0, setup_ns = 0, copy_ns = 0;
  // Only cars can enter the batch or have these flags set (#652).
  const auto cars = car_records();
  // SimCar embeds the whole dynamics state. Avoid moving earlier cars as
  // the new batch grows, including the lane cars used only for contacts.
  batch.cars.reserve(cars->size());
  batch.stepping.reserve(cars->size());
  parked.reserve(cars->size());
  for (auto [chassis, rec_ptr] : *cars) {
    auto& rec = *rec_ptr;
    const auto ineligible = [&rec = rec] {
      // The per-tick reset every record not in the batch gets.
      rec.engine_running = false;
      rec.nitro_active = rec.nitro_flame = false;
      rec.dynamics.drive.nitro = 0;
      rec.render_blend = false;
    };
    if (rec.state.parent) {
      ineligible();
      continue;
    }
    if (rec.external_motion) {
      // Kinematic contact body (#620): the pose and velocity its owner gave.
      const int64_t kinematic_start = dbg::now_ns();
      struct Lap {
        int64_t start, &sum;
        ~Lap() { sum += dbg::now_ns() - start; }
      } lap_kinematic{kinematic_start, kinematic_ns};
      ineligible();
      auto* node = gameref_get(chassis);
      PartMatrix frame;
      if (!node || !contact_visible(chassis) || !scene_instances_script_matrix(chassis, frame.data()) ||
          !finite_frame(frame))
        continue;
      if (!rec.physics_ready && !dynamics_configure(chassis, rec, frame, true))
        continue;
      // Only the contact body participates (#627). Validate it first,
      // then construct the large solver record once in its reserved slot.
      auto body = rec.dynamics.body;
      try {
        body.set_frame(frame);
      } catch (const std::exception&) {
        continue;
      }
      body.velocity = {node->vel[0], node->vel[1], node->vel[2]};
      body.set_omega({0, 0, 0});
      parked.push_back(batch.cars.size());
      auto& car = batch.cars.emplace_back();
      car.kinematic = true;
      car.chassis = chassis;
      car.rec = &rec;
      car.incarnation = node->incarnation;
      car.resource = rec.state.resource;
      car.world = frame;
      car.dynamics.body = body;
      {
        // Map props in its path become loose bodies, as before a released
        // car (#336): its box and where it is a quarter second on, plus
        // half a metre. A lane car passing a sidewalk prop does not wake it.
        const auto ahead = body.velocity * .25;
        WakeBox box{1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f};
        for (const auto& corner : body.corners())
          for (const auto& p : {corner, corner + ahead})
            for (int axis = 0; axis < 3; ++axis) {
              const float v = float(axis == 0 ? p.x : axis == 1 ? p.y : p.z);
              box[axis] = std::min(box[axis], v - .5f);
              box[axis + 3] = std::max(box[axis + 3], v + .5f);
            }
        if (std::all_of(box.begin(), box.end(), [](float v) { return std::isfinite(v); }))
          batch.wake.push_back(box);
      }
      car.ready = true;
      continue;
    }
    auto* node = gameref_get(chassis);
    if (!node || !contact_visible(chassis)) {
      ineligible();
      continue;
    }
    const int64_t setup_start = dbg::now_ns();
    SimCar car;
    car.wheel_draw.input = rec.steering_input;
    car.wheel_draw.correction = rec.steering_correction;
    const bool active = !(rec.physics_suspended && !rec.physics_pending_placement);
    PartMatrix frame, parent = eye_matrix();
    if (active) {
      const auto saved_body = rec.dynamics.body;
      const auto saved_local = node_local(chassis);
      const bool was_ready = rec.physics_ready;
      try {
        if (!scene_instances_script_matrix(chassis, frame.data()) ||
            (node->parent && !scene_instances_script_matrix(node->parent, parent.data()))) {
          ineligible();
          continue;
        }
        const auto local = node_local(chassis);
        if (!finite_frame(frame) || !finite_frame(parent) || !finite_frame(local))
          throw std::runtime_error("non-finite chassis frame");
        bool external = node->parent != rec.physics_parent;
        for (size_t i = 0; i < 16; ++i)
          external = external || std::fabs(local[i] - rec.published_frame[i]) > 1e-5f;
        if (external) rec.physics_ready = false;
        // Each setup step's share (#636).
        using K = dbg::Kind;
        static auto& t_configure = dbg::stat("Physics/Sync/Prepare batch/Cars/Drive and wheel setup/Configure (dirty)", K::Time);
        static auto& t_wheels = dbg::stat("Physics/Sync/Prepare batch/Cars/Drive and wheel setup/Wheels", K::Time, {},
                                          "dynamics_wheels: clutch, flywheel, differentials, gearbox, corners");
        static auto& t_rates = dbg::stat("Physics/Sync/Prepare batch/Cars/Drive and wheel setup/Wheel rates", K::Time);
        static auto& t_roll = dbg::stat("Physics/Sync/Prepare batch/Cars/Drive and wheel setup/Anti-roll", K::Time);
        static auto& t_drive = dbg::stat("Physics/Sync/Prepare batch/Cars/Drive and wheel setup/Drive", K::Time, {},
                                         "configure_drive: engine, gearbox, controls");
        static auto& t_aero = dbg::stat("Physics/Sync/Prepare batch/Cars/Drive and wheel setup/Aero and body (dirty)", K::Time);
        {
          dbg::Timer timer(t_configure);
          if ((!rec.physics_ready || rec.physics_dirty) && !dynamics_configure(chassis, rec, frame)) {
            ineligible();
            continue;
          }
        }
        {
          dbg::Timer timer(t_wheels);
          dynamics_wheels(rec);
        }
        {
          dbg::Timer timer(t_rates);
          apply_wheel_rates(rec, 0, nullptr, 0);
        }
        {
          dbg::Timer timer(t_roll);
          configure_anti_roll(rec);
        }
        {
          dbg::Timer timer(t_drive);
          car.drive = configure_drive(chassis, rec, chassis == controlled);
        }
        car.configured = true;
        if (rec.body_support_dirty) {
          dbg::Timer timer(t_aero);
          rebuild_aerodynamics(chassis, rec);
          rebuild_body_support(chassis, rec);
        }
        car.local = local;
      } catch (const std::exception& error) {
        suspend_chassis(chassis, rec, *node, saved_body, saved_local, was_ready, error.what());
        ineligible();
        continue;
      }
    } else {
      if (rec.physics_fault_reported || (!rec.physics_ready && rec.physics_pending_placement)) {
        ineligible();
        continue;
      }
      if ((node->parent && !scene_instances_script_matrix(node->parent, parent.data())) ||
          !scene_instances_script_matrix(chassis, frame.data())) {
        ineligible();
        continue;
      }
      const auto local = node_local(chassis);
      const bool external = node->parent != rec.physics_parent || local != rec.published_frame;
      // setMatrix/park has authority over an asleep car too. Never publish a
      // stale solver body back over a new scripted placement.
      if (external || !rec.physics_ready || rec.physics_dirty) {
        if (!dynamics_configure(chassis, rec, frame, true)) {
          ineligible();
          continue;
        }
        rec.dynamics.body.velocity = rec.dynamics.body.momentum = {};
        rec.published_frame = local;
      }
      car.local = local;
    }
    const int64_t copy_start = dbg::now_ns();
    setup_ns += copy_start - setup_start;
    struct Lap {
      int64_t start, &sum;
      ~Lap() { sum += dbg::now_ns() - start; }
    } lap_copy{copy_start, copy_ns};
    car.chassis = chassis;
    car.rec = &rec;
    car.incarnation = node->incarnation;
    car.resource = rec.state.resource;
    car.controlled = chassis == controlled;
    car.parent = parent;
    car.world = frame;
    car.dynamics = rec.dynamics;
    car.dynamics.body.velocity += rec.panel_velocity;
    car.dynamics.body.momentum += rec.panel_momentum;
    rec.panel_velocity = rec.panel_momentum = {};
    car.floor_patch = rec.floor_patch;
    car.ready = rec.physics_ready;
    car.released = rec.physics_released;
    car.suspended = rec.physics_suspended;
    car.pending = rec.physics_pending_placement;
    car.fault_reported = rec.physics_fault_reported;
    car.quiet_ticks = rec.physics_quiet_ticks;
    car.engine_running = rec.engine_running;
    car.render_blend = rec.render_blend;
    car.render_from_position = rec.render_from_position;
    car.render_from_orientation = rec.render_from_orientation;
    car.nitro_remaining = rec.nitro_remaining;
    car.nitro_capacity = nitro_capacity(chassis);
    car.nitro_rate = comp(chassis, "consumption_nitro");
    car.nitro_input = rec.nitro_input;
    car.nitro_requested = rec.nitro_requested;
    car.nitro_active = rec.nitro_active;
    car.nitro_flame = rec.nitro_flame;
    car.nitro_random = rec.nitro_random;
    car.steering_input = rec.steering_input;
    car.steering_request = rec.steering_request;
    car.steering_correction = rec.steering_correction;
    car.cockpit_offset = rec.cockpit_offset;
    car.mileage = rec.mileage;
    car.head_steer = options.head_steer;
    car.head_acceleration = options.head_acceleration;
    car.head_velocity = options.head_velocity;
    car.steering = steering_geometry(rec);
    car.steer = steering_input(car.drive.controls);
    if (rec.deformation) {
      const auto probes = chassis_probe_points(rec.dynamics.body, .18);
      for (size_t i = 0; i < probes.size(); ++i)
        car.probe_shift[i] = rec.deformation->displacement(probes[i]);
    }
    (active ? stepping : parked).push_back(batch.cars.size());
    batch.cars.push_back(std::move(car));
  }
  if (open) {
    const SimCar* player = nullptr;
    for (const auto& car : batch.cars)
      if (car.controlled && car.released) player = &car;
    for (auto& car : batch.cars)
      if (player && !car.controlled && car.released && car.dynamics.drive.native_traffic)
        car.stride = traffic_stride(
            (car.dynamics.body.position - player->dynamics.body.position).length());
  }
  // The next frame's race AI follows the distance to the player, for every
  // AI car, not only the native traffic whose solver runs at that stride
  // (#647).
  {
    const SimCar* player = nullptr;
    for (const auto& car : batch.cars)
      if (car.controlled && car.released) player = &car;
    for (const auto& car : batch.cars)
      if (auto* r = record(car.chassis))
        r->ai_stride = player && !car.controlled && car.released
            ? traffic_stride((car.dynamics.body.position -
                              player->dynamics.body.position).length())
            : 1;
  }
  // Live ids order the pair contacts; give them in the former order: stepping
  // cars first, then parked ones.
  for (auto* order : {&stepping, &parked})
    for (size_t index : *order) {
      auto& car = batch.cars[index];
      gameref_make_live(car.chassis);
      car.live_id = gameref_get(car.chassis)->live_id;
    }
  prep_kinematic.add(double(kinematic_ns) * 1e-6);
  prep_setup.add(double(setup_ns) * 1e-6);
  prep_copy.add(double(copy_ns) * 1e-6);
  lap(stats.prepare_cars);

  for (auto it = loose_panels.begin(); it != loose_panels.end();) {
    auto current = it++;
    auto& loose = current->second;
    auto* part = loose.part;
    auto* node = gameref_get(part);
    auto* rec = record(part);
    const bool native_dynamic = rec && rec->config->native_kind == "native_dynamic";
    PartMatrix parent_frame;
    if (!node || !node->parent) {
      loose_panels.erase(current);
      part_destroy(part);
      continue;
    }
    if (!scene_instances_script_matrix(node->parent, parent_frame.data()) ||
        (native_dynamic && !scene_instances_ground_frame(node->parent, parent_frame.data()))) {
      // Its world is no longer the active one (the garage, or a new visit to
      // the city with a new GroundRef). A map prop becomes scenery again where
      // it last was, so the instances it replaced are not left hidden.
      if (native_dynamic && rec->physics_ready) {
        const auto frame = loose.body.frame();
        scene_instances_settle_dynamic(part, frame.data());
      }
      loose_panels.erase(current);
      part_destroy(part);
      continue;
    }
    if (native_dynamic && !rec->physics_ready) {
      // Placement ownership is the map, not whichever car was controlled when
      // the prop woke. The first tick resolves its ground-shell transform.
      loose.body.set_frame(part_matrix_multiply(parent_frame, rec->published_frame));
      rec->physics_ready = true;
    }
    SimLoose sim;
    sim.part = part;
    sim.created = current->first;
    sim.resource = rec ? rec->state.resource : 0;
    sim.native_dynamic = native_dynamic;
    if (rec && rec->config) sim.sound = body_sound(*rec->config);
    sim.parent_frame = parent_frame;
    sim.body = loose.body;
    sim.vehicle = loose.vehicle;
    sim.quiet_ticks = loose.quiet_ticks;
    sim.far_awake_ticks = loose.far_awake_ticks;
    sim.exit_ticks = loose.exit_ticks;
    sim.rest_anchor = loose.rest_anchor;
    if (loose.exit_ticks)
      if (const auto* owner = gameref_find_live(loose.vehicle))
        if (const auto* carrier = record(static_cast<Object*>(owner->key))) {
          for (size_t i = 0; i < batch.cars.size() && sim.carrier < 0; ++i)
            if (batch.cars[i].rec == carrier) sim.carrier = static_cast<int>(i);
          if (sim.carrier < 0) {
            sim.carrier_fixed = true;
            sim.carrier_body = carrier->dynamics.body;
          }
        }
    batch.loose.push_back(std::move(sim));
  }

  std::unordered_set<void*> live;
  for (auto* state : gameref_simulated_bodies()) {
    void* key = state->key;
    PartMatrix parent_frame;
    if (!state->parent || !contact_visible(static_cast<Object*>(key)) ||
        !scene_instances_script_matrix(state->parent, parent_frame.data()))
      continue;
    live.insert(key);
    auto& free = free_bodies[key];
    // Keep the published pose until the complete step has succeeded.
    const std::array<float, 3> saved_pos = free.configured
        ? std::array{free.pos[0],free.pos[1],free.pos[2]}
        : std::array{state->pos[0],state->pos[1],state->pos[2]};
    const std::array<float, 3> saved_ypr = free.configured
        ? std::array{free.ypr[0],free.ypr[1],free.ypr[2]}
        : std::array{state->ypr[0],state->ypr[1],state->ypr[2]};
    try {
      const bool moved = !std::equal(free.pos, free.pos + 3, state->pos) ||
                         !std::equal(free.ypr, free.ypr + 3, state->ypr);
      const bool changed = !free.configured || free.live_id != state->live_id ||
                           free.type_id != state->type_id;
      if (changed || moved || state->state_velocity) {
        // New body, reused key, setMatrix or setState: start at the script
        // pose, at rest unless setState gave velocities.
        if (changed) {
          free = FreeBody{};
          free.live_id = state->live_id;
          free.type_id = state->type_id;
          if (!configure_free_body(*state, free.body)) {
            gameref_set_physics_simulated(key, false);
            continue;
          }
          free.configured = true;
        }
        float local[16];
        PartMatrix script_local;
        scene_instances_local_matrix(*state, local);
        std::copy(local, local + 16, script_local.begin());
        free.body.set_frame(part_matrix_multiply(parent_frame, script_local));
        free.body.velocity = free.body.momentum = {};
        if (state->state_velocity) {
          // GameRef.setState (#336): its velocities are in the parent's
          // frame, as script_motion publishes them.
          const auto world = [&](const float* v) {
            return physics::Vec3{parent_frame[0] * v[0] + parent_frame[4] * v[1] + parent_frame[8] * v[2],
                                 parent_frame[1] * v[0] + parent_frame[5] * v[1] + parent_frame[9] * v[2],
                                 parent_frame[2] * v[0] + parent_frame[6] * v[1] + parent_frame[10] * v[2]};
          };
          free.body.velocity = world(state->vel);
          free.body.set_omega(world(state->angular_vel));
          state->state_velocity = false;
        }
        free.quiet_ticks = 0;
        std::copy(state->pos, state->pos + 3, free.pos);
        std::copy(state->ypr, state->ypr + 3, free.ypr);
      }
    } catch (const std::exception& error) {
      disable_free_body(*state, key, saved_pos, saved_ypr, error.what());
      live.erase(key);
      continue;
    }
    SimFree sim;
    sim.key = key;
    sim.live_id = state->live_id;
    sim.shape = state->physics_shape;
    // A resource body has its object's CFG; a box or sphere has none.
    if (state->physics_shape == PhysicsShape::Resource && state->type_id > 0)
      sim.sound = body_sound(*configuration(static_cast<uint32_t>(state->type_id)));
    sim.parent_frame = parent_frame;
    sim.body = free.body;
    sim.quiet_ticks = free.quiet_ticks;
    sim.rest_anchor = free.rest_anchor;
    std::copy(free.pos, free.pos + 3, sim.pos.begin());
    std::copy(free.ypr, free.ypr + 3, sim.ypr.begin());
    batch.free.push_back(std::move(sim));
  }
  std::erase_if(free_bodies, [&](const auto& entry) { return !live.contains(entry.first); });
  lap(stats.prepare_bodies);

  // Car shells for loose and free bodies; parts keep their place on the
  // chassis during a batch. Only a car that can reach such a body within the
  // batch needs them: the contact test (sim_near) with this batch's travel and
  // a margin for acceleration.
  const double batch_seconds =
      open ? horizon_steps * physics::VehicleDynamics::timestep
           : ticks / double(physics::VehicleDynamics::update_frequency);
  const auto may_meet = [&](const physics::RigidBody& car, const physics::RigidBody& body) {
    const auto gap = body.position - car.position;
    const double reach = ((car.maximum - car.minimum).length() +
                          (body.maximum - body.minimum).length()) * .5 + 3 +
        (car.velocity.length() + body.velocity.length()) * (batch_seconds + .1) * 2;
    return gap.dot(gap) < reach * reach;
  };
  if (!batch.loose.empty() || !batch.free.empty())
    for (auto& car : batch.cars) {
      const auto& body = car.dynamics.body;
      if (std::none_of(batch.loose.begin(), batch.loose.end(),
                       [&](const SimLoose& loose) { return may_meet(body, loose.body); }) &&
          std::none_of(batch.free.begin(), batch.free.end(),
                       [&](const SimFree& free) { return may_meet(body, free.body); }))
        continue;
      const auto inverse_script = part_matrix_inverse_rigid(world_matrix(car.chassis));
      for (const auto& installed : part_installed_tree(car.chassis)) {
        auto* part = record(installed.object);
        if (part != car.rec && part->config->category != 2) continue;
        const auto& mesh = part_collision_mesh(*part);
        if (mesh.indices.empty()) continue;
        car.shells.push_back(
            {&mesh, part_matrix_multiply(inverse_script, world_matrix(installed.object))});
      }
    }
  // Slipstream sources (#549): the released cars moving faster than 5 m/s.
  for (size_t i = 0; i < batch.cars.size(); ++i) {
    const auto& car = batch.cars[i];
    const auto& body = car.dynamics.body;
    if (!car.released || !(body.velocity.length() > 5)) continue;
    batch.slipstream.push_back(
        {i, body.position, body.velocity, std::max(.5, .5 * (body.maximum.x - body.minimum.x))});
  }
  lap(stats.prepare_shells);
  {
    size_t kinematic = 0, coarse = 0;
    for (const auto& car : batch.cars) {
      kinematic += car.kinematic;
      coarse += car.stride > 1;
    }
    stats.cars.set(double(batch.cars.size()));
    stats.kinematic.set(double(kinematic));
    stats.active.set(double(stepping.size()));
    stats.coarse.set(double(coarse));
    stats.loose_count.set(double(batch.loose.size()));
    stats.free_count.set(double(batch.free.size()));
  }
  return batch;
}

// The host's part after a batch: write the bodies back, then publish them and
// apply damage, crush cages, loose-body lifetimes and scene changes in solver
// order.
// Force feedback: the hardest hit on the controlled car since the last
// update (-1..1, positive turns the wheel left), from the committed impacts.
double feedback_jolt = 0;
// Car pairs that hit each other, for EVENT_COLLISION (part_take_collisions).
std::vector<std::pair<Object*, Object*>> pending_collisions;
void commit_batch(SimBatch& batch) {
  trace_flush();
  wind_clock += batch.solver_steps * physics::VehicleDynamics::timestep;
  std::vector<Object*> released;
  const auto current = [](const SimCar& car) -> GameRefState* {
    if (record(car.chassis) != car.rec) return nullptr;
    auto* node = gameref_get(car.chassis);
    return node && node->incarnation == car.incarnation ? node : nullptr;
  };
  for (auto& car : batch.cars) {
    auto* node = current(car);
    if (!node) continue;
    auto& rec = *car.rec;
    // Traffic put back on its lane while this batch ran (#620): the lane
    // pose has authority, not the solver's last step.
    if (rec.external_motion) continue;
    rec.dynamics = car.dynamics;
    rec.physics_ready = car.ready;
    rec.physics_released = car.released;
    rec.physics_suspended = car.suspended;
    rec.physics_pending_placement = car.pending;
    rec.physics_fault_reported = car.fault_reported;
    rec.physics_quiet_ticks = car.quiet_ticks;
    rec.engine_running = car.engine_running;
    rec.render_blend = car.render_blend;
    rec.render_from_position = car.render_from_position;
    rec.render_from_orientation = car.render_from_orientation;
    if (car.render_blend) rec.render_parent = car.parent;
    rec.nitro_remaining = car.nitro_remaining;
    rec.nitro_input = car.nitro_input;
    rec.nitro_requested = car.nitro_requested;
    rec.nitro_active = car.nitro_active;
    rec.nitro_flame = car.nitro_flame;
    rec.nitro_random = car.nitro_random;
    rec.steering_input = car.steering_input;
    rec.steering_request = car.steering_request;
    rec.steering_correction = car.steering_correction;
    rec.cockpit_offset = car.cockpit_offset;
    rec.mileage = car.mileage;
    if (!car.message.empty()) std::fputs(car.message.c_str(), stderr);
    if (car.fault) {
      if (car.publish) rec.published_frame = car.local;
      stop_nitro(rec);
      restore_chassis_pose(*node, rec, car.fault_local, car.fault_was_ready);
    } else if (car.contact_fault) {
      if (car.publish) {
        // The pose it published before the failure, without its motion.
        const auto& local = car.local;
        std::copy(local.begin(), local.end(), node->local_matrix);
        node->matrix_override = true;
        std::copy(local.begin() + 12, local.begin() + 15, node->pos);
        const double pitch = std::asin(std::clamp(-double(local[9]), -1.0, 1.0));
        node->ypr[1] = static_cast<float>(pitch);
        if (std::fabs(std::cos(pitch)) > 1e-6) {
          node->ypr[0] = std::atan2(local[8], local[10]);
          node->ypr[2] = std::atan2(local[1], local[5]);
        } else {
          node->ypr[0] = std::atan2(-local[2], local[0]);
          node->ypr[2] = 0;
        }
        rec.published_frame = local;
      }
      node->render_pose = false;
      std::fill(std::begin(node->vel), std::end(node->vel), 0.f);
      std::fill(std::begin(node->angular_vel), std::end(node->angular_vel), 0.f);
    } else if (car.publish) {
      dynamics_sync(car.chassis, rec, car.parent, car.publish > 1);
    }
    if (car.wheel_draw.active && car.publish > 1 && rec.render_blend && !car.fault && !car.contact_fault) {
      if (!rec.wheel_draw) rec.wheel_draw = std::make_unique<WheelDraw>();
      *rec.wheel_draw = car.wheel_draw;
    } else {
      rec.wheel_draw.reset();
    }
  }
  // One sound per car per batch, from its hardest hit: at 1000 Hz a crash
  // reports many ticks' contacts in the same frame.
  std::unordered_map<size_t, const physics::VehicleDynamics::Impact*> loudest;
  for (const auto& impact : batch.impacts) {
    const auto& car = batch.cars[impact.car];
    if (!current(car)) continue;
    damage_chassis(car.chassis, *car.rec, impact.body, impact.hit, car.controlled, released);
    if (car.kinematic && impact.hit.speed > 1) car.rec->lane_hit = true;
    if (impact.hit.speed > 1) car.rec->ever_hit = true;
    if (car.controlled && impact.hit.speed > 1) {
      // A hit on the left of the car drags that side back: the wheel turns
      // left. 10 m/s and harder is a full jolt.
      const auto& body = impact.body;
      const auto local = body.orientation.inverse_rotate(impact.hit.point - body.position);
      const double jolt = std::copysign(std::min(1.0, impact.hit.speed / 10), -local.x);
      if (std::abs(jolt) > std::abs(feedback_jolt)) feedback_jolt = jolt;
    }
    auto& hit = loudest[impact.car];
    if (!hit || impact.hit.speed > hit->speed) hit = &impact.hit;
    const bool pair_hit = impact.other < batch.cars.size() && current(batch.cars[impact.other]);
    // Traffic drivers brake and settle after a crash (bot.ts impact mode).
    if (!car.controlled && (pair_hit || impact.hit.speed > 4))
      race_note_impact(car.chassis);
    // A hard hit on the world (walls, props, kerbs) is a collision with no
    // other car: scripts receive id 0.
    if (!pair_hit && impact.other == SIZE_MAX && impact.hit.speed > 4) {
      const std::pair<Object*, Object*> wall{car.chassis, nullptr};
      if (std::find(pending_collisions.begin(), pending_collisions.end(), wall) ==
          pending_collisions.end())
        pending_collisions.push_back(wall);
    }
    if (pair_hit) {
      const std::pair<Object*, Object*> pair{car.chassis, batch.cars[impact.other].chassis};
      const std::pair<Object*, Object*> reverse{pair.second, pair.first};
      if (std::find(pending_collisions.begin(), pending_collisions.end(), pair) ==
              pending_collisions.end() &&
          std::find(pending_collisions.begin(), pending_collisions.end(), reverse) ==
              pending_collisions.end())
        pending_collisions.push_back(pair);
    }
  }
  for (const auto& [car_index, hit] : loudest)
    if (current(batch.cars[car_index])) {
      play_impact_audio(*batch.cars[car_index].rec, *hit);
      emit_impact_sparks(*batch.cars[car_index].rec, *hit);
    }
  // Crush cages advance by the substeps the batch ran: other parts' cages as
  // the records loop advanced them, each car's by its own solver steps.
  const unsigned substeps = batch.solver_steps;
  // The active cages step together on the worker pool (#634): after a crash
  // a dozen cages at 120 Hz cost 10 ms and more on the host. Frames are read
  // before and results published after, serially, in the former order.
  struct CageRun {
    Object* part;
    Record* rec;
    unsigned steps;
    SimCar* car;  // null for a part's cage
    PartMatrix frame{};
    bool advanced = false;
  };
  static std::vector<CageRun> cages;
  cages.clear();
  static auto& cage_time = dbg::stat("Physics/Sync/Commit batch/Crush cages", dbg::Kind::Time, {},
                                     "Active crush cages stepped on the worker pool, then published");
  static auto& cage_count = dbg::stat("Physics/Cages/Active", dbg::Kind::Value, "cages");
  dbg::Timer cage_timer(cage_time);
  if (panel_cages_pending) {
    for (auto& [part, rec] : records)
      if (rec.deformation && rec.deformation->active() && rec.config->native_kind != "car")
        cages.push_back({part, &rec, substeps, nullptr});
    panel_cages_pending = !cages.empty();
  }
  for (auto& car : batch.cars)
    if (car.steps && current(car) && car.rec->deformation && car.rec->deformation->active())
      cages.push_back({car.chassis, car.rec, car.steps, &car});
  cage_count.set(double(cages.size()));
  // One floor patch per cage slot, kept across frames while it still covers.
  static std::vector<SceneFloorPatch> cage_floors;
  if (cage_floors.size() < cages.size()) cage_floors.resize(cages.size());
  for (size_t i = 0; i < cages.size(); ++i) {
    auto& cage = cages[i];
    cage.advanced = scene_instances_script_matrix(cage.part, cage.frame.data());
    if (cage.advanced) deformation_floor_patch(cage.part, *cage.rec, cage.frame, cage_floors[i]);
  }
  {
    static auto& step_time = dbg::stat("Physics/Sync/Commit batch/Crush cages/Step", dbg::Kind::Time, {},
                                       "Active crush cages stepped on the worker pool");
    dbg::Timer step_timer(step_time);
    jobs_parallel_for(cages.size(), [](size_t i) {
      auto& cage = cages[i];
      if (cage.advanced)
        cage.advanced = step_deformation(cage.part, *cage.rec, cage.steps, cage.frame, &cage_floors[i]);
    });
  }
  // Shapes to publish, in the former order: parts' cages, then cars'.
  static std::vector<std::pair<Object*, Record*>> publish;
  publish.clear();
  for (auto& cage : cages) {
    if (cage.car || !cage.advanced) continue;
    auto& rec = *cage.rec;
    Object* part = cage.part;
    rec.deformation_upload_ticks += substeps;
    if (rec.deformation_upload_ticks >= 3 || !rec.deformation->active()) {
      publish.emplace_back(part, &rec);
      rec.deformation_upload_ticks = 0;
    }
    rec.state.tear = std::min(rec.state.tear, rec.deformation->condition());
    part->fields["tear"] = Value::make_float(rec.state.tear);
    if (rec.state.parent && rec.deformation->released()) released.push_back(part);
  }
  for (auto& cage : cages) {
    if (!cage.car) continue;
    auto& car = *cage.car;
    auto& rec = *car.rec;
    deformation_advanced(rec, cage.advanced);
    if (cage.advanced) {
      rec.deformation_upload_ticks += car.steps;
      if (rec.deformation_upload_ticks >= physics::VehicleDynamics::frequency / 20 ||
          !rec.deformation->active()) {
        publish.emplace_back(car.chassis, &rec);
        car.chassis->fields["tear"] = Value::make_float(rec.state.tear);
        rec.deformation_upload_ticks = 0;
      }
    }
  }
  if (!publish.empty()) publish_deformations(publish);
  for (const auto& loose : batch.loose) {
    const auto found = loose_panels.find(loose.created);
    if (found == loose_panels.end()) continue;
    auto& panel = found->second;
    play_body_sound(panel.last_sound, loose.sound, loose.body.velocity);
    panel.body = loose.body;
    panel.quiet_ticks = loose.quiet_ticks;
    panel.far_awake_ticks = loose.far_awake_ticks;
    panel.exit_ticks = loose.exit_ticks;
    panel.rest_anchor = loose.rest_anchor;
    panel.draw.root = nullptr;
    if (!loose.published || loose.end == SimLoose::End::Fault) continue;
    if (const auto* node = gameref_get(loose.part); node && !batch.open)
      panel.draw = {loose.from, loose.parent_frame, node->parent};
    auto* rec = record(loose.part);
    if (loose.native_dynamic && rec) {
      for (size_t i = 0; i < rec->renders.size() && i < panel.render_offsets.size(); ++i)
        if (auto* state = gameref_get(rec->renders[i])) {
          const auto slot = part_matrix_multiply(loose.local, panel.render_offsets[i]);
          std::copy(slot.begin(), slot.end(), state->local_matrix);
        }
    } else if (auto* node = gameref_get(loose.part)) {
      std::copy(loose.local.begin(), loose.local.end(), node->local_matrix);
    }
  }
  for (size_t index : batch.loose_ended) {
    const auto& loose = batch.loose[index];
    if (!loose_panels.contains(loose.created)) continue;
    if (loose.end == SimLoose::End::Fault) {
      std::fputs(loose.message.c_str(), stderr);
      if (loose.native_dynamic) scene_instances_settle_dynamic(loose.part, nullptr);
    } else {
      scene_instances_settle_dynamic(
          loose.part, loose.end == SimLoose::End::Settle ? loose.end_frame.data() : nullptr);
    }
    loose_panels.erase(loose.created);
    part_destroy(loose.part);
  }
  for (const auto& free : batch.free) {
    auto* state = gameref_get(free.key);
    const auto found = free_bodies.find(free.key);
    if (!state || !state->physics_simulated || state->live_id != free.live_id ||
        found == free_bodies.end() || state->type_id != found->second.type_id ||
        state->state_velocity) continue;
    if (free.disabled) {
      disable_free_body(*state, free.key, free.pos, free.ypr, free.message.c_str());
      continue;
    }
    auto& body = found->second;
    play_body_sound(body.last_sound, free.sound, free.body.velocity);
    body.body = free.body;
    body.quiet_ticks = free.quiet_ticks;
    body.rest_anchor = free.rest_anchor;
    body.draw.root = nullptr;
    state->render_pose = false;
    if (!free.published) continue;
    if (!batch.open) body.draw = {free.from, free.parent_frame, state->parent};
    state->matrix_override = false;
    std::copy(free.pos.begin(), free.pos.end(), state->pos);
    std::copy(free.ypr.begin(), free.ypr.end(), state->ypr);
    std::copy(free.motion.begin(), free.motion.begin() + 3, state->vel);
    std::copy(free.motion.begin() + 3, free.motion.end(), state->angular_vel);
    std::copy(free.pos.begin(), free.pos.end(), body.pos);
    std::copy(free.ypr.begin(), free.ypr.end(), body.ypr);
  }
  for (const auto& box : batch.wake) scene_instances_wake_dynamics(box.data(), box.data() + 3);
  // After all contact iteration: creating a loose body inserts into `records`.
  scene_instances_promote_dynamics();
  // Wheels whose mounts failed when a chassis cage settled (advance_deformation).
  released.insert(released.end(), settled_wheel_releases.begin(), settled_wheel_releases.end());
  settled_wheel_releases.clear();
  for (auto* part : released)
    if (auto* panel = record(part))
      if (auto* chassis = car(part))
        if (auto* vehicle = record(chassis))
          detach_panel(part, *panel, chassis, *vehicle);
}

PartMatrix drawn_body_frame(const BodyPose& start, const physics::RigidBody& body,
                            const PartMatrix& parent, double alpha) {
  const auto& from = start.orientation;
  const auto& to = body.orientation;
  // q and -q are equivalent. Interpolate along the shorter arc, keeping
  // rotation about the body's centre of mass even for off-centre meshes.
  const double sign =
      from.x * to.x + from.y * to.y + from.z * to.z + from.w * to.w < 0 ? -1 : 1;
  const double a = (1 - alpha) * sign;
  physics::RigidBody drawn = body;
  drawn.position = start.position + (body.position - start.position) * alpha;
  drawn.orientation = physics::Quaternion{from.x * a + to.x * alpha,
                                          from.y * a + to.y * alpha,
                                          from.z * a + to.z * alpha,
                                          from.w * a + to.w * alpha}.normalized();
  return part_matrix_multiply(part_matrix_inverse_rigid(parent), drawn.frame());
}

void publish_body_draws(double alpha) {
  for (const auto& [id, panel] : loose_panels) {
    auto* node = gameref_get(panel.part);
    if (!node) continue;
    const bool draw = panel.draw.root && panel.draw.root == node->parent && alpha < 1;
    PartMatrix local;
    if (draw) local = drawn_body_frame(panel.draw.from, panel.body, panel.draw.parent, alpha);
    if (panel.render_offsets.empty()) {
      node->render_pose = false;
      if (draw && node->matrix_override) gameref_publish_render_matrix(*node, local.data());
      continue;
    }
    // Map objects have sibling render slots. Their CFG offsets must all
    // use the same body frame, including the first slot on the object.
    const auto* rec = record(panel.part);
    if (!rec) continue;
    for (size_t i = 0; i < rec->renders.size() && i < panel.render_offsets.size(); ++i) {
      auto* slot = gameref_get(rec->renders[i]);
      if (!slot) continue;
      slot->render_pose = false;
      if (draw && slot->parent == panel.draw.root && slot->matrix_override)
        gameref_publish_render_matrix(*slot, part_matrix_multiply(local, panel.render_offsets[i]).data());
    }
  }
  for (const auto& [key, body] : free_bodies) {
    if (!body.draw.root) continue;
    auto* node = gameref_get(key);
    if (!node || node->live_id != body.live_id) continue;
    node->render_pose = false;
    if (!node->physics_simulated || node->state_velocity || node->matrix_override ||
        node->parent != body.draw.root || alpha >= 1 ||
        !std::equal(body.pos, body.pos + 3, node->pos) ||
        !std::equal(body.ypr, body.ypr + 3, node->ypr)) continue;
    gameref_publish_render_matrix(*node, drawn_body_frame(body.draw.from, body.body, body.draw.parent, alpha).data());
  }
}

void publish_wheel_draws(Record& rec, double alpha) {
  auto& draw = *rec.wheel_draw;
  draw.drawn = true;
  std::array<PartMatrix, 4> arm, hub, rim;
  const auto steering = steering_geometry(rec);
  for (size_t i = 0; i < 4; ++i) {
    if (!rec.dynamics.wheels[i].enabled) continue;
    const double steer = steered_wheel_angle(steering, rec.steering_input, rec.steering_correction, i);
    physics::WheelState state;
    const double angle = draw.wheels[i].sample(rec.dynamics.state[i], steer, alpha, state);
    bool fitted = false;
    wheel_frames(rec, i, state, angle, arm[i], hub[i], rim[i], fitted);
    draw.hubs[i] = hub[i];
    // Keep all local slot, mesh and mate offsets. Children such as tyres
    // inherit this move once through their normal scene hierarchy.
    arm[i] = part_matrix_multiply(arm[i], part_matrix_inverse_rigid(rec.travel_frame[i]));
    hub[i] = part_matrix_multiply(hub[i], part_matrix_inverse_rigid(rec.steered_frame[i]));
    rim[i] = part_matrix_multiply(rim[i], part_matrix_inverse_rigid(rec.rolling_frame[i]));
  }
  const auto move = [&](void* key, size_t corner, const auto& delta) {
    if (corner >= 4 || !rec.dynamics.wheels[corner].enabled) return;
    auto* node = gameref_get(key);
    if (!node || !node->matrix_override) return;
    PartMatrix local;
    std::copy_n(node->local_matrix, 16, local.begin());
    gameref_publish_render_matrix(*node, part_matrix_multiply(delta[corner], local).data());
  };
  for (const auto& wheel : rec.inline_wheels) move(wheel.node, wheel.corner, rim);
  for (const auto& slot : rec.config->slots) {
    if (!corner_gear(slot.type)) continue;
    const auto child = rec.children.find(slot.id);
    if (child != rec.children.end())
      move(child->second, slot.type % 100 - 1, slot.type >= 301 ? arm : slot.type >= 201 ? hub : rim);
  }
}

// The batch clock leaves a fraction of a host tick unsimulated. The
// free-running clock publishes the latest solver pose (alpha == 1).
void publish_render_poses(double alpha) {
  perf::Scope timing(perf::Zone::Interpolation);
  alpha = std::clamp(alpha, 0., 1.);
  publish_body_draws(alpha);
  const auto cars = car_records();
  for (auto [chassis, rec_ptr] : *cars) {
    auto& rec = *rec_ptr;
    if (rec.wheel_draw) rec.wheel_draw->drawn = false;
    auto* node = gameref_get(chassis);
    if (!node) continue;
    node->render_pose = false;
    if (!rec.render_blend || !node->matrix_override || alpha >= 1 ||
        node->parent != rec.physics_parent ||
        !std::equal(rec.published_frame.begin(), rec.published_frame.end(), node->local_matrix))
      continue;
    const auto local = drawn_body_frame({rec.render_from_position, rec.render_from_orientation},
                                        rec.dynamics.body, rec.render_parent, alpha);
    gameref_publish_render_matrix(*node, local.data());
    if (rec.wheel_draw && rec.wheel_draw->active && rec.dynamic_frames)
      publish_wheel_draws(rec, alpha);
  }
}

void transform_point(const PartMatrix& m, float x, float y, float z, float out[3]) {
  out[0] = m[0] * x + m[4] * y + m[8] * z + m[12];
  out[1] = m[1] * x + m[5] * y + m[9] * z + m[13];
  out[2] = m[2] * x + m[6] * y + m[10] * z + m[14];
}

float ped_unit() {
  ped_rng = ped_rng * 1664525u + 1013904223u;
  return (ped_rng >> 8) * (1.f / 16777216.f);
}

void pose_steering_wheels(double alpha) {
  const auto cars = car_records();
  for (auto [chassis, rec_ptr] : *cars) {
    auto& rec = *rec_ptr;
    if (!rec.config->has_steering)
      continue;
    const PartSlot* mount = nullptr;
    for (const auto& slot : rec.config->slots)
      if (slot.type == 11) mount = &slot;
    if (!mount) continue;
    const auto child = rec.children.find(mount->id);
    if (child == rec.children.end()) continue;
    auto* node = gameref_get(child->second);
    auto* wheel = record(child->second);
    if (!node || !wheel) continue;
    PartMatrix mount_frame;
    if (!mount_matrix(*rec.config, *mount, mount_frame)) continue;
    PartMatrix own = eye_matrix();
    for (const auto& slot : wheel->config->slots)
      if (slot.id == wheel->state.own_slot) {
        part_slot_matrix(*wheel->config, slot, own);
        break;
      }
    // A road car's steering ratio (#383): 14 degrees of steering wheel per
    // degree at the road wheels, about 1.4 turns to lock. The column used to
    // turn like the road wheels, a few degrees at speed.
    const auto inverse = part_matrix_inverse_rigid(own);
    const auto column = [&](double steer) {
      constexpr double kSteeringRatio = 14;
      const float angle = static_cast<float>(steer * kSteeringRatio);
      const float c = std::cos(angle), s = std::sin(angle);
      PartMatrix spin = eye_matrix();
      spin[0] = spin[5] = c;
      spin[1] = s;
      spin[4] = -s;
      return part_matrix_multiply(mount_frame, part_matrix_multiply(spin, inverse));
    };
    const double steer = chassis_steering_angle(rec);
    const auto posed = column(steer);
    std::copy(posed.begin(), posed.end(), node->local_matrix);
    node->matrix_override = true;
    node->render_pose = false;
    if (rec.wheel_draw && rec.wheel_draw->drawn) {
      const auto& draw = *rec.wheel_draw;
      const double from = column_angle(rec, draw.input, draw.correction);
      gameref_publish_render_matrix(*node, column(std::lerp(from, steer, alpha)).data());
    }
  }
}

// Instrument values, shared by the overlay HUD and the dashboard pins.
// Without an engine the tachometer rests at zero.
double gauge_rpm(const Record& rec) {
  return rec.dynamics.drive.torque ? rec.dynamics.engine_omega * 9.54929658551372 : 0;
}
double gauge_speed(const Record& rec) {
  return rec.dynamics.body.velocity.length() * 3.6;
}
// Dashboard pins follow their chassis every frame (#301), like the column.
void pose_cockpit_needles() {
  // Only cars have needles (#652).
  const auto cars = car_records();
  for (auto [chassis, rec_ptr] : *cars) {
    auto& rec = *rec_ptr;
    for (const auto& needle : rec.needles) {
      auto* node = gameref_get(needle.node);
      if (!node) continue;
      const auto& cfg = rec.config->cockpit[static_cast<size_t>(needle.gauge)];
      const double value = needle.gauge == CockpitGauge::Rpm ? gauge_rpm(rec) : gauge_speed(rec);
      const auto local = cockpit_needle_matrix(cfg, value);
      std::copy(local.begin(), local.end(), node->local_matrix);
      node->matrix_override = true;
    }
  }
}

float wheel_rim_radius(Object* wheel) {
  const auto* rec = record(wheel);
  if (!rec) return 0.15f;
  float radius = 0.f;
  for (auto* render : rec->renders) {
    const auto* node = gameref_get(render);
    if (!node) continue;
    const auto mesh = scene_instances_geometry(static_cast<uint32_t>(node->type_id));
    if (!mesh) continue;
    const float scale = mesh->position_scale > 0.f ? mesh->position_scale : 0.01f;
    for (size_t i = 0; i + 1 < mesh->positions.size(); i += 3) {
      const float x = mesh->positions[i] * scale;
      const float y = mesh->positions[i + 1] * scale;
      radius = std::max(radius, std::sqrt(x * x + y * y));
    }
  }
  return radius >= 0.05f && radius <= 0.5f ? radius : 0.15f;
}

void* chassis_root(Object* chassis);

void release_driver(Object* chassis, DriverSeat& seat) {
  gameref_release_render_mask(seat.duplicate_mask);
  if (seat.owned && seat.render && gameref_get(seat.render)) {
    gameref_remove(seat.render);
  } else if (auto* node = seat.render ? gameref_get(seat.render) : nullptr;
             node && node->occupant && node->parent == chassis) {
    // A script's figure (corpse, a brain's driver) leaves the car, as the
    // executable detaches it (0x00449570).
    gameref_set_parent(seat.render, nullptr);
  }
  seat.render = nullptr;
  seat.owned = false;
  seat.gear = -1;
  seat.shifting = false;
}

Object* player_render() {
  if (!runtime) return nullptr;
  if (Object* controller = host_input_player_controller(*runtime)) {
    const auto found = controller_renders.find(controller);
    const auto* node = found != controller_renders.end() ? gameref_get(found->second) : nullptr;
    if (node && node->kind == GameRefKind::RenderRef && node->type_id) return found->second;
  }
  const Value player = runtime->get_static("java.game.GameLogic", "player");
  if (player.tag != ValueTag::Obj || !player.v.o) return nullptr;
  Object* render = part_field(player.v.o, "render");
  const auto* node = gameref_get(render);
  if (!node || node->kind != GameRefKind::RenderRef || !node->type_id) return nullptr;
  return render;
}

void hide_duplicate_drivers(Object* chassis, Object* keep, int32_t type, DriverSeat& seat) {
  gameref_mask_duplicate_renders(seat.duplicate_mask, chassis_root(chassis), keep, type);
}

void pose_seat(Object* chassis, Object* scripted, bool default_driver);

// Renders the `corpse` command seats in a car (#748), chassis -> render.
std::unordered_map<Object*, Object*> seat_occupants;

// `corpse <seat> <render id>` (#748). A render id of 0 empties the seat: its
// render leaves the car (the exe detaches it, 0x00449570).
void seat_occupant_set(Object* chassis, Object* render) {
  const auto found = seat_occupants.find(chassis);
  if (found != seat_occupants.end() && found->second != render) {
    if (auto* node = gameref_get(found->second); node && node->parent == chassis)
      gameref_set_parent(found->second, nullptr);
    seat_occupants.erase(found);
  }
  if (render) {
    // Moving the same figure between cars must not alternate its parent
    // every frame according to the map's iteration order.
    std::erase_if(seat_occupants, [render](const auto& entry) { return entry.second == render; });
    seat_occupants[chassis] = render;
  }
}

// The controlled car's driver (the player's render, or a host vin), then
// every render `corpse` seated in another car.
void pose_driver() {
  static auto& pick = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Driver/Seats", dbg::Kind::Time);
  const auto start = dbg::now_ns();
  Object* controlled = part_controlled_chassis();
  for (auto it = seat_occupants.begin(); it != seat_occupants.end();) {
    const auto* node = gameref_get(it->second);
    const auto previous = drivers.find(it->first);
    const bool left = previous != drivers.end() && previous->second.render == it->second &&
                      node && node->parent != it->first;
    if (!gameref_get(it->first) || !node || left) it = seat_occupants.erase(it);
    else ++it;
  }
  // Race brains seat their figure (`renderinstance`) in the car they drive.
  std::unordered_map<Object*, Object*> brain_seats;
  for (const auto& [car, render] : race_brain_drivers())
    if (Object* chassis = as_part(car); chassis && chassis != controlled &&
                                        !seat_occupants.count(chassis))
      brain_seats[chassis] = render;
  for (auto it = drivers.begin(); it != drivers.end();) {
    if (it->first != controlled && !seat_occupants.count(it->first) &&
        !brain_seats.count(it->first)) {
      release_driver(it->first, it->second);
      it = drivers.erase(it);
    } else {
      ++it;
    }
  }
  if (!runtime || !index) return;
  Object* player = controlled ? player_render() : nullptr;
  pick.add(double(dbg::now_ns() - start) * 1e-6);
  if (controlled) pose_seat(controlled, player, true);
  for (const auto& [car, render] : seat_occupants)
    if (car != controlled) pose_seat(car, render, false);
  for (const auto& [car, render] : brain_seats) pose_seat(car, render, false);
}

void pose_seat(Object* chassis, Object* scripted, bool default_driver) {
  auto* rec = record(chassis);
  if (!rec || !rec->config || !rec->config->has_seat) {
    if (auto old = drivers.find(chassis); old != drivers.end()) {
      release_driver(chassis, old->second);
      drivers.erase(old);
    }
    return;
  }
  using K = dbg::Kind;
  static auto& placement = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Driver/Placement and mask", K::Time);
  static auto& upper_body = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Driver/Head and spine", K::Time);
  static auto& arms = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Driver/Hands", K::Time);
  static auto& legs = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Driver/Feet", K::Time);
  static auto& missing = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Drivers without a wheel", K::Count);
  int64_t mark = dbg::now_ns();
  const auto lap = [&mark](dbg::Stat& stat) {
    const auto now = dbg::now_ns();
    stat.add(double(now - mark) * 1e-6);
    mark = now;
  };
  DriverSeat& seat = drivers[chassis];
  if (scripted) {
    if (seat.render != scripted) {
      release_driver(chassis, seat);
      seat.render = scripted;
      seat.owned = false;
      std::fprintf(stderr, "[driver] vin seated\n");
    }
  } else if (!seat.render && default_driver) {
    const RpkPack* pack = index->pack_by_name("humans.rpk");
    if (!pack || !index->model_for_resource(pack->pack_id, 0x000C).ok) return;
    Object* render = runtime->new_object("java.util.resource.RenderRef");
    auto* node = gameref_upsert(render, GameRefKind::RenderRef);
    gameref_set_type(*node, static_cast<int32_t>(RpkIndex::make_full_id(pack->pack_id, 0x000C)));
    node->script = render;
    node->alias = "driver";
    node->empty = false;
    gameref_set_parent(render, chassis);
    node->matrix_override = true;
    seat.render = render;
    seat.owned = true;
    std::fprintf(stderr, "[driver] vin seated\n");
  }
  auto* node = gameref_get(seat.render);
  if (!node) {
    seat.render = nullptr;
    seat.owned = false;
    return;
  }
  if (node->parent != chassis) gameref_set_parent(seat.render, chassis);
  node->empty = false;
  node->occupant = true;
  const PartMatrix seat_m = part_pose_matrix(rec->config->seat);
  std::copy(seat_m.begin(), seat_m.end(), node->local_matrix);
  node->matrix_override = true;
  hide_duplicate_drivers(chassis, seat.render, node->type_id, seat);
  lap(placement);
  // Solve from the bind pose every frame. Carrying last frame's joints makes
  // the measured limb length shrink until the body collapses onto the wheel.
  character_reset_pose(seat.render);
  const PartMatrix inv_seat = part_matrix_inverse_rigid(seat_m);
  const auto to_cm = [&](float x, float y, float z, float out[3]) {
    float metres[3];
    transform_point(inv_seat, x, y, z, metres);
    for (int i = 0; i < 3; ++i) out[i] = metres[i] * 100.f;
  };
  const int32_t type = node->type_id;
  const auto bone = [&](const char* name) {
    return character_find_bone(seat.render, type, *index, name);
  };
  // The first cockpit camera sits where the head is, and it leans back
  // with acceleration: from inside the car, the head would fill the view.
  // Shrink it to its joint while this car's camera 0 draws the world.
  // The driving camera director (#561) says which of its views are the
  // driver's eyes; otherwise the script's cockpit camera 0 is.
  bool hide_head = camera_director_hides_head(chassis);
  if (const auto cockpit = chassis->fields.find("_hostCockpitCamera");
      !camera_director_posing() && cockpit != chassis->fields.end() && cockpit->second.v.o) {
    const GameRefState* camera = gameref_get(cockpit->second.v.o);
    hide_head = camera && camera->cockpit_index == 0 && camera == fullscreen_script_camera();
  }
  if (hide_head) {
    const int head = bone("Bip01 Head");
    if (head >= 0) character_scale_bone(seat.render, type, *index, head, 1e-3f);
  }
  if (!rec->config->cameras.empty()) {
    const auto& camera = rec->config->cameras[0].position;
    float target[3];
    to_cm(camera[0], camera[1], camera[2], target);
    // The head joint sits ~7 cm above the neck. The neck is what the chain reaches.
    target[1] -= 7.2f;
    const int spine = bone("Bip01 Spine");
    const int spine1 = bone("Bip01 Spine1");
    const int neck = bone("Bip01 Neck");
    if (spine >= 0 && spine1 >= 0 && neck >= 0) {
      // A straight spine cannot shorten by aiming along itself. Bend the
      // middle of the back toward the seat (+Z), not the chest up into the chin.
      const float pole[3] = {0.f, 0.f, 1.f};
      character_solve_limb(seat.render, type, *index, spine, spine1, neck, target, pole);
    }
  }
  lap(upper_body);
  {
    dbg::Timer timer(arms);
    const PartSlot* mount = nullptr;
    for (const auto& slot : rec->config->slots)
      if (slot.type == 11) mount = &slot;
    Object* wheel = nullptr;
    if (mount) {
      const auto child = rec->children.find(mount->id);
      if (child != rec->children.end()) wheel = child->second;
    }
    const auto* wheel_node = gameref_get(wheel);
    if (!wheel_node) missing.add(1);
    // An incomplete car still has a column. Aim at the configured steering
    // frame using the default grip size instead of leaving the arms in bind.
    if (wheel_node || rec->config->has_steering) {
      PartMatrix wheel_m = part_pose_matrix(rec->config->steering);
      if (wheel_node) {
        const float* drawn = gameref_render_matrix(*wheel_node);
        std::copy_n(drawn ? drawn : wheel_node->local_matrix, 16, wheel_m.begin());
      }
      const float grip_r = std::max(0.04f, wheel_rim_radius(wheel_node ? wheel : nullptr) - 0.015f);
      const char* sides[2] = {"L", "R"};
      // Gear-shift gesture (build 606, 0x0044D0C0 and 0x0044D260): on each
      // gear change the hand on the console side (the right one when the
      // seat is left of centre) goes to the lever knob, `shifter` plus an H
      // offset for the new gear, and returns to the wheel 0.7 s later. The
      // exe re-targets the hand at once; here it eases over 0.15 s each way.
      // Physics ticks, so a pause holds the gesture.
      static constexpr float kShiftGrid[8][3] = {
          {0.f, 0.f, 0.f},     {-.05f, 0.f, -.05f}, {-.05f, 0.f, .05f}, {0.f, 0.f, -.05f},
          {0.f, 0.f, .05f},    {.05f, 0.f, -.05f},  {.05f, 0.f, .05f},  {-.09f, 0.f, -.05f}};
      const int gear = std::clamp(rec->dynamics.gear, 0, 7);
      if (seat.gear >= 0 && gear != seat.gear) {
        seat.shift_tick = rec->dynamics.ticks;
        seat.shifting = true;
      }
      seat.gear = gear;
      float lever_weight = 0.f;
      if (seat.shifting) {
        const double t = double(rec->dynamics.ticks - seat.shift_tick) *
                         physics::VehicleDynamics::timestep;
        if (t >= .7) seat.shifting = false;
        else lever_weight = float(std::clamp(std::min(t, .7 - t) / .15, 0., 1.));
      }
      const int shift_side = rec->config->seat.position[0] < 0.f ? 1 : 0;
      float lever[3], lever_x[3], lever_down[3];
      {
        const float* knob = rec->config->shifter;
        const float* cell = kShiftGrid[gear];
        const float p[3] = {knob[0] + cell[0], knob[1] + cell[1], knob[2] + cell[2]};
        to_cm(p[0], p[1], p[2], lever);
        to_cm(p[0] + .01f, p[1], p[2], lever_x);
        to_cm(p[0], p[1] - .01f, p[2], lever_down);
        for (int i = 0; i < 3; ++i) {
          lever_x[i] -= lever[i];
          lever_down[i] -= lever[i];
        }
      }
      for (int side = 0; side < 2; ++side) {
        const float sign = side == 0 ? -1.f : 1.f;
        const float grip_angle = sign;
        float chassis_point[3];
        transform_point(wheel_m, std::sin(grip_angle) * grip_r, std::cos(grip_angle) * grip_r,
                        0.f, chassis_point);
        // `palm` is the rim's centreline at the grip. Start with the wrist
        // 7.8 cm behind it along the wheel's axis toward the driver (the
        // seat's +Z is not that axis on a raked column); refined below.
        float palm[3];
        to_cm(chassis_point[0], chassis_point[1], chassis_point[2], palm);
        physics::Vec3 axis{wheel_m[8], wheel_m[9], wheel_m[10]};
        const physics::Vec3 to_seat{seat_m[12] - wheel_m[12], seat_m[13] - wheel_m[13],
                                    seat_m[14] - wheel_m[14]};
        if (axis.x * to_seat.x + axis.y * to_seat.y + axis.z * to_seat.z < 0) axis = axis * -1.;
        float target[3];
        to_cm(chassis_point[0] + float(axis.x) * 0.078f, chassis_point[1] + float(axis.y) * 0.078f,
              chassis_point[2] + float(axis.z) * 0.078f, target);
        const std::string prefix = std::string("Bip01 ") + sides[side] + " ";
        const int upper = bone((prefix + "UpperArm").c_str());
        const int lower = bone((prefix + "Forearm").c_str());
        const int hand = bone((prefix + "Hand").c_str());
        const int clavicle = bone((prefix + "Clavicle").c_str());
        if (upper < 0 || lower < 0 || hand < 0) continue;
        if (clavicle >= 0)
          character_aim_bone(seat.render, type, *index, clavicle, upper, target, 0.8f);
        const float pole[3] = {sign * 0.5f, -1.f, 0.f};
        character_solve_limb(seat.render, type, *index, upper, lower, hand, target, pole);
        // Hold the rim: the stock fist (one hand bone, no fingers) has its grip
        // hole at about (9.5, 0, -1.2) cm in hand space, open along the hand's
        // Y axis, palm toward -Z. Put that hole on the rim's centreline, its
        // axis along the rim, the palm toward the wheel's centre and the hand
        // as straight with the forearm as that allows; re-solve the arm to the
        // resulting wrist (two passes converge to under a millimetre).
        float rim_ahead[3], centre[3];
        {
          float p[3];
          transform_point(wheel_m, std::sin(grip_angle) * grip_r + std::cos(grip_angle) * 0.01f,
                          std::cos(grip_angle) * grip_r - std::sin(grip_angle) * 0.01f, 0.f, p);
          to_cm(p[0], p[1], p[2], rim_ahead);
          to_cm(wheel_m[12], wheel_m[13], wheel_m[14], centre);
        }
        const auto unit = [](float* v) {
          const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
          if (n > 1e-6f) for (int i = 0; i < 3; ++i) v[i] /= n;
          return n > 1e-6f;
        };
        float tangent[3] = {rim_ahead[0] - palm[0], rim_ahead[1] - palm[1], rim_ahead[2] - palm[2]};
        float inward[3] = {centre[0] - palm[0], centre[1] - palm[1], centre[2] - palm[2]};
        if (side == shift_side && lever_weight > 0.f) {
          // On the knob the fist closes across the car (hole along X), palm
          // down. Blend the hole, its axis and the palm direction.
          const float w = lever_weight;
          float across[3], down[3];
          std::copy(lever_x, lever_x + 3, across);
          std::copy(lever_down, lever_down + 3, down);
          unit(tangent);
          unit(inward);
          unit(across);
          unit(down);
          for (int i = 0; i < 3; ++i) {
            palm[i] += (lever[i] - palm[i]) * w;
            tangent[i] += (across[i] - tangent[i]) * w;
            inward[i] += (down[i] - inward[i]) * w;
          }
        }
        float hand_x[3] = {}, hand_y[3] = {};
        bool oriented = false;
        const bool frame = unit(tangent) && unit(inward);
        for (int pass = 0; frame && pass < 2; ++pass) {
          float elbow[16];
          if (!character_bone_metres(seat.render, lower, elbow)) break;
          float f[3] = {palm[0] - elbow[12] * 100.f, palm[1] - elbow[13] * 100.f,
                        palm[2] - elbow[14] * 100.f};
          const float ft = f[0] * tangent[0] + f[1] * tangent[1] + f[2] * tangent[2];
          for (int i = 0; i < 3; ++i) hand_x[i] = f[i] - ft * tangent[i];
          if (!unit(hand_x)) break;
          std::copy(tangent, tangent + 3, hand_y);
          float hand_z[3] = {hand_x[1] * hand_y[2] - hand_x[2] * hand_y[1],
                             hand_x[2] * hand_y[0] - hand_x[0] * hand_y[2],
                             hand_x[0] * hand_y[1] - hand_x[1] * hand_y[0]};
          // The palm (-Z) faces the wheel's centre.
          if (hand_z[0] * inward[0] + hand_z[1] * inward[1] + hand_z[2] * inward[2] > 0)
            for (int i = 0; i < 3; ++i) { hand_y[i] = -hand_y[i]; hand_z[i] = -hand_z[i]; }
          for (int i = 0; i < 3; ++i)
            target[i] = palm[i] - hand_x[i] * 9.5f + hand_z[i] * 1.2f;
          character_solve_limb(seat.render, type, *index, upper, lower, hand, target, pole);
          oriented = true;
        }
        if (oriented) {
          // X first, then Y: Y is already perpendicular to X, so the second
          // turn is a twist about X and keeps it.
          character_align_axis(seat.render, type, *index, hand, 0, hand_x);
          character_align_axis(seat.render, type, *index, hand, 1, hand_y);
        }
      }
    }
  }
  if (rec->config->has_pedals) {
    dbg::Timer timer(legs);
    const char* sides[2] = {"L", "R"};
    for (int side = 0; side < 2; ++side) {
      const float sign = side == 0 ? -1.f : 1.f;
      float target[3];
      to_cm(rec->config->pedals[0] + sign * 0.1f, rec->config->pedals[1],
            rec->config->pedals[2], target);
      const std::string prefix = std::string("Bip01 ") + sides[side] + " ";
      const int thigh = bone((prefix + "Thigh").c_str());
      const int calf = bone((prefix + "Calf").c_str());
      const int foot = bone((prefix + "Foot").c_str());
      if (thigh < 0 || calf < 0 || foot < 0) continue;
      const float pole[3] = {0.f, 0.5f, -1.f};
      character_solve_limb(seat.render, type, *index, thigh, calf, foot, target, pole);
      // The foot bone's X is the toe. Left on the shin it points along the
      // leg, out through the pedal. Hang it down in the seat frame.
      const float down[3] = {0.f, -1.f, 0.f};
      character_align_axis(seat.render, type, *index, foot, 0, down);
    }
  }
}

std::vector<std::string> cfg_words(std::string line) {
  const auto cut = line.find_first_of(";#");
  if (cut != std::string::npos) line.resize(cut);
  if (!line.empty() && line.back() == '\r') line.pop_back();
  std::istringstream input(line);
  std::vector<std::string> words;
  for (std::string word; input >> word;) words.push_back(std::move(word));
  return words;
}

bool read_ped_kind(uint32_t type_id, PedKind* out) {
  if (!index || !out) return false;
  auto bytes = index->read_payload(type_id);
  std::string text(bytes.begin(), bytes.end());
  if (text.find("eof") == std::string::npos) {
    std::string relative = index->payload_prop(type_id, "native");
    if (relative.rfind("ped ", 0) == 0 || relative.rfind("ped\t", 0) == 0)
      relative.erase(0, 4);
    else
      relative = index->payload_prop(type_id, "sourcefile");
    while (!relative.empty() && (relative.front() == ' ' || relative.front() == '\t'))
      relative.erase(relative.begin());
    if (relative.empty()) return false;
    std::ifstream file(game_path(std::filesystem::path(index->game_root()) / relative), std::ios::binary);
    if (!file) return false;
    std::ostringstream buffer;
    buffer << file.rdbuf();
    text = buffer.str();
  }
  uint32_t render = 0, anim = 0;
  PartPose pose{};
  bool have_pose = false;
  std::istringstream lines(text);
  for (std::string line; std::getline(lines, line);) {
    const auto words = cfg_words(line);
    if (words.empty()) continue;
    if (words[0] == "render" && words.size() >= 2 && render == 0) {
      render = static_cast<uint32_t>(std::strtoul(words[1].c_str(), nullptr, 0));
      if (words.size() >= 8) {
        bool ok = true;
        for (int i = 0; i < 3 && ok; ++i) {
          char* end = nullptr;
          pose.position[i] = std::strtof(words[2 + i].c_str(), &end);
          ok = end && *end == '\0' && std::isfinite(pose.position[i]);
          pose.rotation[i] = std::strtof(words[5 + i].c_str(), &end);
          ok = ok && end && *end == '\0' && std::isfinite(pose.rotation[i]);
        }
        have_pose = ok;
      }
    } else if (words[0] == "anim" && words.size() >= 2 && anim == 0) {
      anim = static_cast<uint32_t>(std::strtoul(words[1].c_str(), nullptr, 0));
    }
  }
  if (!render) return false;
  const int pack = RpkIndex::pack_from_full(type_id);
  auto full = [&](uint32_t local) {
    const uint32_t resolved = index->resolve_embedded_id(pack, local);
    return resolved ? resolved : RpkIndex::make_full_id(pack, local);
  };
  out->render = full(render);
  out->anim = anim ? full(anim) : 0;
  if (!have_pose) pose = {};
  out->pose = pose;
  return true;
}

bool parse_ped_kind(uint32_t type_id, PedKind* out) {
  if (!read_ped_kind(type_id, out)) return false;
  if (const auto mesh = scene_instances_geometry(out->render)) {
    const float scale = mesh->position_scale > 0.f ? mesh->position_scale : 0.01f;
    out->sole = mesh->info.bbox_min[1] * scale;
  }
  out->ready = index->model_for_resource(RpkIndex::pack_from_full(out->render),
                                         out->render & 0xffffu)
                   .ok;
  return out->ready;
}

void clear_ped_agents(PedCrowd& crowd) {
  for (auto& agent : crowd.agents)
    if (agent.render) gameref_remove(agent.render);
  crowd.agents.clear();
  crowd.announced = false;
}

void* chassis_root(Object* chassis) {
  void* key = chassis;
  for (int guard = 0; guard < 64; ++guard) {
    const auto* node = gameref_get(key);
    if (!node || !node->parent) return key;
    key = node->parent;
  }
  return key;
}

PedestrianLines& city_walk() {
  static PedestrianLines lines;
  static bool loaded = false;
  if (!loaded && index) {
    loaded = true;
    const std::filesystem::path path =
        std::filesystem::path(index->game_root()) / "maps" / "city" / "ai" / "city.walk";
    std::ifstream in(game_path(path), std::ios::binary);
    if (!in) return lines;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (lines.load(text))
      std::fprintf(stderr, "[ped] city.walk rows=%d\n", lines.rows());
  }
  return lines;
}

struct PedSlot {
  void* crowd = nullptr;
  size_t index = 0;
  uint32_t gen = 0;
  PedestrianWalker line;
};

// Steps walker records only. Render objects and the skeleton stay on the
// thread that owns them; this one never calls into either.
struct PedSim {
  std::mutex mu;
  std::condition_variable cv;
  bool posted = false;
  bool ready = false;
  float dt = 0.f;
  std::vector<PedestrianCar> cars;
  PedestrianLines* walk = nullptr;
  std::vector<PedSlot> in, out;
  void run(const WorkerStop& stop);
  WorkerThread thread{mu, cv, [this](const WorkerStop& stop) { run(stop); }};
};

void PedSim::run(const WorkerStop& stop) {
  std::unique_lock lock(mu);
  while (!stop.stop_requested()) {
    stop.wait(lock, [&] { return posted; });
    if (stop.stop_requested()) return;
    auto slots = std::move(in);
    const float step_dt = dt;
    const std::vector<PedestrianCar> obstacles = cars;
    PedestrianLines* lines = walk;
    // Keep the job busy until its result is published. Otherwise the main
    // thread can submit another snapshot from before this step completed.
    lock.unlock();
    if (lines && step_dt > 0.f) {
      // All walkers in one step: they steer around each other.
      std::vector<PedestrianWalker> walkers;
      walkers.reserve(slots.size());
      for (const auto& slot : slots) walkers.push_back(slot.line);
      lines->step(walkers, step_dt, obstacles.data(), static_cast<int>(obstacles.size()));
      for (size_t i = 0; i < slots.size(); ++i) slots[i].line = walkers[i];
    }
    lock.lock();
    out = std::move(slots);
    posted = false;
    ready = true;
  }
}

PedSim& ped_sim() {
  static PedSim sim;
  return sim;
}

// The chase camera's vertical field, the same angle mtxProj receives.
// A point outside that cone is the SLRR_rev "hidden" spawn.
struct PedView {
  float eye[3]{};
  float forward[3]{};
  float right[3]{};
  float up[3]{};
  float tan_x = 1.f;
  float tan_y = 1.f;
  bool ok = false;
};

bool ped_point_hidden(float x, float y, float z, void* user) {
  const auto* view = static_cast<const PedView*>(user);
  if (!view || !view->ok) return false;
  const float dx = x - view->eye[0];
  const float dy = y - view->eye[1];
  const float dz = z - view->eye[2];
  const float depth = dx * view->forward[0] + dy * view->forward[1] + dz * view->forward[2];
  if (depth <= 0.2f) return true;
  const float side = dx * view->right[0] + dy * view->right[1] + dz * view->right[2];
  const float lift = dx * view->up[0] + dy * view->up[1] + dz * view->up[2];
  return std::fabs(side) > depth * view->tan_x || std::fabs(lift) > depth * view->tan_y;
}

PedView ped_view() {
  PedView view;
  float at[3]{}, up[3] = {0.f, 1.f, 0.f}, fov = 42.f;
  if (!gameref_world_camera(view.eye, at, &fov, nullptr, nullptr, up)) return view;
  float fx = at[0] - view.eye[0], fy = at[1] - view.eye[1], fz = at[2] - view.eye[2];
  const float fl = std::sqrt(fx * fx + fy * fy + fz * fz);
  if (!(fl > 1e-4f)) return view;
  fx /= fl;
  fy /= fl;
  fz /= fl;
  float rx = up[1] * fz - up[2] * fy;
  float ry = up[2] * fx - up[0] * fz;
  float rz = up[0] * fy - up[1] * fx;
  float rl = std::sqrt(rx * rx + ry * ry + rz * rz);
  if (!(rl > 1e-4f)) return view;
  rx /= rl;
  ry /= rl;
  rz /= rl;
  view.forward[0] = fx;
  view.forward[1] = fy;
  view.forward[2] = fz;
  view.right[0] = rx;
  view.right[1] = ry;
  view.right[2] = rz;
  view.up[0] = fy * rz - fz * ry;
  view.up[1] = fz * rx - fx * rz;
  view.up[2] = fx * ry - fy * rx;
  view.tan_y = std::tan(std::clamp(fov, 10.f, 140.f) * 0.5f * 3.14159265f / 180.f);
  view.tan_x = view.tan_y * (800.f / 600.f);
  view.ok = true;
  return view;
}

void tick_pedestrians(double seconds) {
  // The tick's phases (#671), each from the end of the previous one.
  using K = dbg::Kind;
  static auto& ped_results = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Pedestrians/Results", K::Time);
  static auto& ped_area = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Pedestrians/Walk area", K::Time);
  static auto& ped_prune = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Pedestrians/Prune", K::Time);
  static auto& ped_block = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Pedestrians/Car block", K::Time);
  static auto& ped_spawn = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Pedestrians/Spawn", K::Time);
  static auto& ped_place = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Pedestrians/Place walkers", K::Time);
  static auto& ped_submit = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Pedestrians/Submit", K::Time);
  int64_t ped_mark = dbg::now_ns();
  const auto ped_lap = [&ped_mark](dbg::Stat& stat) {
    const int64_t now = dbg::now_ns();
    stat.add(double(now - ped_mark) * 1e-6);
    ped_mark = now;
  };
  const float dt = static_cast<float>(std::min(seconds, 0.1));
  for (auto it = crowds.begin(); it != crowds.end();) {
    if (!gameref_get(it->first)) {
      clear_ped_agents(it->second);
      it = crowds.erase(it);
    } else {
      ++it;
    }
  }
  Object* chassis = race_population_focus();
  if (!chassis || !runtime || !index) return;
  PartMatrix car;
  if (!scene_instances_script_matrix(chassis, car.data())) return;
  const float car_x = car[12], car_y = car[13], car_z = car[14];
  PedView view = ped_view();
  PedestrianLines& lines = city_walk();
  {
    PedSim& sim = ped_sim();
    std::lock_guard lock(sim.mu);
    if (sim.ready) {
      for (const PedSlot& slot : sim.out) {
        auto found = crowds.find(slot.crowd);
        if (found == crowds.end() || slot.index >= found->second.agents.size()) continue;
        PedAgent& agent = found->second.agents[slot.index];
        if (agent.sim_gen != slot.gen || !agent.line.ok) continue;
        agent.draw.retarget(sim.dt);
        agent.line = slot.line;
        // Left through a gate with no row behind it: hide the body.
        if (!agent.line.ok) {
          agent.placed = false;
          ++agent.sim_gen;
        }
      }
      sim.ready = false;
    }
  }
  const bool routed = lines.rows() > 0;
  void* root = chassis_root(chassis);
  PartMatrix parent_m;
  const bool rooted = root && root != chassis &&
                      scene_instances_script_matrix(root, parent_m.data());
  const PartMatrix parent_inv = rooted ? part_matrix_inverse_rigid(parent_m) : eye_matrix();
  static double clock = 0;
  clock += seconds;
  ped_lap(ped_results);
  for (auto& entry : crowds) {
    PedCrowd& crowd = entry.second;
    if (crowd.kinds.size() != crowd.types.size()) crowd.kinds.resize(crowd.types.size());
    int usable = 0;
    for (size_t i = 0; i < crowd.types.size(); ++i) {
      if (crowd.kinds[i].ready) {
        if (crowd.kinds[i].render) ++usable;
        continue;
      }
      const auto* type = gameref_get(crowd.types[i]);
      const uint32_t id = type ? static_cast<uint32_t>(type->type_id) : 0;
      if (!id || !parse_ped_kind(id, &crowd.kinds[i])) {
        crowd.kinds[i].ready = true;
        crowd.kinds[i].render = 0;
        if (id) std::fprintf(stderr, "[ped] type 0x%x has no walk render\n", id);
        continue;
      }
      ++usable;
    }
    // Far enough that people are already on the sidewalk before they enter
    // the view. 150 m clipped them into existence along the street.
    constexpr float kRadius = 400.f;
    const float slider = std::max(0.f, host_game_options().pedestrian_density);
    // The map coefficients are people per square metre of sidewalk. At the
    // slider maximum that asked for about twenty people inside 150 m.
    constexpr float kDensityScale = 4.f;
    crowd.density = crowd.map_density * slider * kDensityScale;
    float area = 0.f;
    int want = 0;
    if (crowd.density > 0.f && usable > 0 && routed) {
      // StreetLegal stores people per square metre. The tick truncates
      // density times the walkable area, with no fixed headcount.
      area = lines.area_within(car_x, car_y, car_z, kRadius);
      want = static_cast<int>(crowd.density * area);
    }
    ped_lap(ped_area);
    auto retire = [](PedAgent& agent) {
      agent.line.ok = false;
      agent.placed = false;
      ++agent.sim_gen;
      if (auto* hidden = gameref_get(agent.render)) hidden->empty = true;
    };
    auto make_agent = [&]() -> PedAgent* {
      PedAgent agent;
      const int kind_count = static_cast<int>(crowd.kinds.size());
      agent.kind = -1;
      for (int step = 0; step < kind_count; ++step) {
        const int candidate = (crowd.next_kind + step) % kind_count;
        if (!crowd.kinds[static_cast<size_t>(candidate)].render) continue;
        agent.kind = candidate;
        crowd.next_kind = (candidate + 1) % kind_count;
        break;
      }
      if (agent.kind < 0) return nullptr;
      const PedKind& kind = crowd.kinds[agent.kind];
      Object* render = runtime->new_object("java.util.resource.RenderRef");
      auto* node = gameref_upsert(render, GameRefKind::RenderRef);
      gameref_set_type(*node, static_cast<int32_t>(kind.render));
      node->script = render;
      node->alias = "pedestrian";
      node->empty = true;
      node->matrix_override = true;
      if (rooted) gameref_set_parent(render, root);
      if (kind.anim) {
        character_bind_animation(render, render, static_cast<int32_t>(kind.anim), *index);
        character_play(render, true);
        const float duration = character_duration(render);
        if (duration > 0.f) character_seek(render, ped_unit() * duration);
      }
      agent.render = render;
      crowd.agents.push_back(agent);
      return &crowd.agents.back();
    };
    if (!crowd.preloaded && usable > 0 && want > 0) {
      std::vector<uint32_t> ids;
      for (const PedKind& kind : crowd.kinds)
        if (kind.render) ids.push_back(kind.render);
      scene_instances_preload(ids);
      crowd.preloaded = true;
    }
    int active = 0;
    PedAgent* spare = nullptr;
    for (auto& agent : crowd.agents) {
      if (agent.line.ok) ++active;
      else if (!spare) spare = &agent;
    }
    if (clock >= crowd.prune_at) {
      std::vector<PedAgent*> order;
      for (auto& agent : crowd.agents)
        if (agent.line.ok) order.push_back(&agent);
      std::sort(order.begin(), order.end(), [&](const PedAgent* a, const PedAgent* b) {
        const float da = std::hypot(a->line.x - car_x, a->line.z - car_z);
        const float db = std::hypot(b->line.x - car_x, b->line.z - car_z);
        return da > db;
      });
      int remaining = static_cast<int>(order.size());
      for (PedAgent* agent : order) {
        const float away = std::hypot(agent->line.x - car_x, agent->line.z - car_z);
        if (remaining > want || away > kRadius + 50.f) {
          retire(*agent);
          --remaining;
        }
      }
      active = remaining;
      crowd.prune_at = clock + 0.5;
    }
    ped_lap(ped_prune);
    PedestrianBlock car_block{car_x, car_y, car_z, 2.5f};
    if (const auto* body = gameref_get(chassis)) {
      car_block.vx = body->vel[0];
      car_block.vy = body->vel[1];
      car_block.vz = body->vel[2];
      if (auto mesh = scene_instances_geometry(static_cast<uint32_t>(body->type_id))) {
        const float scale = mesh->position_scale > 0.f ? mesh->position_scale : 0.01f;
        float extent = 0.f;
        for (int axis = 0; axis < 3; ++axis) {
          const float span = (mesh->info.bbox_max[axis] - mesh->info.bbox_min[axis]) * scale;
          extent += span * span;
        }
        const float radius = 0.5f * std::sqrt(extent) + 1.f;
        // A part resource that is not the body mesh reports a city-sized box
        // and would reject every sidewalk point after the first spawn.
        if (radius >= 1.f && radius <= 12.f) car_block.radius = radius;
      }
    }
    ped_lap(ped_block);
    if (routed && active < want && clock >= crowd.refill_at) {
      // A full refill in one tick is the hitch, and it puts people on the
      // street in front of the camera. A few per frame, off screen, walk in.
      const int batch = 3;
      bool stalled = false;
      for (int made = 0; active < want && made < batch; ++made) {
        if (!spare) {
          for (auto& agent : crowd.agents)
            if (!agent.line.ok) {
              spare = &agent;
              break;
            }
        }
        if (!spare) spare = make_agent();
        if (!spare) {
          stalled = true;
          break;
        }
        std::vector<PedestrianBlock> taken{car_block};
        for (const auto& other : crowd.agents)
          if (&other != spare && other.line.ok)
            taken.push_back({other.line.x, other.line.y, other.line.z, 2.f});
        if (!lines.spawn(car_x, car_y, car_z, kRadius, 12.f, ped_rng, spare->line,
                         taken.data(), static_cast<int>(taken.size()),
                         &ped_point_hidden, &view)) {
          stalled = true;
          break;
        }
        spare->x = spare->line.x;
        spare->z = spare->line.z;
        spare->yaw = spare->line.yaw;
        spare->placed = true;
        spare->shown = false;  // a recycled slot must not blend across the city
        ++spare->sim_gen;
        spare = nullptr;
        ++active;
      }
      if (!crowd.stocked && (active >= want || stalled)) crowd.stocked = true;
      crowd.refill_at = stalled ? clock + 0.25 : clock;
    }
    if (crowd.density > 0.f && clock >= crowd.report_at) {
      std::fprintf(stderr,
                   "[ped] want=%d active=%d density=%.5f slider=%.2f area=%.0f radius=%.1f\n",
                   want, active, crowd.density, slider, area, car_block.radius);
      crowd.report_at = clock + 2.0;
    }
    if (!crowd.announced && active > 0) {
      std::fprintf(stderr, "[ped] %d walkers\n", active);
      crowd.announced = true;
    }
    ped_lap(ped_spawn);
    for (auto& agent : crowd.agents) {
      // Retired walkers are most of the pool; their bodies are already hidden.
      if (!agent.render || (!agent.line.ok && !agent.shown)) continue;
      auto* node = gameref_get(agent.render);
      if (!node) continue;
      if (!agent.line.ok) {
        node->empty = true;
        agent.shown = false;
        continue;
      }
      if (routed) {
        // The walker already turns at the original rate (pi per metre).
        agent.yaw = agent.line.yaw;
        agent.x = agent.line.x;
        agent.z = agent.line.z;
        agent.placed = true;
        // The original advances the walk clip by the distance moved plus
        // half the turn, so one metre walked is one second of clip.
        character_set_speed(agent.animation, agent.render, agent.line.gait);
      }
      const PedKind& kind = crowd.kinds[static_cast<size_t>(agent.kind)];
      // Feet on the corridor point. The cfg render offset is not part of the
      // streamed mount; the mesh sole is the skinned bounds minimum.
      const float ground = routed ? agent.line.y : car_y;
      const auto drawn = agent.draw.advance({agent.x, ground, agent.z, agent.yaw}, dt, !agent.shown);
      PartMatrix world = eye_matrix();
      const float cy = std::cos(agent.yaw), sy = std::sin(agent.yaw);
      world[0] = cy;
      world[2] = -sy;
      world[8] = sy;
      world[10] = cy;
      world[12] = agent.x;
      world[13] = ground - kind.sole;
      world[14] = agent.z;
      const PartMatrix local = rooted ? part_matrix_multiply(parent_inv, world) : world;
      std::copy(local.begin(), local.end(), node->local_matrix);
      node->matrix_override = true;
      node->render_pose = false;
      if (agent.draw.elapsed < agent.draw.duration) {
        const float c = std::cos(drawn.yaw), s = std::sin(drawn.yaw);
        world[0] = world[10] = c;
        world[2] = -s;
        world[8] = s;
        world[12] = drawn.x;
        world[13] = drawn.y - kind.sole;
        world[14] = drawn.z;
        const auto pose = rooted ? part_matrix_multiply(parent_inv, world) : world;
        gameref_publish_render_matrix(*node, pose.data());
      }
      // Kept in the scene so the skinned mesh is uploaded once, at spawn,
      // not on the frame the camera turns toward them. The draw itself
      // skips anyone behind the camera.
      node->empty = false;
      agent.shown = true;
    }
    ped_lap(ped_place);
  }
  // Pause still consumes a finished job and publishes render poses above,
  // but must not submit zero-duration snapshots with the previous gait.
  if (dt <= 0.f) return;
  bool wake = false;
  {
    PedSim& sim = ped_sim();
    std::lock_guard lock(sim.mu);
    // ready may become true between the result-consumption lock above and
    // this lock. Do not enqueue stale agent positions over an unread result.
    if (sim.posted || sim.ready) {
      ped_backlog = std::min(0.1f, ped_backlog + dt);
    } else {
      sim.in.clear();
      for (auto& entry : crowds) {
        const auto& agents = entry.second.agents;
        for (size_t i = 0; i < agents.size(); ++i) {
          if (!agents[i].line.ok) continue;
          PedSlot slot;
          slot.crowd = entry.first;
          slot.index = i;
          slot.gen = agents[i].sim_gen;
          slot.line = agents[i].line;
          sim.in.push_back(std::move(slot));
        }
      }
      if (!sim.in.empty()) {
        // Frames that passed while the worker was busy still count.
        sim.dt = std::min(0.1f, dt + ped_backlog);
        ped_backlog = 0.f;
        sim.cars.clear();
        PedestrianCar car{car_x, car_y, car_z, 0.f, 0.f};
        if (const auto* body = gameref_get(chassis)) {
          car.vx = body->vel[0];
          car.vz = body->vel[2];
        }
        sim.cars.push_back(car);
        sim.walk = &lines;
        sim.posted = true;
        wake = true;
      }
    }
  }
  if (wake) ped_sim().cv.notify_one();
  ped_lap(ped_submit);
}

// Hinged panels (flap_hinge.hpp) run at a fixed 240 Hz on frame time, so a
// script open or close also moves in the garage, where the chassis is
// suspended. A released car carries its free panels: its velocity change over
// the frame, its wind and gravity act on them in the parent frame. The main
// physics frame never moves for a panel.
constexpr double kFlapStep = 1.0 / 240;
double flap_elapsed = 0;

// An unlatched panel of a moving car against the static scene and native
// objects, with the oriented box of its bounds in its current pose: the same
// box/sphere and wall-triangle queries collide_chassis uses. The box is swept
// from the last frame's centre so a fast pass cannot step over a trunk. A hit
// turns the panel out of the obstacle, swings it shut or tears it off
// (flap_contact); the car itself does not feel the panel's contacts.
// Returns false without a contact.
// A rigid body's bounds as a collision box; false for an unusable body.
bool body_bounds_box(const physics::RigidBody &body, collision::Box &box) {
  const auto &q = body.orientation;
  box.half_extents = (body.maximum - body.minimum) * .5;
  box.center = body.position + q.rotate((body.minimum + body.maximum) * .5 - body.center);
  box.axes = {q.rotate({1, 0, 0}), q.rotate({0, 1, 0}), q.rotate({0, 0, 1})};
  return box.center.finite() && box.half_extents.finite() && box.half_extents.x > 0 &&
         box.half_extents.y > 0 && box.half_extents.z > 0;
}

bool flap_world_contact(Object *part, Record &rec, const physics::FlapGeometry &geometry,
                        const PartMatrix &parent_world, const physics::RigidBody &body,
                        physics::FlapContact &outcome) {
  using physics::Vec3;
  const auto world = part_matrix_multiply(parent_world, node_local(part));
  const Vec3 lo = rec.flap_box_min, hi = rec.flap_box_max, mid = (lo + hi) * .5;
  const float half[3] = {std::max(float(hi.x - lo.x) * .5f, .02f),
                         std::max(float(hi.y - lo.y) * .5f, .02f),
                         std::max(float(hi.z - lo.z) * .5f, .02f)};
  PartMatrix box = world;
  const Vec3 centre{world[0] * mid.x + world[4] * mid.y + world[8] * mid.z + world[12],
                    world[1] * mid.x + world[5] * mid.y + world[9] * mid.z + world[13],
                    world[2] * mid.x + world[6] * mid.y + world[10] * mid.z + world[14]};
  const Vec3 from = rec.flap_world_valid ? rec.flap_world_centre : centre;
  rec.flap_world_centre = centre;
  rec.flap_world_valid = true;
  const Vec3 path = centre - from;
  // A teleport is not a sweep.
  const int samples = path.length() > 5 ? 1
      : static_cast<int>(std::clamp(std::ceil(path.length() / .15), 1.0, 6.0));
  SceneBodyContact hit;
  bool found = false;
  for (int sample = 1; sample <= samples && !found; ++sample) {
    const Vec3 at = path.length() > 5 ? centre : from + path * (double(sample) / samples);
    box[12] = float(at.x);
    box[13] = float(at.y);
    box[14] = float(at.z);
    SceneBodyContact shape, wall;
    const bool shape_hit = scene_instances_contact_box(box.data(), half, shape);
    const bool wall_hit = scene_instances_contact_walls(box.data(), half, wall);
    if (!shape_hit && !wall_hit) continue;
    hit = shape_hit && (!wall_hit || shape.penetration >= wall.penetration) ? shape : wall;
    found = true;
  }
  // The ground, loose and free bodies and other cars (#336), in the drawn
  // pose; the deepest contact wins. A loose or free body is pushed back
  // against the car; another car does not feel the panel, as a wall.
  physics::RigidBody *struck = nullptr;
  const physics::RigidBody *obstacle = nullptr;
  Record *obstacle_car = nullptr;
  unsigned *struck_quiet = nullptr;
  {
    collision::Box panel;
    panel.center = centre;
    panel.axes = {Vec3{world[0], world[1], world[2]}, Vec3{world[4], world[5], world[6]},
                  Vec3{world[8], world[9], world[10]}};
    panel.half_extents = {half[0], half[1], half[2]};
    const double reach = panel.half_extents.length();
    const auto consider = [&](const Vec3 &normal, const Vec3 &point, double penetration,
                              const physics::RigidBody *other, physics::RigidBody *pushed,
                              unsigned *quiet, Record *other_car = nullptr) {
      if (found && penetration <= hit.penetration) return;
      for (int i = 0; i < 3; ++i) {
        hit.normal[i] = float(i == 0 ? normal.x : i == 1 ? normal.y : normal.z);
        hit.point[i] = float(i == 0 ? point.x : i == 1 ? point.y : point.z);
      }
      hit.penetration = float(penetration);
      found = true;
      obstacle = other;
      obstacle_car = other_car;
      struck = pushed;
      struck_quiet = quiet;
    };
    for (int corner = 0; corner < 8; ++corner) {
      const Vec3 p = centre + panel.axes[0] * (corner & 1 ? half[0] : -half[0]) +
                     panel.axes[1] * (corner & 2 ? half[1] : -half[1]) +
                     panel.axes[2] * (corner & 4 ? half[2] : -half[2]);
      SceneFloorHit floor;
      if (!scene_instances_sample_floor(float(p.x), float(p.z), float(p.y + .25), part, floor) ||
          !(floor.height > p.y))
        continue;
      consider({floor.normal[0], floor.normal[1], floor.normal[2]}, {p.x, floor.height, p.z},
               floor.height - p.y, nullptr, nullptr, nullptr);
    }
    const auto against = [&](physics::RigidBody &other, unsigned *quiet, bool push,
                             Record *other_car = nullptr) {
      collision::Box box;
      if (!body_bounds_box(other, box) ||
          (box.center - centre).length() > reach + box.half_extents.length())
        return;
      if (const auto c = collision::overlap_boxes(panel, box))
        consider(c->normal, c->point, c->penetration, &other, push ? &other : nullptr, quiet,
                 other_car);
    };
    Object *chassis = car(part);
    const auto *owner = chassis ? gameref_get(chassis) : nullptr;
    for (auto &[created, loose] : loose_panels) {
      if (loose.part == part) continue;
      // Parts fallen off this car start inside it. A map prop's `vehicle`
      // is only the car that woke it.
      const auto *loose_rec = record(loose.part);
      const bool prop = loose_rec && loose_rec->config &&
                        loose_rec->config->native_kind == "native_dynamic";
      if (!prop && owner && loose.vehicle == owner->live_id) continue;
      against(loose.body, &loose.quiet_ticks, true);
    }
    // The same depth can be reached by two bodies. Choose in stable live-ID
    // order as the solver does, and skip stale or deactivated bodies.
    for (const auto* state : gameref_simulated_bodies()) {
      const auto found = free_bodies.find(state->key);
      if (found == free_bodies.end()) continue;
      auto& free = found->second;
      if (free.configured && state->live_id == free.live_id && state->type_id == free.type_id &&
          !state->state_velocity && contact_visible(static_cast<Object*>(state->key)))
        against(free.body, &free.quiet_ticks, true);
    }
    for (const auto &[object, other] : *car_records())
      if (object != chassis && other->physics_ready && !other->state.parent && contact_visible(object))
        against(other->dynamics.body, nullptr, false, other);
  }
  if (!found) return false;
  // Into the parent frame.
  const Vec3 point{hit.point[0] - parent_world[12], hit.point[1] - parent_world[13],
                   hit.point[2] - parent_world[14]};
  const auto inward = [&](Vec3 v) {
    return Vec3{parent_world[0] * v.x + parent_world[1] * v.y + parent_world[2] * v.z,
                parent_world[4] * v.x + parent_world[5] * v.y + parent_world[6] * v.z,
                parent_world[8] * v.x + parent_world[9] * v.y + parent_world[10] * v.z};
  };
  const Vec3 local_point = inward(point);
  const Vec3 local_normal = inward({hit.normal[0], hit.normal[1], hit.normal[2]});
  // The panel point's velocity: the car at that point plus the swing.
  const Vec3 axis{geometry.axis[0], geometry.axis[1], geometry.axis[2]};
  const Vec3 arm = local_point - Vec3{geometry.pivot[0], geometry.pivot[1], geometry.pivot[2]};
  const Vec3 swing = axis.cross(arm - axis * arm.dot(axis)) * rec.flap.rate;
  const Vec3 world_point{hit.point[0], hit.point[1], hit.point[2]};
  const Vec3 velocity = inward(body.point_velocity(world_point) -
                               (obstacle ? obstacle->point_velocity(world_point) : Vec3{})) +
                        swing;
  const double p[3] = {local_point.x, local_point.y, local_point.z};
  const double n[3] = {local_normal.x, local_normal.y, local_normal.z};
  // A loose or free body gives way: the panel takes the body's share of the
  // approach speed and overlap, m / (m + panel). An 8 kg cone met at 30 km/h
  // tore a door off as a wall does.
  const double yield = struck ? struck->mass / (struck->mass + std::max(geometry.mass, 1.0)) : 1.0;
  outcome = physics::flap_contact(rec.flap, geometry, p, n, -velocity.dot(local_normal) * yield,
                                  hit.penetration * yield);
  const Vec3 normal{hit.normal[0], hit.normal[1], hit.normal[2]};
  // The car's share is kept on its record for the next batch (panel_velocity).
  auto car_after = body;
  Record *carrier = nullptr;
  if (Object *chassis = car(part)) carrier = record(chassis);
  const auto keep = [](Record *owner, const physics::RigidBody &before,
                       const physics::RigidBody &after) {
    // Lane traffic keeps its owner's motion; a parked car is not moved.
    if (!owner || owner->external_motion || !owner->physics_released) return;
    owner->panel_velocity += after.velocity - before.velocity;
    owner->panel_momentum += after.momentum - before.momentum;
  };
  if (struck) {
    // The body feels the car through the panel: a door swung into a cone
    // throws it. It wakes for its next step.
    struck->contact(world_point, normal * -1.0, .08, .6, &car_after);
    if (struck_quiet) *struck_quiet = 0;
  } else if (outcome == physics::FlapContact::Blocked) {
    // On its stop or pushed along its hinge the panel is part of the car: a
    // door open against a post stops the car there, and another car takes
    // the opposite impulse.
    auto other_after = obstacle ? *obstacle : physics::RigidBody{};
    car_after.contact(world_point, normal, .12, .6, obstacle ? &other_after : nullptr);
    if (obstacle) keep(obstacle_car, *obstacle, other_after);
  } else {
    // A panel that swings away or tears off takes the momentum of its own
    // mass at that point, the hinge's effective mass: the car gets it back.
    const double approach = -velocity.dot(local_normal);
    const double r = std::max(arm.length(), .1);
    const double effective = geometry.mass * std::min(1.0, geometry.inertia / (r * r));
    if (approach > 0 && std::isfinite(effective))
      car_after.impulse(
          normal * (effective * approach * (1 + physics::FlapTuning::contact_restitution)),
          world_point);
  }
  keep(carrier, body, car_after);
  return true;
}

void advance_flaps(double seconds) {
  using physics::Vec3;
  flap_elapsed = std::min(flap_elapsed + std::min(seconds, .1), .1);
  const int steps = static_cast<int>(flap_elapsed / kFlapStep);
  flap_elapsed -= steps * kFlapStep;
  std::vector<Object *> torn;
  for (auto &[part, rec] : records) {
    if (!rec.state.parent) {
      if (rec.flap_parent) flap_geometry_for(part, rec);  // taken off: reset
      continue;
    }
    if (rec.flap.latched && rec.flap.angle == 0) {
      // Latched panels only need their mount check, which a toggle or a hit
      // performs before it changes the state.
      rec.flap_carrier_valid = rec.flap_struck = false;
      continue;
    }
    physics::FlapGeometry geometry;
    if (!flap_geometry_for(part, rec, &geometry)) continue;
    PartMatrix frame;
    if (!scene_instances_script_matrix(rec.state.parent, frame.data())) continue;
    // World to parent frame (the script frames are rigid).
    const auto inward = [&](Vec3 v) {
      return Vec3{frame[0] * v.x + frame[1] * v.y + frame[2] * v.z,
                  frame[4] * v.x + frame[5] * v.y + frame[6] * v.z,
                  frame[8] * v.x + frame[9] * v.y + frame[10] * v.z};
    };
    const auto outward = [&](const double (&p)[3]) {
      return Vec3{frame[0] * p[0] + frame[4] * p[1] + frame[8] * p[2] + frame[12],
                  frame[1] * p[0] + frame[5] * p[1] + frame[9] * p[2] + frame[13],
                  frame[2] * p[0] + frame[6] * p[1] + frame[10] * p[2] + frame[14]};
    };
    physics::FlapLoads loads;
    const Vec3 gravity = inward({0, -9.81, 0});
    loads.gravity[0] = gravity.x;
    loads.gravity[1] = gravity.y;
    loads.gravity[2] = gravity.z;
    Object *chassis = car(part);
    Record *vehicle = chassis ? record(chassis) : nullptr;
    // A panel bent beyond its closed pose no longer latches (2% RMS strain
    // halves the cage condition).
    rec.flap.latch_broken = rec.deformation && rec.deformation->condition() < .5f;
    const bool carried = vehicle && vehicle->physics_ready && vehicle->physics_released &&
                         !vehicle->physics_suspended;
    if (carried) {
      const auto &body = vehicle->dynamics.body;
      const Vec3 pivot = outward(geometry.pivot);
      const double centre[3] = {geometry.pivot[0] + geometry.com[0],
                                geometry.pivot[1] + geometry.com[1],
                                geometry.pivot[2] + geometry.com[2]};
      const Vec3 velocity = body.point_velocity(pivot), omega = body.omega();
      const Vec3 air = inward(vehicle->dynamics.aero.wind - body.point_velocity(outward(centre)));
      loads.air[0] = air.x;
      loads.air[1] = air.y;
      loads.air[2] = air.z;
      if (rec.flap_carrier_valid && !rec.flap_struck) {
        const Vec3 dv = velocity - rec.flap_carrier_velocity;
        const Vec3 dw = omega - rec.flap_carrier_omega;
        // A teleport or a reset is not a push.
        if (dv.length() < 25 && dw.length() < 15) {
          const Vec3 local_dv = inward(dv), local_dw = inward(dw);
          const double v[3] = {local_dv.x, local_dv.y, local_dv.z};
          const double w[3] = {local_dw.x, local_dw.y, local_dw.z};
          physics::flap_carrier_impulse(rec.flap, geometry, v, w);
        }
      }
      rec.flap_carrier_velocity = velocity;
      rec.flap_carrier_omega = omega;
      rec.flap_carrier_valid = true;
    } else {
      rec.flap_carrier_valid = false;
    }
    rec.flap_struck = false;
    bool moved = false;
    for (int i = 0; i < steps; ++i)
      moved = physics::flap_step(rec.flap, geometry, loads, kFlapStep) || moved;
    if (moved) place_child(rec.state.parent, rec.state.parent_slot, false);
    // An open panel of a driven car meets the world in the pose just drawn.
    // Not in the garage, where the car is suspended and a door may open into
    // the lift.
    physics::FlapContact contact = physics::FlapContact::Blocked;
    if (carried && !rec.flap.latched && rec.flap_box &&
        flap_world_contact(part, rec, geometry, frame, vehicle->dynamics.body, contact)) {
      if (contact == physics::FlapContact::Torn) {
        torn.push_back(part);
        continue;
      }
      // A push turns it; a stop it was pressed onto may have moved it too.
      place_child(rec.state.parent, rec.state.parent_slot, false);
      moved = true;
    } else if (!carried || rec.flap.latched) {
      rec.flap_world_valid = false;
    }
    if (!moved) continue;
    // Children follow through the render tree; only linked visuals inside the
    // panel's subtree need their anchors again.
    for (const auto &item : part_installed_tree(part))
      if (const auto *installed = record(item.object); installed && !installed->links.empty())
        relink_one(item.object);
  }
  // After the loop: tearing off changes the assembly. detach_panel makes the
  // panel a loose body with the car's velocity at its pose.
  for (Object *part : torn)
    if (auto *panel = record(part))
      if (auto *chassis = car(part))
        if (auto *vehicle = record(chassis)) detach_panel(part, *panel, chassis, *vehicle);
}

} // namespace

void part_set_wind(double speed, double heading_degrees) {
  world_wind.speed = std::isfinite(speed) ? std::max(0.0, speed) : 0.0;
  world_wind.heading = std::isfinite(heading_degrees) ? heading_degrees : 0.0;
}

void part_pause_engine_audio(bool paused) {
  // Trigger sounds are short one-shots, not resumable engine loops. Retire
  // them on pause; resuming a held button is not another press.
  if (paused)
    for (auto &[part, rec] : records) {
      host_sfx_stop(rec.nitro_voice);
      rec.nitro_voice = 0;
      host_sfx_stop(rec.starter_voice);
      rec.starter_voice = 0;
    }
  // These voice IDs belong to the engine/exhaust loops, including any
  // currently stopped chassis whose audio was last updated by the solver.
  for (const auto& [table, items] : sfx_items)
    for (const auto& item : items)
      if (item.voice) host_sfx_pause_loop(item.voice, paused);
  for (const auto &[part, rec] : records)
    // The gear whine (#526) is a loop the engine audio keeps updating:
    // stopped, it would start again while the game is paused.
    for (const int32_t voice : {rec.traffic_voice[0], rec.traffic_voice[1], rec.traffic_voice[2],
                                rec.radio_voice, rec.slide_voice, rec.whine_voice,
                                rec.whine_dec_voice})
      if (voice) host_sfx_pause_loop(voice, paused);
}

namespace {
// The physics thread (#203). It runs one batch at a time; the host waits for
// it only in part_physics_end, part_physics_join and part_physics_begin.
class PhysicsWorker {
public:
  void start(SimBatch &batch) {
    std::lock_guard lock(mutex_);
    batch_ = &batch;
    done_ = false;
    error_ = {};
    work_.notify_one();
  }
  void wait() {
    std::exception_ptr error;
    {
      std::unique_lock lock(mutex_);
      finished_.wait(lock, [&] { return done_; });
      std::swap(error, error_);
    }
    if (error) std::rethrow_exception(error);
  }
  bool on_thread() const { return std::this_thread::get_id() == thread_.get_id(); }

private:
  void run(const WorkerStop& stop) {
    // Frame profiler zones belong to the host thread; the host adds this
    // thread's batch time itself.
    perf::worker_thread() = true;
    std::unique_lock lock(mutex_);
    while (true) {
      stop.wait(lock, [&] { return batch_ != nullptr; });
      if (stop.stop_requested()) return;
      SimBatch *batch = batch_;
      lock.unlock();
      std::exception_ptr error;
      try {
        sample_thread(ThreadRole::Physics);
        simulate_batch(*batch);
      } catch (...) {
        error = std::current_exception();
      }
      lock.lock();
      batch_ = nullptr;
      error_ = error;
      done_ = true;
      finished_.notify_all();
    }
  }
  std::mutex mutex_;
  std::condition_variable work_;
  std::condition_variable finished_;
  SimBatch *batch_ = nullptr;
  bool done_ = true;
  std::exception_ptr error_;
  WorkerThread thread_{mutex_, work_, [this](const WorkerStop& stop) { run(stop); }};
};
PhysicsWorker &physics_worker() {
  static PhysicsWorker worker;
  return worker;
}

// The free-running physics thread (#380). It steps an open batch one solver
// step at a time on the wall clock (1 ms at 1000 Hz), independently of the
// frame rate, and catches up after a short stall. The host pauses it once per
// frame (part_physics_begin): the thread finishes its current step, the host
// commits the steps run so far, prepares the next batch from scripts and
// input, and resumes it. part_physics_join also pauses it, until that sync.
class PhysicsClock {
public:
  using Clock = std::chrono::steady_clock;
  // `scale` is game seconds per wall second: time warp, 0 while paused.
  void resume(SimBatch &batch, double scale) {
    std::lock_guard lock(mutex_);
    // Game time runs on while the host syncs: re-anchor it at the old scale,
    // so the steps owed for the pause are run on resume, not lost.
    const auto now = Clock::now();
    anchor_game_ = game_time(now);
    anchor_wall_ = now;
    scale_ = std::clamp(scale, 0.0, 8.0);
    batch_ = &batch;
    ++resume_generation_;
    paused_ = false;
    work_.notify_all();
  }
  // Returns once no step is running; the batch is the host's again.
  void pause() {
    std::exception_ptr error;
    {
      std::unique_lock lock(mutex_);
      paused_ = true;
      work_.notify_all();
      idle_.wait(lock, [&] { return !stepping_; });
      batch_ = nullptr;
      std::swap(error, error_);
    }
    if (error) std::rethrow_exception(error);
  }
  bool on_thread() const { return std::this_thread::get_id() == thread_.get_id(); }
  // Busy time (profiler ticks) since the last take, once per sync.
  int64_t take_busy_ticks() { return busy_ticks_.exchange(0); }
  // Waits, at most `max_seconds`, until the thread has run the steps due now,
  // so a thread that falls behind slows the frame rate rather than the game
  // (the time beyond the 0.1 s cap is still dropped). Returns the wait.
  double catch_up(double max_seconds) {
    std::unique_lock lock(mutex_);
    if (!batch_ || paused_ || scale_ <= 0) return 0;
    const auto start = Clock::now();
    // The worker can drop time while we wait. Apply its corrected anchor
    // to the original sync instant so we never chase later steps.
    const auto caught_up = [&] {
      const double seconds = std::max(0.0, game_time(start));
      return total_steps_ + 1 >= static_cast<uint64_t>(seconds / physics::VehicleDynamics::timestep);
    };
    if (caught_up()) return 0;
    idle_.wait_until(lock, start + std::chrono::duration_cast<Clock::duration>(
                                       std::chrono::duration<double>(max_seconds)),
                     [&] { return paused_ || error_ || caught_up(); });
    return std::chrono::duration<double>(Clock::now() - start).count();
  }
  // Game seconds dropped since the last take because the thread fell behind.
  double take_dropped_seconds() { return dropped_.exchange(0); }
  // Changes the solver rate while paused, keeping the game time already run.
  void set_rate(unsigned hz) {
    std::lock_guard lock(mutex_);
    const double done = total_steps_ * physics::VehicleDynamics::timestep;
    physics::VehicleDynamics::set_frequency(hz);
    total_steps_ = static_cast<uint64_t>(std::llround(done / physics::VehicleDynamics::timestep));
  }

private:
  void run(const WorkerStop& stop) {
    perf::worker_thread() = true;
    std::unique_lock lock(mutex_);
    while (!stop.stop_requested()) {
      stop.wait(lock, [&] { return batch_ != nullptr && !paused_; });
      if (stop.stop_requested()) return;
      const double step = physics::VehicleDynamics::timestep;
      const auto now = Clock::now();
      uint64_t due = static_cast<uint64_t>(game_time(now) / step);
      // After a stall, drop the time beyond a tenth of a second instead of
      // running a long burst the host would then wait for.
      const uint64_t cap = total_steps_ + physics::VehicleDynamics::frequency / 10;
      if (due > cap) {
        anchor_game_ -= (due - cap) * step;
        dropped_ = dropped_ + (due - cap) * step;
        due = cap;
      }
      if (total_steps_ < due) {
        stepping_ = true;
        SimBatch *batch = batch_;
        lock.unlock();
        std::exception_ptr error;
        const auto started = perf::now_ticks();
        try {
          sample_thread(ThreadRole::Physics);
          simulate_step(*batch);
        } catch (...) {
          error = std::current_exception();
        }
        busy_ticks_ += perf::now_ticks() - started;
        lock.lock();
        ++total_steps_;
        stepping_ = false;
        if (error) {
          error_ = error;
          paused_ = true;
        }
        idle_.notify_all();
        continue;
      }
      // A pause and resume can both finish before we regain the mutex.
      // Recheck the new batch's scale and deadline even in that case.
      const auto rescheduled = [this, generation = resume_generation_] {
        return paused_ || resume_generation_ != generation;
      };
      if (scale_ <= 0) {
        stop.wait(lock, rescheduled);
        continue;
      }
      // The wall time at which game time reaches the next step.
      const double wait = ((total_steps_ + 1) * step - game_time(now)) / scale_;
      stop.wait_until(lock, now + std::chrono::duration_cast<Clock::duration>(
          std::chrono::duration<double>(std::max(0.0, wait))), rescheduled);
    }
  }
  std::mutex mutex_;
  std::condition_variable work_;
  std::condition_variable idle_;
  SimBatch *batch_ = nullptr;
  bool paused_ = true, stepping_ = false;
  double game_time(Clock::time_point now) const {
    if (anchor_wall_ == Clock::time_point{}) return 0;
    return anchor_game_ + std::chrono::duration<double>(now - anchor_wall_).count() * scale_;
  }
  double scale_ = 0;
  Clock::time_point anchor_wall_{};
  double anchor_game_ = 0;
  uint64_t total_steps_ = 0, resume_generation_ = 0;
  std::exception_ptr error_;
  std::atomic<int64_t> busy_ticks_{0};
  std::atomic<double> dropped_{0};
  WorkerThread thread_{mutex_, work_, [this](const WorkerStop& stop) { run(stop); }};
};
PhysicsClock &physics_clock() {
  static PhysicsClock clock;
  return clock;
}
// Free-running mode (#380): the game turns it on at boot; tests and the
// fixed-step benchmark keep the frame-locked batches.
bool physics_free_running = false;
bool physics_clock_running = false;
// Adaptive solver rate (#380). The free-running thread must keep real time:
// when it drops time it halves the rate (down to kMinAdaptiveHz), and it
// doubles back towards the requested rate once it has room. The Physics Lab
// gives the same handling from 250 to 1000 Hz.
constexpr unsigned kMinAdaptiveHz = 250;
unsigned physics_requested_hz = 0;  // 0: the rate when free-running starts
PartPhysicsClockStats clock_stats;
std::chrono::steady_clock::time_point physics_last_sync{};
bool physics_threaded = true;
SimBatch physics_batch;
bool physics_batch_running = false, physics_batch_pending = false;
double physics_frame_seconds = 0;
unsigned physics_frame_ticks = 0;
} // namespace

void part_physics_set_threaded(bool threaded) {
  part_physics_join();
  physics_threaded = threaded;
}

unsigned part_physics_steps_ahead(unsigned host_ticks) {
  unsigned steps = 0;
  for (unsigned t = 0; t < host_ticks; ++t)
    steps += physics::VehicleDynamics::steps_in_host_tick(host_tick_clock + t);
  return steps;
}

PartPhysicsClockStats part_physics_clock_stats() {
  auto stats = clock_stats;
  stats.hz = physics::VehicleDynamics::frequency;
  stats.threaded = physics_threaded;
  stats.free_running = physics_threaded && physics_free_running;
  return stats;
}

void part_physics_trace(const std::string& path) {
  part_physics_join();
  physics_trace = {};
  physics_trace.path = path;
}

void part_physics_set_free_running(bool free_running) {
  part_physics_join();
  physics_free_running = free_running;
  physics_requested_hz = physics::VehicleDynamics::frequency;
}

void part_physics_join() {
  if (physics_clock_running && !physics_clock().on_thread()) {
    // Stays paused until the next part_physics_begin resumes it.
    physics_clock_running = false;
    physics_clock().pause();
  }
  if (!physics_batch_running || physics_worker().on_thread()) return;
  physics_batch_running = false;
  physics_worker().wait();
}

namespace {
// The host's part after a batch ran: results into the records, then what the
// frame draws from them.
// Force feedback from the controlled car's front tyres, after each committed
// batch. A frame without one (pause, a modal, a script holding the car) keeps
// the torque for a moment, then lets go of the wheel.
physics::SteeringFeedback steering_feedback;
double feedback_idle = 0;
// ABS knocks (#474): the releases already felt per channel, the wheel's
// decaying knock and the time since the pad's last pulse.
std::array<unsigned, 4> abs_felt{};
double abs_knock = 0, abs_pad_wait = 0;
void update_force_feedback(double frame_seconds, bool committed) {
  Object* chassis = part_controlled_chassis();
  Record* rec = chassis ? record(chassis) : nullptr;
  const bool driving = rec && rec->config && rec->config->native_kind == "car" &&
                       rec->config->has_steering && rec->physics_released &&
                       !rec->state.parent && !osd_has_modal();
  if (!driving) {
    steering_feedback.reset();
    feedback_idle = 0;
    host_input_force_feedback_stop();
    return;
  }
  if (!committed) {
    feedback_idle += frame_seconds;
    if (feedback_idle > .25) host_input_force_feedback_stop();
    return;
  }
  feedback_idle = 0;
  const auto& dynamics = rec->dynamics;
  std::array<physics::SteeringFeedbackWheel, 2> front;
  for (size_t i = 0; i < front.size(); ++i) {
    const auto& s = dynamics.state[i];
    const auto& wheel = dynamics.wheels[i];
    auto tyre = dynamics.drive.wheels[i].tyre;
    tyre.radius = wheel.radius;
    front[i] = {s.contact && !wheel.metal_contact, s.force, s.slip_angle,
                s.tire_force.lateral, tyre, s.speed, s.tire_force.aligning,
                physics::caster_trail(wheel, s.length),
                -s.force * physics::kingpin_lift_rate(wheel, s.length,
                                                      dynamics.drive.wheels[i].steer)};
  }
  const auto out = steering_feedback.update(front, dynamics.body.velocity.length(),
                                            std::max(frame_seconds, 1e-3), feedback_jolt);
  feedback_jolt = 0;
  // ABS at work (#446, #474): each time a channel opens its outlet valve to
  // release a wheel, the pressure drop knocks back. A front release gives
  // the wheel a short knock (decaying in 40 ms, at most the tyre scrub's
  // strength); any release gives the pad the brake is bound to a short
  // pulse, at most ten a second. Between releases nothing shakes.
  float vibration = out.vibration, vibration_hz = out.vibration_hz;
  bool front_release = false, any_release = false;
  for (size_t i = 0; i < abs_felt.size(); ++i) {
    const unsigned releases = dynamics.abs_releases(i);
    if (releases > abs_felt[i]) {
      any_release = true;
      front_release = front_release || i < 2;
    }
    abs_felt[i] = releases;  // a new car starts from its own count
  }
  abs_knock *= std::exp(-frame_seconds / .04);
  if (front_release) abs_knock = 1;
  if (abs_knock > .05 && .15f * static_cast<float>(abs_knock) > vibration) {
    vibration = .15f * static_cast<float>(abs_knock);
    vibration_hz = 20.f;
  }
  abs_pad_wait = std::max(0.0, abs_pad_wait - frame_seconds);
  if (any_release && abs_pad_wait <= 0) {
    host_input_brake_pulse(.3f);
    abs_pad_wait = .1;
  }
  host_input_force_feedback(out.torque, out.damper, out.detail, out.impact, vibration,
                            vibration_hz, static_cast<float>(frame_seconds));
}

// Game seconds since the session started, carried across midnight: the sun
// clock wraps at 24 h, and a jump back by more than an hour is a new day (a
// night's sleep moves it from evening to morning).
double game_seconds() {
  static double last = -1, days = 0;
  const double now = scene_sun_time();
  if (last >= 0 && now < last - 3600) days += 86400;
  last = now;
  return days + now;
}

// A parked engine cools with game time (#553): while its car's physics does
// not run, the coolant follows Newton's law toward the ambient air through
// the block's 30 W/K (the loss VehicleDynamics uses with the engine off),
// so a hot Baiern (76 kJ/K) loses two thirds of its excess in about 42 game
// minutes. A running car keeps its stamp current and cools in the solver.
void settle_coolant(Record &rec) {
  const double now = game_seconds();
  const double elapsed = rec.coolant_clock < 0 ? 0 : now - rec.coolant_clock;
  rec.coolant_clock = now;
  const bool stepping = rec.physics_released && !rec.physics_suspended && !rec.state.parent;
  const double coolant = rec.dynamics.coolant();
  if (stepping || elapsed <= 0 || !rec.dynamics.drive.cooling_model || coolant < -100) return;
  const double ambient = rec.dynamics.drive.ambient;
  const double capacity = std::max(10.0, rec.dynamics.drive.heat_capacity) * 1000;
  rec.dynamics.set_coolant(ambient + (coolant - ambient) * std::exp(-30 * elapsed / capacity));
}

void finish_physics_frame(double frame_seconds, double alpha, bool committed) {
  auto& stats = pstats();
  int64_t phase = dbg::now_ns();
  const auto lap = [&](dbg::Stat& stat) {
    const int64_t now = dbg::now_ns();
    stat.add(double(now - phase) * 1e-6);
    phase = now;
  };
  if (committed) {
    if (perf::enabled()) perf::add(perf::Zone::Vehicles, physics_batch.thread_ticks);
    stats.impacts.add(double(physics_batch.impacts.size()));
    committed_impacts += physics_batch.impacts.size();
    commit_batch(physics_batch);
    lap(stats.commit);
    // Traffic slide loops (#454): at most two, within 40 m, so the mixer's
    // loop budget stays with the engines. A voice already playing keeps its
    // place until its slide ends.
    int traffic_slides = 0;
    const auto cars = car_records();
    for (const auto [key, rec] : *cars)
      if (rec->native_vehicle && rec->slide_voice) ++traffic_slides;
    for (auto [key, rec_ptr] : *cars) {
      auto& rec = *rec_ptr;
      {
        settle_coolant(rec);
        update_engine_audio(rec, rec.engine_running);
        if (!rec.native_vehicle && rec.physics_released && !rec.state.parent)
          update_backfires(rec, rec.engine_running, frame_seconds);
        // Native traffic: marks and smoke (#454) within 60 m of the camera, a
        // dozen cars at most (it rarely slides), and a slide loop as above.
        const bool tyres = !rec.native_vehicle && rec.physics_released && !rec.state.parent;
        const bool traffic = rec.native_vehicle && rec.physics_released && !rec.state.parent &&
                             distance_gain(rec.dynamics.body.position, 2.f, 40.f) > 0;
        const bool had_voice = rec.slide_voice != 0;
        update_slide_audio(rec, tyres || (traffic && (had_voice || traffic_slides < 2)));
        if (rec.native_vehicle) traffic_slides += (rec.slide_voice != 0) - had_voice;
        if (tyres) {
          update_skid_marks(rec, frame_seconds);
          update_tyre_wear(rec);
          update_punctures(rec, frame_seconds);
          store_flat_spots(rec);
        }
        else if (rec.native_vehicle && rec.physics_released && !rec.state.parent)
          update_skid_marks(rec, frame_seconds, 60.f);
      }
    }
    update_traffic_engine_audio();
    lap(stats.car_effects);
  }
  // The block's parts (#652), each from the end of the previous one.
  using K = dbg::Kind;
  static auto& fx_feedback = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Force feedback", K::Time);
  static auto& fx_flaps = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Flaps", K::Time);
  static auto& fx_poses = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Render poses", K::Time);
  static auto& fx_cockpit = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Steering wheels and needles", K::Time);
  static auto& fx_driver = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Driver", K::Time);
  static auto& fx_walkers = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Pedestrians", K::Time);
  static auto& fx_particles = dbg::stat("Physics/Sync/Feedback, flaps, poses, particles/Particles", K::Time);
  int64_t part = dbg::now_ns();
  const auto part_lap = [&](dbg::Stat& stat) {
    const int64_t now = dbg::now_ns();
    stat.add(double(now - part) * 1e-6);
    part = now;
  };
  update_force_feedback(frame_seconds, committed);
  part_lap(fx_feedback);
  // After the batch, so the hinges see this frame's carrier motion.
  advance_flaps(frame_seconds);
  part_lap(fx_flaps);
  publish_render_poses(alpha);
  part_lap(fx_poses);
  // After the solver, so a flap or a wheel placement cannot put the column back.
  pose_steering_wheels(std::clamp(alpha, 0., 1.));
  pose_cockpit_needles();
  part_lap(fx_cockpit);
  pose_driver();
  part_lap(fx_driver);
  {perf::Scope scope(perf::Zone::Pedestrians);tick_pedestrians(frame_seconds);}
  part_lap(fx_walkers);
  // Every frame, so smoke drifts on while the physics waits (#454).
  script_particles_update(frame_seconds);
  particles_update(frame_seconds);
  part_lap(fx_particles);
  lap(stats.effects);
}

// Free-running frame (#380): pause the clock, commit what it ran since the
// last sync, publish, then hand it the next open batch.
double last_sync_seconds = 0;  // wall time the last sync kept the thread paused
void free_running_sync(double seconds) {
  const auto sync_start = std::chrono::steady_clock::now();
  unsigned rate_change = 0;
  auto& stats = pstats();
  const double waited = physics_clock_running ? physics_clock().catch_up(.05) : 0.0;
  stats.catch_up.add(waited * 1000);
  {
    dbg::Timer timer(stats.join);
    part_physics_join();
  }
  const auto now = std::chrono::steady_clock::now();
  const double wall = physics_last_sync.time_since_epoch().count()
      ? std::chrono::duration<double>(now - physics_last_sync).count() : 0.0;
  physics_last_sync = now;
  const bool ran = physics_batch.open && physics_batch.steps_done > 0;
  physics_batch.thread_ticks = physics_clock().take_busy_ticks();
  {
    // Statistics over about one second for the telemetry overlay.
    static double window_wall = 0, window_dropped = 0, window_sync = 0, window_wait = 0;
    static uint64_t window_steps = 0;
    static int64_t window_busy = 0;
    static unsigned room_windows = 0;
    window_dropped += physics_clock().take_dropped_seconds();
    window_sync += last_sync_seconds;
    window_wait += waited;
    window_wall += wall;
    window_steps += physics_batch.steps_done;
    window_busy += physics_batch.thread_ticks;
    if (window_wall >= 1) {
      clock_stats.steps_per_second = window_steps / window_wall;
      clock_stats.thread_load = window_busy * 1e-9 / window_wall;  // profiler ticks are ns
      clock_stats.dropped = window_dropped / window_wall;
      clock_stats.host_wait = window_wait / window_wall;
      stats.steps_per_second.set(clock_stats.steps_per_second);
      stats.load.set(clock_stats.thread_load * 100);
      stats.dropped.set(clock_stats.dropped * 1000);
      stats.host_wait.set(clock_stats.host_wait * 100);
      // Room for twice the rate: twice the load fits in 80 % of the time
      // the thread is not paused by the sync.
      const double room = std::max(0.0, 1 - window_sync / window_wall) * .8;
      const unsigned hz = physics::VehicleDynamics::frequency;
      // Behind: time dropped, or frames waiting on the thread for over a tenth
      // of the time.
      const bool behind = window_dropped > .02 * window_wall || window_wait > .1 * window_wall;
      if (behind && hz / 2 >= kMinAdaptiveHz) {
        rate_change = hz / 2;
        room_windows = 0;
      } else if (hz < physics_requested_hz && !behind &&
                 clock_stats.thread_load * 2 < room) {
        if (++room_windows >= 3) {
          rate_change = std::min(physics_requested_hz, hz * 2);
          room_windows = 0;
        }
      } else {
        room_windows = 0;
      }
      window_dropped = 0;
      window_sync = 0;
      window_wait = 0;
      window_wall = 0;
      window_steps = 0;
      window_busy = 0;
    }
  }
  {
    struct Clear {
      ~Clear() { physics_batch = {}; }
    } clear;
    finish_physics_frame(seconds, 1.0, ran);
  }
  {
    dbg::Timer timer(stats.damage);
    if (!repair_relink_pending.empty()) {
      for (Object* part : repair_relink_pending)
        if (record(part)) relink_one(part);
      repair_relink_pending.clear();
    }
    if (!pending_damage.empty()) apply_pending_damage();
  }
  stats.hz.set(physics::VehicleDynamics::frequency);
  if (rate_change && rate_change != physics::VehicleDynamics::frequency) {
    std::fprintf(stderr, "[phys] solver rate %u -> %u Hz (%s)%c",
                 physics::VehicleDynamics::frequency, rate_change,
                 rate_change < physics::VehicleDynamics::frequency ? "falling behind real time"
                                                                   : "room again", 10);
    physics_clock().set_rate(rate_change);
  }
  {perf::Scope scope(perf::Zone::Collision);scene_instances_prepare_physics();}
  // Contacts and props are prepared for about one and a half frames of travel.
  const double frame = wall > 0 ? std::min(wall, .1) : kPhysicsTick;
  const unsigned horizon = static_cast<unsigned>(
      std::ceil(frame * 1.5 * physics::VehicleDynamics::frequency));
  {
    dbg::Timer timer(stats.prepare);
    physics_batch = prepare_batch(0, true, horizon);
  }
  physics_batch.vehicles.reserve(physics_batch.cars.size());
  // Game seconds per wall second: time warp, and 0 while the game is paused.
  const double scale = wall > 0 ? seconds / wall : (seconds > 0 ? 1.0 : 0.0);
  physics_clock_running = true;
  last_sync_seconds =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - sync_start).count();
  physics_clock().resume(physics_batch, scale);
}
}  // namespace

void part_physics_begin(double seconds) {
  if (!std::isfinite(seconds) || seconds < 0)
    throw std::invalid_argument("invalid vehicle elapsed time");
  if (physics_threaded && physics_free_running) {
    free_running_sync(seconds);
    return;
  }
  // A frame that never reached part_physics_end still commits its batch first.
  if (physics_batch_pending) part_physics_end();
  if (!repair_relink_pending.empty()) {
    // One local relink per repaired part, after the complete stock repair walk.
    // The empty-set check is the only steady-state cost.
    for (Object* part : repair_relink_pending)
      if (record(part)) relink_one(part);
    repair_relink_pending.clear();
  }
  if (!pending_damage.empty()) apply_pending_damage();
  // Ignore excess time after a long stall so the next frame can still render.
  physics_elapsed += std::min(seconds, kPhysicsTick * kMaxPhysicsTicksPerFrame);
  constexpr double tolerance = kPhysicsTick * 1e-10;
  unsigned ticks = 0;
  while (physics_elapsed + tolerance >= kPhysicsTick) {
    ++ticks;
    physics_elapsed = std::max(0.0, physics_elapsed - kPhysicsTick);
  }
  physics_frame_seconds = seconds;
  physics_frame_ticks = ticks;
  physics_batch_pending = true;
  if (!ticks) return;
  {perf::Scope scope(perf::Zone::Collision);scene_instances_prepare_physics();}
  {
    dbg::Timer timer(pstats().prepare);
    physics_batch = prepare_batch(ticks);
  }
  if (physics_threaded) {
    physics_batch_running = true;
    physics_worker().start(physics_batch);
  } else {
    simulate_batch(physics_batch);
  }
}

void part_physics_end() {
  if (!physics_batch_pending) return;
  physics_batch_pending = false;
  if (physics_frame_ticks) {
    // Clear the batch even when the physics thread failed.
    struct Clear {
      ~Clear() { physics_batch = {}; }
    } clear;
    {
      dbg::Timer timer(pstats().join);
      part_physics_join();
    }
    finish_physics_frame(physics_frame_seconds, physics_elapsed / kPhysicsTick, true);
    return;
  }
  finish_physics_frame(physics_frame_seconds, physics_elapsed / kPhysicsTick, false);
}

void part_physics_advance(double seconds) {
  part_physics_begin(seconds);
  part_physics_end();
}

void part_set_pedestrian_density(void* ground, float density) {
  if (!ground || !std::isfinite(density)) return;
  density = std::max(0.f, density);
  // GroundRef.setPedestrianDensity already multiplied by the slider. Undo that
  // so a later move of the OptionsDialog control changes the live count.
  PedCrowd& crowd = crowds[ground];
  const float slider = host_game_options().pedestrian_density;
  crowd.map_density = slider > 1e-4f ? density / slider : density;
  crowd.density = crowd.map_density * std::max(0.f, slider);
}

void part_add_pedestrian_type(void* ground, void* type) {
  if (!ground || !type) return;
  PedCrowd& crowd = crowds[ground];
  if (std::find(crowd.types.begin(), crowd.types.end(), type) != crowd.types.end())
    return;
  crowd.types.push_back(type);
  crowd.kinds.emplace_back();
}

void part_remove_pedestrian_type(void* ground, void* type) {
  if (!ground) return;
  const auto crowd = crowds.find(ground);
  if (crowd == crowds.end()) return;
  const auto found = std::find(crowd->second.types.begin(), crowd->second.types.end(), type);
  if (found == crowd->second.types.end()) return;
  const auto index = static_cast<size_t>(found - crowd->second.types.begin());
  crowd->second.types.erase(found);
  if (index < crowd->second.kinds.size())
    crowd->second.kinds.erase(crowd->second.kinds.begin() + static_cast<std::ptrdiff_t>(index));
  clear_ped_agents(crowd->second);
}

float part_pedestrian_distance(void* ground, float x, float y, float z, int32_t type_id) {
  // Pedestrian_distance @ 0x00589BE0 (slrr-reverse): nearest live walker,
  // filtered by type id unless it is 0; -1 for an empty or unmatched list.
  if (!ground || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return -1.f;
  const auto crowd = crowds.find(ground);
  if (crowd == crowds.end()) return -1.f;
  float best = -1.f;
  for (const PedAgent& agent : crowd->second.agents) {
    if (!agent.line.ok || agent.kind < 0 ||
        static_cast<size_t>(agent.kind) >= crowd->second.types.size())
      continue;
    if (type_id != 0) {
      const auto* type = gameref_get(crowd->second.types[static_cast<size_t>(agent.kind)]);
      if (!type || type->type_id != type_id) continue;
    }
    const float dx = agent.line.x - x, dy = agent.line.y - y, dz = agent.line.z - z;
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (best < 0.f || d < best) best = d;
  }
  return best;
}

void part_drop_actors() {
  for (auto& entry : drivers) release_driver(entry.first, entry.second);
  drivers.clear();
  seat_occupants.clear();
  for (auto& entry : crowds) clear_ped_agents(entry.second);
  crowds.clear();
  skid_marks_clear();
  particles_clear();
  script_particles_clear();
  water_clear();
}
void part_set_hud_preview(const std::string &path) {
  std::ifstream input(game_path(path), std::ios::binary);
  if (!input) {
    std::fprintf(stderr, "[hud] cannot open %s\n", path.c_str());
    return;
  }
  std::ostringstream text;
  text << input.rdbuf();
  hud_preview = parse_part_config(text.str()).hud;
  hud_preview_directory = std::filesystem::absolute(path).parent_path().string();
}

namespace {
// Top-down (x, z) box of drawn meshes in the car frame.
struct TopBox {
  float x0 = std::numeric_limits<float>::max(), x1 = -std::numeric_limits<float>::max();
  float z0 = std::numeric_limits<float>::max(), z1 = -std::numeric_limits<float>::max();
  bool valid() const { return x1 > x0 && z1 > z0; }
  bool any() const { return x1 >= x0 && z1 >= z0; }
};
void add_render_box(const PartMatrix &part_frame, Object *render, TopBox &box) {
  const auto *node = gameref_get(render);
  if (!node || node->empty || node->light_flags || !node->type_id) return;
  const auto mesh = scene_instances_geometry(static_cast<uint32_t>(node->type_id));
  if (!mesh || !mesh->info.ok) return;
  const auto m = part_matrix_multiply(part_frame, node_local(render));
  const float s = mesh->position_scale;
  const auto &lo = mesh->info.bbox_min, &hi = mesh->info.bbox_max;
  for (int corner = 0; corner < 8; ++corner) {
    const float p[3] = {(corner & 1 ? hi[0] : lo[0]) * s, (corner & 2 ? hi[1] : lo[1]) * s,
                        (corner & 4 ? hi[2] : lo[2]) * s};
    const float x = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
    const float z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
    box.x0 = std::min(box.x0, x);
    box.x1 = std::max(box.x1, x);
    box.z0 = std::min(box.z0, z);
    box.z1 = std::max(box.z1, z);
  }
}
// The gauge describes installed locations, not a panel's bent/open pose. Use
// closed CFG mounts plus intentional setSlotPos, excluding damage slot offsets.
PartMatrix hud_installed_frame(const Record& parent, int slot_id, Object* part) {
  const auto* child = record(part);
  if (!child) return node_local(part);
  const auto mount = std::find_if(parent.config->slots.begin(), parent.config->slots.end(),
      [&](const PartSlot& s) { return s.id == slot_id; });
  const auto mate = std::find_if(child->config->slots.begin(), child->config->slots.end(),
      [&](const PartSlot& s) { return s.id == child->state.own_slot; });
  if (mount == parent.config->slots.end() || mate == child->config->slots.end())
    return node_local(part);
  const auto scripted = [](const Record& rec, const PartSlot& source) {
    PartSlot slot = source;
    if (const auto it = rec.slot_script_pose.find(slot.id); it != rec.slot_script_pose.end()) {
      if (it->second.pos)
        std::copy(it->second.p, it->second.p + 3, slot.pose.position.begin());
      if (it->second.ypr)
        std::copy(it->second.y, it->second.y + 3, slot.pose.rotation.begin());
    }
    return slot;
  };
  PartMatrix a, b;
  if (!mount_matrix(*parent.config, scripted(parent, *mount), a) ||
      !part_slot_matrix(*child->config, scripted(*child, *mate), b)) return node_local(part);
  return part_matrix_multiply(a, part_matrix_inverse_rigid(b));
}
// Engine, body and wheel parts in the rest chassis frame. Prefer chassis-only
// bounds so removing a panel cannot rescale/reassign the surviving indicators.
// Wheels keep their corner from the chassis slot (type 101 + corner).
void hud_damage_parts(Record &rec, VehicleHudState &state) {
  state.part_count = 0;
  state.chassis_condition = std::clamp(rec.state.wear * rec.state.tear, 0.f, 1.f);
  if (rec.hud_revision == rec.tree_revision) {
    for (const auto &location : rec.hud_locations) {
      const auto child = records.find(location.key);
      if (child == records.end()) break;
      const auto &live = child->second.state;
      auto &part = state.parts[state.part_count++];
      part = location.part;
      part.condition = std::clamp(live.wear * live.tear, 0.f, 1.f);
    }
    if (state.part_count == rec.hud_locations.size()) return;
    state.part_count = 0;
  }
  rec.hud_revision = 0;
  rec.hud_locations.clear();
  struct Placed {
    VehicleHudPart part;
    Object *key;
    float x, z;
  };
  std::array<Placed, std::tuple_size_v<decltype(state.parts)>> placed;
  size_t count = 0;
  TopBox car;
  for (Object *render : rec.renders) add_render_box(eye_matrix(), render, car);
  const bool chassis_bounds = car.valid();
  const auto visit = [&](auto &&visit, Object *part, const PartMatrix &frame,
                         int corner, int depth) -> void {
    const auto *child = record(part);
    if (!child || depth > 16) return;
    // Running gear and interior (category 3 and others) have no blip.
    const int category = child->config->category;
    const bool shown = corner >= 0 || category == 1 || category == 2;
    const auto kind = corner >= 0 ? VehicleHudPart::Kind::Wheel
        : category == 1 ? VehicleHudPart::Kind::Engine : VehicleHudPart::Kind::Body;
    TopBox box;
    if (shown)
      for (Object *render : child->renders) add_render_box(frame, render, box);
    if (!chassis_bounds && category == 2 && corner < 0 && box.any()) {
      car.x0 = std::min(car.x0, box.x0);
      car.x1 = std::max(car.x1, box.x1);
      car.z0 = std::min(car.z0, box.z0);
      car.z1 = std::max(car.z1, box.z1);
    }
    if (shown && box.any() && count < placed.size()) {
      auto &entry = placed[count++];
      entry.key = child->state.object;
      entry.part.kind = kind;
      entry.part.quarterpanel = kind == VehicleHudPart::Kind::Body &&
          runtime->tree_instance_of(part, "java.game.parts.bodypart.Quarterpanel");
      entry.part.corner = static_cast<int8_t>(corner);
      entry.part.condition = std::clamp(child->state.wear * child->state.tear, 0.f, 1.f);
      entry.x = .5f * (box.x0 + box.x1);
      entry.z = .5f * (box.z0 + box.z1);
    }
    for (const auto &[slot, grandchild] : child->children)
      visit(visit, grandchild,
            part_matrix_multiply(frame, hud_installed_frame(*child, slot, grandchild)),
            corner, depth + 1);
  };
  for (const auto &[slot_id, child] : rec.children) {
    int corner = -1;
    for (const auto &slot : rec.config->slots)
      if (slot.id == slot_id && slot.type >= 101 && slot.type <= 104) corner = slot.type - 101;
    visit(visit, child, hud_installed_frame(rec, slot_id, child), corner, 0);
  }
  if (!car.valid()) {
    // No chassis mesh or panel: fall back to the extent of the parts.
    for (size_t i = 0; i < count; ++i) {
      car.x0 = std::min(car.x0, placed[i].x);
      car.x1 = std::max(car.x1, placed[i].x);
      car.z0 = std::min(car.z0, placed[i].z);
      car.z1 = std::max(car.z1, placed[i].z);
    }
    if (!car.valid()) return;
  }
  for (size_t i = 0; i < count; ++i) {
    auto part = placed[i].part;
    part.x = 2.f * (placed[i].x - car.x0) / (car.x1 - car.x0) - 1.f;
    part.z = 2.f * (placed[i].z - car.z0) / (car.z1 - car.z0) - 1.f;
    state.parts[state.part_count++] = part;
    rec.hud_locations.push_back({placed[i].key, part});
  }
  rec.hud_revision = rec.tree_revision;
}
}  // namespace

void part_bind_hud(Object *sender, int osd_id) {
  if (osd_id) hud_sender = sender;
  else if (hud_sender == sender) hud_sender = nullptr;
}

bool part_vehicle_hud(VehicleHudState &state) {
  if (!runtime) return false;
  const Value player = runtime->get_static("java.game.GameLogic", "player");
  if (player.tag != ValueTag::Obj || !player.v.o) return false;
  Object *osd = part_field(player.v.o, "osd");
  const auto *viewport = osd ? gameref_get(part_field(osd, "vp")) : nullptr;
  if (!field_int(player.v.o, "_hostVehicleHud", viewport && viewport->vp_active))
    return false;
  state.owner = osd;
  const auto *target = gameref_find_live(controlled_vehicle);
  if (Object *watched = hud_sender ? race_brain_car(hud_sender) : nullptr)
    target = gameref_get(watched);
  auto *rec = target ? record(as_part(static_cast<Object *>(target->key))) : nullptr;
  if (!rec) return true; // The GPS frame also belongs to the empty HUD.
  state.layout = hud_preview_directory.empty() ? &rec->config->hud : &hud_preview;
  state.preview_directory = hud_preview_directory.empty() ? nullptr : &hud_preview_directory;
  state.rpm = gauge_rpm(*rec);
  state.speed = gauge_speed(*rec);
  state.mileage = rec->mileage * .01;
  state.unit_scale = 1000.f / host_game_options().unit_meters;
  const double capacity = nitro_capacity(rec->state.object);
  const float nitro_rate = comp(rec->state.object, "consumption_nitro");
  state.nitro = capacity > 0 && std::isfinite(nitro_rate) && nitro_rate > 0
      ? static_cast<float>(std::clamp(rec->nitro_remaining / capacity, 0., 1.)) : 0.f;
  hud_damage_parts(*rec, state);
  for (const auto &[slot, child] : rec->children) {
    if (rec->engine_running)
      if (Object *dyno = part_field(child, "dynodata"))
        // The live boost (#547) on a turbo; a blower's follows the throttle.
        state.turbo = rec->dynamics.drive.boost_target
            ? static_cast<float>(std::clamp(
                  rec->dynamics.boost() / std::max(.05, comp(dyno, "P_turbo_waste") > 0
                                                            ? std::min<double>(comp(dyno, "P_turbo_waste"),
                                                                               comp(dyno, "P_turbo_max"))
                                                            : comp(dyno, "P_turbo_max")),
                  0.0, 1.0))
            : dyno_boost_fraction(dyno, static_cast<float>(state.rpm)) *
                  static_cast<float>(rec->dynamics.drive.throttle);
  }
  state.gear = rec->physics_released ? rec->dynamics.gear : 0;
  if (rec->dynamics.drive.cooling_model && rec->dynamics.coolant() > -100)
    state.coolant = static_cast<float>(rec->dynamics.coolant());
  // The lamp lights past 5 % of the travel, not on an axis resting near zero.
  state.handbrake = rec->dynamics.drive.handbrake > kHandbrakeFull * .05;
  state.abs = rec->dynamics.abs_active();
  state.asr = rec->dynamics.asr_active();
  state.temperatures = host_hud_tuning().temperatures;
  for (size_t i = 0; i < state.corners.size(); ++i) {
    const auto &cfg = rec->dynamics.drive.wheels[i];
    const auto &wheel = rec->dynamics.state[i];
    auto &c = state.corners[i];
    c.brake = rec->dynamics.wheels[i].enabled && cfg.hardware.specified;
    c.tyre = rec->dynamics.wheels[i].enabled && cfg.tyre_heat.specified;
    c.rotor = static_cast<float>(wheel.brake_temperature);
    c.fluid = static_cast<float>(wheel.fluid_temperature);
    // The tread rubber's temperature, the one that sets the grip (#472).
    c.tread = static_cast<float>(physics::tyre_grip_temperature(wheel.tyre_temperature));
    c.carcass = static_cast<float>(wheel.tyre_temperature.carcass);
    c.pad = static_cast<float>(physics::pad_friction_factor(cfg.hardware, wheel.brake_temperature));
    c.grip = static_cast<float>(physics::tyre_grip_factor(cfg.tyre_heat, c.tread));
    // Below its window the friction still rises with temperature.
    c.pad_cold = physics::pad_friction_factor(cfg.hardware, wheel.brake_temperature + 10) > c.pad + 1e-4;
    c.tread_cold = physics::tyre_grip_factor(cfg.tyre_heat, c.tread + 5) > c.grip + 1e-4;
    c.boiling = physics::fluid_pressure_factor(cfg.hardware, wheel.fluid_temperature) < 1;
  }
  return true;
}

void part_animate_external_wheels(Object *car, float metres, float steer, double seconds) {
  auto *rec = record(as_part(car));
  if (!rec || !rec->external_motion || !std::isfinite(metres) ||
      !std::isfinite(steer))
    return;
  if (seconds > 0 && std::isfinite(seconds)) traffic_turn(*rec, steer, metres / seconds, seconds);
  for (auto &wheel : rec->inline_wheels) {
    wheel.spin =
        std::remainder(wheel.spin - metres / wheel.radius, 6.283185307179586);
    PartPose rotation;
    rotation.rotation = {std::clamp(steer, -.6f, .6f) * wheel.steer_factor,
                         float(wheel.spin), 0};
    auto local = part_matrix_multiply(
        wheel.base,
        part_matrix_multiply(part_pose_matrix(rotation), wheel.mesh));
    if (auto *n = gameref_get(wheel.node)) {
      std::copy(local.begin(), local.end(), n->local_matrix);
      n->matrix_override = true;
    }
  }
}
void part_take_over(Object *object, const float *velocity) {
  Object *chassis = as_part(object);
  auto *rec = record(chassis);
  auto *node = gameref_get(chassis);
  if (!rec || !node || rec->config->native_kind != "car") return;
  rec->external_motion = false;
  rec->physics_ready = false;
  tree_changed(chassis);
  PartMatrix frame;
  // The lane pose already holds the parked, loaded wheel lengths
  // (park_chassis): keep them, or the released springs throw the body up.
  if (!scene_instances_script_matrix(chassis, frame.data()) ||
      !dynamics_configure(chassis, *rec, frame, true))
    return;
  rec->dynamics.body.velocity = {velocity[0], velocity[1], velocity[2]};
  rec->dynamics.body.set_omega({0, 0, 0});
  rec->physics_suspended = false;
  rec->physics_pending_placement = false;
  rec->physics_released = true;
  rec->published_frame = node_local(chassis);
  std::copy(velocity, velocity + 3, node->vel);
}
bool part_was_hit(Object *car) {
  const auto *rec = record(as_part(car));
  return rec && rec->ever_hit;
}
bool part_take_lane_hit(Object *car) {
  auto *rec = record(as_part(car));
  if (!rec || !rec->lane_hit) return false;
  rec->lane_hit = false;
  return true;
}
void part_physical_cars(std::vector<PartMotion> &out) {
  out.clear();
  const auto cars = car_records(CarOrder::RecordScan);
  for (auto [chassis, rec_ptr] : *cars) {
    const auto& rec = *rec_ptr;
    if (rec.external_motion || !rec.physics_ready || rec.state.parent ||
        !contact_visible(chassis))
      continue;
    const auto &body = rec.dynamics.body;
    const auto half = (body.maximum - body.minimum) * .5;
    PartMotion motion;
    motion.car = chassis;
    motion.position[0] = float(body.position.x);
    motion.position[1] = float(body.position.y);
    motion.position[2] = float(body.position.z);
    motion.velocity[0] = float(body.velocity.x);
    motion.velocity[1] = float(body.velocity.y);
    motion.velocity[2] = float(body.velocity.z);
    motion.radius = half.finite() ? float(std::hypot(half.x, half.z)) : 2.5f;
    if (!std::isfinite(motion.position[0]) || !std::isfinite(motion.velocity[0])) continue;
    out.push_back(motion);
  }
}
void part_set_external_motion(Object *car, bool external) {
  auto *rec = record(as_part(car));
  if (rec) {
    rec->external_motion = external;
    rec->traffic_side = 0;
    rec->physics_ready = false;
    ++tree_revision;
    ++rec->tree_revision;
  }
}
bool part_published_local(Object *car, float *local16) {
  auto *rec = record(as_part(car));
  auto *node = gameref_get(car);
  if (!rec || !node || rec->external_motion || !rec->physics_ready ||
      rec->physics_suspended || !node->matrix_override)
    return false;
  std::copy_n(node->local_matrix, 16, local16);
  return true;
}
bool part_set_external_pose(Object *car, const float *local16, double dt) {
  auto *rec = record(as_part(car));
  auto *node = gameref_get(car);
  if (!rec || !node || !rec->external_motion)
    return false;
  for (int i = 0; i < 16; ++i)
    if (!std::isfinite(local16[i]))
      return false;
  const float previous[3] = {node->pos[0], node->pos[1], node->pos[2]};
  const float previous_yaw = node->ypr[0];
  std::copy_n(local16, 16, node->local_matrix);
  node->matrix_override = true;
  std::copy_n(local16 + 12, 3, node->pos);
  // Same Euler extraction as dynamics_sync, so readers of pos/ypr agree.
  const double pitch = std::asin(std::clamp(-double(local16[9]), -1.0, 1.0));
  node->ypr[1] = static_cast<float>(pitch);
  if (std::fabs(std::cos(pitch)) > 1e-6) {
    node->ypr[0] = static_cast<float>(std::atan2(local16[8], local16[10]));
    node->ypr[2] = static_cast<float>(std::atan2(local16[1], local16[5]));
  } else {
    node->ypr[0] = static_cast<float>(std::atan2(-local16[2], local16[0]));
    node->ypr[2] = 0;
  }
  if (dt > 0) {
    const float d[3] = {node->pos[0] - previous[0], node->pos[1] - previous[1],
                        node->pos[2] - previous[2]};
    for (int i = 0; i < 3; ++i)
      node->vel[i] = static_cast<float>(d[i] / dt);
    // Signed travel along the car's forward (z) axis turns the wheels; the
    // yaw change per metre gives a plausible steering angle, as for
    // transform-driven traffic.
    const float advance = d[0] * local16[8] + d[1] * local16[9] + d[2] * local16[10];
    const float turn = std::remainder(node->ypr[0] - previous_yaw, 6.2831853f);
    part_animate_external_wheels(
        car, advance,
        std::fabs(advance) > .001f ? std::atan(2.5f * turn / advance) : 0.f);
  }
  return true;
}
bool part_physics_state(Object *key, PartPhysicsState &state) {
  auto *rec = record(as_part(key));
  if (!rec)
    return false;
  PartMatrix world;
  state = {};
  state.nitro_remaining = rec->nitro_remaining;
  state.nitro_capacity = nitro_capacity(rec->state.object);
  state.nitro_active = rec->nitro_active;
  state.nitro_flame = rec->nitro_flame;
  for (size_t axle = 0; axle < rec->dynamics.anti_roll.size(); ++axle) {
    state.anti_roll_stiffness[axle] = rec->dynamics.anti_roll[axle].stiffness;
    state.anti_roll_damping[axle] = rec->dynamics.anti_roll[axle].damping;
  }
  state.active = rec->physics_ready && !rec->physics_suspended &&
                 scene_instances_script_matrix(as_part(key), world.data());
  if (!rec->physics_ready)
    return true;
  state.mass = rec->dynamics.body.mass;
  state.height = rec->dynamics.body.frame()[13];
  state.vertical_speed = rec->dynamics.body.velocity.y;
  state.ticks = rec->dynamics.ticks;
  state.backlog = rec->dynamics.backlog();
  state.speed_kph = rec->dynamics.body.velocity.length() * 3.6;
  state.rpm = rec->dynamics.engine_omega * 9.54929658551372;
  state.yaw_rate = rec->dynamics.body.omega().y;
  state.steering_help = rec->steering_help;
  state.steering_request = rec->steering_request * std::max(0.f, rec->config->max_steer);
  state.steering_correction = rec->steering_correction;
  state.steering_angle = chassis_steering_angle(*rec);
  state.gear = rec->dynamics.gear;
  state.throttle = rec->dynamics.drive.throttle;
  state.brake = rec->dynamics.drive.brake;
  state.clutch = rec->dynamics.drive.clutch;
  state.abs_active = rec->dynamics.abs_active();
  state.asr_active = rec->dynamics.asr_active();
  state.reference_speed = rec->dynamics.reference_speed();
  state.boost = rec->dynamics.boost();
  state.cooling_model = rec->dynamics.drive.cooling_model && rec->dynamics.coolant() > -100;
  state.coolant = state.cooling_model ? rec->dynamics.coolant() : 0;
  {
    const auto f = rec->dynamics.body.frame();
    const auto &v = rec->dynamics.body.velocity;
    state.local_velocity = {v.x * f[0] + v.y * f[1] + v.z * f[2],
                            v.x * f[4] + v.y * f[5] + v.z * f[6],
                            v.x * f[8] + v.y * f[9] + v.z * f[10]};
  }
  for (size_t i = 0; i < 4; ++i) {
    state.brake_temperature[i] = rec->dynamics.state[i].brake_temperature;
    state.brake_pressure[i] = rec->dynamics.state[i].brake_pressure;
    state.fluid_temperature[i] = rec->dynamics.state[i].fluid_temperature;
    state.tyre_surface[i] = rec->dynamics.state[i].tyre_temperature.surface;
    state.tyre_carcass[i] = rec->dynamics.state[i].tyre_temperature.carcass;
    state.brake_specified[i] = rec->dynamics.drive.wheels[i].hardware.specified;
    state.tyre_specified[i] = rec->dynamics.drive.wheels[i].tyre_heat.specified;
    state.length[i] = rec->dynamics.state[i].length;
    state.force[i] = rec->dynamics.state[i].force;
    state.contact[i] = rec->dynamics.state[i].contact;
    state.geometry_solved[i] = rec->geometry_solved[i];
    const auto &center = rec->dynamics.wheels[i].center;
    state.wheel_center[i] = {center.x, center.y, center.z};
    const auto& wheel = rec->dynamics.state[i];
    state.tires[i] = {rec->dynamics.drive.wheels[i].steer,
                     wheel.slip_speed, wheel.lateral_speed, wheel.tire_force.longitudinal,
                     wheel.tire_force.lateral, wheel.spin * rec->dynamics.wheels[i].radius,
                     rec->dynamics.drive.wheels[i].weight};
  }
  return true;
}

std::vector<std::pair<Object*, Object*>> part_take_collisions() {
  auto out = std::exchange(pending_collisions, {});
  std::erase_if(out, [](const auto& pair) {
    return !record(pair.first) || (pair.second && !record(pair.second));
  });
  return out;
}

Object* part_controlled_chassis() {
  const auto* target = gameref_find_live(controlled_vehicle);
  return target ? as_part(static_cast<Object*>(target->key)) : nullptr;
}

Object* part_live_chassis(int32_t id) {
  const auto* node = gameref_find_live(id);
  if (!node) return nullptr;
  // Only part records are safe to inspect. An arbitrary native key need
  // not point to a script object with a chassis field.
  auto* key = static_cast<Object*>(node->key);
  return car(key) == key ? key : nullptr;
}

std::vector<PartVehiclePosition> part_vehicle_positions() {
  std::vector<PartVehiclePosition> out;
  // The car list, not every part record (#671): the trigger tick asks each
  // frame, and the records' order is kept.
  const auto cars = car_records();
  out.reserve(cars->size());
  for (const auto& [object, rec_ptr] : *cars) {
    Record& rec = *rec_ptr;
    if (rec.state.parent) continue;
    PartMatrix frame;
    if (!scene_instances_script_matrix(object, frame.data())) continue;
    const auto* state = gameref_get(object);
    if (!state || state->streamed_hidden) continue;
    PartVehiclePosition vehicle;
    vehicle.chassis = object;
    vehicle.id = state->live_id ? state->live_id : state->type_id;
    const auto& body = rec.dynamics.body;
    if (rec.physics_ready) {
      vehicle.position[0] = static_cast<float>(body.position.x);
      vehicle.position[1] = static_cast<float>(body.position.y);
      vehicle.position[2] = static_cast<float>(body.position.z);
    } else {
      std::copy(frame.begin() + 12, frame.begin() + 15, vehicle.position);
    }
    out.push_back(vehicle);
  }
  return out;
}

PartSceneFingerprint part_scene_fingerprint() {
  // Every top-level car, streamed traffic hidden or not: its published
  // pose rounded to a centimetre and its heading to 0.01 rad, sorted so the
  // records' order does not matter (#772).
  PartSceneFingerprint out;
  out.impacts = committed_impacts;
  std::vector<std::array<int64_t, 4>> poses;
  const auto cars = car_records();
  for (const auto& [object, rec_ptr] : *cars) {
    if (rec_ptr->state.parent) continue;
    PartMatrix frame;
    if (!scene_instances_script_matrix(object, frame.data()) || !finite_frame(frame)) continue;
    const auto* state = gameref_get(object);
    if (!state) continue;
    ++out.cars;
    if (state->streamed_hidden) ++out.hidden;
    const auto round = [](double value, double step) { return int64_t(std::llround(value / step)); };
    poses.push_back({round(frame[12], .01), round(frame[13], .01), round(frame[14], .01),
                     round(std::atan2(-frame[8], -frame[10]), .01)});
  }
  std::sort(poses.begin(), poses.end());
  uint64_t hash = 1469598103934665603ull;  // FNV-1a
  const auto mix = [&](int64_t value) {
    for (int byte = 0; byte < 8; ++byte) {
      hash ^= uint64_t(value >> (8 * byte)) & 0xFF;
      hash *= 1099511628211ull;
    }
  };
  for (const auto& pose : poses)
    for (int64_t value : pose) mix(value);
  mix(int64_t(out.impacts));
  out.hash = hash;
  return out;
}

Object* part_chassis(Object* object) { return as_part(object); }

Object* part_debug_chassis(Object* object) {
  return car(as_part(object));
}

void *part_shadow_source(void *render, float *frame) {
  for (int guard = 0; render && guard < 64; ++guard) {
    if (auto *rec = record(static_cast<Object *>(render));
        rec && rec->config->native_kind == "car")
      return scene_instances_render_matrix(render, frame) ? render : nullptr;
    auto *node = gameref_get(render);
    render = node ? node->parent : nullptr;
  }
  return nullptr;
}

void part_vehicle_footprints(std::vector<VehicleFootprint>& out) {
  out.clear();
  const auto cars = car_records();
  out.reserve(cars->size());
  for (const auto& [chassis, rec_ptr] : *cars) {
    const auto& rec = *rec_ptr;
    if (rec.state.parent || rec.renders.empty()) continue;
    Object* render = rec.renders.front();
    const auto* node = gameref_get(render);
    if (!node || !node->type_id || node->light_flags || node->parent != chassis) continue;
    VehicleFootprint car;
    car.render = render;
    if (!contact_visible(render, &car.fade) || !std::isfinite(car.fade) || car.fade <= 0 ||
        !scene_instances_render_matrix(chassis, car.frame.data()) || !finite_frame(car.frame))
      continue;

    // dynamics_configure already measured the primary SCX in metres. Apply
    // the render's own placement, including a mod's off-centre body. Keep
    // the box empty for an unconfigured car to avoid loading any geometry.
    if (rec.physics_ready) {
      const auto& body = rec.dynamics.body;
      const auto centre = (body.minimum + body.maximum) * .5;
      const auto half = (body.maximum - body.minimum) * .5;
      const auto m = node_local(render);
      if (!finite_frame(m)) continue;
      for (int j = 0; j < 3; ++j) {
        const double c = m[j] * centre.x + m[4 + j] * centre.y + m[8 + j] * centre.z + m[12 + j];
        const double r = std::abs(m[j]) * half.x + std::abs(m[4 + j]) * half.y +
                         std::abs(m[8 + j]) * half.z;
        car.box_min[j] = float(c - r);
        car.box_max[j] = float(c + r);
      }
    }

    // Parked and lane cars have posed wheels even with no solver contacts.
    // Use only the host's configured sizes and the frames drawn this frame.
    for (size_t i = 0; i < car.wheels.size() && i < rec.config->wheels.size(); ++i) {
      const auto& cfg = rec.dynamics.wheels[i];
      const auto wheel = std::find_if(rec.inline_wheels.begin(), rec.inline_wheels.end(),
                                      [i](const auto& w) { return w.corner == i; });
      std::array<float, 4> bottom{};
      if (wheel != rec.inline_wheels.end()) {
        // Lane animation writes the inline render directly. Undo the mesh
        // offset to recover its hub, independently of the wheel's spin.
        const auto* visual = gameref_get(wheel->node);
        if (!visual || visual->empty || visual->streamed_hidden) continue;
        auto local = node_local(wheel->node);
        if (const auto* drawn = gameref_render_matrix(*visual))
          std::copy_n(drawn, 16, local.begin());
        const auto hub = part_matrix_multiply(local, part_matrix_inverse_rigid(wheel->mesh));
        bottom = {hub[12], hub[13] - wheel->radius, hub[14], 0.f};
      } else {
        if (!rec.dynamic_frames || !cfg.enabled || cfg.metal_contact) continue;
        // pose_wheels stores the steered hub relative to the CFG wheel.
        const auto& p = rec.config->wheels[i].position;
        const auto& hub = rec.wheel_draw && rec.wheel_draw->drawn
                              ? rec.wheel_draw->hubs[i] : rec.steered_frame[i];
        transform_point(hub, p[0], p[1], p[2], bottom.data());
        bottom[1] -= float(cfg.radius);
      }
      // Inline traffic usually has no WheelRef.setWidth. Match the tyre
      // effects' default half-width for those models.
      bottom[3] = cfg.half_width > 0 ? float(cfg.half_width) : .1f;
      if (std::all_of(bottom.begin(), bottom.end(), [](float v) { return std::isfinite(v); }))
        car.wheels[i] = bottom;
    }
    out.push_back(car);
  }
}

bool part_wheel_camera_anchor(void* car, float* position) {
  const auto* rec = record(as_part(static_cast<Object*>(car)));
  constexpr size_t rear_left = 2;
  if (!rec || !position || rec->config->wheels.size() <= rear_left) return false;
  const auto& wheel = rec->dynamics.wheels[rear_left];
  const auto& p = rec->config->wheels[rear_left].position;
  float hub[3] = {p[0], p[1], p[2]};
  if (rec->dynamic_frames && wheel.enabled && !wheel.metal_contact) {
    const auto& frame = rec->wheel_draw && rec->wheel_draw->drawn
                            ? rec->wheel_draw->hubs[rear_left] : rec->steered_frame[rear_left];
    transform_point(frame, p[0], p[1], p[2], hub);
  } else if (rec->dynamic_frames && !wheel.enabled) return false;
  const float half_width = wheel.half_width > 0 ? float(wheel.half_width) : .1f;
  hub[0] -= half_width;
  if (!std::isfinite(hub[0]) || !std::isfinite(hub[1]) || !std::isfinite(hub[2])) return false;
  std::copy_n(hub, 3, position);
  return true;
}

bool part_camera_pose(void* car, int camera, float* matrix, float* fov) {
  auto* chassis = as_part(static_cast<Object*>(car));
  const auto* rec = record(chassis);
  PartMatrix frame;
  // Follow the drawn car, so the view does not step against it.
  if (!rec || !scene_instances_render_matrix(chassis, frame.data())) return false;
  if (camera >= 0) {
    if (static_cast<size_t>(camera) >= rec->config->cameras.size()) return false;
    if (fov) *fov = rec->config->cameras[camera].fov;
    const PartMatrix body = frame;
    frame = part_matrix_multiply(frame, part_pose_matrix(rec->config->cameras[camera]));
    const auto* controlled = gameref_find_live(controlled_vehicle);
    if (controlled && rec->physics_released &&
        as_part(static_cast<Object*>(controlled->key)) == chassis) {
      const auto& lean = rec->cockpit_offset;
      for (int i = 0; i < 3; ++i)
        frame[12 + i] += static_cast<float>(body[i] * lean.x + body[4 + i] * lean.y +
                                            body[8 + i] * lean.z);
    }
  }
  std::copy(frame.begin(), frame.end(), matrix);
  return true;
}
bool part_ext_camera(void* car, PartConfig::ExtCamera* camera) {
  const auto* rec = record(as_part(static_cast<Object*>(car)));
  if (!rec || !rec->config->ext_camera.set) return false;
  if (camera) *camera = rec->config->ext_camera;
  return true;
}
bool part_car_camera_shape(void* car, PartCameraShape* shape) {
  const auto* rec = record(as_part(static_cast<Object*>(car)));
  if (!rec || !shape) return false;
  shape->cameras = rec->config->cameras;
  // The drawn chassis and its body panels (category 2) in the chassis frame,
  // closed and at rest like the damage gauge reads them.
  float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
  const auto add = [&](const PartMatrix& frame, Object* render) {
    const auto* node = gameref_get(render);
    if (!node || node->empty || node->light_flags || !node->type_id) return;
    const auto mesh = scene_instances_geometry(static_cast<uint32_t>(node->type_id));
    if (!mesh || !mesh->info.ok) return;
    const auto m = part_matrix_multiply(frame, node_local(render));
    const float s = mesh->position_scale;
    const auto &a = mesh->info.bbox_min, &b = mesh->info.bbox_max;
    for (int corner = 0; corner < 8; ++corner) {
      const float p[3] = {(corner & 1 ? b[0] : a[0]) * s, (corner & 2 ? b[1] : a[1]) * s,
                          (corner & 4 ? b[2] : a[2]) * s};
      for (int i = 0; i < 3; ++i) {
        const float v = m[i] * p[0] + m[4 + i] * p[1] + m[8 + i] * p[2] + m[12 + i];
        lo[i] = std::min(lo[i], v);
        hi[i] = std::max(hi[i], v);
      }
    }
  };
  for (Object* render : rec->renders) add(eye_matrix(), render);
  const auto visit = [&](auto&& visit, const Record& parent, const PartMatrix& frame,
                         int depth) -> void {
    if (depth > 16) return;
    for (const auto& [slot, child] : parent.children) {
      const auto* sub = record(child);
      if (!sub || sub->config->category != 2) continue;
      const auto local = part_matrix_multiply(frame, hud_installed_frame(parent, slot, child));
      for (Object* render : sub->renders) add(local, render);
      visit(visit, *sub, local, depth + 1);
    }
  };
  visit(visit, *rec, eye_matrix(), 0);
  shape->has_box = hi[0] > lo[0] && hi[1] > lo[1] && hi[2] > lo[2];
  for (int i = 0; i < 3; ++i) {
    shape->box_min[i] = shape->has_box ? lo[i] : 0.f;
    shape->box_max[i] = shape->has_box ? hi[i] : 0.f;
  }
  return true;
}
bool part_car_velocity(void* car, float* velocity) {
  const auto* rec = record(as_part(static_cast<Object*>(car)));
  if (!rec || !velocity) return false;
  const auto& v = rec->dynamics.body.velocity;
  velocity[0] = static_cast<float>(v.x);
  velocity[1] = static_cast<float>(v.y);
  velocity[2] = static_cast<float>(v.z);
  return true;
}
bool part_car_ground(void *key, float *y) {
  if (!key || !y || !car(static_cast<Object *>(key)))
    return false;
  bool any = false;
  float low = 0.f;
  for (const auto &instance : scene_instances_collect_root(key)) {
    if (!instance.geometry)
      continue;
    const auto &geo = *instance.geometry;
    const float scale = geo.position_scale;
    const float *m = instance.transform.data();
    const float xs[2] = {geo.info.bbox_min[0] * scale,
                         geo.info.bbox_max[0] * scale};
    const float ys[2] = {geo.info.bbox_min[1] * scale,
                         geo.info.bbox_max[1] * scale};
    const float zs[2] = {geo.info.bbox_min[2] * scale,
                         geo.info.bbox_max[2] * scale};
    for (float x : xs)
      for (float yy : ys)
        for (float z : zs) {
          const float wy = m[1] * x + m[5] * yy - m[9] * z + m[13];
          if (!any || wy < low) {
            low = wy;
            any = true;
          }
        }
  }
  if (!any)
    return false;
  *y = low;
  return true;
}

Object *vehicle_spawn_stock(Jvm &jvm, RpkIndex &resources, Object *parent,
                            uint32_t chassis, uint32_t texture) {
  if (!texture) {
    const auto colors = jvm.get_static("java.game.GameLogic", "CARCOLORS");
    if (colors.tag == ValueTag::Obj && colors.v.o)
      for (const auto &color : colors.v.o->slots)
        if (color.tag == ValueTag::Int && color.v.i) {
          texture = color.v.i;
          break;
        }
  }
  auto *part = part_create(jvm, resources, parent, chassis, "Vehicle chassis");
  if (!part)
    return nullptr;
  auto *descriptor = jvm.new_object("java.game.parts.Descriptor");
  for (const char *name : {"optical", "power", "wear", "tear"})
    descriptor->fields[name] = Value::make_float(1);
  descriptor->fields["color"] = Value::make_int(texture);
  // Same bracket as Vehicle's constructor: stock parts install while the
  // chassis refresh is suspended, then one forceUpdate runs the dyno.
  part->fields["suspend_update"] = Value::make_int(1);
  stock_parts(jvm, part, descriptor);
  part->fields["suspend_update"] = Value::make_int(0);
  jvm.invoke_by_name(part->class_name, "forceUpdate", {Value::make_obj(part)},
                     false);
  auto *vehicle = jvm.new_object("java.game.Vehicle");
  vehicle->fields["chassis"] = Value::make_obj(part);
  gameref_bind_alias(vehicle, part);
  return vehicle;
}

void register_part_natives(Jvm &jvm, RpkIndex &resources) {
  // A new world drops the old one's batch unpublished.
  part_physics_join();
  physics_batch = {};
  physics_batch_pending = false;
  runtime = &jvm;
  for (auto &[key, rec] : records) {
    if (rec.glass_surface != 0xffff) particle_surface_remove(rec.glass_surface);
    release_side(rec);
  }
  records.clear();
  headlight_profiles.clear();
  panel_cages_pending = false;
  g_flame_jet_bound = 0;
  car_list_dirty = light_list_dirty = true;
  pending_collisions.clear();
  paint_texture_clear_all();
  repair_relink_pending.clear();
  pending_damage.clear();
  // Dyno sessions belong to the old world's Java objects. The registry is
  // deliberately weak during GC, so world teardown must release it explicitly.
  dyno_clear_sessions();
  loose_panels.clear();
  settled_wheel_releases.clear();
  free_bodies.clear();
  invalid_dynamic_types.clear();
  controlled_vehicle = 0;
  hud_preview = {};
  hud_preview_directory.clear();
  physics_elapsed = 0;
  sfx_items.clear();
  configurations.clear();
  part_masses.clear();
  mass_jobs.clear();
  slot_aliases.clear();
  index = &resources;
  jvm.natives().register_method("java.game.Vehicle", "getSpeedSquare", "()F",
    [](Object *self, const std::vector<Value> &) {
      const auto *rec = record(as_part(self));
      return Value::make_float(rec && rec->physics_ready
          ? static_cast<float>(rec->dynamics.body.velocity.dot(rec->dynamics.body.velocity))
          : 0.f);
    });
  jvm.natives().register_method("java.game.Vehicle", "getHorn", "()I",
    [](Object* self, const std::vector<Value>&) {
      const auto* rec = record(as_part(self));
      if (!rec) return Value::make_int(0);
      const int slot = rec->horn_down ? 1 : rec->horn_slot;
      const auto horn = rec->horns.find(slot);
      return Value::make_int(horn != rec->horns.end() && horn->second.sfx != 0);
    });
  jvm.natives().register_method("java.game.Vehicle", "hasCrime", "()F",
    [](Object* self, const std::vector<Value>&) {
      // PE 0x440BF0 returns the active zone speed limit in m/s, or -1. The
      // original zone producers are not recovered; like SLRR_rev
      // vehicle-crime-native.ts, the host zone is the speed band of the road
      // the car is on (RoadRoutes::speed_limit). City adds its 10% tolerance.
      // An explicit crime_speed field still takes precedence.
      return Value::make_float(zone_speed_limit(as_part(self)));
    });
  const std::string owner = "java.game.parts.Part";
  auto bind = [&](const char *name, const char *signature, NativeFn fn) {
    jvm.natives().register_method(owner, name, signature, std::move(fn));
  };
  auto info = [](Object *self, const std::vector<Value> &args) {
    auto *state = gameref_get(self);
    auto *p = record(self);
    const int query = number(args, 0);
    if (query == 56) return Value::make_int(race_traffic_pointer(self));
    // GIR_CAT_VEHICLE for traffic and for a car an AI brain drives (a police
    // scout that left traffic), so City's collision handler counts a crash
    // with either. Picked parts keep GIR_CAT_PART.
    if (query == 7 && (race_traffic_pointer(self) ||
                       race_brain_drives(self)))
      return Value::make_int(5);
    if (query == 25 && state && state->alias == "controller") {
      const float axis = host_input_controller_axis(
          static_cast<Object*>(state->key), number(args, 1));
      return Value::make_int(static_cast<int>(std::clamp(axis, -1.f, 1.f) * 128.f));
    }
    if (!state)
      return Value::make_int(0);
    if (query == 48) {
      const auto* chassis = record(as_part(self));
      return Value::make_int(chassis ? static_cast<int>(chassis->config->cameras.size()) : 0);
    }
    // GII_OWNER is the driver, even before an AI starts moving. Objects
    // without a driver still use the scene parent below.
    if (query == 24 && runtime) {
      if (auto* chassis = as_part(self)) {
        if (auto* controller = host_input_player_controller(*runtime);
            controller && part_controlled_chassis() == chassis)
          return Value::make_int(gameref_make_live(controller));
        if (auto* brain = race_car_brain(chassis))
          return Value::make_int(gameref_make_live(brain));
      }
    }
    // GII_CATEGORY: installed and loose parts, the chassis included, are
    // GIR_CAT_PART (9). Painter, CarMarket and the garage drop test it on
    // the picked object. Traffic and AI-driven cars returned
    // GIR_CAT_VEHICLE (5) above.
    if (query == 7)
      return Value::make_int(p ? 9 : 0);
    if (query == 5 || query == 1)
      return Value::make_int(state->live_id);
    if (query == 6)
      return Value::make_int(state->type_id);
    if (query == 55)
      return Value::make_int(p ? p->config->category : 0);
    if (query == 52) {
      // GII_CAR_DRIVETYPE. Chassis bits DT_FWD=1, DT_RWD=2 become the
      // CarInfo codes: 0 none, 1 all, 2 front, 3 rear, 4 cross.
      Object *chassis = canonical(self);
      if (chassis && chassis->fields.find("drive_type") == chassis->fields.end())
        if (auto it = chassis->fields.find("chassis");
            it != chassis->fields.end() && it->second.tag == ValueTag::Obj)
          chassis = it->second.v.o;
      int bits = 0;
      if (chassis) {
        auto it = chassis->fields.find("drive_type");
        if (it != chassis->fields.end()) {
          if (it->second.tag == ValueTag::Int)
            bits = it->second.v.i;
          else if (it->second.tag == ValueTag::Float)
            bits = static_cast<int>(it->second.v.f);
        }
      }
      const int fwd = bits & 1;
      const int rwd = bits & 2;
      if (!fwd && !rwd)
        return Value::make_int(bits ? 4 : 0);
      if (fwd && rwd)
        return Value::make_int(1);
      return Value::make_int(fwd ? 2 : 3);
    }
    if (query == 24 || query == 43) {
      auto *parent = gameref_get(state->parent);
      return Value::make_int(parent ? parent->live_id : 0);
    }
    if (query == 41) {
      // GII_GETOUT_OK. The chassis stays. A rim leaves with the tyre still
      // mounted: children are part of the assembly, not a reason to refuse.
      if (!p || p->config->native_kind == "car")
        return Value::make_int(-1);
      // Use the same service exception as installation for springs and
      // dampers, so a wheel left on the car cannot prevent their return.
      std::unordered_set<Object *> seen;
      auto *current = p;
      while (current && current->state.parent) {
        if (!seen.insert(current->state.object).second)
          return Value::make_int(-1);
        auto *parent = record(current->state.parent);
        if (!parent)
          break;
        auto blocked = parent->slot_status.find(current->state.parent_slot);
        if (blocked != parent->slot_status.end() && blocked->second &&
            !(blocked->second == 1 && wheel_on_suspension_service(
                                         *parent, current->state.parent_slot,
                                         current->state.object)))
          return Value::make_int(-1);
        current = parent;
      }
      return Value::make_int(0);
    }
    if (query == 71 || query == 72) {
      int id = number(args, 1);
      if (auto *text = object(args, 1)) {
        try {
          id = std::stoi(text->str);
        } catch (...) {
          return Value::make_int(0);
        }
      }
      auto *target = gameref_find_live(id);
      return Value::make_int(
          target && select(canonical(self), static_cast<Object *>(target->key),
                           0, 0, query == 71)
                        .parent
              ? 1
              : 0);
    }
    if (query == 11) {
      // Stock answers the farthest corner from the origin, in centimetres
      // (FUN_005008c0). The full axis length sat the catalog camera too far,
      // so the part looked small in the cell.
      float lo[3] = {1e9f, 1e9f, 1e9f};
      float hi[3] = {-1e9f, -1e9f, -1e9f};
      bool any = false;
      for (const auto &instance :
           scene_instances_collect_root(canonical(self))) {
        if (!instance.geometry)
          continue;
        const auto &mesh = instance.geometry->info;
        const float s = instance.geometry->position_scale;
        any = true;
        for (int i = 0; i < 3; ++i) {
          lo[i] = std::min(lo[i], mesh.bbox_min[i] * s);
          hi[i] = std::max(hi[i], mesh.bbox_max[i] * s);
        }
      }
      if (!any)
        return Value::make_int(100);
      float near2 = 0.f, far2 = 0.f;
      for (int i = 0; i < 3; ++i) {
        const float l = std::min(lo[i], 0.f);
        const float h = std::max(hi[i], 0.f);
        near2 += l * l;
        far2 += h * h;
      }
      const float r = std::sqrt(std::max(near2, far2));
      int cm = 1 + static_cast<int>(r * 100.f);
      if (cm < 1)
        cm = 1;
      if (cm > 10000)
        cm = 10000;
      return Value::make_int(cm);
    }
    return Value::make_int(0);
  };
  jvm.natives().register_method("java.util.resource.GameRef", "getInfo",
                                "(II)I", info);
  jvm.natives().register_method("java.util.resource.GameRef", "getInfo",
                                "(ILjava.lang.String;)I", info);
  bind("getSlots", "()I", [](Object *self, const std::vector<Value> &) {
    auto *p = record(self);
    return Value::make_int(p ? static_cast<int>(p->config->slots.size()) : 0);
  });
  bind("getSlotID", "(I)I", [](Object *self, const std::vector<Value> &a) {
    auto *p = record(self);
    int i = number(a, 0);
    return Value::make_int(!p        ? 0
                           : i == -1 ? p->state.own_slot
                           : i >= 0 && static_cast<size_t>(i) <
                                           p->config->slots.size()
                               ? p->config->slots[i].id
                               : 0);
  });
  bind("partOnSlot", "(I)Ljava.game.parts.Part;",
       [](Object *self, const std::vector<Value> &a) {
         auto *p = record(self);
         if (!p)
           return Value::make_obj(nullptr);
         int slot = number(a, 0);
         if (slot == -1)
           return Value::make_obj(canonical(self));
         if (slot == p->state.own_slot && p->state.parent)
           return Value::make_obj(p->state.parent);
         auto found = p->children.find(slot);
         return Value::make_obj(found == p->children.end() ? nullptr
                                                           : found->second);
       });
  bind("slotIDOnSlot", "(I)I", [](Object *self, const std::vector<Value> &a) {
    auto *p = record(self);
    if (!p)
      return Value::make_int(0);
    int slot = number(a, 0);
    if (slot == p->state.own_slot && p->state.parent)
      return Value::make_int(p->state.parent_slot);
    auto found = p->children.find(slot);
    auto *child = found == p->children.end() ? nullptr : record(found->second);
    return Value::make_int(child ? child->state.own_slot : 0);
  });
  bind("getCarRef", "()Ljava.game.parts.Part;",
       [](Object *s, const std::vector<Value> &) {
         return Value::make_obj(car(s));
       });
  bind("getCar", "()I", [](Object *s, const std::vector<Value> &) {
    return Value::make_int(gameref_make_live(car(s)));
  });
  auto mass_of = [](Object *s, const std::vector<Value> &) {
    auto *p = record(s);
    return Value::make_float(p && p->config ? p->config->mass : 0.f);
  };
  bind("getMass", "()F", mass_of);
  // Chassis.getMass is its own native (empty TREE). The exe (0x0043CAA0)
  // returns the assembled vehicle body's mass, not the chassis part's: it is
  // what CarInfo (kg/HP), the Garage and the catalog delivery price
  // (chassis.getMass()*5.8) read. Same sum the physics body is built from.
  jvm.natives().register_method(
      "java.game.parts.bodypart.Chassis", "getMass", "()F",
      [](Object *s, const std::vector<Value> &) {
        if (!record(s))
          return Value::make_float(0.f);
        float mass = 0, com[3];
        assembly_mass_center(s, mass, com);
        return Value::make_float(mass);
      });
  for (const auto &property :
       std::vector<std::pair<std::string, float InstalledPart::*>>{
           {"Wear", &InstalledPart::wear}, {"Tear", &InstalledPart::tear}}) {
    jvm.natives().register_method(
        owner, "get" + property.first, "()F",
        [field = property.second](Object *s, const std::vector<Value> &) {
          auto *p = record(s);
          return Value::make_float(p ? p->state.*field : 1);
        });
    jvm.natives().register_method(
        owner, "set" + property.first, "(F)F",
        [field = property.second](Object *s, const std::vector<Value> &args) {
          const float value = scalar(args, 0);
          if (auto *p = record(s); p && std::isfinite(value)) {
            p->state.*field = value;
            if (field == &InstalledPart::tear && value >= 1)
              restore_deformation(canonical(s), *p);
          }
          return Value::make_float(value);
        });
    jvm.natives().register_method(
        owner, "set" + property.first, "(F)V",
        [field = property.second](Object *s, const std::vector<Value> &a) {
          if (auto *p = record(s)) {
            p->state.*field = std::clamp(scalar(a, 0), 0.f, 1.f);
            if (field == &InstalledPart::tear && p->state.tear >= 1)
              restore_deformation(canonical(s), *p);
          }
          return Value::make_void();
        });
  }
  bind("setMaxWear", "(F)V", [](Object *self, const std::vector<Value> &args) {
    float value = scalar(args, 0);
    if (auto *p = record(self); p && std::isfinite(value) && value >= 0)
      p->max_wear = value;
    return Value::make_void();
  });
  bind("getWheelID", "()I", [](Object *self, const std::vector<Value> &) {
    auto *p = record(self);
    while (p && p->state.parent) {
      auto *parent = record(p->state.parent);
      if (!parent)
        break;
      if (parent->config->native_kind == "car") {
        int slot = p->state.parent_slot;
        return Value::make_int(slot > 100 && slot <= 400 ? (slot - 101) % 10
                                                         : -1);
      }
      p = parent;
    }
    return Value::make_int(-1);
  });
  auto dyno_fields = [](Object *self) {
    std::unordered_map<std::string, float> fields;
    if (!self)
      return fields;
    for (const auto &entry : self->fields) {
      if (entry.second.tag == ValueTag::Float)
        fields[entry.first] = entry.second.v.f;
      else if (entry.second.tag == ValueTag::Int)
        fields[entry.first] = static_cast<float>(entry.second.v.i);
    }
    return fields;
  };
  auto write_dyno = [](Object *self, const char *name, float value) {
    if (self)
      self->fields[name] = Value::make_float(value);
  };
  jvm.natives().register_method("java.game.parts.DynoData", "newNative", "()V",
                                [](Object *self, const std::vector<Value> &) {
                                  if (self)
                                    self->fields["_host_native_allocated"] =
                                        Value::make_int(1);
                                  return Value::make_void();
                                });
  jvm.natives().register_method(
      "java.game.parts.DynoData", "deleteNative", "()V",
      [](Object *self, const std::vector<Value> &) {
        dyno_forget(self);
        if (self)
          self->fields.erase("_host_native_allocated");
        return Value::make_void();
      });
  jvm.natives().register_method(
      "java.game.parts.DynoData", "calcDyno", "(F)F",
      [dyno_fields, write_dyno](Object *self, const std::vector<Value> &args) {
        const auto fields = dyno_fields(self);
        DynoStats stats;
        if (!dyno_calculate(self, fields, scalar(args, 0), &stats))
          return Value::make_float(0);
        write_dyno(self, "Displacement", stats.displacement);
        write_dyno(self, "Compression", stats.compression);
        write_dyno(self, "maxTorque", stats.max_torque);
        write_dyno(self, "RPM_maxTorque", stats.torque_rpm);
        write_dyno(self, "maxHP", stats.max_hp);
        write_dyno(self, "RPM_maxHP", stats.hp_rpm);
        // #540: SLRR_DYNO_LOG=1 prints each dyno run (power checks).
        if (std::getenv("SLRR_DYNO_LOG")) {
          auto field = [&](const char *name) {
            const auto it = fields.find(name);
            return it == fields.end() ? 0.f : it->second;
          };
          std::fprintf(stderr,
                       "[dyno] %.1f hp @%.0f, %.1f Nm @%.0f; boost %.2f bar (waste %.2f), "
                       "compressor %.2f, intercooled %.2f, charger %.0f, knock %.1f, CR %.2f\n",
                       stats.max_hp, stats.hp_rpm, stats.max_torque, stats.torque_rpm,
                       field("P_turbo_max"), field("P_turbo_waste"), field("charger_efficiency"),
                       field("charger_intercooled"), field("charger_type"),
                       field("knockCompression"), stats.compression);
        }
        const auto rpm = fields.find("maxRPM");
        if (rpm == fields.end() || !(rpm->second > 0.f))
          write_dyno(self, "maxRPM", stats.maximum_rpm);
        return Value::make_float(0);
      });
  jvm.natives().register_method(
      "java.game.parts.DynoData", "getTorque", "(FF)F",
      [](Object *self, const std::vector<Value> &args) {
        return Value::make_float(
            dyno_sample(self, scalar(args, 0), scalar(args, 1), false));
      });
  jvm.natives().register_method(
      "java.game.parts.DynoData", "getHP", "(FF)F",
      [](Object *self, const std::vector<Value> &args) {
        return Value::make_float(
            dyno_sample(self, scalar(args, 0), scalar(args, 1), true));
      });
  jvm.natives().register_method(
      "java.game.parts.bodypart.Chassis", "getTorque", "(FF)F",
      [](Object *self, const std::vector<Value> &args) {
        Object *dyno = nullptr;
        auto take = [&](Object *part) {
          if (!part || dyno)
            return;
          for (const char *name : {"dynodata", "dyno"}) {
            auto it = part->fields.find(name);
            if (it != part->fields.end() && it->second.tag == ValueTag::Obj &&
                it->second.v.o) {
              dyno = it->second.v.o;
              return;
            }
          }
        };
        std::vector<Object *> pending{self};
        for (size_t i = 0; i < pending.size() && i < 64 && !dyno; ++i) {
          Object *part = pending[i];
          if (i)
            take(part);
          if (auto *rec = record(part))
            for (const auto &child : rec->children)
              pending.push_back(child.second);
        }
        if (!dyno)
          take(self);
        return Value::make_float(
            dyno ? dyno_sample(dyno, scalar(args, 0), scalar(args, 1), false)
                 : 0.f);
      });
  for (bool maximum : {false, true})
    jvm.natives().register_method(
        "java.game.parts.bodypart.Chassis", maximum ? "getMax" : "getMin",
        "()Ljava.lang.Vector3;",
        [&jvm, maximum](Object *self, const std::vector<Value> &) {
          auto *vector = jvm.new_object("java.lang.Vector3");
          float bounds[3]{};
          if (auto *p = record(self)) {
            auto model = index->model_for_resource(
                RpkIndex::pack_from_full(p->config->render),
                p->config->render & 0xffff);
            std::replace(model.source.begin(), model.source.end(), '\\', '/');
            auto mesh = load_scx_geometry(
                (std::filesystem::path(index->game_root()) / model.source)
                    .string());
            if (mesh.info.ok)
              for (int i = 0; i < 3; i++)
                bounds[i] =
                    (maximum ? mesh.info.bbox_max[i] : mesh.info.bbox_min[i]) *
                    .01f;
          }
          for (int i = 0; i < 3; i++)
            vector->fields[i == 0   ? "x"
                           : i == 1 ? "y"
                                    : "z"] = Value::make_float(bounds[i]);
          return Value::make_obj(vector);
        });
  bind("getTexture", "()I", [](Object *s, const std::vector<Value> &) {
    auto *p = record(s);
    return Value::make_int(p ? p->state.texture : 0);
  });
  bind("setTexture", "(I)I", [](Object *s, const std::vector<Value> &a) {
    auto *p = record(s);
    int old = p ? p->state.texture : 0;
    if (!p || !p->config->texture)
      return Value::make_int(old);
    const auto id = static_cast<uint32_t>(number(a, 0));
    // 0, and anything that is not a texture record, leaves the part as it
    // is. A loaded car writes 0 for an unpainted piece and a factory color
    // for the rest; clearing the render there made the panels vanish.
    // A Painter texture (and one a save or skin file brought back) is a
    // texture too, though no pack holds it.
    const RpkEntry *entry = id && index ? index->resolve(id) : nullptr;
    if (!paint_texture_exists(id) && (!entry || entry->typeof_ != 7))
      return Value::make_int(old);
    assign_texture(canonical(s), *p, id);
    return Value::make_int(old);
  });
  bind(
      "addPart",
      "(ILjava.lang.String;Ljava.game.parts.Descriptor;)Ljava.game.parts.Part;",
      [&jvm](Object *s, const std::vector<Value> &a) {
        auto *name = object(a, 1);
        return Value::make_obj(add_part(jvm, canonical(s), number(a, 0),
                                        object(a, 2),
                                        name ? name->str : "part"));
      });
  bind("disableSlot", "(II)V", [](Object *s, const std::vector<Value> &a) {
    auto *p = record(s);
    if (!p)
      return Value::make_void();
    const int slot = number(a, 0);
    const int status = number(a, 1);
    // 0 clears. 1 blocks the slot. 2 blocks it and hides the mate.
    if (status <= 0)
      p->slot_status.erase(slot);
    else
      p->slot_status[slot] = status >= 2 ? 2 : 1;
    return Value::make_void();
  });
  bind("isSlotDisabled", "(I)I", [](Object *s, const std::vector<Value> &a) {
    auto *p = record(s);
    if (!p)
      return Value::make_int(0);
    auto it = p->slot_status.find(number(a, 0));
    return Value::make_int(it == p->slot_status.end() ? 0 : it->second);
  });
  bind("getSlotIndex", "(I)I", [](Object *s, const std::vector<Value> &a) {
    auto *p = record(s);
    if (!p)
      return Value::make_int(0);
    const int id = number(a, 0);
    for (size_t i = 0; i < p->config->slots.size(); ++i)
      if (p->config->slots[i].id == id)
        return Value::make_int(static_cast<int>(i));
    return Value::make_int(0);
  });
  bind("getSlotDamage", "(I)Ljava.lang.String;",
       [&jvm](Object *s, const std::vector<Value> &a) {
         auto *p = record(s);
         const int i = number(a, 0);
         if (!p || i < 0 || static_cast<size_t>(i) >= p->config->slots.size())
           return Value::make_obj(nullptr);
         const auto damage = p->slot_damage.find(i);
         // Part.save emits a record only for a non-null damage string or an
         // attachment. Undamaged slots must not masquerade as empty strings.
         return Value::make_obj(damage == p->slot_damage.end()
             ? nullptr : jvm.new_string(damage->second));
       });
  bind("setSlotDamage", "(ILjava.lang.String;)V",
       [](Object *s, const std::vector<Value> &a) {
         auto *p = record(s);
         const int i = number(a, 0);
         if (!p || i < 0 || static_cast<size_t>(i) >= p->config->slots.size())
           return Value::make_void();
         auto *data = object(a, 1);
         const std::string text = data ? data->str : "";
         const int slot = p->config->slots[static_cast<size_t>(i)].id;
         if (text.size() <= 1) {
           p->slot_damage.erase(i);
           return Value::make_void();
         }
         float v[6]{};
         std::sscanf(text.c_str(), "%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2],
                     &v[3], &v[4], &v[5]);
         char buf[96];
         std::snprintf(buf, sizeof(buf), "%.3f,%.3f,%.3f,%.3f,%.3f,%.3f", v[0],
                       v[1], v[2], v[3], v[4], v[5]);
         p->slot_damage[i] = buf;
         auto &ov = p->slot_pose[slot];
         ov.pos = ov.ypr = true;
         std::copy(v, v + 3, ov.p);
         std::copy(v + 3, v + 6, ov.y);
         if (p->state.parent && slot == p->state.own_slot)
           place_child(p->state.parent, p->state.parent_slot);
         else
           place_child(canonical(s), slot);
          invalidate_body_support(canonical(s));
         return Value::make_void();
       });
  bind("setSlotPos", "(ILjava.lang.Vector3;Ljava.lang.Ypr;)V",
       [](Object *s, const std::vector<Value> &a) {
         auto *p = record(s);
         if (!p)
           return Value::make_void();
         const int slot = number(a, 0);
         auto *pos = object(a, 1);
         auto *ori = object(a, 2);
         // Both null restores the cfg pose (hoods and doors do this).
         if (!pos && !ori) {
           p->slot_pose.erase(slot);
           p->slot_script_pose.erase(slot);
         } else {
           auto &ov = p->slot_pose[slot];
           auto &scripted = p->slot_script_pose[slot];
           if (pos) {
             ov.p[0] = comp(pos, "x");
             ov.p[1] = comp(pos, "y");
             ov.p[2] = comp(pos, "z");
             std::copy(ov.p, ov.p + 3, scripted.p);
             ov.pos = scripted.pos = true;
           }
           if (ori) {
             ov.y[0] = comp(ori, "y");
             ov.y[1] = comp(ori, "p");
             ov.y[2] = comp(ori, "r");
             std::copy(ov.y, ov.y + 3, scripted.y);
             ov.ypr = scripted.ypr = true;
           }
         }
         if (p->state.parent && slot == p->state.own_slot)
           place_child(p->state.parent, p->state.parent_slot);
         else
           place_child(canonical(s), slot);
          invalidate_body_support(canonical(s));
         return Value::make_void();
       });
  bind("getMesh", "()I", [](Object *s, const std::vector<Value> &) {
    auto *p = record(s);
    if (!p)
      return Value::make_int(0);
    return Value::make_int(p->mesh_set ? static_cast<int>(p->mesh_id)
                                       : static_cast<int>(p->config->mesh));
  });
  bind("setMesh", "(I)I", [](Object *s, const std::vector<Value> &a) {
    auto *p = record(s);
    if (!p)
      return Value::make_int(1);
    const auto id = static_cast<uint32_t>(number(a, 0));
    // The cfg mesh is already the render's mesh. Pointing the render at
    // the bare scx drops its textures and its flags, so a loaded hood or
    // door is no longer drawn. 0 and a non-mesh id are ignored.
    const RpkEntry *entry = id && index ? index->resolve(id) : nullptr;
    if (!entry || entry->typeof_ != 5 || id == p->config->mesh)
      return Value::make_int(1);
    p->mesh_set = true;
    p->mesh_id = id;
    retarget(*p, p->mesh_id);
    return Value::make_int(1);
  });
  bind("getRenderType", "()I", [](Object *s, const std::vector<Value> &) {
    auto *p = record(s);
    if (!p)
      return Value::make_int(0);
    return Value::make_int(p->render_set ? static_cast<int>(p->render_id)
                                         : static_cast<int>(p->config->render));
  });
  bind("setRenderType", "(I)I", [](Object *s, const std::vector<Value> &a) {
    if (auto *p = record(s)) {
      p->render_set = true;
      p->render_id = static_cast<uint32_t>(number(a, 0));
      retarget(*p, p->render_id);
    }
    return Value::make_int(1);
  });
  // Part.getFlap() is flap(0), toggleFlap() is flap(1). 1 means open: opened
  // by a script or swung open by a hit (advance_flaps).
  bind("flap", "(I)I", [](Object *s, const std::vector<Value> &a) {
    auto *p = record(s);
    if (!p)
      return Value::make_int(-1);
    flap_geometry_for(canonical(s), *p);
    if (number(a, 0) == 1)
      physics::flap_toggle(p->flap);
    return Value::make_int(p->flap.open ? 1 : 0);
  });
  bind("getLogo", "()I", [](Object *s, const std::vector<Value> &) {
    return Value::make_int(field_int(canonical(s), "manufacturer"));
  });
  bind("setSfxLoopParams", "(FF)I", [](Object *s, const std::vector<Value> &a) {
    auto *p = record(s);
    if (!p)
      return Value::make_int(0);
    p->sfx_a = scalar(a, 0, 0);
    p->sfx_b = scalar(a, 1, 0);
    return Value::make_int(1);
  });
  bind("install_OK",
       "(Ljava.util.resource.GameRef;ILjava.util.resource.GameRef;ILjava.lang."
       "Vector3;)[I",
       [&jvm](Object *s, const std::vector<Value> &a) {
         // slot (arg 1) is the parent's slot, slot2 (arg 3) is this part's.
         // A drop point picks the closest free mount; a null point keeps
         // the first match, which is the stock-install walk.
         float hint[3]{};
         const float *use = nullptr;
         if (auto *pos = object(a, 4)) {
           hint[0] = comp(pos, "x");
           hint[1] = comp(pos, "y");
           hint[2] = comp(pos, "z");
           use = hint;
         }
         auto found = select(canonical(s), as_part(object(a, 0)), number(a, 3),
                             number(a, 1), true, use);
         if (!found.parent) {
           auto* child = record(s);
           Object* root = as_part(object(a, 0));
           std::fprintf(stderr, "[part] install_OK refused class=%s cfg=%s root=%s\n",
                        s ? s->class_name.c_str() : "null",
                        child ? child->config->source.c_str() : "missing",
                        root ? root->class_name.c_str() : "null");
           int candidates = 0;
           if (child)
             for (const auto& installed : part_installed_tree(root)) {
               auto* parent = record(installed.object);
               if (!parent) continue;
               for (const auto& mount : parent->config->slots)
                 for (const auto& mate : child->config->slots)
                   if (matches(*parent, mount, *child, mate) && candidates++ < 12) {
                     auto blocked = parent->slot_status.find(mount.id);
                     std::fprintf(stderr, "[part] candidate cfg=%s slot=%d mate=%d occupied=%d disabled=%d\n",
                                  parent->config->source.c_str(), mount.id, mate.id,
                                  parent->children.count(mount.id) != 0,
                                  blocked == parent->slot_status.end() ? 0 : blocked->second);
                   }
             }
           std::fprintf(stderr, "[part] compatible candidates=%d\n", candidates);
           return Value::make_obj(nullptr);
         }
         if (auto *out = object(a, 2))
           gameref_bind_alias(out, found.parent);
         auto *pair = jvm.new_object("[I");
         pair->is_array = true;
         pair->slots = {Value::make_int(found.mount->id),
                        Value::make_int(found.mate->id)};
         pair->fields["length"] = Value::make_int(2);
         return Value::make_obj(pair);
       });
  auto chassis = [&](const char *name, const char *signature, NativeFn fn) {
    jvm.natives().register_method("java.game.parts.bodypart.Chassis", name,
                                  signature, std::move(fn));
  };
  chassis("setTorque", "(F)V", [](Object *s, const std::vector<Value> &a) {
    auto *p = record(s);
    if (!p)
      return Value::make_void();
    const float t = scalar(a, 0, 0);
    const float wear = p->state.wear;
    const float k = wear >= 1.f ? 0.1f : (1.f - wear * wear * 0.6f);
    p->torque = t;
    p->torque_scale = k * t;
    return Value::make_void();
  });
  chassis("setAckermann", "(F)V", [](Object *s, const std::vector<Value> &a) {
    if (auto *p = record(s))
      p->ackermann = scalar(a, 0, 0);
    return Value::make_void();
  });
  // The exe (0x0043CB80) returns the assembled car's centre of mass
  // (car+0x1EAC). Same sum as getMass, in the chassis frame (#748).
  chassis("getCM", "()Ljava.lang.Vector3;",
          [](Object *s, const std::vector<Value> &) {
            float mass = 0, c[3]{};
            if (record(s))
              assembly_mass_center(s, mass, c);
            return Value::make_obj(vec3(c[0], c[1], c[2]));
          });
  chassis("getWheelPos", "(I)Ljava.lang.Vector3;",
          [](Object *s, const std::vector<Value> &a) {
            float p3[3]{};
            if (auto *p = record(s)) {
              const int i = number(a, 0);
              if (i >= 0 && i < wheel_count(s)) {
                seed_wheel(*p, i);
                std::copy(p->wheels[static_cast<size_t>(i)].pos,
                          p->wheels[static_cast<size_t>(i)].pos + 3, p3);
                if (static_cast<size_t>(i) < p->config->wheels.size()) {
                  p3[0] = p->config->wheels[i].position[0];
                  p3[2] = p->config->wheels[i].position[2];
                }
              }
            }
            return Value::make_obj(vec3(p3[0], p3[1], p3[2]));
          });
  chassis("forceUpdate", "()V", [](Object *s, const std::vector<Value> &) {
    Object *chassis_obj = canonical(s);
    refresh_chassis(chassis_obj);
    if (auto *p = record(chassis_obj)) {
      for (int i = 0; i < wheel_count(chassis_obj); ++i)
        seed_wheel(*p, i);
      // A parked car (the garage, #551): its physics does not step, so its
      // wheels keep the pose of its last parking. Park it again where it is,
      // so a tuned geometry, ride height or spring shows at once.
      if (p->physics_suspended && !p->physics_released) park_chassis(chassis_obj, false);
    }
    return Value::make_void();
  });
  chassis("getWheels", "()I", [](Object *s, const std::vector<Value> &) {
    return Value::make_int(wheel_count(s));
  });
  chassis("getWheel", "(I)Ljava.game.parts.WheelRef;",
          [&jvm](Object *s, const std::vector<Value> &a) {
            auto *p = record(s);
            const int id = number(a, 0);
            if (!p || id < 0 || id >= wheel_count(s))
              return Value::make_obj(nullptr);
            seed_wheel(*p, id);
            auto *wr = jvm.new_object("java.game.parts.WheelRef");
            if (!wr)
              return Value::make_obj(nullptr);
            wr->fields["chassis"] = Value::make_obj(canonical(s));
            wr->fields["wheel_id"] = Value::make_int(id);
            return Value::make_obj(wr);
          });
  chassis("getWheelDamage", "(I)Ljava.lang.String;",
          [&jvm](Object *s, const std::vector<Value> &a) {
            std::string text;
            if (auto *p = record(s)) {
              const int i = number(a, 0);
              if (i >= 0 && i < 8)
                text = p->wheel_damage[static_cast<size_t>(i)];
            }
            return Value::make_obj(jvm.new_string(text));
          });
  chassis("setWheelDamage", "(ILjava.lang.String;)V",
          [](Object *s, const std::vector<Value> &a) {
            auto *p = record(s);
            const int i = number(a, 0);
            if (p && i >= 0 && i < 8) {
              auto *data = object(a, 1);
              p->wheel_damage[static_cast<size_t>(i)] = data ? data->str : "";
            }
            return Value::make_void();
          });
  chassis("setCooling", "(FFF)V", [](Object *s, const std::vector<Value> &a) {
    if (auto *p = record(s)) {
      p->cooling[0] = scalar(a, 0, 10);
      p->cooling[1] = scalar(a, 1, 50);
      p->cooling[2] = scalar(a, 2, 0.01f);
    }
    return Value::make_void();
  });
  chassis("setSfxExhaustMinVol", "(F)V",
          [](Object *s, const std::vector<Value> &a) {
            if (auto *p = record(s))
              p->exhaust_min = scalar(a, 0, 0);
            return Value::make_void();
          });
  chassis("setSteerWheelRadius", "(F)V",
          [](Object *s, const std::vector<Value> &a) {
            if (auto *p = record(s))
              p->steer_radius = scalar(a, 0, 0);
            return Value::make_void();
          });
  chassis("setSteerWheel", "(FF)V", [](Object *s, const std::vector<Value> &a) {
    if (auto *p = record(s)) {
      p->steer_r = scalar(a, 0, 0);
      p->steer_z = scalar(a, 1, 0);
    }
    return Value::make_void();
  });
  chassis("setHornSFX", "(Ljava.util.resource.ResourceRef;FI)V",
          [](Object *s, const std::vector<Value> &a) {
            auto *p = record(s);
            if (!p)
              return Value::make_void();
            Record::Horn horn;
            horn.sfx = res_id(object(a, 0));
            horn.pitch = scalar(a, 1, 1);
            p->horns[number(a, 2)] = horn;
            return Value::make_void();
          });
  chassis("setNitroSFX", "(Ljava.util.resource.ResourceRef;F)V",
          [](Object *s, const std::vector<Value> &a) {
            if (auto *p = record(s)) {
              p->nitro_sfx = res_id(object(a, 0));
              p->nitro_pitch = scalar(a, 1, 1);
            }
            return Value::make_void();
          });
  chassis("getMileage", "()F", [](Object *s, const std::vector<Value> &) {
    auto *p = record(s);
    return Value::make_float(p ? p->mileage : 0);
  });
  chassis("setMileage", "(F)V", [](Object *s, const std::vector<Value> &a) {
    if (auto *p = record(s))
      p->mileage = scalar(a, 0, 0);
    return Value::make_void();
  });
  chassis("setBuck", "(IIFFFF)V", [](Object *s, const std::vector<Value> &a) {
    auto *p = record(s);
    if (!p)
      return Value::make_void();
    const int part = number(a, 0), id = number(a, 1);
    for (auto &e : p->bucks)
      if (e.part == part && e.id == id) {
        e.freq = scalar(a, 2, 0);
        e.prob = scalar(a, 3, 0);
        e.rpm = scalar(a, 4, 0);
        e.amp = scalar(a, 5, 0);
        return Value::make_void();
      }
    p->bucks.push_back({part, id, scalar(a, 2, 0), scalar(a, 3, 0),
                        scalar(a, 4, 0), scalar(a, 5, 0)});
    return Value::make_void();
  });
  chassis("getSfxTable", "(I)Ljava.game.parts.SfxTable;",
          [&jvm](Object *s, const std::vector<Value> &a) {
            auto *p = record(s);
            const int id = number(a, 0);
            if (!p || id < 0 || id > 4)
              return Value::make_obj(nullptr);
            if (!p->sfx[static_cast<size_t>(id)]) {
              auto *tab = jvm.new_object("java.game.parts.SfxTable");
              p->sfx[static_cast<size_t>(id)] = tab;
              if (tab)
                sfx_items[tab];
            }
            return Value::make_obj(p->sfx[static_cast<size_t>(id)]);
          });
  auto sfx = [&](const char *name, const char *signature, NativeFn fn) {
    jvm.natives().register_method("java.game.parts.SfxTable", name, signature,
                                  std::move(fn));
  };
  sfx("finalize", "()V", [](Object *s, const std::vector<Value> &) {
    const auto found = sfx_items.find(s);
    if (found != sfx_items.end()) {
      for (auto &item : found->second) host_sfx_stop(item.voice);
      sfx_items.erase(found);
    }
    sfx_effects.erase(s);
    return Value::make_void();
  });
  sfx("getItems", "()I", [](Object *s, const std::vector<Value> &) {
    auto it = sfx_items.find(s);
    return Value::make_int(
        it == sfx_items.end() ? 0 : static_cast<int>(it->second.size()));
  });
  sfx("clear", "()V", [](Object *s, const std::vector<Value> &) {
    auto it = sfx_items.find(s);
    if (it != sfx_items.end()) {
      for (auto &item : it->second) host_sfx_stop(item.voice);
      it->second.clear();
    }
    return Value::make_void();
  });
  // addItem and addItemLoad (#532) share the reading of the sound and its
  // rpm window.
  const auto add_item = [](Object *s, const std::vector<Value> &a, float load_min,
                           float load_max, int variant) {
    auto it = sfx_items.find(s);
    if (it == sfx_items.end() || it->second.size() >= 16 || !index) return;
    SfxItem item;
    auto path = index->payload_prop(res_id(object(a, 0)), "sourcefile");
    if (path.empty()) return;
    std::replace(path.begin(), path.end(), '\\', '/');
    item.path = (std::filesystem::path(index->game_root()) / path).string();
    item.pitch = scalar(a, 1, 1);
    item.pmin = scalar(a, 2, 0);
    item.pmax = scalar(a, 3, 0);
    item.vmin = scalar(a, 4, 0);
    item.vmax = scalar(a, 5, 0);
    item.load_min = std::clamp(load_min, 0.f, 1.f);
    item.load_max = std::clamp(load_max, item.load_min, 1.f);
    item.variant = std::clamp(variant, 0, 2);
    if (item.pitch > 0 && item.pmax > item.pmin) it->second.push_back(std::move(item));
  };
  sfx("addItem", "(Ljava.util.resource.ResourceRef;FFFFF)V",
      [add_item](Object *s, const std::vector<Value> &a) {
        add_item(s, a, 0.f, 1.f, 0);
        return Value::make_void();
      });
  sfx("addItemLoad", "(Ljava.util.resource.ResourceRef;FFFFFFFI)V",
      [add_item](Object *s, const std::vector<Value> &a) {
        add_item(s, a, scalar(a, 6, 0), scalar(a, 7, 1), number(a, 8));
        return Value::make_void();
      });
  sfx("setReverb", "(FF)V", [](Object *s, const std::vector<Value> &a) {
    auto &fx = sfx_effects[s];
    fx.reverb_mix = std::clamp(scalar(a, 0, 0), 0.f, 1.f);
    fx.reverb_size = std::clamp(scalar(a, 1, .5f), 0.f, 1.f);
    return Value::make_void();
  });
  sfx("setEcho", "(FFF)V", [](Object *s, const std::vector<Value> &a) {
    auto &fx = sfx_effects[s];
    fx.echo_delay = std::clamp(scalar(a, 0, 0), 0.f, .5f);
    fx.echo_feedback = std::clamp(scalar(a, 1, 0), 0.f, .9f);
    fx.echo_mix = std::clamp(scalar(a, 2, 0), 0.f, 1.f);
    return Value::make_void();
  });
  auto wheel = [&](const char *name, const char *signature, NativeFn fn) {
    const bool setter = std::string_view(name).starts_with("set");
    jvm.natives().register_method("java.game.parts.WheelRef", name, signature,
      [setter,fn=std::move(fn)](Object* self,const std::vector<Value>& args) {
        if (setter) for (const auto& arg:args) {
          if (arg.tag==ValueTag::Float && !std::isfinite(arg.v.f)) return Value::make_void();
          if (arg.tag==ValueTag::Obj && arg.v.o)
            for (const char* field:{"x","y","z","p","r"}) {
              const auto found=arg.v.o->fields.find(field);
              if(found!=arg.v.o->fields.end() && found->second.tag==ValueTag::Float &&
                 !std::isfinite(found->second.v.f)) return Value::make_void();
            }
        }
        return fn(self,args);
      });
  };
  wheel("finalize", "()V", [](Object *, const std::vector<Value> &) {
    return Value::make_void();
  });
  wheel("getPos", "()Ljava.lang.Vector3;",
        [](Object *s, const std::vector<Value> &) {
          auto *w = wheel_of(s);
          if (!w)
            return Value::make_obj(nullptr);
          float x = w->pos[0], z = w->pos[2];
          if (auto *p = record(s->fields["chassis"].tag == ValueTag::Obj
                                   ? s->fields["chassis"].v.o
                                   : nullptr)) {
            const int i = field_int(s, "wheel_id", -1);
            if (i >= 0 && static_cast<size_t>(i) < p->config->wheels.size()) {
              // Native getPos 0x441B60 takes X/Z from the template, not
              // from any of the three moving visual attachment bodies.
              x = p->config->wheels[i].position[0];
              z = p->config->wheels[i].position[2];
            }
          }
          return Value::make_obj(vec3(x, w->pos[1], z));
        });
  wheel("getYpr", "()Ljava.lang.Ypr;",
        [](Object *s, const std::vector<Value> &) {
          auto *w = wheel_of(s);
          if (!w)
            return Value::make_obj(nullptr);
          return Value::make_obj(ypr_obj(w->ypr[0], w->ypr[1], w->ypr[2]));
        });
  wheel("getDrive", "()F", [](Object *s, const std::vector<Value> &) {
    auto *w = wheel_of(s);
    return Value::make_float(w ? w->drive : 0);
  });
  wheel("getSteer", "()F", [](Object *s, const std::vector<Value> &) {
    auto *w = wheel_of(s);
    return Value::make_float(w ? w->steer : 0);
  });
  wheel("getRadius", "()F", [](Object *s, const std::vector<Value> &) {
    auto *w = wheel_of(s);
    return Value::make_float(w ? w->radius : 0);
  });
  wheel("getBrake", "()F", [](Object *s, const std::vector<Value> &) {
    auto *w = wheel_of(s);
    return Value::make_float(w ? w->brake : 0);
  });
  wheel("getHBrake", "()F", [](Object *s, const std::vector<Value> &) {
    auto *w = wheel_of(s);
    return Value::make_float(w ? w->hbrake : 0);
  });
  auto put = [](Object *s, auto &&write) {
    if (auto *w = wheel_of(s)) {
      write(*w);
      // wheel_of found the chassis field: the wheel's own car.
      tree_changed(s->fields.at("chassis").v.o);
    }
    return Value::make_void();
  };
  wheel("setPos", "(Ljava.lang.Vector3;)V",
        [put](Object *s, const std::vector<Value> &a) {
          return put(s, [&](WheelPhys &w) {
            auto *v = object(a, 0);
            if (!v)
              return;
            w.pos[0] = comp(v, "x");
            w.pos[1] = comp(v, "y");
            w.pos[2] = comp(v, "z");
            w.has_pos = true;
            w.authored_position = true;
            std::copy(w.pos, w.pos + 3, w.input_position);
          });
        });
  wheel("setYpr", "(Ljava.lang.Ypr;)V",
        [put](Object *s, const std::vector<Value> &a) {
          return put(s, [&](WheelPhys &w) {
            auto *v = object(a, 0);
            if (!v)
              return;
            w.ypr[0] = comp(v, "y");
            w.ypr[1] = comp(v, "p");
            w.ypr[2] = comp(v, "r");
            w.has_ypr = true;
          });
        });
  wheel("setDrive", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.drive = scalar(a, 0, 0); });
  });
  wheel("setSteer", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      w.steer = scalar(a, 0, 0);
      w.steer_set = true;
    });
  });
  wheel("setRadius", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.radius = scalar(a, 0, 0); });
  });
  wheel("setWidth", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.width = scalar(a, 0, 0) * 0.5f; });
  });
  wheel("setCPatch", "(FFF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      if (!w.contact)
        return;
      w.cpatch_hw = std::fabs(scalar(a, 0, 0));
      w.cpatch_ang = std::sin(std::fabs(scalar(a, 1, 0)));
      w.cpatch_off = scalar(a, 2, 0);
    });
  });
  wheel("setFriction", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(
        s, [&](WheelPhys &w) { w.friction = w.pacejka[2] = scalar(a, 0, 0); });
  });
  wheel("setFrictn_x", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(
        s, [&](WheelPhys &w) { w.frictn_x = w.pacejka[12] = scalar(a, 0, 0); });
  });
  wheel("setSliction", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(
        s, [&](WheelPhys &w) { w.sliction = w.pacejka[0] = scalar(a, 0, 0); });
  });
  wheel("setStiffness", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(
        s, [&](WheelPhys &w) { w.stiffness = w.pacejka[4] = scalar(a, 0, 0); });
  });
  wheel("setRollRes", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.roll_res = scalar(a, 0, 0); });
  });
  // OpenSLRR native declared by the patched WheelRef: the lateral relaxation
  // length Tyre.SetInflation derives from the pressure.
  wheel("setRelaxation", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.relaxation = scalar(a, 0, .3f); });
  });
  wheel("setBearing", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.bearing = scalar(a, 0, 0); });
  });
  wheel("setMaxLoad", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(
        s, [&](WheelPhys &w) { w.max_load = w.pacejka[11] = scalar(a, 0, 0); });
  });
  wheel("setLoadSmooth", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      w.load_smooth = w.pacejka[14] = scalar(a, 0, 0);
    });
  });
  wheel("setPacejka", "(IF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const int i = number(a, 0);
      if (i < 0 || i >= 17)
        return;
      const float val = scalar(a, 1, 0);
      w.pacejka[i] = val;
      name_pacejka(w, i, val);
    });
  });
  wheel("setForce", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.force = scalar(a, 0, 0); });
  });
  wheel("setDamping", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      w.damp_bound = scalar(a, 0, 0);
      w.damp_rebound = w.damp_bound * 0.7f;
    });
  });
  wheel("setDamping", "(FF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      w.damp_bound = scalar(a, 0, 0);
      w.damp_rebound = scalar(a, 1, 0);
    });
  });
  // OpenSLRR native declared by the patched WheelRef (#502): the damper's
  // knee shaft speed in m/s (0.01 to 1) and its slope past the knee as a
  // fraction of setDamping's coefficient (0.05 to 2; below 1 digressive),
  // bump then rebound.
  wheel("setDampingCurve", "(FFFF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float knee_bound = scalar(a, 0, 0), high_bound = scalar(a, 1, 0);
      const float knee_rebound = scalar(a, 2, 0), high_rebound = scalar(a, 3, 0);
      if (!std::isfinite(knee_bound) || !std::isfinite(high_bound) ||
          !std::isfinite(knee_rebound) || !std::isfinite(high_rebound))
        return;
      w.has_damping_curve = true;
      w.damp_knee_bound = std::clamp(knee_bound, .01f, 1.f);
      w.damp_high_bound = std::clamp(high_bound, .05f, 2.f);
      w.damp_knee_rebound = std::clamp(knee_rebound, .01f, 1.f);
      w.damp_high_rebound = std::clamp(high_rebound, .05f, 2.f);
    });
  });
  // The same in absolute values (#502): slow and fast slopes in N/(m/s) and
  // the knee in m/s, bump then rebound. It sets setDamping's coefficients
  // to the slow slopes, so call it after setDamping (or alone).
  wheel("setDampingCurve", "(FFFFFF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      float v[6];
      for (int i = 0; i < 6; ++i) {
        v[i] = scalar(a, i, 0);
        if (!std::isfinite(v[i])) return;
      }
      const float slow_bound = std::clamp(v[0], 1.f, 1e6f), slow_rebound = std::clamp(v[3], 1.f, 1e6f);
      w.damp_bound = slow_bound;
      w.damp_rebound = slow_rebound;
      w.has_damping_curve = true;
      w.damp_high_bound = std::clamp(std::max(0.f, v[1]) / slow_bound, .05f, 2.f);
      w.damp_knee_bound = std::clamp(v[2], .01f, 1.f);
      w.damp_high_rebound = std::clamp(std::max(0.f, v[4]) / slow_rebound, .05f, 2.f);
      w.damp_knee_rebound = std::clamp(v[5], .01f, 1.f);
    });
  });
  // OpenSLRR native declared by the patched WheelRef (#502): a progressive
  // bump stop over the last `length` metres of compression (0 to 0.1, 0
  // none), `rate` N/mm as it touches (0 to 1000), three times that at full
  // squash.
  // OpenSLRR native declared by the patched WheelRef (#512): the corner's
  // motion ratio, wheel travel per unit of spring travel inverted (0.3 to
  // 1.2): the wheel feels setForce and setDamping times its square.
  wheel("setMotionRatio", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float ratio = scalar(a, 0, 0);
      if (std::isfinite(ratio) && ratio > 0) w.motion_ratio = std::clamp(ratio, .3f, 1.2f);
    });
  });
  // OpenSLRR native declared by the patched WheelRef (#778): the corner's
  // body frequency in Hz (0.5 to 6); the host picks the motion ratio from
  // its parked load. setMotionRatio, when also called, wins.
  wheel("setRideFrequency", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float hz = scalar(a, 0, 0);
      if (std::isfinite(hz) && hz > 0) w.ride_frequency = std::clamp(hz, .5f, 6.f);
    });
  });
  wheel("setBumpStop", "(FF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float length = scalar(a, 0, 0), rate = scalar(a, 1, 0);
      if (!std::isfinite(length) || !std::isfinite(rate)) return;
      w.bump_stop_length = std::clamp(length, 0.f, .1f);
      w.bump_stop_rate = std::clamp(rate, 0.f, 1000.f);
    });
  });
  // OpenSLRR natives declared by the patched WheelRef (#506): the
  // differential of this wheel's axle, or with setCenterDifferential the
  // centre between the axles. Type 0 open, 1 clutch pack (preload Nm, power
  // and coast locking 0 to 1), 2 viscous (preload Nm, coupling Nm per rad/s
  // in `power`), 3 Torsen (preload Nm, power and coast bias ratios), 4
  // locked. setDifferentialRamps sets a clutch pack from its ramp angles in
  // degrees (90: no locking on that side, a 1-way unit).
  const auto set_differential = [](WheelPhys::Diff &d, const std::vector<Value> &a) {
    const int type = number(a, 0);
    const float preload = scalar(a, 1, 0), power = scalar(a, 2, 0), coast = scalar(a, 3, 0);
    if (type < 0 || type > 4 || !std::isfinite(preload) || !std::isfinite(power) ||
        !std::isfinite(coast))
      return;
    d.type = type;
    d.preload = std::clamp(preload, 0.f, 2000.f);
    d.power = d.coast = 0;
    d.viscous = 0;
    if (type == 1) {
      d.power = std::clamp(power, 0.f, 1.f);
      d.coast = std::clamp(coast, 0.f, 1.f);
    } else if (type == 2) {
      d.viscous = std::clamp(power, 0.f, 1000.f);
    } else if (type == 3) {
      d.power = std::clamp(power, 1.f, 10.f);
      d.coast = std::clamp(coast, 1.f, 10.f);
    }
  };
  wheel("setDifferential", "(IFFF)V", [put, set_differential](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { set_differential(w.diff, a); });
  });
  wheel("setCenterDifferential", "(IFFF)V",
        [put, set_differential](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { set_differential(w.center_diff, a); });
  });
  wheel("setDifferentialRamps", "(FFF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float preload = scalar(a, 0, 0), power = scalar(a, 1, 0), coast = scalar(a, 2, 0);
      if (!std::isfinite(preload) || !std::isfinite(power) || !std::isfinite(coast)) return;
      w.diff.type = 1;
      w.diff.preload = std::clamp(preload, 0.f, 2000.f);
      w.diff.power = static_cast<float>(physics::clutch_pack_lock(power));
      w.diff.coast = static_cast<float>(physics::clutch_pack_lock(coast));
      w.diff.viscous = 0;
    });
  });
  wheel("setRestLen", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.rest = scalar(a, 0, 0); });
  });
  wheel("setMinLen", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.min_len = scalar(a, 0, 0); });
  });
  wheel("setMaxLen", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.max_len = scalar(a, 0, 0); });
  });
  wheel("setInstantCenter", "(FFFFFF)V",
        [put](Object *s, const std::vector<Value> &a) {
          return put(s, [&](WheelPhys &w) {
            for (int i = 0; i < 6; ++i) {
              w.ic_offset[i] = scalar(a, static_cast<size_t>(i), 0);
              w.ic[i] = w.ic_offset[i] + w.pos[i % 3];
            }
          });
        });
  wheel("setBrake", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.brake = scalar(a, 0, 0); });
  });
  wheel("setHBrake", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.hbrake = scalar(a, 0, 0); });
  });
  // OpenSLRR native declared by the patched WheelRef (#446): the pad
  // compound (0 street, 1 fast road, 2 race), rotor type (0 solid,
  // 1 grooved, 2 vented, 3 carbon) and rotor diameter in metres.
  wheel("setBrakeSpec", "(FFF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      w.brake_pad = scalar(a, 0, 0);
      w.brake_rotor = scalar(a, 1, 0);
      w.brake_diameter = std::max(0.f, scalar(a, 2, 0));
    });
  });
  // OpenSLRR native declared by the patched WheelRef (#446): the tyre's
  // compound (Tyre.tcSTREET 0, tcSPORT 1, tcSUPERSPORT 2, tcDRAGRADIAL 3).
  wheel("setTyreSpec", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.tyre_compound = std::max(0.f, scalar(a, 0, 0)); });
  });
  // OpenSLRR native declared by the patched WheelRef (#469): anti-dive /
  // anti-lift braking and anti-lift / anti-squat driving, 0 to 1.5.
  wheel("setAnti", "(FF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      w.anti_brake = std::clamp(scalar(a, 0, 0), 0.f, 1.5f);
      w.anti_drive = std::clamp(scalar(a, 1, 0), 0.f, 1.5f);
    });
  });
  // OpenSLRR native declared by the patched WheelRef (#481): the camber
  // curve, degrees per 25 mm of bump at the static ride height (-3 to +1)
  // and the change of that gain per 25 mm of bump (-1 to +1).
  wheel("setCamberGain", "(FF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float gain = scalar(a, 0, 0), progression = scalar(a, 1, 0);
      if (!std::isfinite(gain) || !std::isfinite(progression)) return;
      w.has_camber_gain = true;
      w.camber_gain = std::clamp(gain, -3.f, 1.f);
      w.camber_progression = std::clamp(progression, -1.f, 1.f);
    });
  });
  // OpenSLRR native declared by the patched WheelRef (#484): bump steer,
  // degrees of toe-in per 25 mm of bump at the static ride height (-1 to
  // +1, negative toes out) and its change per 25 mm of bump (-0.5 to +0.5).
  wheel("setBumpSteer", "(FF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float toe = scalar(a, 0, 0), progression = scalar(a, 1, 0);
      if (!std::isfinite(toe) || !std::isfinite(progression)) return;
      w.has_bump_steer = true;
      w.bump_steer = std::clamp(toe, -1.f, 1.f);
      w.bump_steer_progression = std::clamp(progression, -.5f, .5f);
    });
  });
  // OpenSLRR native declared by the patched WheelRef (#484): compliance
  // steer, degrees of toe-in per kN of cornering force pushing the tyre
  // inboard and per kN of braking force (-0.5 to +0.5 each, negative toes
  // out).
  wheel("setComplianceSteer", "(FF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float lateral = scalar(a, 0, 0), braking = scalar(a, 1, 0);
      if (!std::isfinite(lateral) || !std::isfinite(braking)) return;
      w.has_compliance = true;
      w.compliance_lateral = std::clamp(lateral, -.5f, .5f);
      w.compliance_braking = std::clamp(braking, -.5f, .5f);
    });
  });
  // OpenSLRR native declared by the patched WheelRef (#484): the bushings'
  // give, mm of hub travel per kN of cornering force (inboard) and per kN
  // of longitudinal force (along it), 0 to 5 each.
  wheel("setBushingCompliance", "(FF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float lateral = scalar(a, 0, 0), longitudinal = scalar(a, 1, 0);
      if (!std::isfinite(lateral) || !std::isfinite(longitudinal)) return;
      w.has_bushing = true;
      w.bushing_lateral = std::clamp(lateral, 0.f, 5.f);
      w.bushing_longitudinal = std::clamp(longitudinal, 0.f, 5.f);
    });
  });
  // OpenSLRR native declared by the patched WheelRef (#490): this corner is
  // one end of a live axle; degrees of axle steer per degree of the axle's
  // roll against the body (-0.5 to +0.5, positive roll understeer).
  wheel("setLiveAxle", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float roll_steer = scalar(a, 0, 0);
      if (std::isfinite(roll_steer)) w.roll_steer = std::clamp(roll_steer, -.5f, .5f);
    });
  });
  // OpenSLRR native declared by the patched WheelRef (#490): the roll
  // centre's height above the ground at this corner, 0 to 0.6 m.
  wheel("setRollCenterHeight", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float height = scalar(a, 0, 0);
      if (std::isfinite(height)) w.roll_center_height = std::clamp(height, 0.f, .6f);
    });
  });
  // OpenSLRR natives declared by the patched WheelRef (#494): the corner's
  // unsprung mass in kg (2 to 200, in place of its parts'), a live axle's
  // beam mass in kg (0 to 300, the housing and differential, shared by its
  // two wheels), and its wrap: kN per mm of fore-and-aft wind-up at this
  // wheel (0 to 10, 0 none) and damping ratio (0.02 to 1).
  wheel("setUnsprungMass", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float mass = scalar(a, 0, 0);
      if (std::isfinite(mass)) w.unsprung_mass = std::clamp(mass, 2.f, 200.f);
    });
  });
  wheel("setAxleMass", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float mass = scalar(a, 0, 0);
      if (std::isfinite(mass)) w.axle_mass = std::clamp(mass, 0.f, 300.f);
    });
  });
  wheel("setAxleWrap", "(FF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float rate = scalar(a, 0, 0), damping = scalar(a, 1, 0);
      if (!std::isfinite(rate) || !std::isfinite(damping)) return;
      w.axle_wrap_rate = std::clamp(rate, 0.f, 10.f);
      w.axle_wrap_damping = std::clamp(damping, .02f, 1.f);
    });
  });
  // OpenSLRR natives declared by the patched WheelRef (#496): the roll
  // centre's migration, metres of height per metre of bump (-5 to +5), and
  // a live axle's Panhard rod: its length (0.3 to 2 m, 0 none) and the side
  // of its body end (+1 right, -1 left).
  wheel("setRollCenterMigration", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float rate = scalar(a, 0, 0);
      if (std::isfinite(rate)) w.roll_center_migration = std::clamp(rate, -5.f, 5.f);
    });
  });
  wheel("setPanhardRod", "(FF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float length = scalar(a, 0, 0), side = scalar(a, 1, 0);
      if (!std::isfinite(length) || !std::isfinite(side)) return;
      w.panhard_length = length > 0 ? std::clamp(length, .3f, 2.f) : 0.f;
      w.panhard_side = side < 0 ? -1.f : 1.f;
    });
  });
  // OpenSLRR native declared by the patched WheelRef (#498): the tyre's
  // longitudinal relaxation length in metres (0.02 to 1; 0 half the lateral).
  wheel("setLongitudinalRelaxation", "(F)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      const float length = scalar(a, 0, 0);
      if (std::isfinite(length)) w.relaxation_longitudinal = std::max(0.f, length);
    });
  });
  wheel("setOppWheel", "(I)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) { w.opp = number(a, 0); });
  });
  wheel("setArm", "(FFFFFFF)V", [put](Object *s, const std::vector<Value> &a) {
    return put(s, [&](WheelPhys &w) {
      w.has_arm = true;
      for (int i = 0; i < 7; ++i)
        w.arm[i] = scalar(a, static_cast<size_t>(i), 0);
    });
  });
  wheel("setHub", "(FFFFFFFFFF)V",
        [put](Object *s, const std::vector<Value> &a) {
          return put(s, [&](WheelPhys &w) {
            for (int i = 0; i < 10; ++i)
              w.hub[i] = scalar(a, static_cast<size_t>(i), 0);
            w.has_hub = true;
          });
        });
}

void part_visit_gc_roots(const GcRootVisitor& visit) {
  part_visit_gc_roots_shard(0, 1, visit);
}
// Shards split the records' hash buckets; shard 0 also lists the sound,
// driver and crowd roots. They run at once on the GC's worker threads while
// the host waits, so they only read (#740).
void part_visit_gc_roots_shard(size_t shard, size_t shards,
                               const GcRootVisitor& visit) {
  const size_t buckets = records.bucket_count();
  const size_t last = buckets * (shard + 1) / shards;
  for (size_t b = buckets * shard / shards; b < last; ++b) {
    for (auto entry = records.cbegin(b); entry != records.cend(b); ++entry) {
      const auto& r = entry->second;
      visit(entry->first);
      if (r.state.object) visit(r.state.object);
      if (r.state.parent) visit(r.state.parent);
      if (r.physics_parent) visit(r.physics_parent);
      for (const auto& child : r.children) visit(child.second);
      for (auto* render : r.renders) visit(render);
      for (const auto& needle : r.needles) visit(needle.node);
      for (const auto& link : r.links) visit(link.node);
      for (auto* sfx : r.sfx) visit(sfx);
    }
  }
  if (shard != 0) return;
  for (const auto& entry : sfx_items) visit(entry.first);
  for (const auto& entry : drivers) visit(entry.second.render);
  for (const auto& entry : crowds) {
    visit(static_cast<Object*>(entry.first));
    for (void* type : entry.second.types) visit(static_cast<Object*>(type));
    for (const auto& agent : entry.second.agents) visit(agent.render);
  }
}
// Crash bench check (#577, SLRR_GLASS_TEST): every window and light of `car`
// cracked by `amount` (2: shattered) round its shell's centre.
void part_debug_crack_glass(Object *car, float amount) {
  for (const auto &installed : part_installed_tree(car)) {
    auto *part = record(installed.object);
    if (!part || !part->config) continue;
    std::string file = std::filesystem::path(part->config->source).stem().string();
    std::transform(file.begin(), file.end(), file.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (file.find("light") == std::string::npos && file.find("window") == std::string::npos &&
        file.find("windshield") == std::string::npos)
      continue;
    const auto shell = panel_contact(*part, {});
    if (!(shell.maximum.x >= shell.minimum.x)) continue;
    part->glass_impact = (shell.minimum + shell.maximum) * .5;
    part->glass_seed = float(file.size() * 7 % 97);
    part->glass_crack = std::min(amount, 1.f);
    part->glass_shattered = amount > 1.5f;
    show_glass(*part);
    // Shattered: its shards too, thrown gently up and out.
    if (auto *car_rec = record(car); car_rec && part->glass_shattered) {
      physics::VehicleDynamics::Impact hit{};
      const auto w = world_matrix(installed.object);
      const auto c = part->glass_impact;
      hit.point = {w[0] * c.x + w[4] * c.y + w[8] * c.z + w[12], w[1] * c.x + w[5] * c.y + w[9] * c.z + w[13],
                   w[2] * c.x + w[6] * c.y + w[10] * c.z + w[14]};
      hit.normal = {0, 1, 0};
      hit.speed = 3;
      throw_glass(*car_rec, installed.object, *part, hit, true, file);
    }
  }
}
// Crash damage in the car's save (#576): one line per part, sections split
// by ';' (spaces in names become '~'):
//   cage <DeformationCage::serialize>; glass crack shattered x y z seed;
//   crush name value ...; bend corner ox oy oz toe camber mount strut ...
std::string part_damage_save(Object *object) {
  auto *rec = record(object);
  if (!rec || !rec->config) return {};
  std::ostringstream out;
  out.precision(6);
  bool any = false;
  const auto section = [&](const char *tag) {
    if (any) out << ';';
    out << tag;
    any = true;
  };
  if (rec->deformation) {
    section("cage ");
    out << rec->deformation->serialize();
  }
  if (rec->glass_crack > 0 || rec->glass_shattered) {
    section("glass");
    out << ' ' << rec->glass_crack << ' ' << (rec->glass_shattered ? 1 : 0) << ' ' << rec->glass_impact.x << ' '
        << rec->glass_impact.y << ' ' << rec->glass_impact.z << ' ' << rec->glass_seed;
  }
  bool crushed = false;
  for (const auto &[name, value] : rec->crash_crushed) crushed |= value > 1e-4;
  if (crushed) {
    section("crush");
    for (const auto &[name, value] : rec->crash_crushed) {
      if (!(value > 1e-4)) continue;
      std::string token = name;
      std::replace(token.begin(), token.end(), ' ', '~');
      out << ' ' << token << ' ' << value;
    }
  }
  bool bent = false;
  for (size_t corner = 0; corner < 4; ++corner) {
    const auto &b = rec->wheel_bend_hit[corner];
    bent |= b.offset.length() > 1e-4 || std::abs(b.toe) > 1e-5 || std::abs(b.camber) > 1e-5 ||
            rec->wheel_mount[corner] < 1.f || rec->wheel_strut[corner] < 1.f;
  }
  if (bent) {
    section("bend");
    for (size_t corner = 0; corner < 4; ++corner) {
      const auto &b = rec->wheel_bend_hit[corner];
      out << ' ' << b.offset.x << ' ' << b.offset.y << ' ' << b.offset.z << ' ' << b.toe << ' ' << b.camber << ' '
          << rec->wheel_mount[corner] << ' ' << rec->wheel_strut[corner];
    }
  }
  return any ? out.str() : std::string{};
}

void part_damage_load(Object *object, const std::string &text) {
  if (object && !text.empty()) pending_damage[object] = text;
}

namespace {
bool restore_damage(Object *object, Record &rec, const std::string &text) {
  std::istringstream sections(text);
  std::string part;
  bool restored = false;
  while (std::getline(sections, part, ';')) {
    std::istringstream in(part);
    std::string tag;
    in >> tag;
    if (tag == "cage") {
      std::string rest;
      std::getline(in, rest);
      if (auto cage = physics::DeformationCage::restore(rest)) {
        rec.deformation = std::move(cage);
        if (rec.config->native_kind != "car") panel_cages_pending = true;
        publish_deformation(object, rec);
        restored = true;
      }
    } else if (tag == "glass") {
      int shattered = 0;
      if (in >> rec.glass_crack >> shattered >> rec.glass_impact.x >> rec.glass_impact.y >> rec.glass_impact.z >>
          rec.glass_seed) {
        rec.glass_shattered = shattered != 0;
        show_glass(rec);
        restored = true;
      }
    } else if (tag == "crush") {
      std::string name;
      double value = 0;
      while (in >> name >> value) {
        std::replace(name.begin(), name.end(), '~', ' ');
        rec.crash_crushed[name] = value;
      }
      restored = true;
    } else if (tag == "bend") {
      for (size_t corner = 0; corner < 4; ++corner) {
        auto &b = rec.wheel_bend_hit[corner];
        if (!(in >> b.offset.x >> b.offset.y >> b.offset.z >> b.toe >> b.camber >> rec.wheel_mount[corner] >>
              rec.wheel_strut[corner]))
          break;
      }
      restored = true;
    }
  }
  if (restored && rec.config->native_kind == "car") update_wheel_bend(rec);
  return restored;
}
}  // namespace

namespace {
// Saved damage goes on once its part is drawn: its render meshes, which the
// dent moves, exist only then.
void apply_pending_damage() {
  for (auto it = pending_damage.begin(); it != pending_damage.end();) {
    auto *rec = record(it->first);
    bool drawn = rec && !rec->renders.empty();
    if (drawn)
      for (auto *render : rec->renders) {
        const auto *node = gameref_get(render);
        drawn = drawn && node && (node->light_flags || scene_instances_geometry(static_cast<uint32_t>(node->type_id)));
      }
    if (!drawn) {
      ++it;
      continue;
    }
    const bool ok = restore_damage(it->first, *rec, it->second);
    if (std::getenv("SLRR_CRASH_LOG"))
      std::fprintf(stderr, "[damage] restored %s: %s\n",
                   std::filesystem::path(rec->config->source).stem().string().c_str(), ok ? "ok" : "unreadable");
    it = pending_damage.erase(it);
  }
}
}  // namespace
void part_preload_city_walk() { city_walk(); }

void part_preload_pedestrians(std::vector<uint32_t>& renders) {
  if (!index || crowds.empty() || host_game_options().pedestrian_density <= 0.f) return;
  for (const auto& [ground, crowd] : crowds) {
    if (crowd.preloaded || crowd.map_density <= 0.f || !gameref_get(ground)) continue;
    for (auto* type : crowd.types) {
      // The script can still change its types. Use temporary metadata and
      // leave the crowd, including failed entries, to the normal first tick.
      const auto* ref = gameref_get(type);
      PedKind kind;
      if (!ref || !ref->type_id || !read_ped_kind(uint32_t(ref->type_id), &kind)) continue;
      renders.push_back(kind.render);
      character_preload_animation(int32_t(kind.render), int32_t(kind.anim), *index);
    }
  }
}
} // namespace slrr
