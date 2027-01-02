# Traffic and races: remaining-work audit (#197)

**Partial implementation; not full #197 gameplay acceptance.** This audit starts
from OpenSLRR `d1c719d18d6e76db0f3d6b2a8ff54b44a820bdfd`. The accompanying
shared-contact change adds native/mechanical chassis pairs and all-car movable
body contacts, with actual impulse data for damage/detachment. It also keeps
static-world contact/damage active for released driverless cars, including
existing distance accumulation and controlled-car cockpit response.
Complete traffic behavior, audio parity, driver seating and day/night/ROC
acceptance remain outstanding. Keep #197 open.

## Repeated spawn searches (#713)

When the nearby roads were full, each attempted placement reread the
same world transforms and vehicle lengths. The street search now saves
the visible positions and model reaches until a placement succeeds or
the excluded car changes. Each candidate still tests its own reach
against every peer, with at least 12 m of clearance. A new tick, a
different ground or the far search after patrol updates starts fresh.
This keeps the existing random draws, retries and visibility checks.

The pooled-car fixture checks spacing and registration IDs on a single
refill. The stock ValoCity daylight and night replays kept every recorded
simulation fingerprint over 60 seconds, including the initial state.

## Reference and evidence boundaries

Refreshed through GitHub on 19 November 2026 (UTC):

- SLRR_rev `v221`: `7441a697f3b7b2d0ff7ddbe3f20f2e29a03165aa`.
- SLRR_rev `traffic`: `bea8ce06eabef78ad0c25dde00e17a48765199b5` (unchanged).

The implementation comparisons below use the refreshed v221 source, not the old
`88130b3` snapshot. These are upstream gameplay models, not recovered original
MWM behavior. They are not permission to transplant Three.js/WebAudio/worker
ownership. The installed MWM `Bot.java` was also inspected: `enterCar` sends
`renderinstance` before `controllable`; `followCar`/`stopCar` use AI_follow;
`startRace` and `followSplineTrack` include an opponent ID.

Reported visual/audio defects remain reports unless a cause is established
below. Source evidence proves an omitted path, not its complete contribution to
a particular playtest. Prior fixture results in
[shared-races.txt](../../assets/validation/shared-races.txt) are historical, not new
validation of this revision.

## Contacts and motion: baseline findings at d1c719d

| Scenario | Current implementation and evidence | Consequence |
| --- | --- | --- |
| Physical AI versus static walls/buildings/floor | `src/resources/part_runtime.cpp:configure_drive` feeds native or mechanical controls into the same VehicleDynamics; `advance_chassis_tick` advances terrain/suspension and calls `collide_chassis` for released, driven cars. | Not every environment contact is absent. A solver call alone still does not establish correct visible movement. |
| Released/coasting car without Controller or brain | `configure_drive` clears torque/native drive then returns for an unowned car. The old wall-response gate required torque, native drive or a lost engine. | The body continued integrating while static wall response was skipped. The local fix gates response on `physics_released`, independently of its driver. Unreleased catalog placement stays outside that path. |
| Player/AI and AI/AI | `collide_chassis` queries static scene shapes/triangles only. `src/resources/scene_instances.cpp:scene_instances_prepare_physics` excludes vehicle materials. `src/physics/vehicle_dynamics.cpp:VehicleDynamics::step` receives terrain, not a peer-car set. | No chassis/chassis contact production exists. Changing a collision-category flag cannot create equal/opposite pair response. Adding car meshes to the static cache would instead create immovable obstacles and self-contact risks. |
| AI versus movable map props/free PhysicsRef bodies | `part_add_dynamic_native` assigns the controlled car as carrier; `advance_loose_panels` rebinds map props to that car, and `advance_free_bodies` likewise selects only the controlled car. Dynamic bodies are excluded from the static scene cache. | AI can wake a prop through its static-scene query but does not receive a dynamic contact with that promoted prop. This needs an all-vehicle contact owner, not another static collider. |
| Unsupported native chassis | `src/resources/traffic_runtime.cpp:add_car` selects external motion when there is no Part chassis or not exactly four CFG wheels; `race_traffic_tick` then publishes poses, and `advance_chassis_tick` skips external motion. | Transform-driven fallback remains real, including unsupported wheel counts. It must not be mistaken for native four-wheel spring/tyre motion or presented as full physical parity. |

