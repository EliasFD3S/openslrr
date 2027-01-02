#include "race_fixture.hpp"
#include "slrr/game_path.hpp"
#include <cmath>
#include <numbers>
#include <string_view>
using namespace slrr;
void spline_wait_and_arbitration() {
  RaceFixture f;
  auto *car = f.car();
  Object brain;
  gameref_upsert(&brain);
  race_brain_command(f.packs, &brain,
                     "controllable " + std::to_string(gameref_make_live(car)));
  std::ifstream in(game_path(fs::absolute("game/maps/ROC_Track/race.spl")));
  RoadPoint start;
  SLRR_REQUIRE(bool(in >> start[0] >> start[1] >> start[2]));
  gameref_set_matrix(car, start[0], start[1], start[2], 0, 0, 0);
  RaceDriveInput input;
  race_brain_command(f.packs, &brain, "AI_BeginRace 0.5");
  SLRR_REQUIRE(race_drive_input(car, start, 0, 0, .02f, input) &&
               input.throttle == 0 && input.brake == 1);
  SLRR_REQUIRE(race_brain_command(f.packs, &brain,
                                  "AI_spline 5 maps/ROC_Track/race.spl 0"));
  SLRR_REQUIRE(race_drive_input(car, start, 0, 0, .02f, input) &&
               input.throttle > 0 && input.start);
  SLRR_REQUIRE(!race_brain_command(f.packs, &brain, "AI_unknown"));
  SLRR_REQUIRE(race_drive_input(car, start, 0, 0, .02f, input) &&
               input.throttle > 0);
  race_brain_command(f.packs, &brain, "AI_suspend");
  SLRR_REQUIRE(race_drive_input(car, start, 0, 0, .02f, input) &&
               input.throttle == 0 && input.brake == 1);
  gameref_remove(&brain);
  SLRR_REQUIRE(!race_drive_input(car, start, 0, 0, .02f, input));
  part_destroy(car);
  std::puts("PASS ROC closed spline starts; countdown/suspend hold; command "
            "order and destruction");
}
void city_route_drives_and_halts() {
  RaceFixture f;
  auto *car = f.car();
  Object brain;
  gameref_upsert(&brain);
  auto graph = race_ground_roads(f.packs, &f.ground);
  SLRR_REQUIRE(graph && !graph->edges().empty());
  const auto &e = graph->edges().front();
  auto start = e.points.front(), finish = e.points.back();
  gameref_set_matrix(car, start[0], start[1], start[2], 0, 0, 0);
  race_brain_command(f.packs, &brain,
                     "controllable " + std::to_string(gameref_make_live(car)));
  std::string command = "AI_race " + std::to_string(finish[0]) + "," +
                        std::to_string(finish[1]) + "," +
                        std::to_string(finish[2]) + " 0";
  race_brain_command(f.packs, &brain, command);
  RaceDriveInput input;
  SLRR_REQUIRE(race_drive_input(car, start, 0, 0, .02f, input) &&
               input.throttle > 0);
  auto direction = race_last_route(&f.ground)->direction;
  float away = std::atan2(direction[0], direction[2]);
  SLRR_REQUIRE(race_drive_input(car, start, away, 20, .02f, input) &&
               input.throttle == 0 && input.brake > .9f &&
               std::fabs(input.steer) > .05f);
  race_brain_command(f.packs, &brain, "AI_GoToTraffic");
  race_halt_path(f.packs, &f.ground, start, finish);
  // Stopped traffic holds above native traffic's half-brake hold threshold.
  SLRR_REQUIRE(race_drive_input(car, start, 0, 0, .02f, input) &&
               input.throttle == 0 && input.brake > .5f);
  race_clear_halts(&f.ground);
  gameref_remove(&brain);
  part_destroy(car);
  std::puts("PASS city route supplies throttle; traffic respects race path "
            "exclusions");
}
void preview_bend_brakes() {
  RaceFixture f(/*load_city=*/false);
  auto *car = f.car();
  gameref_set_matrix(car, 0, 0, 0, 0, 0, 0);
  Object brain;
  gameref_upsert(&brain);
  fs::create_directory(f.root / "Tracks");
  std::ofstream(f.root / "Tracks" / "Bend.SPL")
      << "0 0 0 0 0 -1\n0 0 -30 0 0 -1\n10 0 -40 1 0 0\n40 0 -40 1 0 0\n";
  race_brain_command(f.packs, &brain,
                     "controllable " + std::to_string(gameref_make_live(car)));
  SLRR_REQUIRE(race_brain_command(f.packs, &brain, R"(AI_spline 5 tracks\bend.spl 0)"));
  RaceDriveInput input;
  SLRR_REQUIRE(race_drive_input(car, {0, 0, 0}, 0, 20, .02f, input) &&
               input.throttle == 0 && input.brake > .1f);
  for (int i = 0; i < 10; ++i)
    race_drive_input(car, {0, 0, -28}, 0, 5, .02f, input);
  SLRR_REQUIRE(std::fabs(input.steer) > .1f);
  gameref_remove(&brain);
  part_destroy(car);
  std::puts("PASS anticipation brakes before a sharp spline bend and turns at "
            "the bend");
}
void steering_across_yaw_wrap() {
  RaceFixture f(/*load_city=*/false);
  auto *car = f.car();
  Object brain;
  gameref_upsert(&brain);
  // A straight spline along +Z. Select its forward direction before
  // varying the measured yaw independently of the path.
  constexpr float pi = std::numbers::pi_v<float>;
  gameref_set_matrix(car, 0, 0, 0, pi, 0, 0);
  std::ofstream(f.root / "straight.spl") << "0 0 0 0 0 1\n0 0 100 0 0 1\n";
  race_brain_command(f.packs, &brain,
                     "controllable " + std::to_string(gameref_make_live(car)));
  SLRR_REQUIRE(race_brain_command(f.packs, &brain, "AI_spline 5 straight.spl 0"));
  RaceDriveInput input;
  for (float yaw : {pi, -pi, pi - .001f, -pi + .001f}) {
    SLRR_REQUIRE(race_drive_input(car, {}, yaw, 0, .02f, input) && input.start);
    // At rest the target is 4 m away. Its lateral component in the
    // chassis frame gives the pursuit curvature without subtracting yaws.
    const double curvature = 2 * std::sin(double(yaw)) / 4;
    const double expected = std::atan(2.7 * curvature) / .6;
    SLRR_REQUIRE(std::fabs(input.steer - expected) < 1.e-9);
  }
  // Exactly behind is a tie. Preserve the positive recovery turn even
  // when atan2 sees a negative zero in the target direction.
  SLRR_REQUIRE(race_drive_input(car, {}, 0, 0, .02f, input));
  SLRR_REQUIRE(input.steer > .05f);
  gameref_remove(&brain);
  part_destroy(car);
  std::puts("PASS pursuit steering stays accurate across the yaw wrap and recovers behind");
}
void night_finish_runout() {
  RaceFixture f;
  auto *car = f.car();
  Object brain;
  gameref_upsert(&brain);
  auto graph = race_ground_roads(f.packs, &f.ground);
  const auto &e = graph->edges().front();
  auto start = e.points.front(), finish = e.points.back();
  gameref_set_matrix(car, start[0], start[1], start[2], 0, 0, 0);
  race_brain_command(f.packs, &brain,
                     "controllable " + std::to_string(gameref_make_live(car)));
  race_brain_command(f.packs, &brain,
                     "AI_race " + std::to_string(finish[0]) + "," +
                         std::to_string(finish[1]) + "," +
                         std::to_string(finish[2]) + " 0");
  race_brain_command(f.packs, &brain, "AI_NightRace");
  RoadRoute route = *race_last_route(&f.ground);
  auto approach = road_at(route, route.length - 5);
  gameref_set_matrix(car, approach[0], approach[1], approach[2], 0, 0, 0);
  race_brain_command(f.packs, &brain, "AI_stop");
  RaceDriveInput input;
  SLRR_REQUIRE(race_drive_input(car, approach, 0, 20, .02f, input) &&
               input.brake == 0 && input.throttle == 0);
  auto previous = route.points[route.points.size() - 2];
  auto direction =
      road_normalize({finish[0] - previous[0], 0, finish[2] - previous[2]});
  RoadPoint past = finish;
  for (int k = 0; k < 3; ++k)
    past[k] += 12 * direction[k];
  SLRR_REQUIRE(race_drive_input(car, past, 0, 20, .02f, input) &&
               input.brake == 1);
  gameref_remove(&brain);
  part_destroy(car);
  std::puts("PASS night finish stop event coasts across the finish plane "
            "before braking");
}
void traffic_blocked_recovery() {
  RaceFixture f;
  f.packs.open_all();
  auto graph = race_ground_roads(f.packs, &f.ground);
  SLRR_REQUIRE(graph);
  size_t edge = 0;
  for (; edge < graph->traffic_edges().size(); ++edge)
    if (!graph->traffic_edges()[edge].crossing &&
        graph->traffic_signal(edge, 0) == -1 &&
        !graph->traffic_edges()[edge].next.empty())
      break;
  SLRR_REQUIRE(edge < graph->traffic_edges().size());
  const auto &e = graph->traffic_edges()[edge];
  RoadRoute line;
  line.points = e.points;
  auto start = road_at(line, e.length * .5f),
       next = road_at(line, e.length * .5f + 1);
  float yaw = std::atan2(-(next[0] - start[0]), -(next[2] - start[2]));
  auto *car = f.car();
  gameref_set_matrix(car, start[0], start[1], start[2], yaw, 0, 0);
  race_set_traffic_mode(f.packs, car);
  RaceDriveInput input;
  bool reverse = false;
  for (int tick = 0; tick < 200; ++tick) {
    SLRR_REQUIRE(race_drive_input(car, start, yaw, 0, .02f, input));
    if (input.reverse) {
      reverse = true;
      SLRR_REQUIRE(input.throttle > 0 && input.brake == 0);
      break;
    }
  }
  SLRR_REQUIRE(reverse);
  auto *rear = f.car();
  gameref_set_matrix(rear, start[0] + std::sin(yaw) * 5, start[1],
                     start[2] + std::cos(yaw) * 5, yaw, 0, 0);
  SLRR_REQUIRE(race_drive_input(car, start, yaw, 0, .02f, input) &&
               !input.reverse && input.brake == 1);
  part_destroy(rear);
  SLRR_REQUIRE(race_drive_input(car, start, yaw, 0, .02f, input) &&
               input.reverse && input.throttle > 0);
  race_brain_command(f.packs, car, "AI_stop");
  SLRR_REQUIRE(race_drive_input(car, start, yaw, 0, .02f, input) &&
               !input.reverse && input.brake == 1);
  part_destroy(car);
  std::puts("PASS blocked traffic physically requests reverse recovery; stop "
            "cancels it");
}
void traffic_follows_peer_and_bot_takes_over() {
  RaceFixture f;
  f.packs.open_all();
  auto graph = race_ground_roads(f.packs, &f.ground);
  SLRR_REQUIRE(graph);
  size_t edge = 0;
  for (; edge < graph->traffic_edges().size(); ++edge)
    if (!graph->traffic_edges()[edge].crossing &&
        graph->traffic_signal(edge, 0) == -1 &&
        !graph->traffic_edges()[edge].next.empty() &&
        graph->traffic_edges()[edge].length > 40)
      break;
  SLRR_REQUIRE(edge < graph->traffic_edges().size());
  const auto &e = graph->traffic_edges()[edge];
  RoadRoute line;
  line.points = e.points;
  auto start = road_at(line, e.length * .25f),
       next = road_at(line, e.length * .25f + 1);
  float yaw = std::atan2(-(next[0] - start[0]), -(next[2] - start[2]));
  RoadPoint forward{-std::sin(yaw), 0, -std::cos(yaw)};
  auto *car = f.car();
  gameref_set_matrix(car, start[0], start[1], start[2], yaw, 0, 0);
  race_set_traffic_mode(f.packs, car);
  RaceDriveInput input;
  SLRR_REQUIRE(race_drive_input(car, start, yaw, 5, .02f, input) &&
               input.throttle > 0);
  // A stopped car 7 m ahead holds the driver; it does not ram it.
  Object lead;
  RacePeer peer;
  peer.car = &lead;
  peer.forward = forward;
  for (int k = 0; k < 3; ++k)
    peer.position[k] = start[k] + 7 * forward[k];
  race_set_peers({peer});
  SLRR_REQUIRE(race_drive_input(car, start, yaw, 5, .02f, input) &&
               input.throttle == 0 && input.brake > .9f);
  SLRR_REQUIRE(race_drive_input(car, start, yaw, 0, .02f, input) &&
               input.throttle == 0 && input.brake > .5f && !input.reverse);
  race_set_peers({});
  // The queued driver reacts .5-1.5 s after the way clears (bot.ts).
  int waited = 0;
  while (race_drive_input(car, start, yaw, 0, .02f, input) &&
         input.throttle == 0 && waited < 100)
    ++waited;
  SLRR_REQUIRE(input.throttle > 0 && waited >= 24 && waited < 80);
  // A Bot adopting the streamed car (City's woken police scout) replaces
  // the host traffic driver.
  Object brain;
  gameref_upsert(&brain);
  race_brain_command(f.packs, &brain,
                     "controllable " + std::to_string(gameref_make_live(car)));
  race_brain_command(f.packs, &brain, "AI_suspend");
  SLRR_REQUIRE(race_drive_input(car, start, yaw, 0, .02f, input) &&
               input.throttle == 0 && input.brake == 1);
  gameref_remove(&brain);
  SLRR_REQUIRE(!race_drive_input(car, start, yaw, 0, .02f, input));
  part_destroy(car);
  std::puts("PASS traffic waits behind a stopped car; a Bot's controllable "
            "replaces the traffic driver");
}
void road_speed_zones() {
  RaceFixture f;
  auto graph = race_ground_roads(f.packs, &f.ground);
  SLRR_REQUIRE(graph);
  int groups[2] = {0, 0};
  for (const auto &e : graph->traffic_edges()) {
    if (e.crossing || e.speed_group < 0 || e.next.empty())
      continue;
    ++groups[e.speed_group];
    RoadRoute line;
    line.points = e.points;
    const auto middle = road_at(line, e.length * .5f);
    const float limit = graph->speed_limit(middle);
    // The nearest curve may be a neighbouring lane of the other group.
    SLRR_REQUIRE(std::fabs(limit - 100 / 3.6f) < 1e-3f ||
                 std::fabs(limit - 35 / 3.6f) < 1e-3f);
  }
  SLRR_REQUIRE(groups[0] + groups[1] > 0);
  auto start = graph->traffic_edges().front().points.front();
  SLRR_REQUIRE(graph->speed_limit({start[0], start[1] + 500, start[2]}) == -1);
  std::printf("PASS road speed zones: %d rural and %d urban lanes; off-road -1\n",
              groups[0], groups[1]);
}
auto game_commands(RaceFixture &f) {
  return [&f](Object &to, const std::string &line) {
    f.registry.invoke("java.util.resource.GameRef", "queueEvent",
                      "(Ljava.util.resource.ResourceRef;ILjava.lang.String;)V",
                      &to,
                      {Value::make_obj(nullptr), Value::make_int(0x10),
                       Value::make_obj(f.vm.new_string(line))});
  };
}
void race_parameters_control_braking_and_corner_speed() {
  RaceFixture f(/*load_city=*/false);
  const auto command = game_commands(f);
  Object brain, other;
  gameref_upsert(&brain);
  gameref_upsert(&other);
  auto *car = f.car(), *rival = f.car();
  std::ofstream(f.root / "straight.spl") << "0 0 0 0 0 -1\n0 0 -40 0 0 -1\n";
  const auto start = [&](Object &driver, Object *vehicle) {
    command(driver, "controllable " + std::to_string(gameref_make_live(vehicle)));
    command(driver, "AI_level 1");
    command(driver, "AI_BeginRace 0.5");
    command(driver, "AI_spline 5 straight.spl 0");
  };
  const auto drive = [](Object *vehicle, float yaw, float speed) {
    RaceDriveInput input;
    SLRR_REQUIRE(race_drive_input(vehicle, {}, yaw, speed, .02f, input) && input.start);
    return input;
  };
  // ROC sets its pair before the countdown. At 20 m/s, 40 m remaining
  // requires at least 5 m/s^2 to stop. Changing only the first value
  // flips the pedal choice without discarding the current spline.
  command(brain, "AI_params  8.1 0.36");
  start(brain, car);
  start(other, rival);
  SLRR_REQUIRE(drive(car, 0, 20).throttle > .9f);
  SLRR_REQUIRE(drive(rival, 0, 20).brake > .6f);
  command(brain, "AI_params 4.0 0.36");
  SLRR_REQUIRE(drive(car, 0, 20).brake > .6f);
  // Same line at a heading error: the steering arc limits speed first.
  const float low = drive(car, .45f, 8).brake;
  command(brain, "AI_params 4.0 0.42");
  const float high = drive(car, .45f, 8).brake;
  SLRR_REQUIRE(high > .2f && high < low - .1f);
  for (auto *bad : {"AI_params", "AI_params 8", "AI_params 8 bad", "AI_params 8 0",
                    "AI_params -8 .5", "AI_params 8 nan", "AI_params 1e40 1",
                    "AI_params 8 .5extra"}) {
    command(brain, bad);
    SLRR_REQUIRE(drive(car, 0, 20).brake > .6f);
    SLRR_REQUIRE(drive(car, .45f, 8).brake == high);
  }
  // The police car in TestTrack uses a pair well outside the ROC range.
  command(brain, "AI_params 50.0 50.35");
  SLRR_REQUIRE(drive(car, .45f, 8).throttle > .9f);
  command(brain, "leave");
  SLRR_REQUIRE(!race_brain_car(&brain));
  start(brain, car);
  SLRR_REQUIRE(drive(car, 0, 20).brake > .6f);
  gameref_remove(&brain);
  gameref_remove(&other);
  part_destroy(car);
  part_destroy(rival);
}
void observers_focus_population() {
  RaceFixture f(/*load_city=*/false);
  f.ground.class_name = "java.util.resource.GroundRef";
  f.controller.class_name = "java.io.Controller";
  gameref_upsert(&f.controller);
  auto command = game_commands(f);
  auto id = [](Object *car) { return std::to_string(gameref_make_live(car)); };
  SLRR_REQUIRE(race_population_focus() == nullptr);
  auto *first = f.car(), *second = f.car();
  command(f.ground, "obs_add " + id(first) + "x");
  command(f.ground, "obs_add " + id(first) + " " + id(second));
  command(f.ground, "obs_add " + id(&f.controller));
  command(f.controller, "obs_add " + id(first));
  SLRR_REQUIRE(race_population_focus() == nullptr);
  command(f.ground, "obs_add " + id(first));
  SLRR_REQUIRE(race_population_focus() == first && !part_controlled_chassis());
  // Releasing a script handle does not release the car. Taking the car out
  // of this ground suspends observation until it returns.
  Object handle;
  SLRR_REQUIRE(gameref_bind_alias(&handle, first));
  command(f.ground, "obs_add " + id(&handle));
  gameref_remove(&handle);
  SLRR_REQUIRE(race_population_focus() == first);
  gameref_set_parent(first, &f.world);
  SLRR_REQUIRE(race_population_focus() == nullptr);
  gameref_set_parent(first, &f.ground);
  SLRR_REQUIRE(race_population_focus() == first);
  for (const char *bad : {"", " car", " 0", " -1", " 2147483647", " 99999999999"})
    for (const char *verb : {"obs_add", "obs_rem"}) {
      command(f.ground, std::string(verb) + bad);
      SLRR_REQUIRE(race_population_focus() == first);
    }
  // Adding a car twice registers it once.
  command(f.ground, "obs_add " + id(second));
  command(f.ground, "obs_add " + id(second));
  SLRR_REQUIRE(race_population_focus() == second);
  command(f.ground, "obs_rem " + id(second));
  SLRR_REQUIRE(race_population_focus() == first);
  // A destroyed car stops observing without obs_rem; its old ID stays dead.
  const auto stale = id(second);
  command(f.ground, "obs_add " + stale);
  SLRR_REQUIRE(race_population_focus() == second);
  part_destroy(second);
  SLRR_REQUIRE(race_population_focus() == first);
  command(f.ground, "obs_add " + stale);
  command(f.ground, "obs_rem " + stale);
  SLRR_REQUIRE(race_population_focus() == first);
  // A newer observer on another world's map counts only while it is active.
  Object other_world, other_ground;
  other_ground.class_name = f.ground.class_name;
  gameref_upsert(&other_world, GameRefKind::Dummy)->flags = kWorldTreeRoot;
  gameref_set_parent(&other_ground, &other_world);
  auto *away = part_create(f.vm, f.packs, &other_ground, f.car_type, "away car");
  SLRR_REQUIRE(away);
  command(other_ground, "obs_add " + id(away));
  SLRR_REQUIRE(race_population_focus() == first);
  scene_instances_select(&other_world, nullptr, false);
  SLRR_REQUIRE(race_population_focus() == away);
  command(other_ground, "obs_rem " + id(away));
  SLRR_REQUIRE(race_population_focus() == nullptr);
  scene_instances_select(&f.world, nullptr, false);
  SLRR_REQUIRE(race_population_focus() == first);
  part_destroy(away);
  gameref_remove(&other_ground);
  gameref_remove(&other_world);
  // The driven car comes first and need not be an observer.
  auto *driven = f.car();
  command(f.controller, "controllable " + id(driven));
  command(f.ground, "obs_add " + id(first));
  SLRR_REQUIRE(race_population_focus() == driven &&
               part_controlled_chassis() == driven);
  command(f.controller, "leave " + id(driven));
  SLRR_REQUIRE(race_population_focus() == first && !part_controlled_chassis());
  command(f.ground, "obs_rem " + id(first));
  SLRR_REQUIRE(race_population_focus() == nullptr);
  command(f.ground, "obs_add\t" + id(first) + " ");
  SLRR_REQUIRE(race_population_focus() == first);
  race_traffic_reset();
  SLRR_REQUIRE(race_population_focus() == nullptr);
  part_destroy(driven);
  part_destroy(first);
  std::puts("PASS map observers focus the population of their active world; the "
            "driven car comes first");
}
void brain_follow_camera() {
  RaceFixture f(/*load_city=*/false);
  auto command = game_commands(f);
  Object brain, other, ref, camera, player;
  gameref_upsert(&brain);
  gameref_upsert(&other);
  auto *cam = gameref_upsert(&camera, GameRefKind::Camera);
  cam->type_id = 0x33;
  gameref_set_parent(&camera, &f.ground);
  auto *car = f.car(), *rival = f.car();
  auto owner = [&](Object *vehicle) {
    return f.registry.invoke("java.util.resource.GameRef", "getInfo", "(II)I",
                             vehicle, {Value::make_int(24), Value::make_int(0)}).v.i;
  };
  const int32_t ground_id = gameref_make_live(&f.ground);
  const int32_t car_id = gameref_make_live(car), rival_id = gameref_make_live(rival);
  const auto bind = "camera " + std::to_string(gameref_make_live(&camera));
  SLRR_REQUIRE(owner(car) == ground_id);
  // TrackScene asks for the owner before the race starts and sends the
  // camera command through a new GameRef pointing to that owner.
  command(brain, "controllable " + std::to_string(car_id));
  const auto *driver = gameref_find_live(owner(car));
  SLRR_REQUIRE(driver && driver->key == &brain);
  command(brain, "AI_stop");
  SLRR_REQUIRE(owner(car) == driver->live_id);
  SLRR_REQUIRE(gameref_bind_alias(&ref, driver->key));
  cam->angle_gain = cam->angle_rate = 1;
  command(ref, bind);
  SLRR_REQUIRE(cam->follow_vehicle == car_id && !part_controlled_chassis());
  SLRR_REQUIRE(!cam->angle_gain && !cam->angle_rate);
  command(ref, "camera bad");
  command(ref, "camera 0x");
  command(ref, "camera " + std::to_string(rival_id));
  SLRR_REQUIRE(cam->follow_vehicle == car_id);
  // A scripted chase shot uses this same camera. It must not be treated
  // as a follow variant when mainloop reads cameraMode.
  cam->follow_variant = 3;
  command(camera, "move " + std::to_string(rival_id) + " 0,1,0 0.01 0,0,-8");
  command(camera, "look " + std::to_string(car_id) + " 0,0,-1");
  SLRR_REQUIRE(!cam->follow_vehicle && !cam->follow_variant &&
               cam->camera_attached && cam->move_id == rival_id && cam->look_id == car_id);
  command(ref, bind);
  SLRR_REQUIRE(cam->follow_vehicle == car_id && !cam->camera_attached && !cam->aim_look);
  command(other, "controllable " + std::to_string(rival_id));
  command(other, bind);
  command(ref, "camera 0");
  SLRR_REQUIRE(cam->follow_vehicle == rival_id);
  command(other, "camera 0");
  SLRR_REQUIRE(!cam->follow_vehicle);

  // A player takeover has priority even if the AI still knows its car.
  f.controller.class_name = "java.io.Controller";
  gameref_upsert(&f.controller);
  player.fields["controller"] = Value::make_obj(&f.controller);
  f.vm.set_static("java.game.GameLogic", "player", Value::make_obj(&player));
  command(ref, bind);
  command(f.controller, "controllable " + std::to_string(car_id));
  command(f.controller, bind);
  command(ref, "camera 0");
  SLRR_REQUIRE(owner(car) == gameref_make_live(&f.controller) && cam->follow_vehicle == car_id);
  command(f.controller, "leave " + std::to_string(car_id));
  command(ref, bind);
  gameref_remove(&ref);
  SLRR_REQUIRE(cam->follow_vehicle == car_id);
  gameref_remove(&brain);
  SLRR_REQUIRE(!cam->follow_vehicle && owner(car) == ground_id);
  race_set_traffic_mode(f.packs, car);
  SLRR_REQUIRE(owner(car) == ground_id);
  command(other, bind);
  command(other, "leave " + std::to_string(car_id));
  int native_key = 0;
  command(other, "leave " + std::to_string(gameref_make_live(&native_key)));
  gameref_remove(&native_key);
  SLRR_REQUIRE(cam->follow_vehicle == rival_id && race_brain_car(&other) == rival);
  SLRR_REQUIRE(race_brain_command(f.packs, &other, "leave"));
  SLRR_REQUIRE(!cam->follow_vehicle && owner(rival) == ground_id);
  command(other, "controllable " + std::to_string(rival_id));
  command(other, bind);
  command(other, "leave " + std::to_string(rival_id));
  SLRR_REQUIRE(!cam->follow_vehicle && owner(rival) == ground_id);
  command(other, "controllable " + std::to_string(car_id));
  command(other, bind);
  command(other, "controllable " + std::to_string(rival_id));
  SLRR_REQUIRE(!cam->follow_vehicle && owner(car) == ground_id);
  command(other, bind);
  race_brains_reset();
  SLRR_REQUIRE(!cam->follow_vehicle && owner(rival) == ground_id);
  command(other, "controllable " + std::to_string(rival_id));
  command(other, bind);
  part_destroy(rival);
  SLRR_REQUIRE(!cam->follow_vehicle);
  part_destroy(car);
  std::puts("PASS script camera follows the AI owner until a staged shot or handoff");
}
int main(int argc, char **argv) {
  if (argc > 1 && std::string_view(argv[1]) == "--synthetic") {
    const standalone::Test tests[] = {preview_bend_brakes, steering_across_yaw_wrap,
                                      race_parameters_control_braking_and_corner_speed,
                                      observers_focus_population, brain_follow_camera};
    return standalone::run("race_brain", tests);
  }
  const standalone::Test tests[] = {road_speed_zones,
      traffic_blocked_recovery, spline_wait_and_arbitration,
      city_route_drives_and_halts, preview_bend_brakes, steering_across_yaw_wrap,
      night_finish_runout, race_parameters_control_braking_and_corner_speed,
      traffic_follows_peer_and_bot_takes_over, observers_focus_population, brain_follow_camera};
  return standalone::run("race_brain", tests);
}
