# World, maps and pedestrians: issue notes

Verified notes on map placement, garage shells, pedestrians and shared
races, moved from the knowledge base. The traffic and race audit is in
[traffic-races.md](traffic-races.md).

## Traffic signal phase changes (#713)

When lights changed to yellow or switched approaches, the host searched
every map prop for signal heads and then every road fixture for each head.
Across six 60-second Valo City drives, the 42 phase changes after frame
900 took a median 3.50 ms of scene collection time outside the world list
and instance queries. Other frames took 0.33 ms in those same scopes.
This measurement includes other collection work.

Each map now keeps its signal heads in the original cell and prop order.
`src/resources/road_routes.cpp:nearest_signal` narrows the search by X
before comparing the same 3D distances. The first fixture strictly within
64 m wins equal distances, including across graphs. Each phase still uses
the current world's registered graphs and the same clock as the drivers.
The host writes the lenses directly into a new mesh grouped by colour.
An earlier frame can keep drawing its own mesh.

The synthetic road test covers ties and the 64 m boundary. The stock
traffic test compares the index with an ordered scan at and near every
city fixture and checks the lens groups at the 10 and 13 second changes.

Timing just the lens mesh rebuilds in four interleaved 1080p Valo City
drives gave 3.10 and 4.25 ms on the control and 1.01 and 1.03 ms with
the index. These are the medians of the last seven phase changes per
run, including all 1,146 lenses. All 61 replay checkpoints matched.

## Traffic visibility on a new ground (#713)

The first visibility ray that reached the second Valo City ground built
its entire spatial index during a drive. At 34.08 s this took 11.3 ms for
252,505 triangles. A similar 198,579-triangle build took 7.0 ms near
the start. The existing ray tests and their order are unchanged.

For grounds with placements and at least 65,536 triangles that meet the
traffic occluder size threshold, build the same grid alongside the map's
object types. The worker reads an immutable mesh and owns its temporary
storage. The host publishes the grid after the existing join. A new POLY
with cached props can build on the host during loading. Expired references
are retired at the next large ground load. Small tracks and unpopulated
garages retain lazy picks. Replacing the mesh also invalidates the
static traffic pick list. Otherwise the first ray after a reload can
still hit the previous ground. The scenery test replaces a populated
shell at different heights and checks the first prop and each hit.

If bounds are invalid or the triangle lists would grow beyond the
budget, picks test the faces directly. This decision is cached with
the same weak mesh reference. The test covers both an unused infinite
vertex and hundreds of overlapping map-wide faces.

In instrumented 60-second Valo drives, the visibility queries at frame
2,045 fell from 11.45 to 0.08 ms by day and from 13.80 to 0.09 ms at
night. The grid construction cost moves into map loading. The 1,580
rays kept the same per-frame counts and all 61 replay checkpoints
matched in each comparison.

## Repeated floor triangles during traffic spawns (#713)

When a car faded in far ahead on the Valo City replay, even a pooled
car spent over 4 ms building its floor patch.
The coarse collision grid lists a face in each cell its bounds touch.
The patch expanded every copy into the same 0.5 m cells, sometimes
writing over a million entries for one car.

Each face now enters the patch from the first overlapping mesh cell.
Large faces outside the coarse grid still enter separately. The
traffic runtime test checks repeated authored faces, height and normals
across cells, including a tie where the patch visits the flat face
before a smaller ramp. On one repeated spawn at frame 2,484, the
patch went from 883 to 165 faces and from 1,275,902 to 81,977 fine
cell entries. Time to build it fell from 5.61 to 0.31 ms.

## Shadow and reflection snapshots and traffic rays

The renderer copied vehicle materials into the frozen world and then
copied them again for the reflection faces. Both static shadows and
reflections discard those entries. `scene_instances_freeze_passes` skips
the copies, keeps the sky marker and builds prop shells from the full
world. A child of a vehicle can still cast a static shadow. The main view,
previews and `scene_instances_freeze_world` keep the full collection.

Rebuilding the traffic occluder list also prepared lighting, draw poses
and materials for the entire world. The ray collector now visits render
nodes in tree order and filters cars, seated characters and sky after
traversal, so eligible children remain. The six-metre mesh cutoff, skin
and pose selection, cache invalidation and per-ray script transforms are
unchanged.

The synthetic `scenery_lights` and `prop_lod` CTest suites passed. They
cover pass ordering, deferred skinning, shell placements, worker LOD,
the occluder size boundary and moving parents. These checks do not
measure frame times or establish visual parity in a populated city.

## Desktop game checks (#55)

The demo shortcut sent command 59 to `MainMenu`. Its dialog owns the
button, so the VM logged a missing method and the benchmark stayed at
the menu. The host now uses the same command dispatch as a click and
adopts the script's next section. A fixture checks for exactly one call.
On patched MWM, Windows and Linux both completed the two-second headless
race in 423 frames. A Windows Vulkan run also played both installed
intro movies and completed a three-second race.

During the Test Track introduction, the script pumps about 14 seconds
of physics before returning control to the host. On MWM the Baiern rolled
down the slope into the garage exit at tick 617. Its confirmation dialog
consumed the remaining headless frames. Timed map launches now hold the
service brake during scripted entry and release it before settling. The
same four-second drive on Windows and Linux finished in 1,204 frames at
44.77 km/h. A 300-frame limit returned 13 on both systems. The SDL input
test covers brake hold, throttle takeover and return to manual controls.

