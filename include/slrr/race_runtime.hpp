#pragma once
#include "slrr/road_routes.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>
namespace slrr {
class Jvm;
class RpkIndex;
class SectionMachine;
struct Object;
void register_race_natives(Jvm &, RpkIndex &, SectionMachine &);
struct GroundMapData;
std::shared_ptr<const RoadRoutes> race_ground_roads(const RpkIndex &,
                                                    void *ground);
// The ground native parses each map while it loads. Its traffic lights and
// exterior maps are kept for the road graph, which otherwise parses the maps
// again on the first traffic tick (#699).
void race_note_ground_map(const RpkIndex &, uint32_t map, const GroundMapData &);
void race_forget(void *key);
void race_reset();
struct RaceDriveInput {
  float throttle = 0, steer = 0, brake = 1;
  bool start = false, reverse = false;
};
bool race_brain_command(const RpkIndex &, void *brain, const std::string &);
bool race_drive_input(Object *car, const RoadPoint &position, float yaw,
                      float speed, float dt, RaceDriveInput &);
// Visible top-level cars at the start of a physics tick, in script metres.
// Brains keep their distance from these (lead-car following).
struct RacePeer {
  Object *car = nullptr;
  RoadPoint position{}, velocity{}, forward{};
  float half_length = 2.3f, half_width = .95f;
};
void race_set_peers(std::vector<RacePeer> peers);
void race_brain_forget(void *);
void race_brains_reset();
void race_set_traffic_mode(const RpkIndex &, Object *);
// True when a brain currently drives the car.
bool race_brain_drives(Object *car);
// The car a brain was given with `controllable`, or nullptr (#748).
Object *race_brain_car(void *brain);
// The scripted driver of a car, excluding the host's self-driven traffic.
void *race_car_brain(Object *car);
// Each live brain's car and the figure `renderinstance` gave it (#748).
std::vector<std::pair<Object *, Object *>> race_brain_drivers();
// The map a car drives on: its traffic registration's, else the first parent
// with a road graph.
void *race_car_ground(const RpkIndex &, Object *car);
// A car-to-car (or hard wall) impact committed to this car: a traffic driver
// brakes, settles and rejoins its lane (SLRR_rev bot.ts impact mode).
void race_note_impact(Object *car);
void register_traffic_natives(Jvm &, RpkIndex &, SectionMachine &);
// Traffic and pedestrians follow the player, or a map observer when nobody
// controls a car. Observing a car does not give it player controls.
Object *race_population_focus();
void race_set_observer(void *ground, int32_t car_id, bool add);
// Motion is bounded independently of the pause/warp-aware signal clock.
// Omit clock_seconds for callers already supplying simulation steps.
void race_traffic_tick(Jvm &, float seconds, double clock_seconds = -1);
int race_signal_at(const RoadPoint &position);
uint64_t race_signal_revision();
void race_traffic_forget(void *);
void race_traffic_reset();
// Traffic on rails (#620): cars follow their lanes without the solver until
// a physical car comes near. Off keeps every capable car in the solver (the
// physical traffic tests; SLRR_TRAFFIC_FULL_PHYSICS=1 at start-up).
void race_traffic_set_rails(bool rails);
bool race_traffic_rails();
int32_t race_traffic_pointer(Object *);
// Current streamed cars, including stopped traffic. A pointer alone can
// also name a hidden or pooled registration.
std::vector<Object *> race_visible_traffic();
// False while a race path or crossing halt closes this traffic curve.
bool race_traffic_edge_open(void *ground, size_t traffic_edge);
// A Bot returning to traffic (AI_GoToTraffic) reached a lane. The next
// traffic tick registers the car (reusing the ID remTrafficCar released) and
// sends "ai_info_entertraffic <id>" to the car's EVENT_COMMAND listeners.
void race_traffic_request_enter(Object *car, void *ground);
// Canonical, incarnation-checked map retained by the traffic registration.
void *race_traffic_ground(Object *);
// True when the car must stop for a signal, STOP line or halt. stop_distance
// receives the distance left to the stopping point (0: stop now).
bool race_traffic_halted(void *ground, const RoadPoint &position,
                         Object *car = nullptr, float *stop_distance = nullptr);
void race_halt_path(const RpkIndex &, void *, const RoadPoint &,
                    const RoadPoint &);
void race_halt_cross(const RpkIndex &, void *, const RoadPoint &, float);
void race_clear_halts(void *);
// Reuses the route queried by Java RaceSetup; a miss clears it.
std::optional<RoadRoute> race_query_route(const RpkIndex &, void *,
                                          const RoadPoint &, const RoadPoint &);
const RoadRoute *race_last_route(void *ground);
const RoadRoute *race_plot_route();
} // namespace slrr
