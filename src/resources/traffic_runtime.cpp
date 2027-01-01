// Java traffic lifecycle adapted from SLRR_rev v221 cbb99147 traffic-native.ts.
// Streaming/controller policy is a host model, not original native pointer/AI
// parity.
#include "slrr/debug_stats.hpp"
#include "slrr/job_system.hpp"
#include "slrr/gameref.hpp"
#include "slrr/host_game_options.hpp"
#include "slrr/jvm.hpp"
#include "slrr/natives_boot.hpp"
#include "slrr/object.hpp"
#include "slrr/part_config.hpp"
#include "slrr/part_runtime.hpp"
#include "slrr/race_runtime.hpp"
#include "slrr/rpk_index.hpp"
#include "slrr/scene_instances.hpp"
#include "slrr/script_events.hpp"
#include "slrr/section_machine.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>
namespace slrr {
namespace {
// begin/end: addTraffic's lenBegin/lenEnd, the model's length behind and
// ahead of its origin (#748). The exe sums them as the car's length when it
// picks a lane at a junction (0x57F5E8); the host spaces lane cars with them.
// wheelbase is not read: the lane pose takes the wheels' own spacing.
struct Model {
  uint32_t type = 0;
  float weight = 0;
  float begin = 0, end = 0, wheelbase = 0;
};
struct Registration {
  // The floor triangles around the car's lane pose (#656): publish queries
  // the floor five times a frame per car, and the scene-wide query scans
  // every floor mesh. Rebuilt when the car leaves it or the floor changes.
  SceneFloorPatch floor;
  int32_t id = 0;
  void *ground = nullptr;
  uint64_t ground_incarnation = 0;
  Object *car = nullptr;
  uint64_t car_incarnation = 0;
  Object *target = nullptr;
  uint64_t target_incarnation = 0;
  bool owned = false, visible = false, notify = false, notified = false,
       unplaced = true, kinematic = false;
  // A chassis the solver cannot take (no Part chassis, not four wheels)
  // stays on its lane (#620).
  bool rails_only = false;
  // Clock time of the last switch to physics, and since when a physical car
  // has been ready to go back on its lane.
  double physical_since = -1, settled_since = -1;
  int mode = 0;
  double distant_next = 0, stop_since = -1;
  // Cached building-occlusion result for the recycle/reshow view test.
  double seen_checked = -1;
  bool occluded = false;
  uint32_t cleared_crossing = 0;
  size_t edge = 0;
  float along = 0, speed = 0, cruise = 0;
  // Lane pose (#620): the wheels' local x/z, half the wheelbase, and the
  // lanes before and after the current one, so a car on its lane turns along
  // its axles and sits on the four contact points.
  float wheel_local[4][2] = {};
  int wheels = 0;
  float half_base = 1.3f;
  size_t prev_edge = SIZE_MAX, next_edge = SIZE_MAX;
  // Model, and its height over the floor on its lane when physics took it.
  uint32_t type = 0;
  float lane_clearance = NAN;
  std::vector<float> ride_samples;  // solver heights over the floor while learning
  // A streamed car kept hidden for reuse instead of destroyed (#620).
  bool pooled = false;
  // The last full park of this car on its lane (#636): its ground point and
  // the part revision it was computed at.
  Object *park_car = nullptr;
  uint64_t park_revision = 0;
  double park_contact[3] = {};
  bool park_ready = false;
  // Clock time until which a lane car stays stopped after a hit.
  double hit_until = -1;
  // A police patrol car (the career's cars/misc/Police model): physical, with
  // its own count (#620).
  bool police = false;
};
struct Seed {
  Model model;
  RoadPoint position{};
  int remaining = 0;
};
struct Population {
  uint64_t incarnation = 0;
  std::vector<Model> models;
  std::vector<Seed> seeds;
  std::unordered_set<uint32_t> blocked;
  std::unordered_map<uint32_t, double> crossings;
  // Signal-clock time of the first populated tick. The first fill happens
  // behind the loading screen and may place cars in view.
  double started = -1;
  // Clock time of the next far-ahead spawn (#620).
  double next_far_spawn = 0;
  // Police patrols spread over the whole map (#711): a lane position each,
  // moved coarsely while no car shows it; `id` is the registration of the
  // car that shows it near the player.
  struct Patrol {
    size_t edge = 0, prev_edge = SIZE_MAX;
    float along = 0, speed = 0;
    double next_move = 0;
    int32_t id = 0;
  };
  std::vector<Patrol> patrols;
  bool patrols_seeded = false;
};
struct Event {
  Object *target;
  uint64_t incarnation;
  Object *ground;
  uint64_t ground_incarnation;
  std::string text;
};
std::unordered_map<void *, Population> populations;
// Track registers the car even when a brain drives it. Keep the map's
// canonical key and the existing live ID without rooting either object.
struct Observer {
  void *ground;
  int32_t car_id;
};
std::vector<Observer> observers;
std::unordered_map<int32_t, Registration> registrations;
std::vector<Event> events;
// Cars remTrafficCar released, by car: a Bot sent back to traffic takes the
// same ID and ownership again (a woken police scout returning to patrol).
struct Detached {
  int32_t id = 0;
  uint64_t car_incarnation = 0;
  bool owned = false, notify = false;
};
std::unordered_map<void *, Detached> detached;
struct EnterRequest {
  Object *car = nullptr;
  uint64_t car_incarnation = 0;
  void *ground = nullptr;
};
std::vector<EnterRequest> enter_requests;
SectionMachine *sections = nullptr;
RpkIndex *resources = nullptr;
int32_t next_id = 1;
uint32_t random_state = 0x8f12345;
double clock_seconds = 0;
uint64_t signal_revision = 1;
float random() {
  random_state ^= random_state << 13;
  random_state ^= random_state >> 17;
  random_state ^= random_state << 5;
  return float(random_state & 0xffffff) / 16777216.f;
}
// A new population draws from a fresh seed (#711): the fixed start state
// placed every racer and patrol on the same lane spots at every launch, six
// racers within 300 m of the first garage each time. The benchmark seed
// (--seed) keeps runs repeatable.
void seed_traffic_random() {
  const int64_t fixed = natives_random_seed();
  uint64_t x = fixed >= 0
                   ? uint64_t(fixed) * 0x9E3779B97F4A7C15ull
                   : uint64_t(std::chrono::system_clock::now().time_since_epoch().count()) ^
                         (uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) << 17);
  x ^= x >> 33;
  x *= 0xff51afd7ed558ccdull;
  x ^= x >> 33;
  random_state = uint32_t(x) ? uint32_t(x) : 0x8f12345;
}
float number(const std::vector<Value> &args, size_t i, float fallback = 0) {
  if (i >= args.size())
    return fallback;
  return args[i].tag == ValueTag::Float ? args[i].v.f
         : args[i].tag == ValueTag::Int ? float(args[i].v.i)
                                        : fallback;
}
Object *object(const std::vector<Value> &args, size_t i) {
  return i < args.size() && args[i].tag == ValueTag::Obj ? args[i].v.o
                                                         : nullptr;
}
std::optional<RoadPoint> point(Object *o) {
  if (!o)
    return {};
  RoadPoint p;
  for (int i = 0; i < 3; ++i) {
    auto it = o->fields.find(i == 0 ? "x" : i == 1 ? "y" : "z");
    if (it == o->fields.end())
      return {};
    p[i] = it->second.tag == ValueTag::Float ? it->second.v.f
           : it->second.tag == ValueTag::Int
               ? float(it->second.v.i)
               : std::numeric_limits<float>::quiet_NaN();
    if (!std::isfinite(p[i]))
      return {};
  }
  return p;
}
void *canonical(void *key) {
  auto *n = gameref_get(key);
  return n ? n->key : nullptr;
}
uint32_t model_type(Object *object) {
  if (!object)
    return 0;
  if (auto *n = gameref_get(object); n && n->type_id)
    return uint32_t(n->type_id);
  auto it = object->fields.find("id");
  return it != object->fields.end() && it->second.tag == ValueTag::Int
             ? uint32_t(it->second.v.i)
             : 0;
}
// A model's length behind and ahead of its origin (#748). Cars no
// addTraffic call describes (racers, script cars) take the stock car's 2 + 5 m.
struct Extent {
  float begin = 2, end = 5;
};
Extent extent(const Population &p, uint32_t type) {
  auto from = [](const Model &m) {
    Extent e;
    if (std::isfinite(m.begin) && m.begin > 0)
      e.begin = std::min(m.begin, 30.f);
    if (std::isfinite(m.end) && m.end > 0)
      e.end = std::min(m.end, 30.f);
    return e;
  };
  if (type) {
    for (const auto &m : p.models)
      if (m.type == type)
        return from(m);
    for (const auto &seed : p.seeds)
      if (seed.model.type == type)
        return from(seed.model);
  }
  return {};
}
float reach(const Extent &e) { return std::max(e.begin, e.end); }
Population *population(void *key) {
  auto *n = gameref_get(key);
  if (!n)
    return nullptr;
  auto &p = populations[n->key];
  if (p.incarnation != n->incarnation) {
    p = {};
    p.incarnation = n->incarnation;
    ++signal_revision;
    seed_traffic_random();
  }
  return &p;
}
RoadPoint position(Object *car) {
  PartMatrix frame;
  if (!scene_instances_script_matrix(car, frame.data()))
    return {};
  return {frame[12], frame[13], frame[14]};
}
// The world camera, sampled once per traffic tick.
struct View {
  bool valid = false;
  float eye[3]{}, forward[2]{}, tan_half = 0, limit = 0;
} view;
void update_view() {
  float at[3], fov = 60, zfar = 3000;
  view.valid = gameref_world_camera(view.eye, at, &fov, nullptr, &zfar);
  if (!view.valid)
    return;
  const float fx = at[0] - view.eye[0], fz = at[2] - view.eye[2],
              fl = std::hypot(fx, fz);
  view.forward[0] = fl > 1e-4f ? fx / fl : 0;
  view.forward[1] = fl > 1e-4f ? fz / fl : 0;
  // Wide enough for a 2:1 window.
  view.tan_half =
      std::tan(std::clamp(fov, 10.f, 120.f) * 3.1415927f / 360) * 2;
  view.limit = std::min(zfar, host_game_options().video.view_distance);
}
// The camera sees a point within the view distance and cone, with a
// car-length margin. Buildings are not tested, so a hidden street can still
// count as seen.
// Scene rays left this traffic tick: each one walks every world instance, so
// only a few candidates per frame are tested for occlusion.
int occlusion_budget = 0;
bool in_view(const RoadPoint &p, bool occlusion = false) {
  if (!view.valid)
    return false;
  const float dx = p[0] - view.eye[0], dz = p[2] - view.eye[2],
              d = std::hypot(dx, dz);
  if (d > view.limit)
    return false;
  if (d < 8 || (view.forward[0] == 0 && view.forward[1] == 0))
    return true;
  const float half = std::atan(view.tan_half) + std::atan(6 / d);
  if ((view.forward[0] * dx + view.forward[1] * dz) / d <=
      std::cos(std::min(half, 3.1415927f)))
    return false;
  // A point inside the cone is hidden when a building lies between it and
  // the camera. Rays aim at roof height so the road surface near the point
  // does not count; without budget the point counts as seen.
  if (!occlusion || occlusion_budget <= 0)
    return true;
  --occlusion_budget;
  const float target[3] = {p[0], p[1] + 1.2f, p[2]};
  float direction[3] = {target[0] - view.eye[0], target[1] - view.eye[1],
                        target[2] - view.eye[2]};
  const float length = std::sqrt(direction[0] * direction[0] +
                                 direction[1] * direction[1] +
                                 direction[2] * direction[2]);
  if (length < 1e-3f)
    return true;
  for (auto &v : direction)
    v /= length;
  float hit[3];
  static auto &ray_time = dbg::stat("Traffic/Tick/Occlusion rays", dbg::Kind::Time, {},
                                    "View rays against the static scene (at most 24 a tick)");
  bool blocked_ray;
  {
    dbg::Timer ray_timer(ray_time);
    blocked_ray = scene_instances_pick_static(view.eye, direction, hit);
  }
  if (!blocked_ray)
    return true;
  const float distance = std::sqrt((hit[0] - view.eye[0]) * (hit[0] - view.eye[0]) +
                                   (hit[1] - view.eye[1]) * (hit[1] - view.eye[1]) +
                                   (hit[2] - view.eye[2]) * (hit[2] - view.eye[2]));
  return distance > length - 6;
}
// The camera sees the car's position: inside the view cone and, rechecked
// at most every 1.5 s within the per-tick ray budget, not behind a building.
bool seen(Registration &r, const RoadPoint &p) {
  if (!in_view(p))
    return false;
  // Twice a second: at speed a street hidden 1.5 s ago can be in plain view.
  if (clock_seconds - r.seen_checked >= .5 && occlusion_budget > 0) {
    r.seen_checked = clock_seconds;
    r.occluded = !in_view(p, true);
  }
  return !r.occluded;
}
bool belongs(void *key, void *world) {
  for (int i = 0; key && i < 64; ++i) {
    auto *n = gameref_get(key);
    if (!n)
      return false;
    if (n->key == world)
      return true;
    key = n->parent;
  }
  return false;
}
void queue(Registration &r, bool add) {
  if (add == r.notified)
    return;
  if (add && !r.notify)
    return;
  auto *car = gameref_get(r.car);
  if (!car)
    return;
  if (!r.target && sections) {
    r.target = sections->actual();
    auto *target = gameref_get(r.target);
    r.target_incarnation = target ? target->incarnation : 0;
  }
  if (r.target)
    events.push_back({r.target, r.target_incarnation,
                      static_cast<Object *>(r.ground), r.ground_incarnation,
                      (add ? "car_add " : "car_rem ") +
                          std::to_string(gameref_make_live(r.car)) +
                          (add ? " " + std::to_string(r.id) : "")});
  r.notified = add;
}
// remTrafficCar keeps the car: Bot.followCar/startRace detach a streamed car
// from traffic before driving it, and Java then owns its destruction.
void remove(int32_t id, bool destroy_car = true) {
  auto found = registrations.find(id);
  if (found == registrations.end())
    return;
  auto r = found->second;
  queue(r, false);
  registrations.erase(found);
  if (!destroy_car && r.car)
    detached[r.car] = {r.id, r.car_incarnation, r.owned, r.notify};
  if (auto *n = gameref_get(r.car); n && n->incarnation == r.car_incarnation) {
    n->streamed_hidden = false;
    if (r.kinematic)
      part_set_external_motion(r.car, false);
    if (r.owned && destroy_car)
      part_destroy(r.car);
  }
}
bool blocked(const Population &p, const RoadRoutes::Edge &e) {
  for (auto id : e.roads)
    if (p.blocked.contains(id))
      return true;
  auto cross = p.crossings.find(e.to);
  return cross != p.crossings.end() && cross->second > clock_seconds;
}
size_t choose_transition(const std::vector<size_t> &choices,
                         const RoadRoutes &graph) {
  // Upstream chooses a destination branch first, then one of its lanes. A wide
  // outgoing street must not be more likely simply because it has more lanes.
  std::vector<uint32_t> branches;
  for (auto i : choices) {
    auto branch = graph.traffic_edges()[i].branch;
    if (std::find(branches.begin(), branches.end(), branch) == branches.end())
      branches.push_back(branch);
  }
  auto branch = branches[std::min<size_t>(size_t(random() * branches.size()),
                                          branches.size() - 1)];
  std::vector<size_t> lanes;
  for (auto i : choices)
    if (graph.traffic_edges()[i].branch == branch)
      lanes.push_back(i);
  return lanes[std::min<size_t>(size_t(random() * lanes.size()),
                                lanes.size() - 1)];
}
// Ride height per traffic model (#620). park_chassis sags each spring
// linearly under its share of the weight; the solver settles higher (11 cm on
// the Taxi). The first car of a model settles in the solver right after it
// spawns, out of sight; the difference then lifts every car of that model on
// its lane, so a takeover starts at the solver's own height.
std::unordered_map<uint32_t, float> ride_offsets;
// The registration settling for each model still unknown: one car at a time.
std::unordered_map<uint32_t, int32_t> ride_learners;
// The chassis origin's height over the floor under it.
float clearance(Object *car) {
  auto *n = gameref_get(car);
  SceneFloorHit floor;
  return n && scene_instances_sample_floor(n->pos[0], n->pos[2], n->pos[1] + 2, car, floor)
             ? n->pos[1] - floor.height
             : NAN;
}
// The signs that turn a tilt of the local back (z) and right (x) axes into
// setMatrix pitch and roll, read once from the pose matrix park uses.
float lane_pitch_sign() {
  static const float sign = [] {
    PartPose pose;
    pose.rotation = {0.f, .1f, 0.f};
    return part_pose_matrix(pose)[9] > 0 ? 1.f : -1.f;
  }();
  return sign;
}
float lane_roll_sign() {
  static const float sign = [] {
    PartPose pose;
    pose.rotation = {0.f, 0.f, .1f};
    return part_pose_matrix(pose)[1] > 0 ? 1.f : -1.f;
  }();
  return sign;
}
// A point `s` metres along the car's lane, continued onto the lane before or
// after it (or straight on past an end when there is none yet).
RoadPoint lane_point(const Registration &r, const RoadRoutes &graph, float s) {
  const auto &edges = graph.traffic_edges();
  const auto &e = edges[r.edge];
  if (s > e.length && r.next_edge < edges.size())
    return road_at(edges[r.next_edge].points, std::min(s - e.length, edges[r.next_edge].length));
  if (s < 0 && r.prev_edge < edges.size())
    return road_at(edges[r.prev_edge].points, std::max(0.f, edges[r.prev_edge].length + s));
  if ((s > e.length || s < 0) && e.points.size() >= 2) {
    const bool past = s > e.length;
    const auto &a = past ? e.points[e.points.size() - 2] : e.points[1];
    const auto &b = past ? e.points.back() : e.points.front();
    const auto d = road_normalize({b[0] - a[0], b[1] - a[1], b[2] - a[2]});
    const float over = past ? s - e.length : -s;
    return {b[0] + d[0] * over, b[1] + d[1] * over, b[2] + d[2] * over};
  }
  return road_at(e.points, std::clamp(s, 0.f, e.length));
}
// The car on its lane (#620). Its axles sit on the lane half a wheelbase
// either side of t, so it turns like a car rather than in a step at each
// lane point, and a long bus sweeps its turns. The body follows the plane of
// the floor under its four wheels: tilted on slopes and camber, the wheels
// on the ground.
// The pose is split in three (#656): the floor patch and the result touch
// host state, the pose between them only reads the lane and the patch, so the
// lane cars of a tick compute their poses on the worker pool.
struct LanePose {
  RoadPoint p, direction;
  float yaw = 0, pitch = 0, roll = 0;
};
float lane_reach(const Registration &r) {
  float reach = 1;
  for (int i = 0; i < r.wheels && i < 4; ++i)
    reach = std::max(reach, std::hypot(r.wheel_local[i][0], r.wheel_local[i][1]) + 1);
  return reach;
}
// Every floor query of lane_pose lies within lane_reach of the lane point at
// `at`: the patch covers it, else the query falls back to the scene query
// (same triangles, same heights).
void lane_floor_patch(Registration &r, const RoadRoutes &graph, float at) {
  const auto p = lane_point(r, graph, at);
  const float reach = lane_reach(r);
  if (!scene_instances_floor_patch_covers(r.floor, p[0] - reach, p[2] - reach, p[0] + reach,
                                          p[2] + reach, r.car))
    scene_instances_floor_patch(p[0] - reach - 8, p[2] - reach - 8, p[0] + reach + 8,
                                p[2] + reach + 8, r.car, r.floor);
}
LanePose lane_pose(const Registration &r, const RoadRoutes &graph, float at) {
  auto p = lane_point(r, graph, at);
  const auto front = lane_point(r, graph, at + r.half_base);
  const auto rear = lane_point(r, graph, at - r.half_base);
  auto direction = road_normalize({front[0] - rear[0], front[1] - rear[1], front[2] - rear[2]});
  if (!std::isfinite(direction[0]) || (direction[0] == 0 && direction[2] == 0)) {
    const auto &e = graph.traffic_edges()[r.edge];
    const auto q = road_at(e.points, std::min(e.length, at + .25f));
    const auto previous = road_at(e.points, std::max(0.f, at - .25f));
    direction = road_normalize({q[0] - previous[0], q[1] - previous[1], q[2] - previous[2]});
  }
  const float yaw = std::atan2(-direction[0], -direction[2]);
  SceneFloorHit floor;
  if (scene_instances_sample_floor(r.floor, p[0], p[2], p[1] + 4, floor))
    p[1] = floor.height;
  float pitch = 0, roll = 0;
  if (r.wheels == 4) {
    // The wheels' ground points in this heading: local x along the car's
    // right, local z along its back (the frame setMatrix gives a yaw).
    const float right[2] = {std::cos(yaw), -std::sin(yaw)}, back[2] = {std::sin(yaw), std::cos(yaw)};
    float y[4], sx = 0, sz = 0, sy = 0;
    bool grounded = true;
    for (int i = 0; i < 4 && grounded; ++i) {
      const float lx = r.wheel_local[i][0], lz = r.wheel_local[i][1];
      const float wx = p[0] + right[0] * lx + back[0] * lz, wz = p[2] + right[1] * lx + back[1] * lz;
      SceneFloorHit hit;
      grounded = scene_instances_sample_floor(r.floor, wx, wz, p[1] + 3, hit) && std::fabs(hit.height - p[1]) < 2;
      y[i] = hit.height;
      sx += lx, sz += lz, sy += y[i];
    }
    if (grounded) {
      // Least squares plane y = a + b x + c z over the four wheels (local).
      const float mx = sx / 4, mz = sz / 4, my = sy / 4;
      float xx = 0, zz = 0, xz = 0, xy = 0, zy = 0;
      for (int i = 0; i < 4; ++i) {
        const float dx = r.wheel_local[i][0] - mx, dz = r.wheel_local[i][1] - mz, dy = y[i] - my;
        xx += dx * dx, zz += dz * dz, xz += dx * dz, xy += dx * dy, zy += dz * dy;
      }
      const float det = xx * zz - xz * xz;
      if (std::fabs(det) > 1e-6f) {
        const float b = (xy * zz - zy * xz) / det, c = (zy * xx - xy * xz) / det;
        p[1] = my - b * mx - c * mz;
        pitch = std::atan(c);  // floor rising toward the back lifts the tail
        roll = std::atan(b);   // floor rising to the right lifts that side
      }
    }
  }
  LanePose pose;
  pose.p = p;
  pose.direction = direction;
  pose.yaw = yaw;
  pose.pitch = pitch;
  pose.roll = roll;
  return pose;
}
void apply_lane_pose(Registration &r, const LanePose &pose) {
  const auto &p = pose.p;
  const auto &direction = pose.direction;
  gameref_set_matrix(r.car, p[0], p[1], p[2], pose.yaw, lane_pitch_sign() * pose.pitch,
                     lane_roll_sign() * pose.roll);
  // setMatrix input is a contact point. Park computes the loaded wheel
  // contact origin; a body-mesh bounding box is not a tyre contact plane.
  // A car on its lane keeps its parts: after one full park (wheels, mass,
  // loaded springs, about 15 us) only the shift is applied, until anything
  // it depends on changes (#636).
  if (r.kinematic && r.park_ready && r.park_car == r.car && r.park_revision == part_tree_revision(r.car)) {
    part_park_shift(r.car, r.park_contact);
  } else {
    part_park_chassis(r.car);
    r.park_car = r.car;
    r.park_revision = part_tree_revision(r.car);
    r.park_ready = r.kinematic && part_park_contact(r.car, r.park_contact);
  }
  if (auto *n = gameref_get(r.car)) {
    if (const auto offset = ride_offsets.find(r.type); offset != ride_offsets.end())
      n->pos[1] += offset->second;
    for (int i = 0; i < 3; ++i)
      n->vel[i] = direction[i] * r.speed;
  }
}
void publish(Registration &r, const RoadRoutes &graph, float at) {
  lane_floor_patch(r, graph, at);
  apply_lane_pose(r, lane_pose(r, graph, at));
}
struct SpawnPeers {
  struct Peer {
    RoadPoint point;
    float reach;
  };
  std::vector<Peer> cars;
  std::optional<int32_t> excluding;
};
// far (#620): a spot 250-350 m away inside the view cone, for a car that
// then fades in. Open roads have nothing to hide a spawn behind, so no car
// ever appeared ahead there.
constexpr float kFarSpawnMin = 250, kFarSpawnMax = 350;
bool place(Registration &r, const RoadRoutes &graph, const Population &p,
           const RoadPoint &focus, SpawnPeers &peers, bool initial, bool unseen = false,
           bool far = false) {
  const float nearest = far ? kFarSpawnMin : 45, farthest = far ? kFarSpawnMax : 160;
  // Consecutive misses in the same spawn loop leave the visible cars in
  // place. Keep their matrices' translations and model reaches across the
  // retries, even when the next candidate is a different model.
  const float own = reach(extent(p, r.type));
  if (peers.excluding != r.id) {
    peers.cars.clear();
    for (const auto &[id, peer] : registrations)
      if (id != r.id && peer.visible)
        peers.cars.push_back({position(peer.car), reach(extent(p, peer.type))});
    peers.excluding = r.id;
  }
  for (int attempt = 0; attempt < 96; ++attempt) {
    size_t edge =
        std::min<size_t>(size_t(random() * graph.traffic_edges().size()),
                         graph.traffic_edges().size() - 1);
    float at = 0;
    if (far) {
      // Aim into the view cone at the range and take the nearest lane: a
      // random lane of the map seldom lies there.
      if (!view.valid || attempt >= 24)
        break;
      const float distance = kFarSpawnMin + random() * (kFarSpawnMax - kFarSpawnMin);
      const float turn = (random() * 2 - 1) * std::atan(view.tan_half) * .6f;
      const float c = std::cos(turn), s = std::sin(turn);
      const RoadPoint aim{view.eye[0] + (view.forward[0] * c - view.forward[1] * s) * distance, view.eye[1],
                          view.eye[2] + (view.forward[0] * s + view.forward[1] * c) * distance};
      const auto lane = graph.traffic_project(aim);
      if (!lane || lane->distance > 20)
        continue;
      edge = lane->edge;
      at = lane->along;
    }
    const auto &e = graph.traffic_edges()[edge];
    if (blocked(p, e) || e.crossing || e.next.empty() || e.length < 15)
      continue;
    if (!far)
      at = random() * e.length;
    at = std::clamp(at, 5.f, e.length - 5);
    // Every point of the lane lies within half its length of an end: a lane
    // whose nearer end is farther than that beyond the range cannot qualify (#620).
    if (initial && std::min(road_distance(e.points.front(), focus), road_distance(e.points.back(), focus)) -
                           e.length * .5f > farthest)
      continue;
    auto candidate = road_at(e.points, at);
    float distance = road_distance(candidate, focus);
    if (initial && (distance < nearest || distance > farthest))
      continue;
    // A car must not appear where the player can see it, unless it fades in
    // far ahead; that one must be in view, or it would go again at once.
    if (far ? !in_view(candidate) : unseen && in_view(candidate, true))
      continue;
    if (initial && distance < 80) {
      PartMatrix frame;
      if (auto *player = race_population_focus();
          player && scene_instances_script_matrix(player, frame.data())) {
        float ahead = -(candidate[0] - focus[0]) * frame[8] -
                      (candidate[2] - focus[2]) * frame[10];
        if (ahead > distance * .25f)
          continue;
      }
    }
    // Keep the clearance candidate-specific for long vehicles (#748).
    if (std::any_of(peers.cars.begin(), peers.cars.end(), [&](const auto &peer) {
          return road_distance(candidate, peer.point) < std::max(12.f, own + peer.reach + 1);
        }))
      continue;
    // A success can move a car here or create/reuse one in the caller.
    peers.excluding.reset();
    r.edge = edge;
    r.along = at;
    r.prev_edge = r.next_edge = SIZE_MAX;
    r.unplaced = false;
    // A candidate can be checked before allocating a vehicle.
    if (r.car)
      publish(r, graph, at);
    return true;
  }
  return false;
}
// A spot anywhere on the map's lanes, uniform along their length (#711): the
// original spreads its racers and police over the whole map when a city
// starts (SLRR_rev:src/engine/distant-rivals.ts and traffic-residency.ts take
// any lane sample past a near radius). At least `nearest` from the focus,
// clear of the visible cars, and out of view when `hidden`.
bool place_anywhere(const RoadRoutes &graph, const Population &p, const RoadPoint &focus,
                    float nearest, bool hidden, size_t &edge, float &along) {
  const auto &edges = graph.traffic_edges();
  if (edges.empty())
    return false;
  // Cumulative lane lengths, rebuilt for another graph.
  static const RoadRoutes::Edge *cached_edges = nullptr;
  static size_t cached_count = 0;
  static std::vector<float> cumulative;
  if (cached_edges != edges.data() || cached_count != edges.size()) {
    cached_edges = edges.data();
    cached_count = edges.size();
    cumulative.resize(edges.size());
    float total = 0;
    for (size_t i = 0; i < edges.size(); ++i)
      cumulative[i] = total += std::max(0.f, edges[i].length);
  }
  if (!(cumulative.back() > 0))
    return false;
  std::vector<RoadPoint> taken;
  for (const auto &entry : registrations)
    if (entry.second.visible)
      taken.push_back(position(entry.second.car));
  for (int attempt = 0; attempt < 96; ++attempt) {
    const float pick = random() * cumulative.back();
    const size_t i = std::min<size_t>(
        size_t(std::upper_bound(cumulative.begin(), cumulative.end(), pick) - cumulative.begin()),
        edges.size() - 1);
    const auto &e = edges[i];
    if (blocked(p, e) || e.crossing || e.next.empty() || e.length < 15)
      continue;
    const float at = std::clamp(random() * e.length, 5.f, e.length - 5);
    const auto candidate = road_at(e.points, at);
    if (road_distance(candidate, focus) < nearest)
      continue;
    if (hidden && in_view(candidate, true))
      continue;
    if (std::any_of(taken.begin(), taken.end(),
                    [&](const RoadPoint &spot) { return road_distance(candidate, spot) < 12; }))
      continue;
    edge = i;
    along = at;
    return true;
  }
  return false;
}
// A hidden racer far from the player only needs its place for the distance
// tests: its lane point and heading, without the floor patch, the floor
// sample and the park that publish adds (#711: publishing 48 racers spread
// over the map cost 21 ms of the first traffic tick on four efficiency
// cores). It waits on rails, as a hidden car does, and is published in full
// when it is shown.
bool traffic_on_rails();
void place_far(Registration &r, const RoadRoutes &graph, float at) {
  if (!r.car)
    return;
  if (!r.kinematic) {
    if (r.rails_only || !traffic_on_rails()) {
      publish(r, graph, at);
      return;
    }
    part_set_external_motion(r.car, true);
    r.kinematic = true;
  }
  const auto &e = graph.traffic_edges()[r.edge];
  const auto p = road_at(e.points, at);
  const auto q = road_at(e.points, std::min(e.length, at + .25f));
  const auto previous = road_at(e.points, std::max(0.f, at - .25f));
  const auto direction =
      road_normalize({q[0] - previous[0], q[1] - previous[1], q[2] - previous[2]});
  gameref_set_matrix(r.car, p[0], p[1], p[2], std::atan2(-direction[0], -direction[2]), 0, 0);
}
// A registered racer without a position (Valocity.java passes null) starts
// anywhere on the map, then drives in coarsely until it is near (#711).
bool place_rival(Registration &r, const RoadRoutes &graph, const Population &p,
                 const RoadPoint &focus, bool unseen) {
  size_t edge = 0;
  float at = 0;
  if (!place_anywhere(graph, p, focus, 45, unseen, edge, at))
    return false;
  r.edge = edge;
  r.along = at;
  r.prev_edge = r.next_edge = SIZE_MAX;
  r.unplaced = false;
  if (road_distance(road_at(graph.traffic_edges()[edge].points, at), focus) > 300)
    place_far(r, graph, at);
  else if (r.car)
    publish(r, graph, at);
  return true;
}
// Moves a hidden car's lane position `distance` along the lanes, choosing a
// branch at each junction: hidden racers and patrols every five seconds.
void advance_coarse(const RoadRoutes &graph, const Population &p, size_t &edge, float &along,
                    size_t &prev_edge, float distance) {
  along += distance;
  for (int hop = 0; hop < 32 && along > graph.traffic_edges()[edge].length; ++hop) {
    const auto &e = graph.traffic_edges()[edge];
    std::vector<size_t> choices;
    for (size_t i : e.next)
      if (!blocked(p, graph.traffic_edges()[i]))
        choices.push_back(i);
    if (choices.empty()) {
      along = e.length;
      break;
    }
    along -= e.length;
    prev_edge = edge;
    edge = choose_transition(choices, graph);
  }
  along = std::min(along, graph.traffic_edges()[edge].length);
}
// A patrol is shown within this road distance of the player; owned cars are
// hidden again past 220 m.
constexpr float kPatrolShow = 180;
// The original's police is a traffic model like the others, drawn by its
// catalog weight (Valocity.java: 30 of 847 by day, 3 of 233 at night), and
// its cars are spread over the map. Here the streamed traffic leaves that
// model to the patrols, and the patrols keep the catalog's police share of
// this many cars within kPatrolShow of the player on average: one patrol by
// day in Valo City, a third of one at night. Four (the #620 cap), or the
// streamed police spawned 45-160 m around the player, gathered several
// police cars around the player at all times.
constexpr float kPatrolTraffic = 28;
// How many patrols the map holds: as many as keep, spread uniformly, `near`
// patrols within kPatrolShow of the player. The share of lane length within
// that radius is sampled at lane midpoints once per graph: 2% of Valo City's
// 334 km of lanes, so about 50 patrols by day. A patrol without a car is only
// a lane position.
size_t patrol_count(const RoadRoutes &graph, float near) {
  static const RoadRoutes::Edge *cached_edges = nullptr;
  static size_t cached_count = 0;
  static float share = 0;
  const auto &edges = graph.traffic_edges();
  if (!(near > 0) || edges.empty())
    return 0;
  if (cached_edges != edges.data() || cached_count != edges.size()) {
    cached_edges = edges.data();
    cached_count = edges.size();
    std::vector<RoadPoint> middles(edges.size());
    float total = 0;
    for (size_t i = 0; i < edges.size(); ++i) {
      middles[i] = road_at(edges[i].points, edges[i].length * .5f);
      total += edges[i].length;
    }
    constexpr size_t kSamples = 48;
    const size_t step = std::max<size_t>(1, edges.size() / kSamples);
    double near = 0;
    size_t samples = 0;
    for (size_t s = 0; s < edges.size(); s += step, ++samples)
      for (size_t i = 0; i < edges.size(); ++i)
        if (road_distance(middles[s], middles[i]) <= kPatrolShow)
          near += edges[i].length;
    share = total > 0 && samples ? float(near / samples / total) : 0;
  }
  if (!(share > 0))
    return 1;
  return std::clamp<size_t>(size_t(std::lround(near / share)), 1, 256);
}
// Traffic on rails (#620). Every traffic car ran the player's solver at
// 1000 Hz: about 100 cars took the physics thread to 23 ms a frame on the
// Valo City drive. A streamed car now follows its lane (the kinematic path
// below) and meets other cars as a kinematic contact body that takes the
// damage. Racers and police keep their physics.
// SLRR_TRAFFIC_FULL_PHYSICS=1 keeps every capable car in the solver, as before.
bool g_traffic_rails = [] {
  const char *full = std::getenv("SLRR_TRAFFIC_FULL_PHYSICS");
  return !(full && *full && *full != '0');
}();
bool traffic_on_rails() { return g_traffic_rails; }
// This tick's cars with a live solver body.
std::vector<PartMotion> physical_cars;
// Hands a lane car to the solver at its lane speed; its traffic brain then
// drives it physically.
void take_over(Registration &r, GameRefState &n) {
  const float velocity[3] = {n.vel[0], n.vel[1], n.vel[2]};
  r.lane_clearance = clearance(r.car);
  part_take_over(r.car, velocity);
  if (resources)
    race_set_traffic_mode(*resources, r.car);
  r.kinematic = false;
  r.physical_since = clock_seconds;
  r.settled_since = -1;
}
// Puts a car back on its lane where it stands.
void back_on_rails(Registration &r, const RoadProjection &lane, float speed) {
  part_set_external_motion(r.car, true);
  r.kinematic = true;
  r.edge = lane.edge;
  r.along = lane.along;
  r.prev_edge = r.next_edge = SIZE_MAX;
  r.speed = speed;
  r.cleared_crossing = 0;
  r.settled_since = -1;
}
// A physical traffic car goes back on its lane after a second upright,
// within 1.5 m of a lane and along it, under 90 km/h, with no physical car
// within 20 m.
void maybe_back_on_rails(Registration &r, const GameRefState &n, const RoadRoutes &graph) {
  const auto where = position(r.car);
  bool ready = true;
  for (const auto &other : physical_cars)
    if (other.car != r.car &&
        std::hypot(other.position[0] - where[0], other.position[2] - where[2]) < 20)
      ready = false;
  PartMatrix frame;
  const float speed = std::hypot(n.vel[0], n.vel[2]);
  if (ready && (speed > 25 || !scene_instances_script_matrix(r.car, frame.data()) || frame[5] < .9f))
    ready = false;
  std::optional<RoadProjection> lane;
  if (ready) {
    const RoadPoint heading = road_normalize({-frame[8], 0, -frame[10]});
    lane = graph.traffic_project(where, &heading);
    const float along = lane ? lane->direction[0] * heading[0] + lane->direction[2] * heading[2] : 0;
    ready = lane && lane->distance < 1.5f && along > .94f;
  }
  if (!ready) {
    r.settled_since = -1;
    return;
  }
  if (r.settled_since < 0)
    r.settled_since = clock_seconds;
  if (clock_seconds - r.settled_since >= 1)
    back_on_rails(r, *lane, speed);
}
// The career's police model (City.GRI_POLICECAR, cars/misc/Police:0x0006), or 0.
uint32_t police_model() {
  static const RpkIndex *cached_for = nullptr;
  static uint32_t type = 0;
  if (resources != cached_for) {
    cached_for = resources;
    type = 0;
    if (resources) {
      const auto pack = resources->open_lib("cars/misc/Police.rpk");
      if (pack >= 0)
        type = RpkIndex::make_full_id(pack, 6);
    }
  }
  return type;
}
// Streamed traffic is recycled (#620). Each streamed car is a complete Java
// part assembly: destroying the ones that drove out of range and building
// new ones left thousands of objects a minute to the collector, and its full
// collections froze career Valo City for about 230 ms every ten seconds or
// so. A car that leaves range unhit waits hidden, and the next spawn of its
// model takes it back: lane cars, and police patrols. Cars that were hit, or
// went through the solver to learn a ride height, are destroyed.
constexpr size_t kTrafficPoolSize = 128;
// A streamed model drawn by catalog weight, or null. Where patrols run the
// police model is theirs (#711): streamed police appeared 45-160 m around
// the player and gathered there.
const Model *pick_street_model(const Population &p, bool patrols) {
  const uint32_t police = patrols ? police_model() : 0;
  float total = 0;
  for (const auto &m : p.models)
    if (!police || m.type != police)
      total += m.weight;
  if (!std::isfinite(total) || total <= 0)
    return nullptr;
  float choice = random() * total;
  const Model *selected = nullptr;
  for (const auto &m : p.models) {
    if (police && m.type == police)
      continue;
    selected = &m;
    if ((choice -= m.weight) < 0)
      break;
  }
  return selected;
}
size_t pooled_cars() {
  size_t count = 0;
  for (const auto &entry : registrations)
    count += entry.second.pooled;
  return count;
}
// Match the tick's registration order. Hash table iteration can pick a
// different car on each platform and leave a different hidden pose behind.
int32_t take_pooled(void *ground, uint32_t type) {
  Registration *match = nullptr;
  GameRefState *node = nullptr;
  for (auto &[id, r] : registrations) {
    if (!r.pooled || r.ground != ground || r.type != type ||
        (match && id >= match->id))
      continue;
    auto *n = gameref_get(r.car);
    if (!n || n->incarnation != r.car_incarnation)
      continue;
    match = &r;
    node = n;
  }
  if (!match)
    return 0;
  match->pooled = false;
  match->prev_edge = match->next_edge = SIZE_MAX;
  match->speed = 0;
  match->cleared_crossing = 0;
  match->stop_since = -1;
  match->seen_checked = -1;
  match->settled_since = -1;
  match->ride_samples.clear();
  node->fade = 1;
  return match->id;
}
int32_t add_car(const RpkIndex &rpk, void *ground, Object *car, Object *where,
                bool owned) {
  population(ground);
  auto *g = gameref_get(ground);
  auto *c = gameref_get(car);
  if (!g || !c)
    return 0;
  for (const auto &entry : registrations)
    if (entry.second.ground == g->key && entry.second.car == c->key &&
        entry.second.car_incarnation == c->incarnation)
      return entry.first;
  if (next_id == INT32_MAX)
    return 0;
  Registration r;
  r.id = next_id++;
  r.ground = g->key;
  r.ground_incarnation = g->incarnation;
  r.car = static_cast<Object *>(c->key);
  r.car_incarnation = c->incarnation;
  r.owned = owned;
  r.notify = owned;
  r.cruise = (15 + random() * 20) / 3.6f;
  auto cfg = load_part_config(rpk, uint32_t(c->type_id));
  r.type = uint32_t(c->type_id);
  r.rails_only = !part_chassis(r.car) || cfg.wheels.size() != 4;
  // Racers and police (registered by the scripts, not streamed) keep their
  // physics; streamed traffic drives on its lanes (#620).
  if (cfg.wheels.size() == 4) {
    float front = INFINITY, rear = -INFINITY;
    for (int i = 0; i < 4; ++i) {
      r.wheel_local[i][0] = cfg.wheels[i].position[0];
      r.wheel_local[i][1] = cfg.wheels[i].position[2];
      front = std::min(front, r.wheel_local[i][1]);
      rear = std::max(rear, r.wheel_local[i][1]);
    }
    r.wheels = 4;
    r.half_base = std::clamp((rear - front) * .5f, .8f, 8.f);
  } else if (!cfg.wheels.empty()) {
    // A bus or a truck on rails only: its axles' spread still sets its turns.
    float front = INFINITY, rear = -INFINITY;
    for (const auto &wheel : cfg.wheels)
      front = std::min(front, wheel.position[2]), rear = std::max(rear, wheel.position[2]);
    r.half_base = std::clamp((rear - front) * .5f, .8f, 8.f);
  }
  // Traffic drives on its lane without the solver (#620); physics takes a
  // car over when a physical car comes near it.
  r.police = owned && r.type && r.type == police_model();
  r.kinematic = r.rails_only || (traffic_on_rails() && owned && !r.police);
  if (r.kinematic)
    part_set_external_motion(r.car, true);
  if (auto p = point(where)) {
    gameref_set_matrix(r.car, (*p)[0], (*p)[1], (*p)[2], 0, 0, 0);
    r.unplaced = false;
    auto graph = race_ground_roads(rpk, ground);
    if (auto projected = graph ? graph->traffic_project(*p) : std::nullopt) {
      r.edge = projected->edge;
      r.along = projected->along;
      publish(r, *graph, r.along);
    } else {
      r.unplaced = true;
    }
  }
  c->streamed_hidden = true;
  registrations.emplace(r.id, r);
  return r.id;
}
} // namespace
void race_set_observer(void *ground, int32_t car_id, bool add) {
  // Re-adding a car makes it the most recent observer on this map.
  std::erase_if(observers, [&](const Observer &o) {
    return o.ground == ground && o.car_id == car_id;
  });
  if (add && belongs(part_live_chassis(car_id), ground))
    observers.push_back({ground, car_id});
}
Object *race_population_focus() {
  if (auto *player = part_controlled_chassis())
    return player;
  // Car swaps can leave a previous observer registered. A parked car
  // reparented to the player no longer belongs to the map.
  for (auto it = observers.rbegin(); it != observers.rend(); ++it) {
    auto *car = part_live_chassis(it->car_id);
    if (belongs(car, it->ground) && belongs(it->ground, scene_instances_world()))
      return car;
  }
  return nullptr;
}
void race_traffic_forget(void *key) {
  std::erase_if(observers, [key](const Observer &o) {
    const auto *car = gameref_find_live(o.car_id);
    return o.ground == key || !car || car->key == key;
  });
  populations.erase(key);
  std::vector<int32_t> ids;
  for (const auto &e : registrations)
    if (e.second.ground == key || e.second.car == key)
      ids.push_back(e.first);
  for (auto id : ids)
    remove(id);
}
void race_traffic_set_rails(bool rails) { g_traffic_rails = rails; }
bool race_traffic_rails() { return g_traffic_rails; }
void race_traffic_reset() {
  ++signal_revision;
  registrations.clear();
  detached.clear();
  enter_requests.clear();
  observers.clear();
  populations.clear();
  events.clear();
  next_id = 1;
  clock_seconds = 0;
}
void *race_traffic_ground(Object *car) {
  const auto *node = gameref_get(car);
  if (!node)
    return nullptr;
  // SLRR_rev TrafficNative.Registration retains the original map/ground.
  // Native maps can be GameType resources rather than enum GroundRef nodes.
  for (const auto &[id, r] : registrations)
    if (r.car == node->key && r.car_incarnation == node->incarnation) {
      const auto *ground = gameref_get(r.ground);
      return ground && ground->incarnation == r.ground_incarnation
                 ? ground->key : nullptr;
    }
  return nullptr;
}
bool race_traffic_edge_open(void *ground, size_t edge) {
  auto *p = population(ground);
  if (!p || !resources)
    return true;
  auto graph = race_ground_roads(*resources, ground);
  return !graph || edge >= graph->traffic_edges().size() ||
         !blocked(*p, graph->traffic_edges()[edge]);
}
void race_traffic_request_enter(Object *car, void *ground) {
  auto *n = gameref_get(car);
  if (!n || !ground)
    return;
  enter_requests.push_back({static_cast<Object *>(n->key), n->incarnation, ground});
}
std::vector<Object *> race_visible_traffic() {
  std::vector<Object *> cars;
  cars.reserve(registrations.size());
  for (const auto &[id, r] : registrations) {
    if (!r.owned || !r.visible || r.pooled)
      continue;
    const auto *car = gameref_get(r.car), *ground = gameref_get(r.ground);
    if (car && ground && car->incarnation == r.car_incarnation &&
        ground->incarnation == r.ground_incarnation && car->parent == ground->key &&
        !car->empty && !car->streamed_hidden)
      cars.push_back(r.car);
  }
  return cars;
}