### Why a shared-contact port is not a local enable switch

`SLRR_rev:src/engine/vehicle-physics-world.ts` advances full cars on a shared
substep schedule and resolves each unordered pair once. Its
`SLRR_rev:src/engine/vehicle-pair-test.ts:vehiclePairContact` computes two-body effective
mass and contact impulse; the world applies mass-weighted separation.
`SLRR_rev:src/engine/race-driver.ts:raceTrafficContact` passes opposite impulses to the
full-car and traffic impact owners.

At the baseline, OpenSLRR already had a two-body `RigidBody::contact` primitive,
but callers did not produce car pairs. Its `VehicleDynamics::Impact` carried
only point, normal and speed.
`src/resources/part_runtime.cpp:damage_wheel_mounts` and `damage_engine_mount`
use `src/physics/wheel_mount.cpp:contact_impulse_energy`, which assumes a body
hitting an immovable wall. `pre_contact_velocity` reconstructs velocity under
the same assumption. Passing the full relative closing speed to both cars would
miscompute mount damage and detached-engine velocity even if momentum response
looked plausible.

A faithful port therefore needs coordinated changes to the vehicle-step/contact
ownership and the impact-data contract consumed by chassis damage, mount failure
and detachment, together with replacing the controlled-car-only dynamic-body
selection. Player driving, mechanical/native AI, released parked cars and loose
bodies are all callers/participants. Appending a pair pass after already
published per-car ticks or treating a moving car as static does not preserve the
upstream state/ownership contract. The coordinated implementation below follows that ownership change instead of
silently replacing it with a collision-filter toggle.

## Shared-contact implementation

- The existing 60 Hz host accumulator/control API is preserved. Every accepted
  host tick now advances all cars on the same two 120 Hz substeps; each unordered
  pair resolves once before final body/wheel publication. World, full ancestor
  visibility and incarnation checks exclude hidden/recycled/other-world cars.
- `src/physics/vehicle_contacts.cpp` reuses validated OBB SAT, reciprocal contact
  points and two-body effective inertia. Equal/opposite impulses and capped,
  inverse-mass separation follow the pinned upstream host model. A bounded
  translational sweep is an OpenSLRR extension; it holds current orientations,
  uses at most 64 samples and is not exact rotational/grazing CCD.
- Existing wall-impact callers keep their default contract. Pair damage carries
  actual normal impulse and each participant's pre-impact rigid motion. Legacy
  deformation/wear severity is translated to the participant's equivalent wall
  speed, rather than applying full pair-relative speed twice. Mount energy uses
  the actual impulse; engine detachment retains the first queued pre-hit motion.
- Sleeping parked cars may be woken by contact without acquiring a driver.
  Scripted relocation/park remains authoritative even after prior simulation;
  passive bodies are refreshed rather than republishing stale solver poses.
- Promoted map props, detached assemblies and free PhysicsRef bodies query all
  relevant active cars. Their old carrier is retained only for temporary
  freshly detached engine exit-ignore, not contact ownership. Sleep/reach and
  native-prop demotion consider all cars. Damage/wake events commit only after
  the loose/free body's finite step succeeds; numerical faults remain local.
- Chassis contacts use conservative chassis OBBs, not individual body-panel
  meshes. Loose bodies keep their existing authored-mesh-versus-car path; since
  #336 they collide with one another as boxes (`sim_body_pairs`), and lane
  traffic wakes and pushes props. Unsupported non-four-wheel traffic still uses
  external motion. The full upstream impact/recovery/queue policy is not added
  by this contact change.

## Presentation and audio