The optional `traffic_runtime` test assumed the older spawn rules. A racer
without an explicit location can start anywhere on the map (#711). The
test now moves the observer into range for the staging check and places
enough racers nearby to test the density caps. It allows two seconds for
the bounded search for free lanes (#660). The native car test loads the
installed classes in its temporary VM so the Baiern's constructors can
call their inherited methods.

## Map observers in the scripted demo (#55)

`Track.enter` skips the controller's `controllable` command in demo mode
but sends `obs_add` to the map. The host dropped this command and used
only the controlled car to place traffic and pedestrians. A 25-second
Valo City demo on Windows showed just the two racers in all 26 samples
and never started the pedestrian crowd.

`race_population_focus` keeps the controlled car first. Otherwise it
uses the most recently registered live chassis still under its map in
the selected world. `obs_rem` removes one registration. Removing the
map or car also drops it, while releasing an alias leaves it intact.
This models one local observer. SLRR_rev's `game-type-native.ts` forwards
command events but supplies no observer policy.

The synthetic `race_brain` test failed on the first valid registration
before the fix. It covers duplicate commands, stale IDs, reparenting,
world selection and controller takeover. The private `traffic_runtime`
test leaves the controller and waits for a map observer before checking
that cars spawn. With the fix, the same 25-second demo on Windows and
Linux opened 81 packs and finished in 1,803 frames. The first sample
had 22 visible cars on both hosts and both logged active pedestrians.
The private `check_game_drive` target now enters this demo through the
menu. Its two-second sample checks for a changing scene, traffic beyond
the two racers, active walkers and dropped observer or camera commands.

## Pursuit steering across the yaw wrap (#55)

Near a straight path the car's yaw and the target heading can straddle
−π and +π. Rounding the target to a float and wrapping their difference
with three float trigonometric calls could erase or double a small steering
correction. An instrumented Valo City demo showed the two x64 hosts giving
the same driver slightly different steering inputs before the cars visibly
diverged.

`race_drive_input` now computes the target heading in double precision
and reduces the difference to a single turn with `std::remainder`. The
curvature and steering outputs are still floats. The exact half-turn tie
keeps the positive recovery turn for a target straight behind the car.
The synthetic `race_brain` test checks both sides of the wrap against a
straight spline's lateral projection and checks the recovery direction.

For the patched MWM demo at hour 13, compare the two x64 builds at 12 s
using the larger of the two racers' 3D position differences. On seeds
0, 1, 3, 6, 7, 15, 26, 42, 53, 73, 97 and 333 the median fell from
56 mm to 6 mm. On ten further seeds (10 to 100 in steps of 10) it fell
from 0.64 mm to 0.02 mm, while the largest difference in that group
grew from 45 mm to 57 mm. Four of the 22 seeds got worse. These are
short runs and do not establish identical race outcomes.

## Reusing streamed cars (#55)

In the menu demo with seed 30, two pooled cars of the same type were
available for the same lane. `take_pooled` chose the first match in a
hash table. At 3.083 s of game time Windows reused registration 8 and
Linux reused 9. The next reuse left a different hidden car parked, so the
scene fingerprints disagreed before the measured drive began. Hidden
cars count in the fingerprint because they can rejoin traffic.

The pool now follows the tick's ascending registration order among live
cars of the required model on the same map. The private `traffic_runtime`
test empties a four-car stream and requests one car at a time. It failed
on Linux before the change and passed on both x64 hosts afterward. The
initial fingerprints for seeds 30 and 100 now match across those hosts.

## Local rotations during scene collection (#713)

Scene nodes, local character bones and part configurations built the
same yaw, pitch and roll transform with two full matrix multiplications.
They now share `part_pose_matrix`. Translation-only nodes skip trigonometry
and yaw-only nodes fill the two rotated axes directly. For combined
rotations, expand `(Y * X) * Z` in that order and keep the intermediate
products rounded to float. Preserve the zero signs from the final sum.
Non-finite script angles still go through the full matrix products.

The part configuration check compares all 16 floats byte for byte with
the full products for translations, single axes and combined rotations.

## Scene rounding across processors (#55, #772)

The same five-second Valo City drive with a Baiern, seed 42 and start
hour 13 reached 58.95 km/h on x64 and emulated Linux ARM64. Each sample
included 21 cars and zero impacts. Five of the six scene fingerprints
differed, including the starting sample.

On Linux x64, building the runtime with `-mfma -ffp-contract=fast`
reproduced all six ARM64 fingerprints. Recording the rounded positions
showed centimetre differences in individual cars. Keeping `-mfma` and
using `-ffp-contract=off` restored all 126 sampled poses from the x64
control. The runtime and the separate solver builds now use
`SLRR_PRECISE`. The `part_config` test multiplies two transforms whose
X products cancel when rounded separately. It failed with contraction
enabled and passed with it disabled. The packaged Windows and Linux
x64 executables and the Linux ARM64 executable under QEMU then matched
at all six checkpoints, including the initial positions.

Extending that drive to ten seconds exposed a second issue. After the
first impact the player car could diverge on the same machine. With
[ordered contacts](../vehicles/notes.md#contact-order-after-a-panel-breaks-away-55),
12 Windows and 12 Linux x64 runs each repeated all 11 samples on their
own host, alternating the worker and `--physics-inline`. All ran 723
frames with 21 cars and one impact. The two builds agreed through eight
seconds. At nine and ten seconds the player car differed by millimetres
and crossed rounding boundaries. The 20 traffic cars still matched at
the fingerprint precision. Use `check_game_drive` to repeat the comparison
on one build without relying on a particular platform's hashes.

The point of divergence depends on the build. On the same Linux x64
host with fresh copies of the same game, the packaged build (GCC 11)
and local build (GCC 15) agreed through the impact at 6 s and differed
at 7, 8 and 10 s. Their final speeds were 1.44 and 1.40 km/h. The Linux
x64 packages for `25d75838` and `239989cb` matched at all 11 samples.

## Recorded drives (#55)

A missing or unusable `--replay-path` logged an error and let the host
continue. With a one-sample recording and `--bench-drive 2`, the Baiern
accelerated to 24.20 km/h and reported a successful drive on both x64
hosts. Without an explicit duration a headless run could exit successfully
without starting the drive. Opening a recording for writing could also
truncate the replay before the host read it.

The host now loads the replay before starting a career or opening the
output. It checks the duration, both file identities, each pose update
and the recording's final flush. A timed drive must finish even in a
window. The engine fixture covers a missing file, short and zero-duration
recordings, two names for one file, CRLF input, blocked output and an
early quit. Linux also checks a buffered write to `/dev/full`.

With `--record-path` on a 320-frame Valo City run, both x64 hosts saved
317 matching samples. Each replayed the other's file in 440 frames.

On patched MWM, Windows and Linux x64 replayed the 135.44 s reference
drive in Valo City with a Baiern, seed 42, hour 13 and 1,000 Hz physics.
All four runs (threaded and inline on each host) completed 8,250 frames
and matched all 136 scene fingerprints. The solver reported zero speed
in all 1,355 samples because the recording sets the player car's pose.

With the same seed, hour and physics rate, the 90 s menu demo matched all
91 fingerprints between threaded and inline runs on each host. Between
hosts the first six samples matched. By 90 s Windows had 25 cars and 40
impacts, Linux 28 cars and 42 impacts. A fixed clock and seed do not
guarantee identical race outcomes.

On Windows, `perf_baseline.ps1` split paths at spaces and tried to read
the CSV even when the host failed. It now quotes the arguments and checks
both the exit code and the completion message. Blocking the first capture
left 15 CSV rows and a completion message, then the host returned 13.
The script correctly stopped without summarizing those rows.

The low preset also assumed a graphics file existed and the initial
resolution differed from 1920×1080. It now adds overrides to the private
game copy, even before the first manual graphics change. The same MWM
replay with spaces and Unicode in its path produced an 800×600 capture
with the saved settings and a 1920×1080 capture with the low preset.

## Garage lifetime correction (#122)

Boot no longer loads G1 meshes unconditionally into the renderer's permanent
ScenePart list and the global static collision cache. Garage.java selects its
GroundRef and stuff RenderRef from garageIndex; the normal resource/scene path
owns their lifetime. The boot copy had no world owner and was drawn whenever
the garage viewport was active, including G2/G3/ROC, and entered reflection
captures as well. Its collision triangles also survived garage changes.

The patch removes this duplicate preload rather than adding garage-name checks
or deleting cached resources still owned by a live scene. Resource decoding
continues through natives_resref and scene_instances. No Java changes.
Release x64 compiles and knowledge reference validation passes (219 references).
No in-game validation is claimed yet. Test initial G1, then use fastpromotion
for club garages and letmeroc for the ROC garage; inspect walls, floor/lift,
props and reflections for old G1 geometry. Confirm the car remains supported
by each active garage's collision geometry and that returning to G1 works.
Issue #93 / PR #121 is independent of the garage lifetime correction.

### Garage shell follow-up: obsolete exclusion removed

User testing of #122 exposed missing garage shells after removing boot G1.
spawn_ground_shell still explicitly skipped model paths containing "garage",
assuming the boot preload owned them. Remove that exclusion: the selected
GroundRef now owns its POLY/render shell and collision override, like other
maps. Keep the boot preload removed. The user reports improved city shadows
with that removal; the causal rendering mechanism has not been isolated.

Read-only integration test against local game/misc/garage.rpk: G1 (0x7a),
G2 (0x06), G3 (0xc7), ROC (0x2f) each attach and collect one shell; repeated
spawn does not duplicate it. Before a61b1ba: 0/4 pass; corrected: 4/4 pass.
Run `./scripts/run_save_io_tests.ps1 -Suite garage_shell` (requires game assets),
and add `-BaselineRef a61b1ba` for reproduction. No saves or game files changed.
Release x64 rebuilt successfully. Full visual/collision validation in G3 and
ROC remains pending; the test checks scene attachment, not GPU output.

## Standalone map placements (#134)

spawn_ground_shell previously registered native placements only for secondary
grounds or primary grounds with exterior-map references. This silently excluded
standalone TestTrack and ROC, despite their placement tables being parsed.
Register placements for every attached ground shell; exterior references still
control traversal of additional maps. Existing render-id cache and attached-shell
checks prevent duplication. No Java edits or per-track special cases.

Read-only integration tests use local game assets and the production resource
index, ground decoder, shell attachment and scene collection. TestTrack reports
1413 placements / 1435 render instances; ROC 1791 / 1791. Before 933cf0a neither
registered its props (0/2 passing); corrected both register and supply resident
meshes (2/2 passing). Repeated attachment keeps the shell count unchanged.
Evidence: assets/validation/map-props. Run
`./scripts/run_save_io_tests.ps1 -Suite map_props`, optionally with
`-BaselineRef 933cf0a`. These tests require game assets; no saves are modified.
Release x64 compiled; knowledge references 219 checked, zero errors.
In-game validation remains pending: inspect poles/objects in TestTrack and ROC,
reenter the maps, and verify frame time and collisions now that props exist.
The scripted trigger/race progression issues are separate.

### Track structures casting shadows (follow-up to #134)

User confirms standalone native placements appear. The tower/stairs remain
unshadowed because they belong to the ground POLY itself, excluded wholesale
from the static shadow caster pass. Ground POLY now casts as well as receives;
vehicle, sky, skinned and light exclusions remain. Fragment receiver bias now
uses the depth gradient in shadow UV coordinates over the PCF footprint rather
than derivatives measured in screen pixels. This is intended to avoid terrain
self-shadow grids when including the ground; the cap is 0.004 normalized depth.
Potential tradeoff: excess bias can detach fine contact shadows, especially at
shallow angles. Visual validation is required before merge.

Release x64 and embedded DXBC/GLSL shaders compile. Knowledge references: 219
checked, zero errors. No GPU visual test was performed by the agent. Retest
TestTrack tower/stairs and adjacent apron for shadows/acne, then Valo buildings
and roads. These rendering checks are separate from placement integration tests.

## Character animation pause (#128)

Character pose rebuilds used gameref_now (wall time), while pedestrians moved
with the JVM simulation clock. With timeWarp(0), their world position stopped
but skinning continued. The main loop now publishes jvm.sim_time to character
animation immediately after advance_sim_time; all six character pose/bone/palette
read paths sample that clock. Pause and time scaling therefore match physics,
without adding the paused wall interval on resume. UI timers/orbit clocks are
unchanged. No Java changes. This applies to character animations, not FMVs.

Release x64 compiled; source audit confirms no remaining gameref_now calls in
character.cpp. Knowledge references: 219 checked, zero errors. No automated
animation playback or agent in-game validation is claimed. Manual check: in
Valo face a walking pedestrian, pause for several seconds, confirm limbs are
frozen, resume without pose catch-up, then repeat. Also check mechanic/driver
animations during normal play. Save/section changes should remain functional.

### Pedestrian worker after pause (PR #136 follow-up)

User reports walkers blocking each other after pause, near the first garage.
Direct deterministic crossing checks pass without changing avoidance forces.
Inspection found the worker cleared posted before calculating a step, allowing
another pre-result snapshot to be queued. A result can also become ready between
the main thread's consume and submit locks. Keep posted through calculation,
clear it only on result publication, and defer submission while posted OR ready.
Zero-duration (pause) ticks consume results/update poses but submit no new job.
This prevents stale snapshots and zero-time jobs from rolling back movement.

Release x64 rebuilt. Twenty head-on crossings on real city.walk corridors pass;
these are avoidance regression checks, not proof of the worker race fix or the
specific first-garage encounter. No adjustment to avoidance weights, density or
freecam range. In-game retest remains necessary: watch first-garage pedestrians,
pause/resume repeatedly, then watch opposing pairs pass. Freecam behavior was
explicitly deferred by the user. Knowledge check: 219 references, zero errors.

## Shared race support (#179; #60, #61, #62)

Road ownership and cache: `src/resources/race_runtime.cpp:race_ground_roads`.
The ground native builds a ground's road graph while it loads, from the
traffic lights and exterior maps it noted while parsing each map
(`src/resources/race_runtime.cpp:race_note_ground_map`, #699);
directed TRC solver: `src/resources/road_routes.cpp:RoadRoutes`;
traffic identities/streaming/halts: `src/resources/traffic_runtime.cpp:race_traffic_tick`;
brain commands: `src/resources/race_brain.cpp:race_brain_command` and
`race_drive_input`; mechanical input integration:
`src/resources/part_runtime.cpp:configure_drive`; route ribbon:
`src/natives/natives_renderref.cpp:plotRoute`.
Sources and host limits: EXTERNAL_RESEARCH v221 section and scripting/runtime.md shared
race section. Tests include road_routes, race_brain, traffic_runtime and race_vehicle.
CTest runs `road_routes_test --synthetic` for one-way roads, crossing
selection and signal timing. `race_brain_test --synthetic` creates a car and
a short spline under a temporary game root, loads `Tracks/Bend.SPL` through
the command path `tracks\bend.spl` and checks braking and steering.
Running the two programs without arguments also exercises the original maps.
A real assembled Baiern moves under original Bot.startRace commands in an
isolated fixture; this is not proof of finished career day/night/ROC sessions.
A brain outside traffic finds its ground through the car's parents
(`src/resources/race_brain.cpp:car_ground`): nothing tags a script GroundRef or
native map with the GroundRef kind at run time, so before #226 day, quick and
night race opponents and pursuing police got no route and never moved.
Before #324 the police chase still failed: Bot.followCar calls remTrafficCar,
which destroyed the streamed police car the scout had just adopted. It now keeps
the car, and the scout's `controllable` replaces the host traffic driver. Lead-car
following (`src/resources/race_brain.cpp:following_speed`, fed once per physics
tick by `race_set_peers` from `src/resources/part_runtime.cpp:prepare_batch`),
eased stops (`src/resources/traffic_runtime.cpp:race_traffic_halted` returns the
distance to the stop point) and camera-aware spawning
(`src/resources/traffic_runtime.cpp:in_view`) are described in
[scripting/runtime.md](../scripting/runtime.md).
The #324 review follow-up (PR #350) fixed four reported problems:
- Traffic stopping in the middle of roads and junctions. The physical driver
  rebuilt its lookahead from the nearest curve every 2 s, so overlapping
  junction curves could swap its exit mid-junction, and it let the lookahead
  run down to 8 m before extending it. Its straight following corridor also
  caught oncoming cars on bends and cars waiting on a crossing street, and a
  red could stop a car whose nose was already in the junction. The driver now
  keeps a plan of committed curves (`src/resources/race_brain.cpp:traffic_route`),
  follows peers along that path (`src/resources/race_brain.cpp:along_path`) and
  clears a light it is past.
- Bouncy traffic bodies ("hydraulics"): native traffic springs are firmer with
  the same ride height (`src/resources/part_runtime.cpp:dynamics_wheels`) and
  traffic pedals move at a bounded rate.
- Police chasing only along roads: AI_follow drives straight at an off-road or
  nearby target (`src/resources/race_brain.cpp:pursuit_route`).
- PR limitations: scouts rejoin traffic with ai_info_entertraffic
  (`src/resources/traffic_runtime.cpp:race_traffic_request_enter`), car-to-car
  impacts reach City as EVENT_COLLISION, physical traffic chooses exits branch
  first and spawn candidates get a budgeted occlusion ray.
Validation: Release build; race_brain (6), traffic_runtime (10, re-entry
added), road_routes (6) and vehicle_contacts_runtime (12) pass. race_vehicle
fails both tests on the merged base before these changes as well. Not run in
game.
A second round closed the remaining PR limitations: SLRR_rev speed groups
(`src/resources/road_routes.cpp:speed_limit`) give traffic rural/urban cruise
bands and Vehicle.hasCrime a host speed zone, so City's speeding fine is no
longer zero; traffic changes lanes
(`src/resources/race_brain.cpp:try_change_lane`), reacts after queues, settles
after impacts (`race_note_impact`) and rams after a minute stuck; pursuers
steer round obstacles on direct legs
(`src/resources/race_brain.cpp:direct_route`); recycled and reshown cars get
the occlusion ray (`src/resources/traffic_runtime.cpp:seen`); world hits reach
scripts as EVENT_COLLISION with id 0 and brain-driven cars report
GIR_CAT_VEHICLE. race_brain gains a speed-zone test (7 pass); traffic_runtime
allows rural cruise speeds in its per-tick step bound (10 pass).
race_vehicle had failed on main since #461/#462 and #452, independently of
#324. Its city leg hits a ground collision shape about 0.5 m from the route
(near x 115.3, z -1489) at about 55 km/h; since #461 that pinches and debeads
the Baiern's rear tyres, and the test drove the ROC lap with that damaged car.
The ROC lap now spawns a new stock car. The Enula's worst deviation, at the
run-off of the corner near (616, -994), grew from 7.7 m to 12.5 m with #452's
texture-name sand guess and the later tyre changes (10.4 m without the sand);
the bound is 14 m. Both race_vehicle tests pass on 880106b plus this change.
The original issues and #179 were closed for consolidation, not gameplay acceptance;
#197 retains the remaining work. The [current audit](traffic-races.md)
records the baseline's missing chassis pairs/player-only movable contacts, the
shared-contact implementation and remaining physical/kinematic, seating/audio
limits. Contact integration is not acceptance of the complete #197 checklist.

## Addon track render-only meshes (Tsukuba Circuit)

Track Wizard 2.0 addons split a track into a ground (POLY + PHYS, the
driveable surface) and a render-only SCX (buildings, stands, trees, pylons)
named by a native `object` type whose RSD is `native object
<path>\TrackRenders.cfg`; that cfg holds `render 0x101`. The ground places it
with an RSD of `gametype 0x00000006` alone, without a `params` line. Two
gaps hid it: `append_ground_placement` dropped placements without `params`,
and `ground_prop_config` only read embedded ICFG configs. A placement without
`params` now sits at the map origin, and
`src/resources/rpk_index.cpp:RpkIndex::native_config` reads either form; the
prop loader, scenery ambience and race traffic-light scan all use it.

`./scripts/run_save_io_tests.ps1 -Suite map_props` checks Tsukuba when
`game/maps/Addon_Maps/Tsukuba_Circuit.rpk` exists (SKIP otherwise): before,
112 placements and Render/Tsukuba.SCX not resident (FAIL); after, 113
placements and the 623,853-vertex render resident; TestTrack and ROC still
pass. In game (bench drive on a copy of `game/` with the addon): the pit
building, control tower, stands, trees and power pylons now render.
Collision is unchanged (the render-only SCX carries none, as intended).

## A flat test map (#564)

`scripts/gen_flat_map.py <game root>` writes `maps/Addon_Maps/Flat_Test.rpk`
and `maps/Addon_Maps/Flat_Test/` (patch copy under `patch/maps/`): a 2 km
square of flat dry asphalt at height 0, a 10 m grid, nothing on it. It is for
handling tests (steady circles, slaloms, lane changes) that every stock
track ends against a wall. `--bench-map Flat` starts it. The track class
`Flat_Test_Track` is compiled with `compile_game_sources.exe <root>
maps/Addon_Maps/Flat_Test/Scripts`.

Layout, as `src/resources/scene_instances.cpp:walk_ground_node` reads it:
the ground entry 0x1 (typeof 1, flags 0x11, its bbox) is a root node with
one child node per 50 m tile and an RSD (`gametype 0x00010035`, the native
ground; `params 0x00000004,0,0,0,0,0,0,<SCM>`, the render entry and the
material file). Each tile node holds a POLY chunk (one section, four 56-byte
vertices, two triangles wound so that (b - a) x (c - a) points up) and a PHYS
chunk (two faces and four vertices, metres). Child node offsets are absolute
in the file. The SCY is one INVO v3 material without geometry, the SCM a text
file (`material 0 Road`, friction 1). The Track script entry sits under
MW_Mod's MAP_ROOT (0x20abc, MW_Mod.rpk the pack's dependency slot 2), which
GameLogic lists after `System.rpkScan("maps\\Addon_Maps\\")`.

Validation: the host lists "Flat Test", loads 3,200 POLY and PHYS triangles
and drives a Duhen on it (bench drive, screenshot: the grid to the horizon).
Not checked in the original game exe.

### Surfaces, obstacles and props (#566)

The generator now lays out, around the start at the origin (facing -z):
- ahead: cone slaloms every 18 m (x 0) and 12 m (x 30), a lane change
  (x 60) and a crash zone at z -470..-600 (bins, stacked crates, hydrants,
  benches, small crates, road barriers, a wall of five containers);
- behind: 24 cones on a 40 m circle about (0, 100), a skidpad;
- east, x 150..350: grass (z -450..-250), gravel (-200..0), sand (50..250)
  and snow (300..500), 200 m squares on the 50 m tile grid;
- west, lanes driven towards -z: kerb platforms 10 m long every 40 m at 8 cm
  (x -160), 12 cm with a 67 degree bevel as Valo City's (x -190), 15 cm
  (x -220) and 20 cm (x -250); 7 cm speed bumps every 25 m (x -280); a 200 m
  washboard of 3 cm ripples every 0.8 m (x -310); a 1 m jump (x -350); a 15 %
  hill to 4.5 m (x -400).

The SCY has one material per surface and the render one texture per SCY
slot. The SCM sets each material's friction, `rollres`, `skid_PS` (particles.rpk
local ids, 0xffff0102 grass, 0103 pebbles, 0104 sand), `skid_SM` (0xffff0202)
and `skid_SMcolor` (ARGB). Snow (friction 0.35) uses the sand cloud: the dust
takes the texture's colour (`ground_texture_color`). A text SCM must start
with `materials`; with a comment first it was read as the binary form and
only the name guesses applied. Props are placement children (flags 0x21, an
RSD `gametype 0x0003<id>` naming objects.rpk, the pack's dependency slot 3,
and `params x,y,z,yaw,pitch,roll` at the object's base), as test_track's.
Obstacles are their own ground nodes (POLY + PHYS with side walls).

Validation: the host loads 7 materials (grass 0.65/0.080, gravel 0.70/0.030,
sand 0.60/0.150, snow 0.35/0.050, each with its cloud, mark and dust),
126 placements and 16,188 triangles; bench drives from moved starts
(temporary class, not committed) crossed the four surfaces, the bevelled
kerb lane and the jump, with screenshots. Light textures saturate under the
noon sun, so they are darker than their real colour. Not checked in the
original exe.

## Pedestrians and ambience cost (#671)

In career, `CPU/Main thread/Physics sync/Pedestrians` cost 0.28 to 0.35 ms
per frame and `CPU/Main thread/Frame blocks/Ambience and triggers` 0.35 ms.

Measured with phase timers on the real-time career bench (Valo City, 394
walkers, 13,750 map sound emitters, 3 trigger volumes, about 88 cars):

- Pedestrians 0.295 ms: `Place walkers` 0.227 ms, every other phase below
  0.03 ms. The pool held about 1,000 walkers, 394 of them active; each one,
  retired or not, did two `gameref_get` lookups per frame, and each active
  one a `character_set_speed` (two more hash lookups). The loop is cache
  misses on hash nodes, not arithmetic.
- Ambience 0.131 ms: only 4 to 20 emitters had something to do, but the tick
  read the `loop`, `scheduled` and `next_time` fields of all 13,750 large
  `Emitter` records to find them.
- Triggers 0.284 ms: `Vehicle positions` 0.225 ms. `part_vehicle_positions`
  still walked every part record (2,000 to 4,000) to keep the cars, the
  loop #652 moved elsewhere to `car_records()`.

Fix:

- `tick_pedestrians` (`src/resources/part_runtime.cpp`) hides a retired
  walker's body once and then skips it (`PedAgent::shown`); an active walker
  is looked up once. The clip speed goes through a `CharacterAnimationSlot`
  (`include/slrr/skeleton.hpp`): the walker remembers its `Character`, and
  `src/resources/character.cpp` moves an epoch on every animation binding
  change and every erasure from its maps, after which the slot looks the
  character up again. Removing a ref that is not a character does not move
  it.
- `scene_ambience_tick` scans a parallel array of due times per shell
  (`ShellAmbience::due`, minus infinity for a loop or an unscheduled
  emitter) and touches an emitter only when it is due, in the same order.
- `part_vehicle_positions` walks `car_records()` in the records' order. The
  trigger contacts are an `unordered_map` on a packed key; events still
  follow the trigger and car order.

Validation:

- **Frame-locked career bench**: the 1355 `[bench]` lines are identical.
- **Real-time career bench** (last second, 103 and 111 FPS): Pedestrians
  0.295 -> 0.136 ms (`Place walkers` 0.227 -> 0.073), Ambience and triggers
  0.415 -> 0.133 ms (`Ambience` 0.131 -> 0.029, `Triggers` 0.284 -> 0.104,
  `Vehicle positions` 0.225 -> 0.055).
- In game: not yet validated.

Not fixed:

- `Walker palettes` (0.18 to 0.19 ms on the bench, 0.44 to 0.58 ms in game)
  does not share the cause: it is the pose rebuild of each walker in view
  (`rebuild` in `src/resources/character.cpp`), already on the job pool.
  Resolving each bone's clip track once per clip instead of by name on every
  sample did not change it measurably and was left out. The rebuild's
  per-call vector allocations remain a candidate.
- `Vehicle positions` still reads each car's script matrix (0.055 ms for
  about 88 cars).

## Racers and police spread at launch (#711)

Entering a city in the career, every racer and police patrol appeared
around the player; the original spreads them over the whole map (seen in
game by Elias). In the perf bench the replayed car rammed a Duhen racer
parked at the city entrance in the first second of driving (a temporary
impact log: 26 m/s, then the Duhen hit two walls).

Cause:

- `Valocity.java` registers each racer with `addTrafficCar(dummycar, null)`.
  A registration without a position was placed by `place(..., initial)`,
  45-160 m from the player.
- OpenSLRR's patrol rule (#620) spawned 2-4 physical patrols 45-160 m from
  the player. In the original, police is a traffic model like the others
  (weight 30 of 847 in Valo City by day).

Fix (`src/resources/traffic_runtime.cpp`), from SLRR_rev's
`distant-rivals.ts` and `traffic-residency.ts`:

- `place_anywhere` takes a lane spot uniform along the lanes' length, past a
  near radius. A racer without a position starts there (`place_rival`);
  past 300 m it waits on rails with its lane point and heading only
  (`place_far`), and hidden racers move every 5 s at their cruise speed.
- Police patrols are lane positions spread over the map (`Population::Patrol`),
  moved every 5 s and shown by a car within 180 m. Police chosen with
  Elias: map-wide patrols.
- After Elias's first in-game check (police still fairly close): every
  patrol starts past 220 m, and the map keeps one patrol within 180 m of the
  player on average by day instead of the #620 four (2% of Valo City's
  334 km of lanes lies within 180 m of a lane point, so about 50 patrols).
- After the second check (police and racers still gathered around the
  player, as if respawned around it; the original has them loaded at random over
  the map from the start), a realtime bench trace every 2 s found three
  causes:
  - The streamed traffic drew the police model at its catalog weight (30 of
    847) and spawned it 45-160 m around the player, outside the police cap:
    3-4 streamed police around the player against at most one patrol. The
    streamed traffic now leaves that model to the patrols
    (`pick_street_model`), and the patrols keep the catalog's police share
    of 28 cars within 180 m (`kPatrolTraffic`: one by day, a third at
    night).
  - The traffic RNG started from a fixed state and was never reseeded, so
    racers and patrols took the same lane spots at every launch: six
    racers within 300 m of the first garage each time. `place_anywhere` is
    uniform (2,000 draws at launch: 4.2% within 300 m for 5.0% of the lane
    length, the 45 m exclusion making the difference). Each new population
    now reseeds from the clock, or from `--seed` (`seed_traffic_random`).
  - A racer hidden within 300 m (in view, or past the cap) stopped moving
    until the player left. Hidden racers now drive on wherever they are.

Validation:

- Bench, frame-locked, temporary trace: at launch the patrols lay 321 m to
  2.6 km from the player and the 48 racers 131 m to 2.1 km; the impact log
  stayed empty (no car hit). Over the 30 s drive 4-7 racers and 0-4 police
  cars were shown at a time. The frame-locked run completes (1921 frames).
- Realtime career bench, `main` and #711 alternated, first traffic frame:
  e4 `Traffic/Tick` 68.4, 65.4 ms -> 58.2, 59.9 ms (frame 111, 94 ->
  121, 108 ms; worst frames 162, 200 -> 150, 160 ms); all cores
  `Traffic/Tick` 36.2 -> 27.4 ms. Publishing the 48 spread racers in full
  had cost 21 ms before `place_far`.
- After the density change, bench GPS every 3 s of the drive: at launch one
  police badge (a streamed catalog car) instead of two, and fewer along
  the drive.
- After the second round, realtime bench trace: no streamed police (0-1
  police shown, a patrol, against 1-4 before); two launches without
  `--seed` put 1 and 5 racers within 300 m at the start (always 6 before).
  Over the drive 3-6 racers stay within 300 m against about 2.4 expected
  from the lane share: visible racers keep their physics and drive the
  same roads as the player, so they stay near longer than parked spots
  would.
- In game: first check by Elias showed police still close (fixed above)
  and broken trees (a render regression, see
  [materials.md](../rendering/materials.md) "Foliage coverage on the worker
  world views"). Second check: trees fine; police and racers still gathered
  (fixed above). Third check pending.

Not fixed:

- `Traffic/Tick/Spawns` is 18-28 ms in the first traffic tick on e4
  (12-17 ms before); not split further.
- The bench's `[bench] t=` lines carry no motion (the replayed car is
  kinematic: speed 0), so the frame-locked comparison of the #699-#709
  PRs only proved the frame count; it needs a scene fingerprint (car
  positions, impacts). Done in #772, below.

## Bench fingerprint (#772)

Issue #772 (from #747 §3, performance roadmap item 5).

- **Fingerprint.** `part_scene_fingerprint` (`src/resources/part_runtime.cpp`)
  counts the top-level cars and the hidden ones, takes the impacts committed
  since start, and hashes the cars' poses (centimetre, 0.01 rad, sorted) with
  that count. The bench prints it as `[fingerprint]` every simulated second
  (`src/boot/boot.cpp`).
- **Cause: the traffic was not repeatable.** Valo City replay
  (`drive.path`, Baiern, `--bench-traffic 1 --seed 1`): two runs of one
  build differed on 29 of 31 lines, from t=2 s. Without traffic, and on Flat
  Test at full throttle, they were identical. At the drive's first frame the
  traffic cars were already a millimetre apart, and the AI made that a lane
  change or another spawn. Four inputs varied from run to run:
  - the wall clock: script `Thread.sleep`, GameType timers,
    `System.currentTime`, loading-plate waits and the traffic's occlusion
    refresh read it, and the frames before the drive (loading, script pumps)
    stepped real time;
  - the script scheduler: slices and the frame's budget in milliseconds, and
    ready threads in the order of their addresses;
  - the car list (`car_records`), in the hash map's order: the race AI reads
    its peers in that order, and the same peers in another order gave
    another throttle (0.483 against 0.513 at 10.2 s, same car state);
  - the player's input: the mouse over the bench window turns the camera,
    which decides what traffic is seen.
- **Fix.** A frame-locked benchmark locks the host clock
  (`include/slrr/host_clock.hpp`) to 1/60 s a frame from the first script,
  every frame steps 1/60 s, those clock readers use it
  (`gameref_now`, `now_seconds`, `host_script_sleep`, script threads, the
  loading plate, `scene_instances_pick_static`); the scheduler counts
  checkpoints and runs ties in start order (`src/jvm/script_threads.cpp`);
  `car_records` sorts by `Record::created`; the window, `host_input_poll_keys`
  and pads ignore the player (`src/render/bgfx_lib_backend.cpp`,
  `src/platform/host_input.cpp`). Outside the bench the clock is the steady
  clock as before; the thread and car orders are the new ones everywhere.
- **Ruled out.** The car steps on the physics team: recomputing every car
  serially after the parallel step gave the same bits; the threads'
  floating-point control word is the same (0x1fa0) on all of them.

Validation:

- Valo City replay, 30 s, `--seed 1`: eight runs with the input ignored,
  0 of 31 lines different from the reference run; `--seed 2`: 31 of 31
  different. 2 s windows with every car dumped each frame: 21 runs
  identical, 6 of them with 14-16 busy processes beside the game.
- Flat Test full throttle, 10 s: two runs identical, `[bench]` and
  `[fingerprint]` lines. Its trace moves slightly, as the frames before the
  drive now step 1/60 s: 105.42 km/h at 10 s against 105.35.
- Suites: `splash_boot`, `script_safety`, `race_vehicle`,
  `vehicle_contacts_runtime`, `sdl_input` pass. `traffic_runtime` 9 passed,
  2 failed (test 6 `local == total` or `days >= 6`, test 7 a hidden car):
  the same without the car sort, and with `-BaselineRef origin/main`
  (main's traffic files); not checked on a clean `main` build.

Not fixed:

- Before the input was ignored, 3 of about 15 runs still drifted at
  t=2 s; the mouse over the window is the likely cause, not proven.
- Other `records` walks keep the hash map's order (11 loops); none showed
  in these runs.
- The two `traffic_runtime` failures above are historical. See the
  [desktop checks](#desktop-game-checks-55) for the updated fixtures.

### Realtime samples (#746)

The realtime bench maps elapsed time to a nominal 60 Hz frame number.
Testing that number for an exact multiple could miss a checkpoint on a
slow frame or print it several times on fast frames. In a 42 s stationary
drive, 63 fingerprint lines covered only 35 of the 43 timestamps.

The host now reports the first frame of each new interval it observes.
The 10 Hz vehicle trace follows the same rule. It leaves a gap if a stall
spans a whole interval. `frame_profiler` covers skipped and repeated
frames, settling and the fixed 60 Hz schedule. The two
[stationary runs](../rendering/performance.md#stationary-city-view-746)
each logged exactly one fingerprint at each of the 43 timestamps
and one vehicle sample at each of the 421 tenths, including time zero.
The pose hash stayed constant.

## Maps as scenes (#765)

Cause: maps loaded three different ways. `GameLogic` built each add-on's
track class through `GameRef.create(..., "load Track script")`, which
allocated it without its constructor and copied its statics into fields;
`TrackSelect` then called `StartMap()` on that half-built object. Valo City's
entry was a stub (`ValoCity_Track.StartMap` = `new Valocity()`), the main menu
built `new Valocity()` and the garage `new TestTrack()` directly, and
`--bench-map` called `StartMap()` too. Each track class mixed its place
(ground, objects, camera, lights) with its logic.

Fix: one path, `MapRegistry` (contract and class tree in
[maps.md](maps.md)). The host gives a `MapInfo` per map from the class's
statics (`"map info"`) and builds the scene with its constructor
(`"load scene"`, `src/natives/natives_gameref.cpp:map_scene_for`). The main
menu, the garage, the track selector and `--bench-map` call
`MapRegistry.load`. Valo City and Test Track RPKs name the scene classes
directly (`patch/maps/Addon_Maps/Valo_City.rpk`, `Test_Track.rpk`), so
`MW_Mod/Scripts/ValoCity_Track.class` is removed. Track, City, TestTrack,
ROCTrack, Valocity and Garage are split into a scene script
(`TrackScene`, `CityScene`, `TestTrackScene`, `ROCTrackScene`,
`ValocityScene`, `GarageScene`) and the logic, which keeps the class name.
Moving `CAMMODE_*` and other statics to `TrackScene` needed static reads to
walk the superclasses (`src/jvm/jvm.cpp:static_owner`, ENGINE_CONTRACT §5).

Validation:

- Compile: all patch scripts with `compile_game_sources` (no error). The
  sources of GameLogic, TrackSelect, Valocity, MainMenu, Garage, Track,
  City, TestTrack and ROCTrack were first checked to rebuild the installed
  classes byte for byte. `class_lifetime` suite: 5 passed (new
  `inherited_statics`).
- Bench on a copy of the game with the patch: the 13 maps listed;
  `--bench-map ValoCity`, `TestTrack`, `Drag` and `Flat` load their scene and
  drive (TestTrack 86 km/h, Drag Track 95 km/h at 8 s); the same Valo City
  trace before and after the City/Garage split. Career save: the garage's
  TEST TRACK command enters TestTrack through the registry, the ROC command
  enters the open-air ROC garage. `--auto-cmd demo` goes through the track
  selector into Valo City.
- `main` on a clean MWM (`clean/game`) gives a Valo City drive that also
  stops against a car within 8 s: not a regression.
- Second round: CarLot and CarMarket split (`CarLotScene`,
  `CarMarketScene`), Flat Test and Tsukuba split, `StartMap` restored as the
  map's start step (Tsukuba shows its mode dialog there). CarMarket's source
  rebuilds the installed class (only the compile stamp differs). Career save:
  the car lot (111), new (112) and used (122) dealers open and close; TEST
  TRACK goes through `load` and `StartMap`. `--bench-map Flat` 93.6 km/h and
  `Tsukuba` 86.8 km/h at 8 s.
- The Test Track exit prompt and demo dispatch failures originally seen
  here are covered by the [desktop checks](#desktop-game-checks-55).
- Third round: the game data keeps four add-on maps (Valo City, Test
  Track, Flat Test, Tsukuba Circuit, now with its split); the MWM add-ons
  without sources, their MW_Mod scripts and `maps/DamageTrack`,
  `maps/DriftTrack` are removed (openslrr-data). Bench: the selector lists
  the four maps; Tsukuba and Valo City load and drive.
- Fourth round: each map's scripts moved beside its files
  (`maps/city/Scripts`, `maps/test_track/Scripts`, `maps/ROC_track/Scripts`);
  every `Scripts` folder under `maps/` is on the classpath from the start.
  `class_lifetime` 6 passed (new `map_script_folders`). The moved classes
  rebuild as before (Valocity differs only by the case of a pack path).
  Bench: Valo City gives the same trace as before the move (4.06 km/h at
  6 s); Tsukuba 75.4 km/h at 6 s; career: HIT THE STREET, TEST TRACK and the
  ROC (enters `ROCTrack`) without script errors. The ROC run logs five
  `GameRef.load(File)` misses while loading parts (`N2o_Rail.cfg`), not
  checked on `main`.
- In game by hand: pending.