int32_t race_traffic_pointer(Object *car) {
  auto *n = gameref_get(car);
  if (!n)
    return 0;
  for (const auto &e : registrations)
    if (e.second.car == n->key && e.second.car_incarnation == n->incarnation)
      return e.first;
  return 0;
}
void race_halt_path(const RpkIndex &rpk, void *ground, const RoadPoint &a,
                    const RoadPoint &b) {
  auto graph = race_ground_roads(rpk, ground);
  auto *p = population(ground);
  if (!graph || !p)
    return;
  auto route = graph->query(a, b);
  if (!route)
    return;
  std::unordered_set<uint32_t> selected(route->roads.begin(),
                                        route->roads.end());
  std::vector<std::pair<uint32_t, uint32_t>> pairs;
  for (const auto &e : graph->edges())
    if (std::any_of(e.roads.begin(), e.roads.end(),
                    [&](auto id) { return selected.contains(id); }))
      pairs.push_back({std::min(e.from, e.to), std::max(e.from, e.to)});
  for (const auto &e : graph->edges())
    if (std::find(pairs.begin(), pairs.end(),
                  std::pair{std::min(e.from, e.to), std::max(e.from, e.to)}) !=
        pairs.end())
      for (auto id : e.roads)
        p->blocked.insert(id);
}
void race_halt_cross(const RpkIndex &rpk, void *ground,
                     const RoadPoint &position, float duration) {
  if (!std::isfinite(duration) || duration <= 0)
    return;
  auto graph = race_ground_roads(rpk, ground);
  auto *p = population(ground);
  if (!graph || !p)
    return;
  uint32_t node = 0;
  float best = std::numeric_limits<float>::infinity();
  for (const auto &e : graph->edges()) {
    float a = road_distance(position, e.points.front()),
          b = road_distance(position, e.points.back());
    if (a < best) {
      best = a;
      node = e.from;
    }
    if (b < best) {
      best = b;
      node = e.to;
    }
  }
  if (!node)
    return;
  double expiry = clock_seconds + std::min(duration, 86400.f);
  p->crossings[node] = std::max(p->crossings[node], expiry);
}
void race_clear_halts(void *ground) {
  if (auto *p = population(ground)) {
    p->blocked.clear();
    p->crossings.clear();
  }
}
bool lane_halted(Population &population, const RoadRoutes &graph, size_t edge, float along, float speed,
                 Registration *registered, float &stop);