- **Police completeness is not yet reproduced.** Installed
  `cars/misc/Police.rpk:0x6` resolves to the native Police_V3 chassis. Its CFG
  lists nine stock body/siren parts with matching mount slots; the referenced
  native child resources exist. `src/resources/part_runtime.cpp:part_create`
  calls `install_cfg_stock` for native vehicles, and the generic slot matcher
  installs compatible stock parts recursively. This is evidence against
  declaring the whole stock-assembly path missing, not proof of a complete
  rendered police car. A police-specific runtime assembly/material/ownership
  comparison is still required. Upstream `SLRR_rev:docs/java-traffic-models.md` records
  assembling Police as well as the regular traffic catalog.
- **Mechanical AI audio is not globally disabled.**
  `src/resources/part_runtime.cpp:part_physics_advance` updates engine audio for
  every car record, not only the controlled car. The real SfxTables and RPM/load
  path must be checked in a script-loaded reproduction before attributing all
  missing sounds to ownership.
- **Native traffic engine loop (host model).**
  `src/resources/part_runtime.cpp:update_traffic_engine_audio` gives every
  released native car (traffic, fake racers) a loop from the three
  `cars/traffic/sounds/engines/diesel_5.0L` samples, cross-faded by an RPM
  modelled from speed through a stepped gearbox. The gain falls with the
  distance to the world camera; the loop is a placed voice at the car's body
  with its velocity (#390), so the host pans it, adds Doppler and the
  environment reverb while keeping this gain law (`attenuate = false`). Pitch follows
  the CFG mass plus a stable per-car offset, so heavy and light cars differ.
  The CFG `sfx_loop` (`PartConfig::sfx_loop`; Erbilac and Wagon, a radio
  music loop) plays as that car's own loop within 40 m. Only the four nearest
  cars within 80 m hold voices. This is a host fallback modelled on upstream
  `SLRR_rev:src/audio/traffic-audio.ts`, not vehicle-specific SfxTable parity; the
  Police main CFG has no loop of its own.
- **Racer seating is explicitly omitted.**
  `src/resources/race_brain.cpp:race_brain_command` accepts `renderinstance`
  without retaining its render ID. `src/resources/part_runtime.cpp:pose_driver`
  seats only the controlled car. Upstream
  `SLRR_rev:src/render/java-vehicles.ts` resolves the brain's render and binds it for a
  mechanical vehicle; it explicitly leaves native-only fake racers unseated.
  Thus visible drivers in fake racers cannot be claimed as an existing upstream
  mechanic. A local pending-render/seat binding can reuse general seating, but
  must not reuse the player's world-wide same-type duplicate masking: multiple
  independent racers can share a character type. Java retains render ownership,
  and the pre-controllable command order and teardown need coverage.
- **Lamp support is not AI lamp behavior.**
  `src/resources/part_runtime.cpp:part_lamp_lit` currently exposes night-running
  light state (flag 4), not independent brake/reverse/indicator control.
  Upstream `SLRR_rev:src/render/traffic-lamps.ts` has steering-derived indicator state,
  blinking and brake/reverse channels; its documented indicator policy is not
  predictive route/lane-change intent. This distinction matters before claiming
  the requested indicator port complete.

## Traffic, signals and race policy

| Requested area | Finding / remaining work |
| --- | --- |
| Full traffic Bot | Upstream `SLRR_rev:src/engine/bot.ts` contains impact/settle/recover/reverse/ram modes, oriented-hull following, queue restart hysteresis/delay, junction clearance and a per-yellow-phase decision. The host has a subset: its `followingSpeed` corridor (#324, along the planned path) for physical traffic and pursuers, eased stops at signals and halts, a held brake when stopped, a distance-based yellow/red commit, rate-limited pedals, reverse recovery, and (also #324) impact/settle, ram after 60 s stuck and the .5-1.5 s queue reaction delay. Oriented-hull following and junction-clearance reverse are not ported. |
| Route branches / lanes / speed groups | Since #324 the physical `race_brain.cpp` driver keeps a plan of committed curves (a route cursor) and chooses branch then lane at each exit, avoiding closed curves, like upstream and the external/coarse path. The host also ports upstream's blended safe lane change and urban/rural speed groups (cruise drawn from 15-35 or 60-100 km/h after each junction). |
| Signals / signs | Shared lamp/driver phases and missing-lamp STOP already exist. Upstream `traffic-control.ts` has explicit signal/STOP/YIELD fixture rules; STOP/YIELD waits are themselves a simplified host policy without crossing-traffic checks. Host fixture production remains trlight-only. Do not infer sign identities from arbitrary numbered decorative resources. Repeated approach-specific cycles and pause/resume still need actual game validation. |
| Population / streaming | Host count scale, radii, rounding and initial candidate rules are documented policies. After the first fill, cars neither appear nor recycle inside the world camera's view cone (#324). Spawn candidates and recycled/reshown cars inside the cone get a scene occlusion ray (twelve a tick, rechecked every 1.5 s per car); past that budget a point counts as seen. Upstream `traffic-stream.ts` also checks oriented size/velocity-based spawn safety. Neither implementation is an original-game population oracle. |
| Police / pursuit | Upstream `SLRR_rev:docs/traffic-java-bridge.md` explicitly leaves police wake/follow/horns/drivers/reinsertion chase flow incomplete; source does not implement the MWM AI_follow/AI_GoToTraffic/AI_GoToTarget commands. Host follow behavior is an extension (#324): remTrafficCar keeps the woken car, the Bot's brain replaces the traffic driver, the offset is in the player's frame and getRouteLength is direct for nearby cars, so City's chase, PULL OVER message and fine run. A scout sent back to traffic is registered again with its old ID once it drives along a lane and receives `ai_info_entertraffic`. Off-road targets are chased directly, turning up to 75° round an obstacle a scene ray finds. Car-to-car and hard world impacts reach City as EVENT_COLLISION, and a chasing scout reports GIR_CAT_VEHICLE. |
| AI fields / splines | Behavior mode and trailing model values are stored without tuning. The host parses AI_spline width but does not translate width/key speed metadata/opponent ID into driving policy; AI_race's opponent ID is not used. Refreshed upstream has no AI_spline/AI_params implementation to port. Original Bot command text confirms argument order, not native semantics. |
| Day/night/ROC | Existing route/physics fixtures do not exercise the complete challenge, meeting, countdown, result and return state machines. Native registrations or a reached ROC gate are not those flows' acceptance. Preserve the consolidated issue's unchecked gameplay items. |

## Traffic on rails, kinematic contacts (#620)

With city traffic at its maximum (`perf_baseline.ps1 -Traffic 1`, about 100
cars), the recorded Valo City drive ran at 40 FPS against 181 without
traffic. Physics waited 22 ms a frame: every traffic car ran the player's
solver at 1000 Hz (suspension raycasts, contacts, pair contacts) with only its
tyres simplified (`native_traffic`), on the player's physics thread.

**Rails.** Every traffic car now follows its lane without the solver.
`add_car` puts it in external motion. The kinematic path that already moved
unsupported chassis drives it: cruise speed band, following distance, lane
choice at junctions, `publish` onto the floor, and `part_animate_external_wheels`.
Its stops use `lane_halted`, the stop rule taken out of
`race_traffic_halted`, so a car on rails and the physical driver obey the same
signals, closed crossings and missing-lamp STOP (stop, wait 5 s, go).

**Lane pose.** `publish` sets the body from the lane:
- **Heading.** It runs from the lane point half a wheelbase behind to the
  point half a wheelbase ahead, continued onto the previous lane and the next
  one, which the car chooses before it reaches the junction. Taking the
  heading from a quarter metre of polyline turned the cars in a step at each
  lane point (every 1.5 m), and a long bus swept wrongly through its turns.
- **Tilt.** The body sits on the least-squares plane of the floor under its
  four wheels. On a slope or camber a level body left the downhill wheels in
  the air.
- **Ride height.** `park_chassis` sags each spring linearly under its share of
  the weight, and the solver settles higher (0.836 against 0.950 m over the
  floor on the Taxi). The first car of a model settles in the solver right
  after it spawns, out of sight, one car per model at a time. The difference
  then lifts every car of that model on its lane (`ride_offsets`). It is the
  median of 30 samples taken on a lane, upright and steady, kept only when
  they agree within 3 cm and stay under 30 cm: a single sample taken on a
  kerb set a whole model floating. On the drive the models learnt +0.006 to
  +0.016 m, and the test Taxi +0.114 m.

**Kinematic contact bodies.** A streamed car never switches to the solver.
An earlier version handed a car to physics when a physical car came near. That
gave a small bump as the car switched, and physics for a nearby car added
nothing a deformable obstacle does not give.

`prepare_batch` now lists every car in external motion as a kinematic
`SimCar`:
- **Contact body.** Its body is configured once (`dynamics_configure` keeps a
  per-file cache of chassis bounds), posed from the lane each tick and moved
  along its lane velocity each step.
- **Contacts.** The pair loop resolves its contacts as if it weighed a thousand
  times more, then restores its pose and velocity. The other car bounces off,
  and two kinematic cars ignore each other.
- **Damage.** The impact still damages it (`damage_chassis`) and sets
  `lane_hit`. Traffic reads that flag (`part_take_lane_hit`) and stops the
  car on its lane for 4 s.
- **Commit.** `commit_batch` never writes a kinematic car back.

A lane car also keeps its distance behind a physical car on its lane (within
35 m ahead and 2.2 m across), as behind a lane peer.

`part_take_over` remains only for the first car of a model, which settles in
the solver out of sight to learn its ride height. It keeps the lane pose's
parked wheel lengths: `part_apply_state` released the springs and threw the
body up. That car goes back on its lane once it has stayed for 1 s:
- upright;
- within 1.5 m of a lane and along it;
- under 90 km/h;
- with no physical car within 20 m.

A hidden car always waits on rails.

**Three populations.** The density slider sets:
- **Streamed cars** on rails: 0 to 100 (`kMaxStreamed`).
- **Racers**: the script-registered cars (`addTrafficCar`, the career's
  `cars/racers`). They keep their physics. At most 6 to 12 of them are shown
  at once whatever the density (`kMinRivals`, `kMaxRivals`), at most as many
  as are registered. `Valocity.java` registers them without a position: such
  a racer starts anywhere on the map's lanes, uniform along their length and
  at least 45 m away (`place_anywhere`, #711), as the original spreads its
  racers when a city starts. Hidden racers move every 5 s at their cruise
  speed, near the player too (in view or past the cap), and are shown within
  300 m. Past 300 m a racer waits on rails with
  only its lane point and heading (`place_far`): no floor patch and no park
  until it is shown. Placing them 45-160 m away made all of
  them start around the player (the bench car rammed one at the city
  entrance).
- **Random seed**: each new population (a city entered) reseeds the traffic
  RNG from the clock (`seed_traffic_random`), or from `--seed` for a
  repeatable benchmark. The fixed start state placed every racer and patrol
  on the same lane spots at every launch (six racers within 300 m of the
  first garage each time).
- **Police patrols**: the career's `cars/misc/Police` model
  (City.GRI_POLICECAR), spread over the whole map (#711). Each patrol is a
  lane position moved every 5 s while far; a car (pooled or new, two a tick
  at most) shows it within 180 m (`kPatrolShow`), out of view after the first
  3 s. Every patrol starts past 220 m, so none waits around the player at
  launch. At most 2 to 4 police cars are shown at once whatever the density
  (`kMinPolice`, `kMaxPolice`; 6 to 12 swarmed the player). In the original
  the police is a traffic model drawn by its catalog weight (`Valocity.java`:
  30 of 847 by day, 3 of 233 at night). Where patrols run, the streamed
  traffic leaves that model to them (`pick_street_model`): streamed police
  appeared 45-160 m around the player and gathered there. The map holds as
  many patrols as keep the catalog's police share of 28 cars within 180 m of
  the player on average (`kPatrolTraffic`, `patrol_count`): one by day in
  Valo City (2% of its 334 km of lanes, about 50 patrols), a third of one at
  night. With the #620 density (four within 180 m) the GPS always showed
  several police badges around the player. A
  patrol whose car is hidden or pooled keeps its lane position; one whose
  car is hit or taken by a chase is replaced past the show radius. City
  tracks the cars by model on `car_add`, as its own `addTrafficP` patrols.
  They appear only where City runs: declared traffic models and registered
  racers.

A brief cap of 40 streamed cars left the career's streets almost empty at the
saved density.

**Recycling.** The pool holds up to 128 cars. Unhit police patrols are
recycled too (`part_was_hit`): with 100 streamed cars and police built and
destroyed, the 48-car pool overflowed and the GC freezes came back
(284-410 ms worst frames on career e-1, then 69-85 ms).

**Cars ahead on open roads.** After the first fill no car may appear inside
the camera's view. In town buildings hide spots ahead, but on the ramp and
the highway at the end of the drive no car ever appeared ahead (with full
physics too). While the population is short, one car every 0.5 s now
appears 250-350 m ahead inside the view cone. `place` aims into the cone at
that range and takes the nearest lane, because a random lane of the map
seldom lies there. The car fades in over a second:
- `GameRefState::fade` goes from 0 to 1, and `SceneInstance::fade` multiplies
  the chassis's and its parents' values, so the wheels and parts fade too.
- `fs_vehicle` dithers by `u_vehicleFade` (the share still hidden: an unset
  uniform draws the car whole).
- `fs_mesh` dithers when the tint alpha is negative.

**Recycled cars.** Each streamed car is a whole Java part assembly. In career
Valo City (save e-1, recorded drive, traffic from the save), destroying the
cars that left range and building new ones gave the collector a full
collection about every ten seconds:
- about 11,000 objects freed per collection, 1,300 to 1,600 of them
  finalized;
- each collection froze a frame for 250 to 320 ms.

A streamed car that leaves range untouched (never in the solver, on rails)
now waits hidden, up to 48 of them. The next spawn of its model reuses it
(`take_pooled`). Cars that went through the solver are still destroyed.

Results on the same career run:
- worst frames from 250-320 to 70-120 ms;
- average GC per frame from 0.30 to 0.08 ms;
- 80 to 89 FPS;
- 200 to 500 objects finalized per collection.

The remaining collections still free about 11,000 objects from other sources
(career scripts, events) and pause about 100 ms. That is the collector's own
cost (docs/scripting/vm-gc.md), not traffic.

**Spawn cost.** `scene_instances_pick` collected the whole world and tested
every triangle of the ground (about 450,000 over city and city2): about 6 ms
a ray. The spawn search and the recycle view test cast some most frames. Two
changes fix it:
- Picks over meshes with at least 4,096 triangles walk a grid over the
  mesh's local X/Z. Most build on the first pick (`pick_grid`).
  [Large populated grounds](notes.md#traffic-visibility-on-a-new-ground-713)
  prepare their grids while loading.
- Traffic occlusion rays use `scene_instances_pick_static`, which keeps the
  static world list until the world or its collision changes.

That list holds only meshes 6 m across or more: a lamp post, sign or tree on
the line of sight no longer counts as hiding a spot, which let cars appear in
plain view ahead. A car's view test is also rechecked every 0.5 s rather than
1.5 s, within 24 rays a tick: at speed, a street hidden 1.5 s earlier can be
in view.

The spawn search also reads `road_at` over the lane points without copying
them, and skips lanes whose nearer end lies more than half their length
beyond 160 m.

`race_traffic_set_rails(false)`, or `SLRR_TRAFFIC_FULL_PHYSICS=1` at
start-up, keeps every capable car in the solver. The physical traffic tests
use it.

Recorded Valo City drive, day, scattered, all cores, same session:

| | FPS | Frame ms | p95 ms | Physics ms | Traffic ms | Render thread ms | GPU ms | Car draws |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| No traffic | 181 | 5.61 | 6.48 | 1.38 | 0.01 | 1.44 | 4.76 | 192 |
| Traffic, full physics | 40 | 27.96 | 31.15 | 22.10 | 0.50 | 2.66 | 8.59 | 1,206 |
| Traffic on rails | 125 | 8.20 | 9.77 | 1.76 | 1.46 | 2.55 | 5.03 | 1,200 |
| Rails, lane pose and ride heights | 123 | 8.38 | | 1.84 | 1.58 | | 4.67 | 1,198 |
| Kinematic contacts, density bounds (40 + 6 cars) | 139 | 7.24 | | 1.72 | 0.93 | | 4.65 | 883 |

Career Valo City (save e-1, recorded drive): 104 FPS against 89 with recycling
alone. Worst frames 43-59 ms against 90-122, GC 0.03 ms a frame.

The full-physics row already has the pick and spawn fixes. Before them, its
traffic tick took 3.5 ms and the run 36 FPS. The bench's player car is a
replay, outside the solver: crashes into traffic were not exercised there.
`rails_contact_body` checks:
- a lane car stays out of the solver beside the player's car;
- a Taxi thrown at it from the side stops against it;
- the lane car keeps its pose and stops on its lane.

The density test checks the new bounds. traffic_runtime (11), race_brain,
road_routes and race_vehicle pass. Not yet validated in game.

Remaining:
- About 1,000 car draws: traffic cars draw part by part, with no merging or
  instancing.
- The traffic tick's own 1.5 ms, mostly `part_park_chassis` in `publish`
  (about 16 µs a car).
- Garbage collections still pause 40-60 ms in career (other sources than
  traffic: scripts, events).

## Verification record and remaining evidence

The local regression `released_car_without_driver_hits_static_wall` releases a
synthetic native chassis through `part_apply_state`, without a Controller or
brain, towards a static PhysicsRef wall. Nine additional real-assembly runtime
cases cover native/mechanical and retained-player/AI pair contacts, passive wake,
relocation/mass, filtering, free/promoted bodies, damage/detachment, pause,
handoff/deletion and explicit recovery. Those are separate from complete race
state-machine acceptance.

Actual checks and build-only staging deviations are recorded in
[traffic-race-audit.txt](../../assets/validation/traffic-race-audit.txt). Matched
[Before/After full-career captures and natural AI/AI contact evidence](../../assets/validation/traffic-contacts/README.md)
are supplied with clearly labelled read-only diagnostic provenance. The images
show rendering/static-contact smoke, not vehicle-pair impact footage; the
60-simulated-second full-career trace records actual pair response. No audible
comparison, complete police presentation capture or full day/night/ROC
playthrough is supplied. No menu/layout changes are made. The newly eligible released bodies also reach
the existing damage/hinge/mount logic and distance accumulation; a controlled
engine-less car also receives the existing cockpit lean. Those are consequences
of removing the engine gate, not newly implemented damage or camera models.
This validated partial change is not acceptance of the entire #197 checklist.

## Parking lane cars (#636)

`publish` places a lane car with `gameref_set_matrix` and parks it. The full
park (`part_park_chassis`: wheels, mass centre, loaded springs, wheel poses)
runs once per car. It runs again whenever `part_tree_revision` changes or the
car leaves its lane. On the other frames, `part_park_shift` applies the
ground point that full park kept (`part_park_contact`). Notes:
docs/vehicles/notes.md, "Car setup and parking cost (#636)".

The revision a lane car checks is its own car's (#658,
`part_tree_revision(car)`). `tree_changed` raises the global revision and
that of the car holding the part: a part fitted or removed, a wheel setter,
a refresh, a take-over or a motion mode change. With the global revision,
every car built or hidden elsewhere parked all the lane cars again: in game,
392 full parks a second early in a session and spikes of 1.4 ms in the
traffic tick. The real-time career bench went from 15 full parks a second
to 1 (tick 0.71 to 0.67 ms); the frame-locked bench is identical.

## Traffic tick cost (#656)

The tick is timed by phase under `Traffic/Tick/...`: setup and rejoins,
visibility and caps, lane cars (following and stops, speed and lanes,
poses), spawns, police, far spawns and script events. The first spawn
timer covers seeds and cars added out of sight. `Traffic/Tick/Far spawns`
measures street cars that fade into view ahead of the player. Before
#713 this work was included in the police patrol timer.

Cause, from the real-time career bench (Valo City, about 85 lane cars):
the tick cost 0.90 ms, of which 0.47 ms went to the lane cars' poses and
wheels. `publish` asks for the floor five times per car (the lane point and
the four wheels), and the scene-wide query scans every floor mesh.

Fix:

- Each registration keeps a `SceneFloorPatch` (`Registration::floor`, the
  grid the solver's wheels use, #380) around its lane point, 8 m wider than
  its wheels' reach. It is rebuilt when the car leaves it or the floor
  changes (about 50 builds a second, 0.03 ms). Patch queries give the same
  heights; `publish` uses no normal.
- `publish` is split into `lane_floor_patch`, `lane_pose` (lane points,
  floor and tilt; reads only the lane and the patch) and `apply_lane_pose`
  (`gameref_set_matrix`, park, ride offset, velocity). The lane cars of a
  tick queue their poses; the patches are checked on the host, the poses are
  computed on the worker pool (`jobs_parallel_for`), then applied on the host
  with the wheel animation, in the former order. The queue is flushed before
  `place` and `seen`, which read other cars' positions, and at the end of the
  loop, so every read sees what the serial order gave.

Validation:

- Frame-locked career bench: the 1355 `[bench]` lines are identical.
- Real-time career bench: tick 0.90 ms to 0.71 ms; lane cars 0.60 to 0.39 ms
  (poses 0.25 ms, mostly the host part: set matrix, park shift, wheel
  matrices).
- In game: not yet validated.

Not fixed:

- The host part of the poses (0.25 ms) writes GameRef state and stays
  serial.
- Spawns (0.19 ms), visibility and caps (0.07 ms) and setup (0.06 ms) are
  only measured.

## Spawn search cost (#660)

Cause, from an in-game report while traffic filled: `Traffic/Tick/Spawns`
cost 2.85 ms per frame on average, 4 to 5 ms in most spikes.

- Traffic's occlusion rays (`in_view`, `scene_instances_pick_static`) test a
  list of static occluders that was collected again whenever
  `g_floor_revision` changed. Any floor mesh moving changes it (a knocked
  prop, one of the loose parts), so in a busy career the first ray of a tick
  could cost the whole collection, about 3 ms.
- For a population's first 3 s, before `unseen` holds, the streamed-car
  search had no miss limit: 300 failed `place` searches a tick (about 31,000
  tries), 3 to 4 ms.

Fix:

- `g_static_revision` changes with the map's own collision only: a section
  reset, a world change, a ground shell rebuilt or gone. The occluder list is
  collected again at once when it changes, and at most every 2 s when only a
  floor mesh moved, so a large moving object is not left out for long.
- The search stops after 8 failed placements in a tick in both phases, and
  tries again next tick.
- `Traffic/Tick/Occlusion rays` times the rays.

Validation:

- Frame-locked career bench: the 1355 `[bench]` lines are identical.
- Real-time career bench: traffic cost in the first two seconds after the
  first 3.94 and 3.76 ms to 0.96 and 0.72 ms per frame; unchanged afterwards
  (the bench does not move floor meshes every frame).
- In game: not yet validated.

Not fixed:

- After the first seconds a short population still runs 8 searches a tick
  (about 1,350 tries, 0.2 ms).
- A floor mesh moving also rebuilds the floor patches of cars, cages and
  lane cars (`SceneFloorPatch` checks `g_floor_revision`).

