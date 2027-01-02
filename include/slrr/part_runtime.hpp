#pragma once
#include "slrr/part_config.hpp"
#include "slrr/light_resource.hpp"
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace slrr {
class Jvm;
class RpkIndex;
struct Object;
struct InstalledPart {
  Object *object = nullptr;
  uint32_t resource = 0;
  Object *parent = nullptr;
  int parent_slot = 0, own_slot = 0;
  uint32_t texture = 0;
  float wear = 1.f, tear = 1.f;
};
void register_part_natives(Jvm &jvm, RpkIndex &resources);
Object *part_create(Jvm &jvm, RpkIndex &resources, Object *parent,
                    uint32_t resource, const std::string &alias,
                    const std::string &params = {}, bool native_only = false);
// Positive-mass native map placement. Uses the loose-part mesh solver and
// exchanges contact impulses with active-world physical cars and static scene.
// Returns the loose body's node, or nullptr when it could not be created.
Object* part_add_dynamic_native(const PartConfig& config,
                             const std::vector<PartRender>& renders,
                             const PartMatrix& world, void* parent, int32_t seed);
bool part_install(Object *child, Object *root, int own_slot = 0,
                  int parent_slot = 0, const float *hint = nullptr);
bool part_destroy(Object *part);
// GameRef id of the chassis the player controls (0 when none).
int32_t part_controlled_vehicle();
bool part_command(Object *part, const std::string &command);
// Car setMatrix: loaded springs, contacts on the given point, body asleep.
// shift is false for reset, which tucks the springs and does not move the body.
void part_park_chassis(Object *car, bool shift = true);
// Streamed traffic parks every car it moves on every frame (#636). The
// chassis-local point the last park put on the ground (false when that park
// stopped early), the shift alone for a car whose parts have not changed,
// and a revision that changes with any part tree, wheel setter or physics
// configuration change: a park result is reusable while it holds.
bool part_park_contact(Object *car, double contact[3]);
void part_park_shift(Object *car, const double contact[3]);
uint64_t part_tree_revision();
// The revision of one car's own tree (#658): it changes with a part fitted
// to or removed from that car, its wheel setters, its refresh, take-over or
// motion mode. A lane car's park depends only on its own tree, so a car
// built elsewhere no longer parks every lane car again.
uint64_t part_tree_revision(Object *car);
// setState supplies linear/angular velocity after setting the pose. Cars use
// world axes. Free bodies use the parent's axes, as getVel does.
void part_apply_state(Object *object, const float* velocity, const float* angular_velocity);
// A driverless car rolls instead of being held by its brakes (#570: the
// crash bench's second car).
void part_set_free_rolling(Object *car, bool rolling);
// Gives a car standing on its wheels a velocity (script world m/s) and
// releases it, without placing it again (#570). False before its physics
// is ready.
bool part_launch(Object *car, const float *velocity);
// Cracks (amount to 1) or shatters (2) every window and light of `car` round
// its centre: the crash bench's glass check (#577, SLRR_GLASS_TEST).
void part_debug_crack_glass(Object *car, float amount);
// A part's crash damage as one line of text for the car's save (#576): its
// dent cage, crushed members, glass and wheel bends; empty when undamaged
// or not a part. part_damage_load restores it once the part is drawn.
std::string part_damage_save(Object *part);
void part_damage_load(Object *part, const std::string &text);
// The point setMatrix consumed to produce the current pose: the midpoint of
// the static tyre contacts. getPos of a car returns this, so a saved pose
// placed again does not climb by the ride height.
bool part_car_script_pos(void *key, float *x, float *y, float *z);
// City lamps require a running engine at night. The showroom preview can
// demonstrate the lights with its own time-of-day toggle. Brake lamps (flag
// 1, #279), reverse (2) and signals (16 left, 32 right) follow the pedal,
// engaged gear and flasher with the engine running. Outside the preview a lamp whose
// part condition (wear x tear) is at most kLampBrokenCondition is broken and
// never lit.
inline constexpr float kLampBrokenCondition = .25f, kLampFullCondition = .5f;
bool part_lamp_lit(void *part, uint32_t flags, bool preview);
// Light output of a lamp part by its condition c = wear x tear: 0 at or
// below kLampBrokenCondition, then 40 % rising linearly to full power at
// kLampFullCondition.
float part_lamp_power(float condition);
// Tears an installed part off its car as a loose body, as a collision that
// exceeds its tear limit does. False when it is not installed on a car.
bool part_tear_off(Object *part);

// Car lights (#279). Each light belongs to the part whose cfg places it, as a
// `render <type-13 light>` child: a headlight is the part's first city-group
// (`flags 4`) light of type `spot`; a brake light is its first brake-group
// (`flags 1`) light of any type (stock brake lights are glow-only
// `fakespot`). A part keeps at most one of each, plus reverse, indicator and NOS
// placement. NOS follows the chassis injection/flicker sample, never preview.
// A light is reported only
// while its part is installed on a car (a detached, removed or destroyed
// part reports nothing) and lit by part_lamp_lit with that group.
// Positions and directions are render space (script Z flipped), the space
// of the scenery lamps; the light resource values are as authored.
// Flame (#528): an exhaust backfire's light, omnidirectional (zero
// direction), its `power` the flame's flicker 0..1.
enum class CarLightKind : int32_t {
  Headlight = 0, Brake = 1, Nitro = 2, Flame = 3, Reverse = 4, Indicator = 5
};
struct CarLight {
  Object *part = nullptr;  // owning part, the light's stable identity
  Object *car = nullptr;   // chassis it is installed on
  CarLightKind kind = CarLightKind::Headlight;
  uint32_t resource = 0;   // type-13 full id
  std::array<float, 3> position{}, direction{0, 0, 1};
  std::array<float, 3> diffuse{1, 1, 1}, attenuation{1, 0, 0};
  float range = 0.f, theta = 0.f, phi = 0.f;  // authored; cone full angles
  float power = 1.f;  // part_lamp_power of the owning part's condition
  LightResource light;
  std::shared_ptr<const HeadlightProfile> profile;
  std::array<float, 3> right{1, 0, 0};  // mounted beam's horizontal axis
};
// Lights of every part with a light child, whether lit or not, when `lit_only`
// is false (diagnostics and tests); else the lit ones only.
std::vector<CarLight> part_car_lights(bool lit_only = true);
// Chassis-mounted CITY lenses on native street traffic. Only a forward
// Spot can also light the road. The render key matches the primary mesh
// on the host, never a handle to dereference during submission.
struct TrafficFlare {
  Object *render = nullptr;
  std::array<float, 3> position{}, direction{};
  uint32_t texture = 0, color = 0;  // full texture id and authored RGBA
  float radius = 0, offset = 0, range = 0, outer = 0;
  float tile = 1, power = 1;
  // Authored RGB and D3D attenuation, independent of the optical halo.
  // Zero RGB keeps fake spots and rear markers purely optical.
  std::array<float, 3> diffuse{}, attenuation{1.f, 0.f, 0.f};
  uint32_t flags = 0;  // CFG channels, including traffic indicators
};
void part_traffic_flares(std::vector<TrafficFlare> &out);
// An exhaust backfire's jet of fire (#528), script world space: its root at
// the outlet, its direction, its length now and half-width (m), its age
// (0..1 of its life), seed and the pop's strength.
struct FlameJetView {
  std::array<float, 3> root{}, direction{};
  float length = 0, width = 0, age = 0, seed = 0, strength = 0;
};
std::vector<FlameJetView> part_flame_jets();
// The jets' flame atlas (#528): the texture of particles.rpk's backfire
// cloud, as a disk path; empty with the stock particles.rpk.
std::string part_flame_texture();
// Render node or one of its parents, when that node is an installed part.
Object *part_render_owner(void *key);
// Propagate ownership down the drawn GameRef tree. The traversal passes
// canonical keys, and the installed tree decides which chassis owns a part.
struct PartRenderOwner {
  Object *part = nullptr;
  Object *chassis = nullptr;
};
PartRenderOwner part_render_link(void *key, PartRenderOwner parent);
// Part.getTexture and the cfg `texture` (the paint slot; 0 = unpaintable).
bool part_paint_textures(Object *part, uint32_t *current, uint32_t *source);
// Part.setTexture for a pack texture or a Painter texture (paint_texture.hpp).
// Unused Painter textures are reclaimed after the script frame.
bool part_set_paint_texture(Object *part, uint32_t texture);
// True when another live part than `part` shows this texture.
bool part_paint_texture_shared(uint32_t texture, Object *part);
// A live part showing this texture, or null.
Object *part_showing_texture(uint32_t texture);
// World height of the tyre contact under a car. The camera's `move` spring
// hangs on this point; `look` stays on the chassis origin.
bool part_car_ground(void *key, float *y);
bool part_camera_pose(void* car, int camera, float* matrix, float* fov = nullptr);
// Left rear tyre sidewall, chassis-local. Includes suspension displacement.
bool part_wheel_camera_anchor(void* car, float* position);
// The car cfg's `ext_camera` (#529); false when the car has none.
bool part_ext_camera(void* car, PartConfig::ExtCamera* camera);
// What the driving camera (#561) places its views on: the bounding box of
// the drawn chassis and body panels in the chassis frame (x right, y up,
// -z ahead) and the cfg `camera` poses. False when `car` is not a car.
struct PartCameraShape {
  bool has_box = false;
  float box_min[3] = {}, box_max[3] = {};
  std::vector<PartConfig::Camera> cameras;
};
bool part_car_camera_shape(void* car, PartCameraShape* shape);
// World linear velocity of a car's chassis body, in m/s.
bool part_car_velocity(void* car, float* velocity);
// Chassis owning a render node, with its active-world script frame.
void *part_shadow_source(void *render, float *frame);
// Host collection for ground shading. The render key identifies a primary
// SceneInstance in this frame only. Never dereference it during submission.
struct VehicleFootprint {
  void* render = nullptr;
  PartMatrix frame{};  // drawn chassis to script world, before the Z reflection
  // Chassis-local metres. Zero bounds until the chassis has a measured box.
  std::array<float, 3> box_min{}, box_max{};
  // CFG corner order, each {x, bottom y, z, tyre half-width} in chassis
  // metres. A zero half-width means this corner has no tyre footprint.
  std::array<std::array<float, 4>, 4> wheels{};
  float fade = 1.f;  // primary render and its ancestors
};
void part_vehicle_footprints(std::vector<VehicleFootprint>& out);
// Advance only cars belonging to the active world, at a fixed physics step.
// The bodies step on the physics thread (#203): part_physics_begin prepares
// the frame's host ticks and starts them, part_physics_end waits for them and
// publishes the results, then poses panels, drivers and pedestrians. Between
// the two the host may render, but must not run scripts, destroy parts or
// change scene collision without part_physics_join() first.
// part_physics_advance does both at once.
void part_physics_begin(double seconds);
void part_physics_end();
void part_physics_advance(double seconds);
// Waits for a running batch without publishing it. A no-op without one.
void part_physics_join();
// Free-running physics thread (#380): the solver steps on the wall clock,
// independently of the frame rate; the host syncs with it once per frame.
// The fixed-step benchmark turns it off (frame-locked batches).
void part_physics_set_free_running(bool free_running);
// --physics-trace: appends the controlled car's solver steps around each
// vertical jolt over 1.5 g (0.6 s before, 0.3 s after) to a CSV file.
void part_physics_trace(const std::string& path);
// False runs each batch on the calling thread (--physics-inline).
void part_physics_set_threaded(bool threaded);
// The wind on released cars: m/s at 10 m height, blowing towards
// heading_degrees from +Z towards +X (physics::wind_velocity). 0 is calm.
void part_set_wind(double speed, double heading_degrees);
// External traffic motion owns pose/velocity; physics resumes from that pose on release.
void part_set_external_motion(Object*,bool);
// The cars the solver steps (#620): position, velocity and footprint radius
// of every car with a live body (the player's, AI cars, traffic taken over
// by physics). Host thread, between batches' commits.
struct PartMotion {
  Object *car = nullptr;
  float position[3]{}, velocity[3]{};
  float radius = 2.5f;
};
void part_physical_cars(std::vector<PartMotion> &out);
// Hands a car in external motion to the solver where it stands, with its
// parked wheel lengths and `velocity` (#620: traffic taken off its lane).
void part_take_over(Object *car, const float *velocity);
// A car in external motion takes part in the solver's car contacts as a
// kinematic body: it keeps its pose and velocity and takes the damage. True
// once after it was hit (#620).
bool part_take_lane_hit(Object *car);
// Whether the car took any hit over 1 m/s since it was built (#620).
bool part_was_hit(Object *car);
// The chassis local matrix physics published last; false before physics
// runs, while suspended, or for a car in external motion (#358).
bool part_published_local(Object* car, float* local16);
// Poses a car in external motion from a local matrix and turns its wheels by
// the travel since the previous pose, dt seconds ago (#358 drive replay).
bool part_set_external_pose(Object* car, const float* local16, double dt);
// Metres travelled and road-wheel steering angle for externally driven traffic.
void part_animate_external_wheels(Object*,float metres,float steer,double seconds = 0);
// GroundRef pedestrian natives. Density is people per square metre after the
// script's Config factor. Types are the GameRefs Valocity registers.
void part_set_pedestrian_density(void* ground, float density);
void part_add_pedestrian_type(void* ground, void* type);
void part_remove_pedestrian_type(void* ground, void* type);
// Distance in metres from a point to the nearest live pedestrian of that
// type id on this ground, or of any type when type_id is 0. -1 when none.
float part_pedestrian_distance(void* ground, float x, float y, float z, int32_t type_id);
// Map unload. Drops the seated driver and the walking crowd.
void part_drop_actors();
// Reads the walkers' lines (maps/city/ai/city.walk) now, once: the ground
// native calls it while a map loads, so the first pedestrian tick in the
// city does not parse the file (#703).
void part_preload_city_walk();
// Game thread, while the loading screen covers a new map. Append the
// crowd's render ids and read the rigs and clips without spawning walkers.
void part_preload_pedestrians(std::vector<uint32_t>& renders);
void part_pause_engine_audio(bool paused);
struct PartPhysicsState {
  bool active = false;
  double mass = 0, height = 0, vertical_speed = 0;
  uint64_t ticks = 0, backlog = 0;
  std::array<double, 4> length{}, force{};
  // Installed front/rear anti-roll inputs (N/m and N s/m), zero when absent.
  std::array<double, 2> anti_roll_stiffness{}, anti_roll_damping{};
  std::array<std::array<double, 3>, 4> wheel_center{};
  std::array<bool, 4> contact{};
  std::array<bool, 4> geometry_solved{};
  struct TireSample {
    double steer = 0, slip_speed = 0, lateral_speed = 0;
    double longitudinal_force = 0, lateral_force = 0;
    double wheel_speed = 0;  // spin x radius, m/s (#380 telemetry)
    double drive = 0;        // the wheel's script drive weight (setDrive)
  };
  std::array<TireSample, 4> tires{};
  double speed_kph = 0, rpm = 0, yaw_rate = 0;
  double nitro_remaining = 0, nitro_capacity = 0;
  bool nitro_active = false, nitro_flame = false;
  double steering_help = 0, steering_request = 0, steering_angle = 0;
  double steering_correction = 0;
  int gear = 0;
  // Drive inputs the solver applies (#380 telemetry).
  double throttle = 0, brake = 0, clutch = 0;
  // Brakes and driving aids (#446): rotor temperature (deg C), caliper
  // pressure (fraction of full pedal), the controller's reference speed.
  std::array<double, 4> brake_temperature{}, brake_pressure{};
  // Brake fluid and tyre tread / carcass temperatures (deg C); whether the
  // patched scripts gave the brake and the tyre a spec.
  std::array<double, 4> fluid_temperature{}, tyre_surface{}, tyre_carcass{};
  std::array<bool, 4> brake_specified{}, tyre_specified{};
  bool abs_active = false, asr_active = false;
  double reference_speed = 0;
  // In-game telemetry overlay (#557): live boost (bar), coolant temperature
  // (deg C, when the coolant model runs) and the body's velocity in its own
  // frame (x right, y up, z rear; m/s).
  double boost = 0, coolant = 0;
  bool cooling_model = false;
  std::array<double, 3> local_velocity{};
};
// Solver statistics over the last second (#380): rate, steps actually run
// per second and the physics thread's busy fraction (free-running mode).
struct PartPhysicsClockStats {
  unsigned hz = 0;
  double steps_per_second = 0, thread_load = 0;
  double dropped = 0;  // game seconds per second dropped: the thread fell behind
  double host_wait = 0;  // share of wall time the frame waited for the thread
  bool free_running = false;
  bool threaded = true;  // frame-locked batches can also run on the host
};
PartPhysicsClockStats part_physics_clock_stats();
// Solver steps the next `host_ticks` frame-locked 60 Hz host ticks will run
// (2 per tick at 120 Hz, 16 or 17 at 1000 Hz).
unsigned part_physics_steps_ahead(unsigned host_ticks);
bool part_physics_state(Object *car, PartPhysicsState &state);
Object* part_controlled_chassis();
// A live ID can also refer to a render, a wheel or another non-car object.
Object* part_live_chassis(int32_t id);
// Top-level cars of the active world, for trigger volumes: the chassis key,
// the id() scripts see for its Vehicle, and the body position in script metres.
struct PartVehiclePosition {
  Object* chassis = nullptr;
  int32_t id = 0;
  float position[3] = {0.f, 0.f, 0.f};
};
std::vector<PartVehiclePosition> part_vehicle_positions();
// The frame-locked bench's scene fingerprint (#772): every top-level car
// (streamed traffic included), how many are hidden, the impacts committed
// since start, and a hash of the cars' rounded poses and the impact count.
struct PartSceneFingerprint {
  size_t cars = 0, hidden = 0;
  uint64_t impacts = 0, hash = 0;
};
PartSceneFingerprint part_scene_fingerprint();
// Impacts committed since the last call, one per pair and batch: (chassis,
// the other chassis), both still alive, or (chassis, null) for a hit on the
// world above 4 m/s. The main loop forwards them to scripts as
// EVENT_COLLISION (City alerts the police, #324).
std::vector<std::pair<Object*, Object*>> part_take_collisions();
// Chassis mesh of a Vehicle. Follows a bound alias, then the chassis field.
Object* part_chassis(Object* object);
Object* part_debug_chassis(Object* object);
// One installed part as the damage gauge (osd_damage) sees it. `x` and `z`
// are the centre of its meshes in the closed/rest installed pose, normalised
// to chassis bounds: -1 is the left / front edge, +1 the right / rear.
struct VehicleHudPart {
  enum class Kind : uint8_t { Engine, Body, Wheel };
  Kind kind = Kind::Body;
  // Script type, not a CFG filename: only Quarterpanel instances own fender blips.
  bool quarterpanel = false;
  int8_t corner = -1;   // Wheel: the corner of its chassis slot (101 + corner)
  float x = 0, z = 0;
  float condition = 1;  // Stock Part.getConditionNoAttach: wear * tear
};
struct VehicleHudState {
  const VehicleHudLayout *layout = nullptr;
  const std::string *preview_directory = nullptr;
  Object *owner = nullptr;
  double rpm = 0, speed = 0, mileage = 0;
  float unit_scale = 1.f;
  float nitro = 0, turbo = 0;
  // Engine coolant temperature in deg C (#553); NaN without the coolant model.
  float coolant = std::numeric_limits<float>::quiet_NaN();
  int gear = 0;
  bool handbrake = false;
  // ABS / ASR intervening this step (#446): the stock lamps light then.
  bool abs = false, asr = false;
  // Brake and tyre temperatures per wheel (#446), front left, front right,
  // rear left, rear right, for the panel host option 32 turns on.
  struct Corner {
    bool brake = false, tyre = false;  // the patched scripts gave a spec
    float rotor = 25, fluid = 25, tread = 25, carcass = 25;  // deg C
    float pad = 1, grip = 1;  // friction relative to the working value
    bool pad_cold = false, tread_cold = false, boiling = false;
  };
  std::array<Corner, 4> corners{};
  bool temperatures = false;
  // Engine (category 1), body (category 2) and wheel parts of the car. A
  // part absent from the tree is absent here, so its gauge blip goes away.
  std::array<VehicleHudPart, 192> parts{};
  size_t part_count = 0;
  // The chassis itself (wear * tear); colours the car outline glyph.
  float chassis_condition = 1;
};
void part_set_hud_preview(const std::string &path);
bool part_vehicle_hud(VehicleHudState &state);
// `osd <id>` sent to a Controller or a brain (#748, exe 0x0042E08A): that
// controller's car feeds the vehicle HUD; `osd 0` from the same sender
// unbinds it. A brain's car replaces the player's (City's race spectator).
void part_bind_hud(Object *sender, int osd_id);
// Depth first, parent before children, siblings in ascending parent-slot order.
std::vector<InstalledPart> part_installed_tree(Object *root);
Object *vehicle_spawn_stock(Jvm &jvm, RpkIndex &resources, Object *parent,
                            uint32_t chassis, uint32_t texture = 0);
} // namespace slrr