bool race_traffic_halted(void *ground, const RoadPoint &position, Object *car,
                         float *stop_distance) {
  float ignored = 0;
  float &stop = stop_distance ? *stop_distance : ignored;
  stop = 0;
  auto *p = population(ground);
  if (!p || !resources)
    return false;
  static auto &t_street = dbg::stat(
      "Physics/Sync/Prepare batch/Cars/Drive and wheel setup/Drive/AI input/Halted check/Street projection",
      dbg::Kind::Time, {}, "RoadRoutes::project for the blocked streets");
  static auto &t_lane = dbg::stat(
      "Physics/Sync/Prepare batch/Cars/Drive and wheel setup/Drive/AI input/Halted check/Lane projection",
      dbg::Kind::Time, {}, "RoadRoutes::traffic_project for the car's lane");
  auto graph = race_ground_roads(*resources, ground);
  {
    dbg::Timer timer(t_street);
    if (graph)
      if (auto street = graph->project(position))
        for (auto road : graph->edges()[street->edge].roads)
          if (p->blocked.contains(road))
            return true;
  }
  PartMatrix frame;
  RoadPoint heading{};
  if (car && scene_instances_script_matrix(car, frame.data()))
    heading = {-frame[8], -frame[9], -frame[10]};
  const int64_t lane_start = dbg::now_ns();
  auto projection =
      graph ? graph->traffic_project(position, car ? &heading : nullptr, true)
            : std::nullopt;
  t_lane.add(double(dbg::now_ns() - lane_start) * 1e-6);
  if (!projection)
    return false;
  Registration *registered = nullptr;
  if (car)
    for (auto &entry : registrations)
      if (entry.second.car == car) {
        registered = &entry.second;
        break;
      }
  if (registered) {
    if (registered->edge != projection->edge) {
      registered->cleared_crossing = 0;
      registered->stop_since = -1;
    }
    registered->edge = projection->edge;
    registered->along = projection->along;
  }
  const auto *node = car ? gameref_get(car) : nullptr;
  const float speed = node ? std::hypot(node->vel[0], node->vel[2]) : 0;
  return lane_halted(*p, *graph, projection->edge, projection->along, speed, registered, stop);
}
// The stop rule on a lane (#620: shared by the physical traffic driver and
// the cars on rails): blocked lanes, closed crossings, signals, and the
// missing-lamp junction where a car stops, waits 5 s and goes.
bool lane_halted(Population &population, const RoadRoutes &graph, size_t edge, float along, float speed,
                 Registration *registered, float &stop) {
  auto *p = &population;
  const auto &e = graph.traffic_edges()[edge];
  for (auto road : e.roads)
    if (p->blocked.contains(road))
      return true;
  // A traffic lane ends where the junction begins. The car's centre stops a
  // few metres short so its nose stays out of the junction, and the driver
  // brakes over the whole approach rather than locking at a fixed distance.
  const float remaining = e.length - along;
  stop = std::max(0.f, remaining - 3);
  // Too close to stop at a comfortable 3 m/s2 when the light turns yellow.
  const bool committed = speed * speed / 6 > stop + 1;
  auto cross = p->crossings.find(e.to);
  if (cross != p->crossings.end() && cross->second > clock_seconds &&
      remaining < 22)
    return true;
  auto color = graph.traffic_signal(edge, clock_seconds);
  if (registered) {
    // A car whose nose is already over the stop line, or which could only
    // stop inside the junction even braking hard (6 m/s2), clears it rather
    // than stopping in the middle of the crossing (#324).
    const bool past_line = remaining < 1.5f ||
                           (speed > 1 && speed * speed / 12 > stop + .5f);
    if ((color == 2 && remaining < 14) ||
        (color == 1 && remaining < 22 && committed) ||
        ((color == 0 || color == 1) && remaining < 22 && past_line))
      registered->cleared_crossing = e.to;
    if (registered->cleared_crossing == e.to)
      return false;
    if (color == -2 && remaining < 22) {
      if (remaining < 6 && speed < .5f) {
        if (registered->stop_since < 0)
          registered->stop_since = clock_seconds;
        if (clock_seconds - registered->stop_since >= 5) {
          registered->cleared_crossing = e.to;
          return false;
        }
      } else
        registered->stop_since = -1;
      return true;
    }
  }
  if (color == 1 && committed)
    return false;
  return (color == 0 || color == 1) && remaining < 22;
}
void register_traffic_natives(Jvm &vm, RpkIndex &rpk, SectionMachine &machine) {
  race_traffic_reset();
  sections = &machine;
  resources = &rpk;
  vm.natives().register_method(
      "java.util.resource.GroundRef", "addTrafficCar",
      "(Ljava.util.resource.GameRef;Ljava.lang.Vector3;)I",
      [&rpk](Object *self, const std::vector<Value> &a) {
        auto *car = object(a, 0);
        if (auto *chassis = part_chassis(car))
          car = chassis;
        return Value::make_int(add_car(rpk, self, car, object(a, 1), false));
      });
  vm.natives().register_method(
      "java.util.resource.GroundRef", "remTrafficCar", "(I)V",
      [](Object *self, const std::vector<Value> &a) {
        auto id = int32_t(number(a, 0));
        auto it = registrations.find(id);
        if (it != registrations.end() && it->second.ground == canonical(self))
          remove(id, false);
        return Value::make_void();
      });
  vm.natives().register_method(
      "java.util.resource.GroundRef", "notifyTrafficCar", "(II)I",
      [](Object *self, const std::vector<Value> &a) {
        auto it = registrations.find(int32_t(number(a, 0)));
        if (it == registrations.end() || it->second.ground != canonical(self))
          return Value::make_int(0);
        bool enabled = number(a, 1) != 0;
        if (!enabled)
          queue(it->second, false);
        it->second.notify = enabled;
        if (enabled && it->second.visible)
          queue(it->second, true);
        return Value::make_int(1);
      });
  auto model = [](Object *self, const std::vector<Value> &a) {
    auto *p = population(self);
    auto type = model_type(object(a, 0));
    if (!p || !type)
      return Value::make_int(0);
    constexpr size_t offset = 1;
    float weight = number(a, offset);
    if (!std::isfinite(weight) || weight <= 0)
      return Value::make_int(0);
    Model m{type, weight, number(a, offset + 1), number(a, offset + 2),
            number(a, offset + 3)};
    if (!m.type)
      return Value::make_int(0);
    for (size_t i = 0; i < p->models.size(); ++i)
      if (p->models[i].type == m.type) {
        p->models[i].weight += weight;
        return Value::make_int(int32_t(i + 1));
      }
    p->models.push_back(m);
    return Value::make_int(int32_t(p->models.size()));
  };
  vm.natives().register_method(
      "java.util.resource.GroundRef", "addTrafficN",
      "(Ljava.util.resource.GameRef;IFFF)I",
      [model](Object *self, const std::vector<Value> &a) {
        return model(self, a);
      });
  vm.natives().register_method(
      "java.util.resource.GroundRef", "addTrafficP",
      "(Ljava.util.resource.GameRef;Ljava.lang.Vector3;IFFF)I",
      [](Object *self, const std::vector<Value> &a) {
        auto *p = population(self);
        auto type = model_type(object(a, 0));
        auto position = point(object(a, 1));
        float count = number(a, 2);
        if (!p || !type || !position || !std::isfinite(count) || count <= 0)
          return Value::make_int(0);
        Seed seed;
        seed.model = {type, 1, number(a, 3), number(a, 4), number(a, 5)};
        seed.position = *position;
        seed.remaining = int(std::min(count, 50.f));
        if (!seed.remaining)
          return Value::make_int(0);
        p->seeds.push_back(seed);
        return Value::make_int(seed.remaining);
      });
  vm.natives().register_method("java.util.resource.GroundRef", "delTraffic",
                               "()V",
                               [](Object *self, const std::vector<Value> &) {
                                 auto key = canonical(self);
                                 std::vector<int32_t> ids;
                                 for (const auto &e : registrations)
                                   if (e.second.ground == key)
                                     ids.push_back(e.first);
                                 for (auto id : ids)
                                   remove(id);
                                 populations.erase(key);
                                 return Value::make_void();
                               });
  vm.natives().register_method(
      "java.util.resource.GroundRef", "setTrafficCarBehaviour", "(II)V",
      [](Object *self, const std::vector<Value> &a) {
        auto it = registrations.find(int32_t(number(a, 0)));
        if (it != registrations.end() && it->second.ground == canonical(self))
          it->second.mode = int(number(a, 1));
        return Value::make_void();
      });
  vm.natives().register_method(
      "java.util.resource.GroundRef", "haltTrafficCross",
      "(Ljava.lang.Vector3;F)V",
      [&rpk](Object *self, const std::vector<Value> &a) {
        auto p = point(object(a, 0));
        if (p)
          race_halt_cross(rpk, self, *p, number(a, 1));
        return Value::make_void();
      });
  vm.natives().register_method(
      "java.util.resource.GroundRef", "haltTrafficPath",
      "(Ljava.lang.Vector3;Ljava.lang.Vector3;)V",
      [&rpk](Object *self, const std::vector<Value> &a) {
        auto x = point(object(a, 0)), y = point(object(a, 1));
        if (x && y)
          race_halt_path(rpk, self, *x, *y);
        return Value::make_void();
      });
  vm.natives().register_method("java.util.resource.GroundRef", "clearHalts",
                               "()V",
                               [](Object *self, const std::vector<Value> &) {
                                 race_clear_halts(self);
                                 return Value::make_void();
                               });
}
uint64_t race_signal_revision() { return signal_revision; }
int race_signal_at(const RoadPoint &position) {
  if (!resources)
    return -1;
  int result = -1;
  float best = 64.f;
  for (const auto &entry : populations) {
    if (!belongs(entry.first, scene_instances_world()))
      continue;
    auto graph = race_ground_roads(*resources, entry.first);
    if (!graph)
      continue;
    for (const auto &fixture : graph->signals()) {
      float d = road_distance(position, fixture.position);
      if (d < best) {
        best = d;
        result = graph->signal(fixture.crossing, fixture.branch, clock_seconds);
      }
    }
  }
  return result;
}
namespace {
// Debug menu numbers (#632).
struct TrafficStats {
  using K = dbg::Kind;
  dbg::Stat &tick = dbg::stat("Traffic/Tick", K::Time, {}, "race_traffic_tick, all phases");
  dbg::Stat &events = dbg::stat("Traffic/Tick/Script events", K::Time, {},
                                "ai_info_entertraffic and queued handleEvent calls");
  dbg::Stat &streamed = dbg::stat("Traffic/Population/Streamed cars", K::Value, "cars",
                                  "Visible cars on rails (density slider, 0 to 100)");
  dbg::Stat &streamed_cap = dbg::stat("Traffic/Population/Streamed cap", K::Value, "cars");
  dbg::Stat &racers = dbg::stat("Traffic/Population/Racers", K::Value, "cars",
                                "Visible script-registered cars (6 to 12)");
  dbg::Stat &racer_cap = dbg::stat("Traffic/Population/Racer cap", K::Value, "cars");
  dbg::Stat &police = dbg::stat("Traffic/Population/Police", K::Value, "cars");
  dbg::Stat &police_cap = dbg::stat("Traffic/Population/Police cap", K::Value, "cars");
  dbg::Stat &registered = dbg::stat("Traffic/Population/Registrations", K::Value, "cars",
                                    "Every traffic registration, hidden and pooled included");
  dbg::Stat &pooled = dbg::stat("Traffic/Population/Pooled", K::Value, "cars",
                                "Hidden cars kept for reuse (at most 128)");
  dbg::Stat &kinematic = dbg::stat("Traffic/Population/Kinematic", K::Value, "cars",
                                   "Registrations moved on their lane, out of the solver");
  dbg::Stat &hidden = dbg::stat("Traffic/Events/Hidden", K::Count, "cars",
                                "Cars hidden: over a cap, far away or on a blocked road");
  dbg::Stat &police_spawns = dbg::stat("Traffic/Events/Police spawns", K::Count, "cars");
  dbg::Stat &far_spawns = dbg::stat("Traffic/Events/Far spawns", K::Count, "cars",
                                    "Cars faded in far ahead in view");
  dbg::Stat &created = dbg::stat("Traffic/Events/Cars created", K::Count, "cars",
                                 "part_create calls: the pool was empty");
  dbg::Stat &entered = dbg::stat("Traffic/Events/Bots rejoined", K::Count, "cars");
  // The tick's phases (#656).
  dbg::Stat &setup = dbg::stat("Traffic/Tick/Setup and rejoins", K::Time, {},
                               "Clock, view, physical cars, bots rejoining traffic");
  dbg::Stat &visibility = dbg::stat("Traffic/Tick/Visibility and caps", K::Time, {},
                                    "Cars hidden over a cap, far away or on a blocked road");
  dbg::Stat &lane_cars = dbg::stat("Traffic/Tick/Lane cars", K::Time, {},
                                   "Hidden rivals, cars shown again, lane cars driven");
  dbg::Stat &following = dbg::stat("Traffic/Tick/Lane cars/Following and stops", K::Time, {},
                                   "Distance to physical cars and lane peers, stop rule");
  dbg::Stat &pose = dbg::stat("Traffic/Tick/Lane cars/Speed and lanes", K::Time, {},
                              "Speed, lane change");
  dbg::Stat &poses = dbg::stat("Traffic/Tick/Lane cars/Poses", K::Time, {},
                               "Lane poses on the worker pool, then set on the cars with their wheels");
  dbg::Stat &spawns = dbg::stat("Traffic/Tick/Spawns", K::Time, {},
                                "Seeds and streamed cars placed out of sight");
  dbg::Stat &far_time = dbg::stat("Traffic/Tick/Far spawns", K::Time, {},
                                  "Fading in street cars ahead of the player");
  dbg::Stat &police_time = dbg::stat("Traffic/Tick/Police", K::Time, {}, "Patrol spawns");
};
TrafficStats &tstats() {
  static TrafficStats s;
  return s;
}
} // namespace

void race_traffic_tick(Jvm &vm, float seconds, double elapsed_seconds) {
  if (!std::isfinite(seconds) || seconds < 0 || !resources)
    return;
  auto &stats = tstats();
  dbg::Timer tick_timer(stats.tick);
  auto lap_start = std::chrono::steady_clock::now();
  const auto lap = [&](dbg::Stat &stat) {
    const auto now = std::chrono::steady_clock::now();
    stat.add(std::chrono::duration<double, std::milli>(now - lap_start).count());
    lap_start = now;
  };
  auto phase = [](double seconds) {
    return uint64_t(seconds / 13) * 2 + (std::fmod(seconds, 13) >= 10);
  };
  auto old_phase = phase(clock_seconds);
  // Slow frames must not stretch a 13-second signal slot into minutes. The
  // caller passes elapsed time with pause/time-warp applied, independently
  // of the bounded motion step. Tests/fixed-step callers can omit it.
  if (elapsed_seconds < 0)
    elapsed_seconds = seconds;
  if (std::isfinite(elapsed_seconds) && elapsed_seconds > 0)
    clock_seconds += elapsed_seconds;
  if (old_phase != phase(clock_seconds))
    ++signal_revision;
  auto *world = scene_instances_world();
  update_view();
  occlusion_budget = 24;
  part_physical_cars(physical_cars);
  // The controlled car counts even when something else moves it (a replay,
  // a scripted placement): traffic must still give way to it.
  if (auto *player = part_controlled_chassis();
      player && std::none_of(physical_cars.begin(), physical_cars.end(),
                             [&](const PartMotion &m) { return m.car == player; }))
    if (auto *node = gameref_get(player)) {
      PartMotion motion;
      motion.car = player;
      const auto at = position(player);
      std::copy(at.begin(), at.end(), motion.position);
      std::copy(node->vel, node->vel + 3, motion.velocity);
      physical_cars.push_back(motion);
    }
  // Bots that drove back onto a lane rejoin traffic (Bot.reJoinTraffic).
  std::vector<std::pair<Object *, int32_t>> entered;
  for (const auto &request : std::exchange(enter_requests, {})) {
    auto *n = gameref_get(request.car);
    auto *g = gameref_get(request.ground);
    if (!n || n->incarnation != request.car_incarnation || !g ||
        race_traffic_pointer(request.car))
      continue;
    auto graph = race_ground_roads(*resources, g->key);
    auto *p = population(g->key);
    const auto where = position(request.car);
    auto lane = graph ? graph->traffic_project(where) : std::nullopt;
    if (!p || !lane)
      continue;
    Registration r;
    auto old = detached.find(request.car);
    const bool known = old != detached.end() &&
                       old->second.car_incarnation == request.car_incarnation &&
                       !registrations.contains(old->second.id);
    if (known) {
      r.id = old->second.id;
      r.owned = old->second.owned;
      r.notify = old->second.notify;
    } else {
      if (next_id == INT32_MAX)
        continue;
      r.id = next_id++;
    }
    if (old != detached.end())
      detached.erase(old);
    r.ground = g->key;
    r.ground_incarnation = g->incarnation;
    r.car = request.car;
    r.car_incarnation = request.car_incarnation;
    r.cruise = (15 + random() * 20) / 3.6f;
    // City still holds the car's tracker; it reads the new pointer through
    // GII_CAR_TRAFFICPTR, so no second car_add is sent.
    r.notified = r.notify;
    r.visible = true;
    r.unplaced = false;
    r.edge = lane->edge;
    r.along = lane->along;
    r.speed = std::hypot(n->vel[0], n->vel[2]);
    registrations.emplace(r.id, r);
    entered.push_back({request.car, r.id});
    stats.entered.add(1);
  }
  lap(stats.setup);
  auto *focus_car = race_population_focus();
  const auto focus = focus_car ? position(focus_car) : RoadPoint{};
  // Three populations (#620), from the density slider: 0 to 100 streamed
  // cars on rails, and apart from them, whatever the density, 6 to 12 racers
  // (script-registered cars) and 2 to 4 police patrol cars, both physical.
  // Six or more patrols in the spawn ring swarmed the player.
  constexpr int kMaxStreamed = 100, kMinRivals = 6, kMaxRivals = 12;
  constexpr int kMinPolice = 2, kMaxPolice = 4;
  const float density = host_game_options().traffic_density;
  const float share = std::isfinite(density) ? std::clamp(density, 0.f, 1.f) : 0.f;
  const int traffic_cap = int(std::round(share * kMaxStreamed));
  std::vector<void *> ground_keys;
  for (const auto &e : populations)
    ground_keys.push_back(e.first);
  for (void *key : ground_keys) {
    if (!world || !focus_car || !belongs(key, world) || seconds == 0)
      continue;
    auto graph = race_ground_roads(*resources, key);
    auto *p = population(key);
    if (!graph || !p || graph->traffic_edges().empty())
      continue;
    if (p->started < 0)
      p->started = clock_seconds;
    const bool unseen = clock_seconds - p->started > 3;
    std::vector<int32_t> ids;
    for (const auto &e : registrations)
      if (e.second.ground == key)
        ids.push_back(e.first);
    std::sort(ids.begin(), ids.end());
    float model_weight = 0, police_weight = 0;
    for (const auto &model : p->models) {
      model_weight += model.weight;
      if (model.type && model.type == police_model())
        police_weight += model.weight;
    }
    int registered = 0;
    for (auto id : ids)
      if (!registrations.at(id).owned)
        ++registered;
    // Each original addTrafficCar entry has weight one, just like upstream's
    // catalog. It does not reserve half the population ahead of road traffic.
    const int extra = int(std::round(share * (kMaxRivals - kMinRivals)));
    const int rival_cap = std::min(registered, kMinRivals + extra);
    // Patrols where the career's City runs: it declares traffic models and
    // always registers racers.
    const int police_cap = police_model() && registered > 0 && !p->models.empty()
                               ? kMinPolice + int(std::round(share * (kMaxPolice - kMinPolice)))
                               : 0;
    int visible = 0, rivals = 0, police = 0;
    for (auto id : ids) {
      auto it = registrations.find(id);
      if (it == registrations.end())
        continue;
      auto &r = it->second;
      auto *n = gameref_get(r.car);
      if (!n || n->incarnation != r.car_incarnation) {
        remove(id);
        continue;
      }
      if (r.edge >= graph->traffic_edges().size()) {
        r.edge = 0;
        r.unplaced = true;
      }
      // A distant car stays while the player can still see it.
      const auto where = position(r.car);
      const bool far = road_distance(where, focus) > (r.owned ? 220 : 380) &&
                       !(unseen && seen(r, where));
      if (r.visible &&
          ((!r.owned ? rivals >= rival_cap : r.police ? police >= police_cap : visible - rivals - police >= traffic_cap) ||
           far ||
           blocked(*p, graph->traffic_edges()[r.edge]))) {
        queue(r, false);
        r.visible = false;
        n->streamed_hidden = true;
        stats.hidden.add(1);
        // A hidden car waits on its lane, out of the solver (#620).
        if (!r.kinematic && !r.rails_only && !r.police && traffic_on_rails()) {
          part_set_external_motion(r.car, true);
          r.kinematic = true;
        }
        if (r.owned) {
          if (!part_was_hit(r.car) && pooled_cars() < kTrafficPoolSize &&
              (r.police || (r.physical_since < 0 && r.kinematic)))
            r.pooled = true;
          else
            remove(id);
          continue;
        }
        r.distant_next = 0;
      }
      if (r.visible) {
        ++visible;
        if (!r.owned)
          ++rivals;
        else if (r.police)
          ++police;
      }
    }
    lap(stats.visibility);
    // The lane cars' poses wait here and are computed together (#656). They
    // are flushed before anything that reads other cars' positions (place,
    // seen), so every read sees what the serial order gave.
    struct PendingPose {
      Registration *r;
      float at, advance;
      LanePose pose;
    };
    static std::vector<PendingPose> pending;
    pending.clear();
    const auto flush = [&] {
      if (pending.empty())
        return;
      dbg::Timer poses_timer(stats.poses);
      for (auto &job : pending)
        lane_floor_patch(*job.r, *graph, job.at);
      jobs_parallel_for(pending.size(), [&](size_t i) {
        pending[i].pose = lane_pose(*pending[i].r, *graph, pending[i].at);
      });
      for (auto &job : pending) {
        auto *node = gameref_get(job.r->car);
        if (!node)
          continue;
        const float previous_yaw = node->ypr[0];
        apply_lane_pose(*job.r, job.pose);
        const float delta = std::remainder(node->ypr[0] - previous_yaw, 6.2831853f);
        part_animate_external_wheels(
            job.r->car, job.advance,
            job.advance > .001f ? std::atan(2.5f * delta / job.advance) : 0);
      }
      pending.clear();
    };
    for (auto id : ids) {
      auto it = registrations.find(id);
      if (it == registrations.end())
        continue;
      auto &r = it->second;
      auto *n = gameref_get(r.car);
      if (!n)
        continue;
      if (!r.visible && !r.owned && clock_seconds >= r.distant_next) {
        r.distant_next = clock_seconds + 5;
        if (r.unplaced) {
          flush();
          place_rival(r, *graph, *p, focus, unseen);
        } else {
          auto near = graph->traffic_project(position(r.car));
          if (near) {
            r.edge = near->edge;
            r.along = near->along;
            r.prev_edge = r.next_edge = SIZE_MAX;
            // Coarse updates own hidden rivals only; visible chassis keep
            // physical motion. A racer placed far away has not moved yet: it
            // drives at its cruise speed. A racer hidden near the player (in
            // view, or past the cap) drives on too, rather than waiting where
            // the player left it (#711).
            advance_coarse(*graph, *p, r.edge, r.along, r.prev_edge,
                           (r.speed > 0 ? r.speed : r.cruise) * 5);
            place_far(r, *graph, r.along);
          }
        }
      }
      if (!r.visible && !r.owned && rivals < rival_cap) {
        flush();
        if (r.unplaced && !place_rival(r, *graph, *p, focus, unseen))
          continue;
        if (road_distance(position(r.car), focus) > 300 ||
            (unseen && seen(r, position(r.car))))
          continue;
        r.visible = true;
        n->streamed_hidden = false;
        publish(r, *graph, r.along);
        ++visible;
        ++rivals;
        if (!r.kinematic) {
          race_set_traffic_mode(*resources, r.car);
        }
        queue(r, true);
      }
      // A visible physical car whose Bot left it (ai_info_entertraffic,
      // leaveCar) is driven by the host again.
      if (r.visible && !r.kinematic && !race_brain_drives(r.car))
        race_set_traffic_mode(*resources, r.car);
      // A car that appeared far ahead fades in over a second (#620).
      if (n->fade < 1)
        n->fade = r.visible ? std::min(1.f, n->fade + std::max(seconds, 0.f)) : 1.f;
      // A streamed car in the solver (the first of a model, settling to learn
      // its ride height) goes back on its lane once settled, alone (#620).
      // Lane cars stay on their lanes: they meet other cars as kinematic
      // contact bodies that take the damage, so nothing switches near them.
      if (r.visible && r.owned && !r.police && !r.rails_only && traffic_on_rails()) {
        if (!r.kinematic) {
          const double held = clock_seconds - r.physical_since;
          const bool known = ride_offsets.contains(r.type);
          // Learn the model's ride height once it has settled (1.5 s on,
          // upright, hardly moving vertically).
          // Samples only on a lane, upright and steady; the median of thirty
          // that agree within 3 cm (one taken on a kerb or mid-bounce set a
          // whole model floating).
          if (!known && held >= 1.5 && std::isfinite(r.lane_clearance) && std::fabs(n->vel[1]) < .1f) {
            PartMatrix frame;
            const float now = clearance(r.car);
            const auto where = position(r.car);
            const RoadPoint heading = scene_instances_script_matrix(r.car, frame.data())
                                          ? road_normalize({-frame[8], 0, -frame[10]})
                                          : RoadPoint{};
            const auto lane = graph->traffic_project(where, &heading);
            if (std::isfinite(now) && frame[5] > .97f && lane && lane->distance < 1.f)
              r.ride_samples.push_back(now - r.lane_clearance);
            if (r.ride_samples.size() >= 30) {
              auto samples = r.ride_samples;
              std::sort(samples.begin(), samples.end());
              const float median = samples[samples.size() / 2];
              const float spread = samples[samples.size() * 9 / 10] - samples[samples.size() / 10];
              if (spread < .03f && std::fabs(median) < .3f) {
                ride_offsets[r.type] = median;
                std::printf("[traffic] ride height of model 0x%x: %+.3f m over the lane pose\n", r.type, median);
                ride_learners.erase(r.type);
              }
              r.ride_samples.clear();
            }
          }
          if (held >= 2 && (known || held >= 6))
            maybe_back_on_rails(r, *n, *graph);
        }
      }
      if (!r.visible || !r.kinematic)
        continue;
      const auto &e = graph->traffic_edges()[r.edge];
      float desired = r.cruise;
      // Hit as a contact body: it took the damage and stays where it stopped.
      if (part_take_lane_hit(r.car))
        r.hit_until = clock_seconds + 4;
      if (clock_seconds < r.hit_until) {
        desired = 0;
        r.speed = 0;
      }
      std::optional<dbg::Timer> following_timer(std::in_place, stats.following);
      // It keeps its distance behind a physical car on its lane (the player,
      // a racer, a learning car), as behind a lane peer.
      // Spacing from the models' lengths (#748): this car's front, the
      // leader's rear and a metre; 8 m between two stock cars (2 + 5 m).
      const Extent own = extent(*p, r.type);
      {
        const auto here = road_at(e.points, r.along);
        const auto ahead = road_at(e.points, std::min(e.length, r.along + 1));
        const float dx = ahead[0] - here[0], dz = ahead[2] - here[2], dl = std::hypot(dx, dz);
        if (dl > 1e-3f)
          for (const auto &other : physical_cars) {
            if (other.car == r.car || std::fabs(other.position[1] - here[1]) > 3)
              continue;
            const float rx = other.position[0] - here[0], rz = other.position[2] - here[2];
            const float along = (rx * dx + rz * dz) / dl, across = std::fabs(rx * dz - rz * dx) / dl;
            if (along > 0 && along < 35 && across < 2.2f)
              desired = std::min(desired, std::sqrt(8 * std::max(0.f, along - own.end - 2)));
          }
      }
      // The physical driver's stop rule, on the car's own lane (#620).
      float stop = 0;
      const bool halted = lane_halted(*p, *graph, r.edge, r.along, r.speed, &r, stop);
      if (halted)
        desired = std::min(desired, std::sqrt(8 * stop));
      for (const auto &entry : registrations) {
        const auto &peer = entry.second;
        if (peer.id != r.id && peer.visible && peer.ground == key &&
            peer.edge == r.edge && peer.along > r.along)
          desired = std::min(
              desired, std::sqrt(8 * std::max(0.f, peer.along - r.along - own.end -
                                                  extent(*p, peer.type).begin - 1)));
      }
      following_timer.reset();
      dbg::Timer pose_timer(stats.pose);
      r.speed += std::clamp(desired - r.speed, -4.f * seconds, .8f * seconds);
      float advance = r.speed * seconds;
      if (halted)
        advance = std::min(advance, stop);
      r.along += advance;
      if (advance == 0)
        r.speed = 0;
      // The next lane is chosen before the car reaches it, so its front axle
      // already follows that lane through the junction (#620).
      const auto open_next = [&] {
        std::vector<size_t> choices;
        for (size_t i : e.next)
          if (!blocked(*p, graph->traffic_edges()[i]))
            choices.push_back(i);
        return choices;
      };
      if (r.next_edge < graph->traffic_edges().size() &&
          blocked(*p, graph->traffic_edges()[r.next_edge]))
        r.next_edge = SIZE_MAX;
      if (r.next_edge == SIZE_MAX && e.length - r.along < r.half_base + 1)
        if (const auto choices = open_next(); !choices.empty())
          r.next_edge = choose_transition(choices, *graph);
      if (r.along > e.length) {
        if (r.next_edge == SIZE_MAX)
          if (const auto choices = open_next(); !choices.empty())
            r.next_edge = choose_transition(choices, *graph);
        if (r.next_edge == SIZE_MAX)
          r.along = e.length;
        else {
          r.along -= e.length;
          r.cleared_crossing = 0;
          r.prev_edge = r.edge;
          r.edge = r.next_edge;
          r.next_edge = SIZE_MAX;
          // Each road draws a cruise from its speed band (rural/urban).
          if (!graph->traffic_edges()[r.edge].crossing) {
            const auto band = road_speed_band(graph->traffic_edges()[r.edge].speed_group);
            r.cruise = (band[0] + random() * (band[1] - band[0])) / 3.6f;
          }
        }
      }
      pending.push_back(
          {&r, std::min(r.along, graph->traffic_edges()[r.edge].length), advance, {}});
    }
    flush();
    lap(stats.lane_cars);
    // Positioned reinsertion is a finite request, never a permanent model
    // weight.
    for (auto &seed : p->seeds)
      while (seed.remaining > 0 &&
             (seed.model.type == police_model() ? police < police_cap : visible - rivals - police < traffic_cap)) {
        auto projected = graph->traffic_project(seed.position);
        if (!projected || blocked(*p, graph->traffic_edges()[projected->edge]))
          break;
        Object *car = part_create(vm, *resources, static_cast<Object *>(key),
                                  seed.model.type, "positioned traffic");
        if (!car) {
          seed.remaining = 0;
          break;
        }
        auto id = add_car(*resources, key, car, nullptr, true);
        auto it = registrations.find(id);
        if (it == registrations.end()) {
          part_destroy(car);
          break;
        }
        auto &r = it->second;
        r.edge = projected->edge;
        r.along = projected->along;
        r.unplaced = false;
        r.visible = true;
        publish(r, *graph, r.along);
        if (auto *n = gameref_get(car))
          n->streamed_hidden = false;
        if (!r.kinematic)
          race_set_traffic_mode(*resources, car);
        queue(r, true);
        ++visible;
        police += r.police;
        --seed.remaining;
      }
    std::erase_if(p->seeds,
                  [](const Seed &seed) { return seed.remaining <= 0; });
    // Original Java model weights choose appearance; the user density bounds
    // the active host population independently, as in the v221 stream model.
    // Unseen road can run short; retry next frame rather than search on.
    // So can the ring before `unseen` holds (#660): 300 failed searches a
    // tick cost 3 to 4 ms for the first 3 seconds.
    SpawnPeers peers;
    for (int attempt = 0, misses = 0; visible - rivals - police < traffic_cap && !p->models.empty() &&
                                      attempt < traffic_cap * 3 && misses < 8;
         ++attempt) {
      const Model *selected = pick_street_model(*p, police_cap > 0);
      if (!selected)
        break;
      // Placement rejection must not construct and destroy a complete CFG
      // assembly every frame. Upstream also selects a safe spawn before it
      // creates the traffic vehicle. Keep the same search/safety budget.
      Registration candidate;
      candidate.type = selected->type;
      if (!place(candidate, *graph, *p, focus, peers, true, unseen)) {
        ++misses;
        continue;
      }
      auto id = take_pooled(key, selected->type);
      Object *car = id ? registrations.at(id).car : nullptr;
      if (!id) {
        car = part_create(vm, *resources, static_cast<Object *>(key), selected->type, "streamed traffic");
        if (!car)
          continue;
        id = add_car(*resources, key, car, nullptr, true);
      }
      auto it = registrations.find(id);
      if (it == registrations.end()) {
        part_destroy(car);
        continue;
      }
      auto &r = it->second;
      r.edge = candidate.edge;
      r.along = candidate.along;
      r.unplaced = false;
      publish(r, *graph, r.along);
      r.visible = true;
      if (auto *n = gameref_get(car)) {
        n->streamed_hidden = false;
        // A model whose ride height is not known yet settles in the solver
        // first, here, out of sight (#620).
        if (r.kinematic && !r.rails_only && traffic_on_rails() && !ride_offsets.contains(r.type)) {
          const auto learner = ride_learners.find(r.type);
          const auto other = learner == ride_learners.end() ? registrations.end()
                                                            : registrations.find(learner->second);
          if (other == registrations.end() || other->second.kinematic || !other->second.visible) {
            ride_learners[r.type] = r.id;
            take_over(r, *n);
          }
        }
      }
      if (!r.kinematic) {
        race_set_traffic_mode(*resources, car);
      }
      queue(r, true);
      ++visible;
    }
    lap(stats.spawns);
    // Police patrols (#620, #711): spread over the whole map like the
    // racers, so a city does not start with every patrol around the player.
    // Each moves coarsely along the lanes while far and is shown by a car
    // (pooled or new, up to two a tick and police_cap at once) when it comes
    // within kPatrolShow out of view. City tracks those cars by their model
    // (car_add).
    auto &patrols = p->patrols;
    // A car hidden or pooled leaves its lane position to its patrol; a car
    // removed (hit, or taken by a chase) takes its patrol with it.
    for (auto it = patrols.begin(); it != patrols.end();) {
      if (it->id) {
        auto found = registrations.find(it->id);
        if (found == registrations.end() || !found->second.police) {
          it = patrols.erase(it);
          continue;
        }
        auto &r = found->second;
        if (!r.visible || r.pooled) {
          it->edge = std::min(r.edge, graph->traffic_edges().size() - 1);
          it->along = r.along;
          it->prev_edge = SIZE_MAX;
          it->next_move = clock_seconds + 5;
          it->id = 0;
        }
      }
      ++it;
    }
    const size_t patrol_target =
        police_cap > 0 && model_weight > 0 ? patrol_count(*graph, kPatrolTraffic * police_weight / model_weight) : 0;
    if (patrols.size() > patrol_target)
      for (auto it = patrols.begin(); it != patrols.end() && patrols.size() > patrol_target;)
        it = it->id ? std::next(it) : patrols.erase(it);
    // Every patrol starts past the show radius, so none waits around the
    // player at launch; later ones (a patrol lost to a hit or a chase) also
    // out of view.
    for (size_t attempt = 0; patrols.size() < patrol_target && attempt < 2 * patrol_target; ++attempt) {
      Population::Patrol patrol;
      if (!place_anywhere(*graph, *p, focus, kPatrolShow + 40, p->patrols_seeded, patrol.edge, patrol.along))
        continue;
      patrol.speed = (15 + random() * 20) / 3.6f;
      patrol.next_move = clock_seconds + 5;
      patrols.push_back(patrol);
    }
    if (patrols.size() >= patrol_target)
      p->patrols_seeded = true;
    int made = 0;
    for (auto &patrol : patrols) {
      if (patrol.id)
        continue;
      if (clock_seconds >= patrol.next_move) {
        patrol.next_move = clock_seconds + 5;
        advance_coarse(*graph, *p, patrol.edge, patrol.along, patrol.prev_edge, patrol.speed * 5);
      }
      if (police >= police_cap || made >= 2)
        continue;
      const auto &lane = graph->traffic_edges()[patrol.edge];
      if (blocked(*p, lane) || lane.crossing)
        continue;
      const float at = std::clamp(patrol.along, 0.f, lane.length);
      const auto spot = road_at(lane.points, at);
      if (road_distance(spot, focus) > kPatrolShow || (unseen && in_view(spot, true)))
        continue;
      if (std::any_of(registrations.begin(), registrations.end(), [&](const auto &entry) {
            return entry.second.visible && road_distance(position(entry.second.car), spot) < 12;
          }))
        continue;
      auto id = take_pooled(key, police_model());
      Object *car = id ? registrations.at(id).car
                       : part_create(vm, *resources, static_cast<Object *>(key), police_model(), "streamed traffic");
      if (!car)
        break;
      if (!id)
        stats.created.add(1);
      stats.police_spawns.add(1);
      if (!id)
        id = add_car(*resources, key, car, nullptr, true);
      auto it = registrations.find(id);
      if (it == registrations.end()) {
        part_destroy(car);
        break;
      }
      auto &r = it->second;
      r.edge = patrol.edge;
      r.along = at;
      r.prev_edge = r.next_edge = SIZE_MAX;
      r.unplaced = false;
      publish(r, *graph, r.along);
      r.visible = true;
      if (auto *n = gameref_get(car))
        n->streamed_hidden = false;
      if (!r.kinematic)
        race_set_traffic_mode(*resources, car);
      queue(r, true);
      patrol.id = id;
      ++visible;
      ++police;
      ++made;
    }
    lap(stats.police_time);
    // One car every half second far ahead in view, fading in over a second
    // (#620), while the population is short: the unseen search above finds
    // nothing on open roads.
    if (unseen && visible - rivals - police < traffic_cap && !p->models.empty() && clock_seconds >= p->next_far_spawn) {
      p->next_far_spawn = clock_seconds + .5;
      Registration candidate;
      const Model *selected = pick_street_model(*p, police_cap > 0);
      if (selected)
        candidate.type = selected->type;
      // Patrols may have appeared or moved since the street search.
      SpawnPeers far_peers;
      if (selected && place(candidate, *graph, *p, focus, far_peers, true, false, true)) {
        auto id = take_pooled(key, selected->type);
        Object *car = id ? registrations.at(id).car
                         : part_create(vm, *resources, static_cast<Object *>(key), selected->type, "streamed traffic");
        if (car) {
          if (!id)
            stats.created.add(1);
          stats.far_spawns.add(1);
          if (!id)
            id = add_car(*resources, key, car, nullptr, true);
          if (auto it = registrations.find(id); it == registrations.end()) {
            part_destroy(car);
          } else {
            auto &r = it->second;
            r.edge = candidate.edge;
            r.along = candidate.along;
            r.unplaced = false;
            publish(r, *graph, r.along);
            r.visible = true;
            if (auto *n = gameref_get(car)) {
              n->streamed_hidden = false;
              n->fade = 0;
            }
            if (!r.kinematic)
              race_set_traffic_mode(*resources, car);
            queue(r, true);
            ++visible;
          }
        }
      }
    }
    lap(stats.far_time);
    stats.streamed.set(visible - rivals - police);
    stats.streamed_cap.set(traffic_cap);
    stats.racers.set(rivals);
    stats.racer_cap.set(rival_cap);
    stats.police.set(police);
    stats.police_cap.set(police_cap);
  }
  {
    size_t pooled = 0, kinematic = 0;
    for (const auto &e : registrations) {
      pooled += e.second.pooled;
      kinematic += e.second.kinematic;
    }
    stats.registered.set(double(registrations.size()));
    stats.pooled.set(double(pooled));
    stats.kinematic.set(double(kinematic));
  }
  dbg::Timer events_timer(stats.events);
  // Deliver after placement and after native entry has returned. Original City
  // creates its own TrafficTracker and marker; the host never duplicates them.
  for (const auto &[car, id] : entered) {
    if (!gameref_get(car))
      continue;
    auto *message = vm.new_string("ai_info_entertraffic " + std::to_string(id));
    script_event_emit(vm, car, nullptr, 0x10, Value::make_obj(message));
  }
  auto pending = std::move(events);
  events.clear();
  for (const auto &e : pending) {
    auto *target = gameref_get(e.target);
    if (!target || target->incarnation != e.incarnation ||
        !(target->event_mask & 0x10) || !gameref_get(e.ground) ||
        gameref_get(e.ground)->incarnation != e.ground_incarnation)
      continue;
    auto *message = vm.new_string(e.text);
    Jvm::RootScope roots(vm, [&](const GcRootVisitor &visit) {
      visit(e.target);
      visit(e.ground);
      visit(message);
    });
    vm.invoke(e.target->class_name, "handleEvent",
              "(Ljava.util.resource.GameRef;ILjava.lang.String;)V",
              {Value::make_obj(e.target), Value::make_obj(e.ground),
               Value::make_int(0x10), Value::make_obj(message)},
              false);
  }
}
} // namespace slrr
