# Vehicles, parts and driver: issue notes

Verified notes on physics bodies, steering, stock part data, the
dashboard, nitrous, opening panels and the seated driver. The driving
model is in [driving-model.md](driving-model.md); the physics clock and
engine calibration in [physics-tick.md](physics-tick.md).

## Driver placement and lifetime (#746)

The script can reparent a seated render or remove the car before the
next driver update. The existing `corpse 0 0` and driver release paths
missed these cases. A change of parent now clears the seat flag, local
seat override, bone overrides and interpolated pose. Replacing a figure
releases the previous seat and duplicate mask. A figure moved to a
different car keeps its new parent. Repeating the same parent is a no-op.
`driver_mask` exercises reparenting, idempotence and orphaning.

The career replay exposed an outstretched arm through the MC GT's door.
The stock ROC save used for this check has a steering mount and no wheel
installed (741 seated frames in the 11 s fixed Valo replay). The old
grip solve ran only for an installed wheel. In this case use the CFG
steering frame and the existing fallback rim radius. Both arms stayed
inside in the matched chase view. A stock Baiern with its wheel installed
still uses the rim mesh and follows the column. The fallback does not
install a part or alter the save.

Driver timers now separate seat lookup, placement and duplicate masking,
head and spine, hands, and feet. The Baiern replay measured 0.055 ms on
average, 0.253 ms worst, with placement and masking at 0.219 ms worst.
The MC replay measured 0.037 ms and 0.126 ms respectively. Neither
reproduced the 1.1 ms outlier reported in #662.

## Free-running physics waits (#713)

The host can pause and resume the same batch storage before the solver
reacquires its mutex. Checking only the paused flag could leave the worker
asleep at zero time scale or waiting on an old deadline. `PhysicsClock`
now counts resumes under the mutex. Both waits reconsider the new schedule
when that count changes.

After a stall the solver can drop time beyond its 100 ms backlog while
the host is already waiting. `catch_up` now evaluates the original sync
instant against the corrected game clock on each wake. The one-step
tolerance, 50 ms wait limit and adaptive rate thresholds stay the same.

To check both cases, hold the worker outside the mutex through a pause and
resume from zero or slow motion to normal speed. Either wait must wake
without another pause. Separately, let the host start waiting with 250 ms
owed at 1000 Hz before the worker runs. After discarding the excess, the
host should only wait for the steps still due at its original sync
instant, with the usual one-step tolerance.

A local harness compiled the clock with a gated worker wait and a
counter in place of simulation. Four repeats per case on Windows and
Linux reproduced all three stale waits before the change. All twelve
passed on each platform afterwards. In the backlog case the worker ran
100 steps before the host paused it again.

Real-time full-throttle runs with `--bench-realtime` and seed 42
completed in Valo City (35 s) and on the Test Track (17 s). The final
debug samples reported 1000 Hz and no dropped time in either scene.
These runs check the live solver. Fixed-step replay uses a different
worker and cannot reproduce these waits.

## Vehicle footprints for ground shading (#713)

A lane car can move on the road with zero solver ticks. Parking clears the
tyre contact flags, and the chassis drawn between ticks can differ from the
last physics pose. Using those flags or the simulated centre of mass would
drop a parked car's shading or shift it away from the wheels.

`part_vehicle_footprints` collects the drawn chassis frame and inherited fade
on the host, using the cached list of cars. The primary render key identifies
the corresponding instance for this frame only. The frame uses script
coordinates. The measured chassis box and four tyre bottoms use chassis-local
metres. The box includes the primary render's placement and excludes attached
panels. It stays zero until the chassis has a measured box. Collection never
loads a model, queries the floor or joins a physics batch.

Fitted wheels follow the published steered hubs. Lane animation poses inline
wheel meshes directly, so collection removes each mesh's local offset to
recover its hub. Tyres without a specified width use the tyre effects'
10 cm half-width. A missing corner has zero width. The renderer determines
the height over a receiving surface.

`traffic_runtime` checks the moving lane Taxi and settled Wagon and Teg.
`vehicle_contacts_runtime` checks parked inline and mechanical wheels before
and after configuration, plus the drawn pose, inherited fade, hidden parents,
other worlds and an elevated car during a physics batch.

## Physics batch allocation and part scans

Each physics batch grew its list of cars by moving earlier entries. Each
entry has space for the full vehicle dynamics state, even for a traffic
car that only needs a contact body. `prepare_batch` now reserves
room for the chassis count before collecting cars and AI peers.
For lane cars the host validates the contact body before constructing
the solver record in its reserved slot. This removes the remaining
move of a full dynamics record per visible lane car. The live ID order
and ownership of the published body stay the same. A fixed 10-second
collision drive matched all 11 reference samples in the worker and
inline modes.

Two other host loops visited every installed part on each update.
`part_physical_cars` now reads the chassis in the original registry scan
order. The same cache rebuild keeps the creation order used by the
solver and AI. Visibility, external motion and physics readiness are
still checked on each call.

A hit or a saved dent flags panel cages for inspection. `commit_batch`
checks the panels in registry order until a scan finds none active.
Chassis cages still follow their own solver steps. Repair or removal can
cause one extra scan. Solver rates, contact order and damage publication
are unchanged.

The synthetic `physics_recovery` case covers chassis insertion, hiding,
external motion and deletion. The `vehicle_contacts_runtime` crash case
checks that a hit after idle frames publishes a displaced panel mesh,
excluding the glass that is reshaped when a lamp is assembled.

## Car pair traversal in dense traffic

In a Valo City night replay the final profiler window showed 0.483 ms
per frame for car pairs. Its last solver step listed 61 bodies, 59 of
them kinematic. Of 1,830 possible pairs, the solver always rejected the
1,711 pairs made up of two kinematic cars.

`simulate_step` reuses the live ID order inside a batch when all cars
were listed with distinct IDs. It still validates each passive body and
removes any that fail. A partial list or duplicate IDs cause the next
step to sort again. All cars remain available to loose and free bodies.

After the step team joins, its index buffer holds the positions of
non-kinematic cars in the ordered list. Each kinematic car visits only
later positions from that buffer. All other cars still visit every later
body. Kinematic ownership is fixed for a batch. A hit can wake a parked
car or suspend a faulty body, so the loop checks those states at each
pair and refreshes the bounds after a hit.

The `physics_recovery` mixed-traffic test checks both live ID orders of
physical and kinematic collisions, plus two kinematic cars on a collision
course. The reduction in candidate pairs depends on the mix of traffic.

## Contact order after a panel breaks away (#55)

The solver applies one impulse at a time. In the seed 42 Valo City drive
the Baiern lost two panels on the first impact. Two runs of a Linux
build could then differ because detached bodies came from a hash table
keyed by pointers. Forcing creation order on that build gave one result
five times. Reversing it gave the other result five times.

The host now keeps the loose bodies in a map keyed by the part's creation
number. It uses the same number to commit a batch and to remove an entry
when a part settles, is destroyed or is fitted again. Free PhysicsRef
bodies are collected by live ID. The `physicsref` test activates six boxes
out of order and fixes and releases one of them again.

Installed shells also broke ties in different orders on Windows and Linux.
Before the fix, a detached panel's position differed by about 4 cm one
frame after release. The installed tree now visits siblings by slot ID.
Stock assembly still chooses mounts in CFG order (#383). On both hosts a
two-slot reassembly test in `save_persistence` failed before this change
and passed afterwards. The [city test](../world/notes.md#desktop-game-checks-55)
also compares worker and inline batches through the collision.

## Physics shutdown in short sessions (#55)

On Windows the two-frame dialog fixture intermittently hung after
logging a successful exit. The same input completed 16 consecutive
runs in each of the batch and inline modes. In the default mode the
physics clock can keep taking steps after `part_physics_end`, even in
an empty scene. It could still be using the solver team at teardown.

`close_game` now calls `part_physics_join` after disabling the script
pump, before shutting down script threads and the renderer. This waits
for the active step and leaves the clock paused. The previously failing
fixture completed 60 consecutive runs with the default clock and the
original timeout. The full `engine_boot` test passed on Windows and Linux.

## Stock body colour after a save and reload (#55)

`Part.addPart` assigned the descriptor's body colour to all attached
parts. On the first reload, `Part.setTexture` ignored the colour on
parts without a CFG texture slot. A Baiern kept all 80 parts but lost
59 unused paint references. Reloading on the same operating system
gave the same result as copying the save between Windows and Linux.

Stock assembly now checks the CFG slot just as `paint_one` and
`Part.setTexture` do. The private `race_vehicle` test checks both
paintable panels and parts with no paint slot on the Baiern and Enula.
It failed on each car before the change and passed on Windows and Linux
x64 afterward. With the [numeric array fix](../scripting/notes.md#numeric-arrays-and-saved-gear-ratios-55),
the Baiern's vehicle file survived both transfers byte for byte.

## Inertia on ARM64 (#55)

The old diagonal terms subtracted the axial square from the total squared
distance. With floating-point contraction on Apple Silicon this left a
nonzero residual for a mass exactly on the axis and could discard the
contribution of small transverse offsets. `mass_properties.cpp` now sums
the two perpendicular squared distances directly. The `mass_properties`
test checks both a collinear mass and a thin assembly on ARM64.

## Per-body physics failure containment (#75)

The rigid-body kernel deliberately throws on invalid mass/bounds/orientation,
non-finite frames and non-finite integration state. Keep those kernel checks:
the owning runtime now contains failures at each chassis, loose-part and free
PhysicsRef body rather than allowing a frame pump to unwind a Java dialog or
terminate the host. std::exception failures are reported and handled locally.

Chassis configuration is transactional (configure/set_frame on a candidate).
An invalid chassis is suspended with physics_pending_placement cleared; a step
failure restores its saved rigid body and the last finite local pose, resets
motion and interpolation and leaves other chassis ticking. Pose orientation is
reconstructed as in dynamics_sync. With no valid pose to restore, the node is
hidden. The normal start/wakeup path can retry simulation; unchanged bad data
will suspend it again. A chassis failure is logged once per record lifetime.

Loose-body creation also configures a candidate. Failed native map promotion
cleans partial nodes, keeps the ordinary scenery and suppresses repeated retries
for that resource until the part runtime is reset. A failed active loose body
is removed; a promoted map prop returns to its authored placement. A failed free
PhysicsRef restores its last published finite pose and is removed from simulated
bodies. Failed loose/free contact steps restore the collision partner's saved
rigid body too. These guards do not roll back arbitrary script/asset mutations
or promise recovery from allocation failure.

GameRef.setMatrix rejects non-finite position/rotation before mutation. WheelRef
setters reject non-finite scalar or Vector3/Ypr fields atomically; finite values
retain their existing semantics. Numeric overflow generated later in the solver
is caught before an invalid body frame is published. Free bodies now have an
explicit first-configuration flag (live_id can legitimately still be zero), and
free-body state plus failed-native-type suppression reset with part registration.
No native signature is added; the kernel and normal physics tick remain intact.

Validation: physics_recovery is 0/8 passing on f3638a1 and 8/8 on the fix. Its
isolated synthetic RPK/CFG/SCX fixtures cover NaN poses, malformed free-body
bounds, invalid free frames, zero-height chassis bounds, corrupted chassis
pose/orientation, wheel updates, extreme finite velocity overflowing the render
frame, and transactional invalid map-body creation. A native pump callback
returns after the numerical failure while a healthy chassis keeps ticking.
This is not an automated real Dialog.display test. Active detached-panel failure
and contact-partner rollback paths are implemented but not separately fault-
injected by this suite. map_props and physics_position regressions pass. The
Release build and native audit checks pass. In-game driving/collision/dialog
smoke validation is pending. Evidence: assets/validation/physics-recovery.

## Initial garage steering (#125)

The setsteer command updated steering_input/request but placed attached parts
using the existing dynamic hub matrices. The steering wheel read the new scalar
while the wheels kept the prior pose until another operation recomputed it.
When dynamic_frames are already available, setsteer now calls pose_wheels,
which rebuilds steered/rolling frames from the current suspension state and
places/relinks the assembly. It does not integrate physics, change chassis pose,
repark the car or reset wheel spin. Before dynamic frame initialization the
existing rest placement path is preserved; later parking reads the saved steer.

Release x64 compiles; knowledge references 219 checked, zero errors. Source
trace: Garage.java sends setsteer -0.7 on entry and mechanic-mode changes.
No automated assembled-vehicle regression or agent in-game validation claimed.
Manual check: enter/load the garage and inspect wheel braquage before touching
any part; change mechanic modes and return from catalog/dealer, then confirm
normal driving steering still works. Notes stay in this file.

## Anti-roll bars: stock data behind the catalog branch (#300, PR #307)

Read-only scan of `game/parts.rpk` (RPAK TOC; the 16-byte TOC header sits after
the dependency table, as in `src/resources/rpk_index.cpp:RpkIndex::parse_rpak`):

- The stock RPK already holds 48 bar resources. They hang under
  `0x0220 "anti-roll"` → `0x021F "_hidden_"` → `0x0019 "runinggear"`, in nine
  brand folders `0x00DC..0x00E4` (Baiern … Shimutshibu). The stock Catalog only
  browses `0xF229` (Suspensions), so the hidden branch never showed. PR #307
  adds `parts:0x0220r` as a second root of the Running Gear/Suspension page;
  no RPK byte changes. `0xF232 "anti-roll"` under Shocks is an empty folder.
- The brand folders live in parts.rpk, so the Catalog's car-pack filter
  (`id() >> 16` against car packs) never hides them: every car sees all 48 bars,
  as it already does for the Suspensions brand folders.
- Each bar RSD is `script parts\running_gear\scripts\sways\swaybar_*.class` +
  `native part parts\running_gear\scripts\swaybar.cfg`. That CFG has
  `compatible 0x00004000 1`; `parts:0x4000` is the base class node
  `Swaybar` (`script java.game.parts.rgearpart.Swaybar`). Car mounts use
  `attach 0x00044000 1`, dependency 4 = parts.rpk. Fit is therefore generic:
  any bar fits any 701 (front) / 702 (rear) mount; the front/rear in the name
  is not a restriction.
- Only ten stock chassis CFGs author mounts: Duhen ×4 (701+702), Focer ×3
  (701+702), Einvagen ×3 (701 only). Other cars can buy a bar but cannot fit it.
- All 48 scripts set `force = 25000`, `damping = 2500`: every bar is
  functionally identical. Stock data also gives the six Ishima bars and the
  Duhen 1.8/2.0/2.2 bars `name_prefix = "Duhen SunStrip 1.5 DVC"`, which the
  patched `Swaybar.calcStuffs` now shows in their names.
- The Java `updatevariables` still has its `addrollbar` commands commented
  out; the host reads `force`/`damping` from the installed part instead
  (`src/resources/part_runtime.cpp:configure_anti_roll`).
- Every stock racer script lists its bars in commented-out
  `stock_parts_list_RGear_sways` lines (Focer RC 300 also `stg_1_`). `Chassis`
  already pushes that list with the other running-gear lists, and
  `src/resources/part_runtime.cpp:add_part` destroys a part no slot accepts, so
  a listed bar without a mount adds nothing. #311 adds the missing mounts to
  the 17 other racer chassis CFGs (Einvagen gets 702 only) and uncomments all
  24 lists. Stock lists that named the wrong bar are corrected: Duhen 1.5 rear
  `0x41FF` to `0x017C`, Ishima Enula WRZ `0x41FF` to `0x0195/0x0196` (stage 1
  `0x0197/0x0198`), WR SuperTurizmo `0x41FF` to `0x0197/0x0198`.
- **The installed MWM 2.2.1 car classes are not built from `sources/`.** MWM
  added stock neons to the NOS branches: five `addPart( parts:0xD2xxr, "<color>" )`
  after the canisters of each branch (`parts:0xD273` Red, `0xD285` Green,
  `0xD288` Blue, `0xD291` Cyan, `0xD294` Aqua, `0xD279` Pink, `0xD276` Purple,
  `0xD282` Orange, `0xD267` Yellow, `0xD270` White; neon RSDs under
  `parts:0xF24B`). The count per branch varies (5, 7 or 8). The SuperDuty top
  branch replaces the four canisters with two bottles (`parts:0xD215` Botle,
  `0xD339` Double Botle), ten neons and `cars.racers.SuperDuty:0xD1` rollbar
  (the RID form must match the `stg_` list one exactly, or the constant pool
  differs). No MWM car
  source ships, and recompiling `sources/` would drop them. The bundled compiler
  reproduces original classes byte for byte (only header bytes 9-11 differ;
  source line numbers are encoded in the tree), so a reconstruction is proven
  by an identical output. The reconstructed sources are in
  `patch/cars/racers/*_data/scripts/src/`; see scripting/compiler.md.
- **The local `game/` may hold an installed patch.** On 2026-11-22 the patch
  (sl, parts and ten car classes) was copied into `game/` for in-game tests, so
  tests that expect stock classes failed there. To test against stock, build a
  hard-linked view whose changed files come from the untouched MWM 2.2.1 copy
  and run the test executable from it; `tests/test_swaybars.cpp` builds its
  patched game view the same way (patched files replace their link, never
  written through).

## Dashboard pins: CFG `cockpit_rpm` / `cockpit_speed` (#301)

- Format, from the MWM executable (SHA-256 `b284a7a5…2b03`, read-only
  disassembly): `cockpit_rpm` (0x00444B60) and `cockpit_speed` (0x00444CB0)
  scan `x y z yaw pitch roll render offset factor low high` with
  `%f %f %f %f %f %f %d %f %f %f %f`. The game's own scanner (0x00553890)
  reads `0x` hex for `%d`, so stock ids parse. Defaults (constructor
  0x004467D1): offset 2.2, factor -0.0005 rpm / -0.02 speed, low -2.2,
  high 2.2. The render is resolved as type 14 against the owning pack.
- Update (0x0043C0A0, mode 1): `angle = value * factor + offset`; below `low`
  it becomes `low`, otherwise above `high` it becomes `high` (no swap). The
  pin is posed at `(yaw, pitch, roll + angle)`, which with
  `src/resources/part_config.cpp:part_pose_matrix` (yaw, pitch, then roll) is
  a turn about the posed local Z axis. Values (0x0045283C): rpm is
  `|engine rad/s| * 9.5493` (0x005F0C14), speed `|velocity| * 3.6`
  (0x005F0C04), the same sources as `osd_rpmpin` / `osd_spdpin`.
- The modding tool's `needles.ts` description (field order, defaults, Z spin,
  km/h) matches the binary. Its "SLRR units, pi = 3.147" remark has no
  counterpart in the engine: the angle goes straight into the roll in radians.
- Stock data: 17 racer cfgs in `patch/` and 24 in `game/` carry both lines,
  all with pin `0x00020037` = `cars:0x37` (`cars\meshes\pin_small.SCX`).
  Enula, Nonus, SuperDuty pitch their pins; Einvagen rests at its `high` 1.5
  because its offset 2.2 is above it.
- OpenSLRR: `include/slrr/part_config.hpp:CockpitNeedle`, parsed in
  `src/resources/part_config.cpp:parse_part_config` (a line without pose and
  render, or with a bad number, goes to `unknown` and does not invalidate the
  cfg), angle in `src/resources/part_config.cpp:cockpit_needle_angle`. The
  chassis (`native_kind == "car"`) gets one RenderRef child per defined pin in
  `src/resources/part_runtime.cpp:render_part`, kept in `Record::needles`, not
  in `renders` (deformation, lamp snapping and HUD bounds must not see a part
  that turns). `src/resources/part_runtime.cpp:pose_cockpit_needles` sets
  their matrix every `part_physics_advance` after the steering column;
  `part_destroy` removes them and `part_visit_gc_roots` marks them.
- Build 606 only updates the pins in a view whose flag `+0x3C` is set and
  destroys them otherwise (0x00452836, view record `car + idx * 0x2B8 +
  0x11C`); the flag is not decoded (probably the internal camera). OpenSLRR
  keeps them on every car with the lines, in every view.
- CTest runs `cockpit_needles_test --synthetic` to check gauge limits,
  malformed inputs and shifter defaults. The complete suite in
  `tests/test_cockpit_needles.cpp` also checks the Baiern (flat) and Enula
  (pitched) at rest and driving, fixed pivots and axes, and pin removal when
  the car is destroyed. Those cases need the original cars.
- Pin material: `cars\meshes\pin_small.SCX` is SCX3 with one group of flags
  `0x101` (SCX3 blend) on `cars	extures\Pin.dds`, a DXT5 card that is clear
  except for the needle. The vehicle path
  (`src/render/bgfx_lighting.cpp:draw_instance`) only sent the SCX4
  transparent bit `0x40000000` and flag-256 flames to its blended pass, so the
  card was drawn opaque: a black square behind each needle. SCX3 blend now
  blends on any vehicle mesh without `light_flags`. In the MWM `cars/` and
  `parts/`, the other SCX3 blend groups are lamp glows (`lampglow.SCX`,
  Focer and Enula light meshes), drawn with `light_flags`, so unchanged.
- In game (`--bench-drive`, ValoCity, Baiern, F1 with the #318 fix): both pins
  show on the dashboard dials at rest, thin needles with no card. The chase
  view and the overlay pins are unchanged.

## Nitrous driving and exhaust (#303, #304)

- Ownership: `src/resources/part_runtime.cpp:configure_drive` takes mapped axis
  31 from the controlled mechanical car. Native remaining starts at zero;
  `reload` fills the script capacity, while refresh only clamps. `Canister.actual`
  remains unchanged script save data. Stock Track reloads on entering driving;
  arbitrary save/load does not preserve the native aggregate. HUD fill is the
  remaining/capacity ratio, only for positive injector consumption.
- Physics: `src/physics/vehicle_dynamics.cpp:VehicleDynamics::step_drive` keeps
  dry torque and accepts an optional wet dyno callback/input, blending after the
  predictive limiter. No #215 dyno or torque-gain correction is copied. The Part
  owner consumes `RPM * .0002 * input * limiter * dt * consumption_nitro` once per
  fixed solver step. The stock injector's nominal RPM/throttle fields are not
  exported. Audio uses the configured one-shot or default `sound:25` once per
  press; release, pause, reset and teardown do not create extra triggers.
- Evidence: direct read-only MWM executable disassembly, SHA-256
  `b284a7a53909d0b9ce59d59ddc11e14df40a7eb74d86fa76efb06305aadc2b03`,
  plus MWM Chassis, Canister, NOSInjectorSystem, Track and ControlSet sources.
  Addresses, version distinctions and upstream checks are in
  [EXTERNAL_RESEARCH §7](../research/EXTERNAL_RESEARCH.md#7-migrating-mechanics-from-slrr_rev).
- Actual authored asset: mufflers resolve `particles:1E` through `MW_Mod:28`
  (`NOS_Flames.SCX`, SCX3 flags 0x101, 48 vertices/16 triangles) and `MW_Mod:27`
  (`NOS_Flames.png`, RGBA8 425x554). Independent SCX parsing and full PNG
  CRC/zlib/filter decode establish alpha 0..209, not an opaque card. PNG uploads
  are premultiplied; only flag-256 transparent vehicle sections use the matching
  blend and no depth write. Flame geometry is excluded from lamp-glass snapping.
- Flag-256 mesh/fake-light visibility uses eligible injection, >1000 RPM,
  throttle >.01 and a shared deterministic 30% simulation-clock pulse. This is
  explicitly not the original per-render-child RNG cadence. Collection and
  cameras do not spend fuel or resample it; paused physics freezes it.
- Baiern's pipe carries two separate `particles:1F` FakeSpot children. All
  placements survive collection. `src/render/bgfx_lighting.cpp:LibBgfxBackend::draw_nitro_flares`
  draws their authored central atlas glow with source depth; they never enter
  physical road-light arrays. The Flares option gates this view-only draw.
  Sizing follows the existing sun approximation, with mode-2 atlas/cm-offset
  evidence from SLRR_rev `2663d686`. Original size units, directional convention
  and ray/ghost fidelity remain unverified; no arbitrary backward rotation,
  floodlight, replacement texture or particle emitter is introduced.
- Regression entry points: `tests/test_nitrous.cpp`, `tests/test_sdl_input.cpp`,
  `tests/test_vehicle_dynamics.cpp`, `tests/test_script_lights.cpp` and the
  `scene_shadow_gpu` nitrous case. Compilation and actual gameplay captures
  must still be reported separately; these sources alone are not pixel acceptance.
- In the private MWM test run (#55), `start` released the chassis but left
  the ignition off. The test now selects `engine auto` (#504). Its separate
  solver prediction includes the cold idle offset (#553), which affects
  pumping loss. The stock injector consumed 0.000254386933 over the 17
  solver steps in the Linux check, matching the prediction. The full
  lifecycle test also passed on Windows with the original tolerances.

## Doors and hoods open with build 606's spring (#327, from #204)

- Before: a script open/close (`Part.flap`, `flap_toggle`) drove the hinge
  with a critically damped servo (9 rad/s): the panel glided to its stop like
  an interpolation. In the original game it visibly shakes.
- Build 606 (read-only disassembly): `flap_toggle` (0x00474B00, switch on the
  command) only sets flag 2 (open) or 4 (close) at joint+0x88, bit 1 being
  the latch (0x0043F280 releases it). The flap solver (0x0043F850; the drive
  at 0x0044030D) adds `gain * (target - edge) * dt` to the free edge's
  velocity, with no damping term there: open targets the edge at
  `0.05 lo + 0.95 hi` of the CFG travel and close the `lo` pose, both with
  gain 60 (0x42700000); otherwise the gain is a per-joint value at +0x34,
  used only above 0.1. Gravity acts on the same edge, so a heavy hood sags
  about 9.81 / 60 m below the target. Not decoded: the term scaled by
  joint+0x7C at 0x0043FF05 (likely a damping), and the CFG field order of
  +0x24 / +0x28 / +0x34.
- OpenSLRR (`src/physics/flap_hinge.cpp:flap_step`, `FlapTuning`): the open
  hold is `script_spring * (0.95 upper - angle) - script_damping * rate`
  (60 s⁻², 2.3 s⁻¹, a host damping ratio near 0.15 in place of the undecoded
  term), the close drive the same spring aimed 0.35 rad through the closed
  pose. The opening counts as finished once the panel has been free for 1 s
  and moves under 0.05 rad/s; the weaker door-check limit applies only then.
- Simulated (Baiern door, 1.134 rad travel): it reaches the stop at 0.25 s,
  falls back to 0.95, returns to the stop at 0.8 s and rests near 1.05-1.08
  by about 1.2 s. The Baiern hood rests near 0.66 of its 0.873 travel. A close
  latches in 0.2 s. Tests: `tests/test_flap_hinge.cpp` (12/12), including the
  overshoot onto the stop and the fall back below the target.

## Driver duplicate visibility (#112)

`DriverSeat` now owns a `GameRefRenderMask`. The duplicate-render mask is rebuilt
when the scene revision, root, kept render or resource type changes, rather
than undoing visibility and breadth-first walking the world on every pose.
Creation/upsert, removal, clear, alias binding, changed parenting and resource
type changes invalidate it. All production GameRef type assignments use
`gameref_set_type`; direct metadata mutation outside these entry points must
explicitly use upsert or the appropriate setter. Upsert conservatively
invalidates even an existing entry, as callers may initialize more metadata
afterwards. Ordinary transform changes and redundant parent assignments do not
invalidate. Frequent scene mutations can therefore still cause repeated walks;
there is no measured in-game frame-time claim.

Rebuild traversal has no 4,096-node cutoff and visits each canonical key once,
terminating even with aliases/cycles. Already-empty renders are left alone.
Release restores only entries hidden by this mask, checking their per-creation
incarnation so a recycled key or cleared world is never unhidden accidentally.
Incarnations continue across clear and do not alter live IDs or Java GC roots.

Release build and driver_mask, live_lookup, script_safety, ped_crossing pass.
The driver-mask fixture checks a duplicate after 5,000 nodes, 10,000 unchanged
cache hits, motion/no-op parenting, late creation, type/reparent/world changes,
alias/cycle traversal, original hidden visibility, removal/reused keys and
clear/release. This tests the shared production mask used by pose_driver, not
seated animation or a full garage transition. Evidence:
`assets/validation/driver-mask/after.txt`. No production Java/native API change.

## Driver head in the cockpit camera (#320)

- `src/resources/part_runtime.cpp:pose_driver` aims the seated driver's neck
  at the car's first cfg camera, 7.2 cm below it, so camera 0 sits in the
  head. The cockpit camera also leans with acceleration (`cockpit_offset`, in
  `part_camera_pose`), and the face then filled the view (seen in a bench
  drive: the driver's face from the front at full throttle).
- While this car's `_hostCockpitCamera` is camera 0 and is the scene camera
  (`fullscreen_script_camera`), `pose_driver` shrinks `Bip01 Head` to 1/1000
  about its joint with `src/resources/character.cpp:character_scale_bone`.
  Hair and face follow the head bone; neck, body and hands stay. The pose is
  rebuilt from bind every frame, so the head is back in every other view,
  for other cars and for the other internal cameras.
- Not checked: whether the original exe hides the head the same way (the
  view flag `+0x3C` of #301 is a candidate). The head is also missing from
  the car's shadow and mirrors while in the cockpit view.
- In game (`--bench-drive`, ValoCity, Baiern, F1 with #318): before, the face
  in front of the camera on six shots at full throttle; after, none. F3 back to
  the chase view runs unchanged.

## Driver hands on the wheel (#302, P2)

- `src/resources/part_runtime.cpp:pose_driver` aims each hand at the rim at
  ±1 rad from the top (radius = rim radius − 1.5 cm). It used to put the wrist
  7.8 cm behind that point along the seat's +Z and leave the hand on the
  forearm's bind orientation.
- Measured on stock Baiern and Enula, wheel centred and at both locks (bench
  drive, temporary log; the "palm" is the wrist plus 8 cm along the hand
  bone's X axis): the wrist target was always reached (reach 44–52 cm for a
  62 cm arm, no clamping), but the palm sat 2–3 cm inside the rim, 0.5 cm at
  Enula's right lock. On a raked column the seat's +Z is not the wheel axis,
  so the wrist landed 4.1 cm (Baiern) or 6.5 cm (Enula) out of the wheel
  plane instead of 7.8 cm.
- First fix (06610f4): the wrist on the elbow-to-palm line and the hand's X
  axis pointed at the rim. The palm point then sat within 1.2 mm of the rim,
  but in game the fists only rested on the wheel: the stock driver
  (`humans\drivers\vin.SCX`, 20 bones) has a single `Bip01 L/R Hand` bone and
  no finger bones; the fist is modelled closed.
- Grip: in hand space (bind pose, vertices weighted to the hand bone) the
  fist spans x 1.7–12.1 cm, palm toward -Z, and its grip hole is at about
  (9.5, 0, -1.2) cm, open along the hand's Y axis (both hands; the left one
  is mirrored in Y). `pose_driver` now puts that hole on the rim's centreline
  with Y along the rim, the palm (-Z) toward the wheel's centre and X as
  close to the forearm as that allows, solves the arm to the resulting wrist
  (two passes) and turns the hand with two `character_align_axis` calls (X,
  then Y, which is a twist about X).
- In game (cockpit view, Baiern, with #318 and #320 applied): the rim now
  runs into both fists. Not checked: steering locks in game, other drivers
  (the grip-hole numbers are for `vin.SCX`), P3 (gear-shift gesture).

## Gear-shift gesture (#302, P3)

- Build 606 (read-only disassembly of `StreetLegal_Redline.exe`): the chassis
  cfg line `shifter x y z [yaw pitch roll]` (handler 0x00444990) stores the
  lever knob at car+0x9AC. No stock racer has the line (only
  `cars\traffic\Wreck_data`), so the knob stays at the chassis origin.
- On a gear change (0x0044D0C0, gear at +0x1DF8, 0 = N, 1-6, 7 = R) the exe
  plays `sfx_gearchange`, sets two timers to now + 0.3 s and now + 0.7 s,
  and re-targets the console-side hand (right when the seat x < 0, otherwise
  left) to the knob plus an H-pattern offset per gear (table 0x0063C6B0,
  metres): N 0, 1 (-0.05, 0, -0.05), 2 (-0.05, 0, 0.05), 3 (0, 0, -0.05),
  4 (0, 0, 0.05), 5 (0.05, 0, -0.05), 6 (0.05, 0, 0.05), R (-0.09, 0, -0.05).
  When both timers have run out, 0x0044D260 puts the hand back on the wheel.
  The driver setup (0x00449200) reads the bone names `lfbone`, `rfbone`,
  `lhbone`, `rhbone`, `sthbone` and `gsbone` from the human, with Biped
  defaults; no stock human overrides them.
- OpenSLRR: `PartConfig::shifter` (parsed in
  `src/resources/part_config.cpp:parse_part_config`), and
  `src/resources/part_runtime.cpp:pose_driver` keeps the last gear per
  `DriverSeat`. A change starts a 0.7 s gesture counted in physics ticks (a
  pause holds it; releasing the seat cancels it). The console-side fist moves
  to the knob over 0.15 s, closes across the car with the palm down, and
  eases back over the last 0.15 s. The exe switches the hand at once.
- Tests: `cockpit_needles` case `parse_shifter_line`. In game (bench drive,
  Baiern, cockpit view): on the 1 to 2 shift the right hand leaves the rim for
  about 0.7 s and returns. With the knob at the chassis origin it goes below
  the view, as the stock data implies.

## PhysicsRef position readback (#86)

World PhysicsRef objects with a physics shape now return a fresh Vector3 from
canonical GameRefState.pos, the position updated by the free-body simulation.
Previously the stored setMatrix argument always won, hiding subsequent motion.
A body made static after moving must also report its current state.

Shape-less OSD hit rectangles retain their script-space position copy. They use
setMatrix for hotspot coordinates but physicsref_set_matrix deliberately does
not create a physical pose for them. Both paths return independent vectors so
Osd.moveFocus cannot mutate the stored rectangle position through its result.
No Java changes or section-specific exceptions are introduced. This fixes an
existing native readback contract; it does not change integration or collisions.

### Validation

Release x64 compilation succeeds. Tests invoke registered native methods,
create real box state and update its position as the simulation does. They
cover moved bodies, frozen bodies, independent results, and shape-less OSD
coordinates. The state update is deterministic; this is not a solver test.
Main c26ef62: 2 pass / 2 fail. Corrected: 4 pass / 0 fail.
Knowledge references: 219 checked, zero errors.

```powershell
./scripts/run_save_io_tests.ps1 -Suite physics_position
./scripts/run_save_io_tests.ps1 -Suite physics_position -BaselineRef c26ef62
python scripts/check_knowledge_refs.py
```

[Before](../../assets/validation/physics-position/before.txt) /
[after](../../assets/validation/physics-position/after.txt).
In-game validation remains pending: inspect moving PhysicsRef readback and
navigate menu focus with the arrow keys. There is no in-game screenshot yet.

## Tyre squeal, skid marks and collision sounds

Cause: the host never played the stock tyre or impact clips and drew no tyre
marks; only the SfxTable engine loops, nitrous, horn and radio sounded.

Stock data: `sound.rpk` has `surface/slide` (0x06, SLIP3.WAV), `surface/roll`
(0x08) and `collision` (0x0b, Collision.wav); `collision/chassis` (0x13) and
`collision/window` (0x14) have empty payloads, so the parent 0x0b holds the
clip. The exe reads per-material `skid_PS`/`skid_SM`/`skid_SMcolor`/`skid_SFX`
from map SCM files and `particles/scripts/skids/sliding/*.cfg` (maxcount 100,
width, uv, fade) for marks. None of that is read yet. SLRR_rev 4ca11c2
implements squeal and impacts (`SLRR_rev:src/audio/vehicle-audio.ts`) and marks
(`SLRR_rev:src/render/tire-effects.ts`); both were migrated.

Fix:

- `update_slide_audio` (`part_runtime.cpp`): one SLIP3 loop per car from its
  most slipping wheel in contact (not a hub on the road), gain
  `clamp((slip - 2) / 10) * 0.3 * skidLoudness(speed)`, pitch 0.92-1.15 with
  the slip (a host addition; SLRR_rev keeps 1). One loop per car, not per
  wheel, keeps the mixer's 24-loop budget for engines. A sideways snap above
  14 m/s with 3.4 m/s lateral slip plays `surface/skid_ok.wav` once.
- `play_impact_audio`: `commit_batch` keeps each car's hardest impact of the
  batch (at 1000 Hz one crash reports many ticks) and plays Collision.wav,
  plus `MetalHit2.WAV` above 7 m/s and `Metal_plane_hit_04.WAV` above 14 m/s,
  at most every 160 ms per car.
- `skid_marks.cpp`: SLRR_rev's mark strips without the smoke. Per wheel, a
  scrub over the threshold (load >= 300 N and slip ratio > 0.25 with slip
  speed > 2 m/s, or lateral speed > 5.5 m/s) starts a track; 0.28 m quads
  follow the contact patch, fade in and out over 0.45 m, and a still burnout
  adds a short quad every 0.14 s. A ring of 1400 quads caps the count.
  `update_skid_marks` samples the published wheel state once per host frame
  in `finish_physics_frame`, so the 1000 Hz free-running clock adds no work.
  Map unload (`part_drop_actors`) clears the ring.
- `draw_skid_marks` (`bgfx_lighting.cpp`): one transient draw in the world
  view after the world, multiplicative blend (the mark only darkens),
  emission path over a white mask so sun, shadow and fog do not touch it,
  SLRR_rev's road colour 0x17191a at 0.62.
- Both audio paths use the inverse distance gain of SLRR_rev's panner (ref 2
  or 3 m, rolloff 0.25, silent past 55 or 70 m) on the world camera distance;
  the host mixer has no 3D one-shots. Marks skip cars past 120 m.
- Native traffic (`native_vehicle`) gets neither squeal nor marks, so ~100
  traffic cars cost nothing here.

Validation:

- Compilation: `slrr_host` Release builds.
- In game (`build/Release/perf-roots/saved`, Baiern CoupeSport on ValoCity,
  13:00), with temporary env-gated hooks since removed:
  - Stock bench launch: rear slip stays under 1 m/s (soft auto clutch) and ABS
    braking holds the slip near 15 % (1.4 m/s), so no squeal or mark there,
    as with SLRR_rev's thresholds.
  - ABS off, full brake and full lock from 37 km/h: the wheels lock, 143 quads
    are laid, and a screenshot after driving on shows two dark rear-wheel
    tracks behind the car, depth-tested.
  - An earlier needle-game launch with 13-15 m/s slip started the SLIP3 loop
    (gain 0.18), and an 8.9 m/s hit played Collision.wav.
  - A free-running (`--bench-realtime`) drive exited cleanly.
- Not listened to: the sounds were confirmed by trace only.

Limitations: no ground materials (grass/sand marks and clips, `surface/roll`
rolling noise, SCM `skid_SM` colours, the stock skid textures), marks are flat
quads, so a strip crossing a kerb step floats across it; no tyre smoke; no
object `material` impact sounds (`material 0 0 0x567 500` on map objects); no
stereo pan on one-shots; traffic leaves no marks.

## Tyre model (#383)

Cause: the tyre law put the lateral peak near 16 degrees of slip angle and
kept 99 % of it at 20 degrees; the longitudinal and lateral curves were
separate, joined by an ellipse; peak friction was about 1.42 sideways and 1.50
lengthwise for the stock tyre; and `sliction` was divided by the stock value,
so it did nothing for the stock tyre. The cars could not break loose, slide
or burn out. The original law (nicolas-found42/sl-remastered, recovered from
the Steam EXE at 00454500) uses one Magic Formula curve on the combined slip,
with C from `setSliction`, B from `setStiffness` and E = -1; its stock C
(0.81) has no peak at all.

Fix (`src/physics/tire_model.cpp`, [driving model](driving-model.md)): one
combined-slip curve with the original's structure and load smoothing; C set
from sliction read as the slide/grip ratio its script documents; peak
friction 1.15 for the stock tyre; a 0.3 m lateral relaxation length in
`VehicleDynamics`.

Validation (Physics Lab, 1000 Hz, `tyre_curve` and the driving scenarios):

| | Before | After |
|---|---|---|
| Lateral peak (3500 N) | 1.314 at 15.8 deg | 1.072 at 8.1 deg |
| Lateral at 20 deg | 1.309 | 0.988 |
| Longitudinal peak / locked | 1.493 at 14.4 % / 1.161 | 1.072 at 14 % / 0.913 |
| Lateral at 6 deg, with 20 % wheelspin | 0.819 | 0.482 |
| Skidpad | 1.111 g | 0.985 g |
| 100-0 km/h, locked wheels (no ABS) | 30.8 m | 43.0 m |
| 0-100 km/h, ASR | 7.64 s | 7.69 s |
| Burnout, rear wheel speed | 2.4 m/s | 11.8 m/s |
| Power oversteer at 40 km/h, rear slip angle | 4.8 deg | 24.7 deg |

The suites pass; three `vehicle_dynamics` tests pinned the old curve and were
restated for the new one, the coasting grip test now opens the clutch (in
first gear at 72 km/h the engine braking locked the rear wheels and spun the
car), and the race AI gets 7 s to stop from 166 km/h. Its line error on the
ROC fell from 12.6 m to 6.6 m (8.4 m on the second lap; the test allows 9 m). In game, the bench drive in Valo City runs as
before; the handling itself is not judged yet.

Keyboard steering: with the game's steering help at 0 (a career save's
`player_steeringhelp`), a key turned the wheels to full lock at 2 rad/s at any
speed, which with a peak near 8 degrees was a slide: "very lively on the
keyboard". `steering_filter` now shapes digital steering whatever the help:
the wheel angle is capped at what a 1.2 g turn needs plus 8 degrees of slip,
about the tyre's peak (17 degrees at 50 km/h, 12.5 at 72, 9.1 at 144, full
lock below about 27 km/h; first 1 g and 5 degrees, which felt too tight on
every device), and it turns in at 2 / (1 + (v / 15 m/s)^2) rad/s (0.72 at
72 km/h), returning at 2 rad/s. The help still adds its curvature bound and
counter-steer. An analog wheel is unchanged.

The window follows the slide: towards the inside of the turn the cap above
holds, but countersteer may reach the direction the front axle travels in,
plus the same margin. Capped around the body alone it stopped near 9 degrees
at 72 km/h, so a rear sliding at 20 degrees could not be caught; that showed
on the AWD Focer (its stock tyre's stiffness 22 against the Baiern's 17.7
puts its peak near 6 degrees). The Focer's script and CFG values are
consistent: 1475 kg, 47/53 front/rear, 50 % drive per wheel, diff lock 0.2,
springs 46/42 kN/m, yaw inertia 2350 kg m2.

Steering input on every device: the stock ControlSet smoothing of
AXIS_TURN_LEFTRIGHT (`ControlSet.java`: power `Config.steeringPower` 1.5,
rate `Config.steerSpeed` 0.01) gave a half-turned wheel or stick 35 % of the
lock and lagged about 400 ms. `host_input_update_controller` now reads the
steering axis directly (a script-forced steer still wins): an analog device
steers linearly and follows at up to 6 rad/s, a key is shaped by
`steering_filter` alone. The cockpit steering wheel turned like the road
wheels, a few degrees at speed; `pose_steering_wheels` now applies a 14:1
ratio (about 1.4 turns to the 0.65 rad lock every stock car has).

Steering options (Options → Controls → Response): the direct steering axis
still applies the STEERING GAMMA slider (the ControlSet power) and its STEERING
DEAD ZONE. The pad's left stick lost its fixed XInput dead zone (7849 of
32767, 24 %, which felt like a dead zone on the steering) for a 5 % noise
floor (`kLeftStickFloor`), so the slider's dead zone is the one that counts.
A new STEERING SPEED SENS. slider (host option 21, `InputTuning`, saved in
`openslrr_options.json`) blends an analog device's full lock towards the keyboard
window as speed rises: 0 keeps full lock, 50 (default) halfway, 100 like the
keyboard. `SteeringGeometry::speed_sensitivity` carries it to the physics
thread.

Stock assembly slot order: `Chassis.addStockParts` installs the rims and
tyres of a list in order (front left, front right, rear left, rear right),
each with `addPart` on the chassis, and the native install takes the first
free compatible slot (`Part.addPart` leaves `installCheck` commented out). The
host's `select` walked a part's children from an `unordered_map`, so that first
slot came in hash order: a newly assembled Baiern CoupeSport GT III got its
295 rear rims and tyres on the left side and its 255 front ones on the right.
`select` now walks children in the order the parent's CFG declares their slots
(501-504: front left, front right, rear left, rear right), then any other by
id. Cars already saved keep the tyres they were assembled with. With the
staggered tyres in place the Lab's GT III (`physics_lab --gt3`) holds 1.25 g on
the skidpad, stops from 100 km/h in 34 m on locked wheels and keeps 9 degrees
of rear slip in the power oversteer test; with the left/right swap (`--mixed`)
its rear slid to 28 degrees.

Limitations: at 120 Hz (`--physics-hz 120`) full-throttle wheelspin in a
turn runs away and spins the car (stable from 160 Hz; the adaptive rate never
goes below 250 Hz). The SCM surface friction is not read yet. No
longitudinal relaxation, camber or aligning torque.

## Force feedback (#395)

Cause: no force reached a force feedback wheel. SDL was built with
`SDL_HAPTIC` off (`CMakeLists.txt`), and nothing in the host sent an effect;
the stock FORCE FEEDBACK slider (`Config.FFB_strength`) was stored only.

Fix: `physics::SteeringFeedback` (`src/physics/steering_feedback.cpp`) turns the
front tyres' state into a steering torque. A lateral force acts behind the
patch centre: with the solver's axes (side = forward x up, steer positive to
the left) its moment on the steering axis is trail x `tire_force.lateral`. The
trail is a pneumatic part (3.5 cm at zero slip, gone at 1.5 times the slip
angle of the lateral peak, which is found on the tyre's own curve) and a
caster part (1.5 cm), so the torque peaks before the grip and keeps 30 % in a
slide. It is divided by twice the peak of that moment at the resting front
load (smoothed over 3 s), faded out below 3 m/s, and low-passed at 20 ms. A
damper runs from 0.6 parked to 0.1 at speed. `host_input_force_feedback`
sends it to the first steering binding on a haptic device, with the binding's
sign, the strength slider and INVERT FFB (host option 25); SDL plays a
constant force and a damper on `SDL_HAPTIC_STEERING_AXIS`. Options > Devices
shows FORCE FEEDBACK and its TEST button turns the wheel left then right.

Validation: Release build; `vehicle_dynamics` 38/38 with three new tests
(sign and symmetry, lighter past the peak, full scale at most 1 and
independent of load, fade when parked or airborne, a coasting car steered
left is pulled right and vice versa); `sdl_input` 2/2. Java compiled (the
compile root first rebuilt HEAD's classes byte for byte). A bench drive
starts with haptics initialised. Not checked on a force feedback wheel: the
SDL direction convention for a positive level is assumed (INVERT FFB covers a
wheel that disagrees), and the strength and feel are not tuned on hardware.

Not done: emulated force feedback for devices without it
(`Config.FFB_strength_emulated`) and a per-car caster from the suspension
geometry.

## Brake strength and balance (#400)

Play test with a pedal set: "the brakes brake far too hard". A probe with the
stock Baiern CoupeSport's torques (script discs 3718 Nm front, 2928 Nm rear
before Brake.java's split, `brake_inertia` 32) on the solver, 100-0 km/h,
linear pedal:

| Pedal | Before | After |
|---|---|---|
| 20 % | 0.47 g | 0.24 g |
| 40 % | 0.86 g, rears lock | 0.47 g |
| 50 % | all four locked | 0.58 g |
| 70 % | locked | 0.81 g |
| 80 % | locked | 0.84 g, fronts lock |
| 100 % | 0.89 g, 43.5 m | 0.89 g, 43.0 m; with ABS 0.98 g, 40.4 m |

Cause: the host gain `50 / brake_inertia` gave about 2.5 g of brake torque.
Halving it alone failed `race_vehicle` (ROC line error 9.3 and 11.1 m
against 9): the stock split (`brake_balance` 0.5, rear discs x b and front x
(1 - b)) left about 56 % of the braking on the front, so once the brakes no
longer locked all four wheels the rears locked first and the AI's Enula spun
braking into a bend at 125 km/h (yaw -1.7 rad/s). With everything locked the
car had slid straight, which hid the split. An AI-side ABS, a higher AI brake
gain, a pedal cap and releasing the brake while steering each moved the
error from one car to the other.

Fix: `kBrakeGain` 25 (the handbrake keeps 50), and `distribute_brakes`
(`include/slrr/brake_balance.hpp`) reads the chassis `brake_balance` as a
front share: 0.5 gives 70 %, an adjuster (`brake_balance_can_be_set`: Focer
RC 300 and WRC, Enula WR SuperTurizmo, Baiern GT III...) moves it from 100 %
(b = 0) to 40 % (b = 1). The total is what the stock split gives at b = 0.5
and each wheel keeps its share of its axle; saved cars keep their balance
value. The race AI is unchanged.

Validation: `vehicle_dynamics` 42/42 (two new tests: 70 % at the stock
balance with the total kept, the adjuster moving the share monotonically
within 40-100 %, a car without rear brakes left alone); `race_vehicle`
passes with line errors 5.9 and 6.2 m (6.6 and 8.4 before) and stops from
170 and 133 km/h; `race_brain`, `traffic_runtime`, `physics_recovery` pass;
the Valo City bench ends with `drive done`, exit 0. `swaybars` fails 4 of 8
from `build/sr`, identically on `main`. Not tried by a player yet; the
default brake gamma (`Config.brakePower` 2.5) still softens the start of the
pedal on top of this.

## Force feedback detail (#399)

Play test of #395: the pull was right but bumps, kerbs, impacts and scrub
were not felt. `SteeringFeedback::update` now also returns:

- a bump kick, 0.6 per m/s of the two front suspension rates
  (`WheelState::speed`) moving apart, limited to 0.5 and faded below 5 m/s: a
  bump under the left wheel shortens it and drags it back, so the wheel turns
  left. A dip across both wheels gives no kick;
- an impact jolt: `commit_batch` keeps the controlled car's hardest hit
  (10 m/s and harder is full scale, positive on a hit on the left of the car)
  and the wheel rings at 12 Hz, dying out over about 0.1 s;
- a vibration: past the grip peak, 0.4 per unit of slip angle over the peak
  (at most 0.3) at 20-30 Hz; on a rough road, half the smoothed sum of both
  front suspension rates (at most 0.3) at 35-60 Hz. It plays as an
  `SDL_HAPTIC_SINE` on wheels that have one.

Kicks and jolts add to the constant force; FFB DETAIL (host option 26, 0-200
%, default 100) scales them and the vibration, then FORCE FEEDBACK scales all.

Validation: `vehicle_dynamics` 40/40 (new: kicks by side, none for a dip
across both wheels, a jolt that dies within 0.5 s, scrub vibration past the
peak only); `sdl_input`, `race_vehicle`, `race_brain` pass; the Valo City
bench drive ends with `drive done` and exit 0, with the same speed trace as
`main`. Not checked on a force feedback wheel. Roll on turn-in moves the two
suspensions apart too, so it gives a small kick; kerbs are felt only through
the suspension (the SCM surface type is not read).

## Force feedback felt like a pad's rumble (#405)

Report: on a wheel the vibrations were violent and felt like a pad's rumble
motor rather than a steering wheel.

Cause, from the code (#399): three parts played as buzz on a belt or gear
wheel. The rough-road vibration was an `SDL_HAPTIC_SINE` at 35-60 Hz that ran
whenever the front suspensions moved, so on almost every road at speed. The
bump kick read the raw suspension rates, which change from one solver step
to the next, so the constant force stepped every frame. The impact jolt rang
at 12 Hz up to full scale. FFB DETAIL scaled all three together, up to 2x.

Fix (`src/physics/steering_feedback.cpp`, `host_input.cpp`):

- no periodic effect for the road; road texture comes only through the kicks;
- kicks: rates low-passed over 25 ms, a 0.05 m/s dead band, 0.5 per m/s,
  limited to 0.35;
- impacts: one knock limited to 0.6 that decays over 0.05 s, no ring;
- scrub vibration: 0.25 per unit of slip over the peak, at most 0.15, 18-26 Hz;
- separate gains (host options 26-29: road feel, impacts, vibration at 50 %
  by default, damper), a minimum force for the wheel's dead band (30) and a
  low-pass on the summed force (31, 10 ms by default);
- Options > Controls > FORCE FEEDBACK groups them with a WHEEL TYPE preset
  (gear, belt or direct drive) and a TEST button.

Validation: `vehicle_dynamics` 44/44 (kicks by side, none for a dip across
both wheels, no kick from step-to-step chatter, one knock that never changes
sign, scrub vibration at most 0.15); `sdl_input` 2/2. Not checked on a force
feedback wheel; the preset values are a starting point, not measured.

## Wheels locked when a spin turns the car round

Play test: in a spin, once the car travelled backwards it could not be
caught, because every wheel locked. `step_drive` had a direction brake from
the first drive model: with a forward gear and the car going backwards faster
than 1 m/s (or reverse held while going forwards), it cut the throttle,
decoupled the clutch and set the service brake to 1 on all four wheels, pedal
or not. Nothing in SLRR_rev or the docs backs it.

It is gone. A gear now only turns the driven wheels its own way through the
clutch: going backwards in first, the undriven wheels roll freely and the
throttle spins the driven ones forwards; holding reverse while rolling
forwards spins them backwards once the auto clutch takes up (launch rpm), and
the car then backs away. Only the brake pedal and handbrake brake.

The vehicle tab of the debug overlay shows each wheel's script drive weight
(`setDrive`). A stock Einvagen spawned on the Valo City bench reads
FL/FR 1.00 and RL/RR 0.00, so front-wheel drive is applied as authored.

Validation: `vehicle_dynamics` 44/44 (new: sliding backwards in first keeps
the wheels rolling, with and without throttle; reverse while rolling forwards
drives the wheels backwards and reverses the car). Before the fix the
reverse case locked all four wheels within 0.15 s at 7 m/s with no brake
pedal. Confirmed in game: a spin can be caught again. A manual (non-auto) clutch still
couples a stalling engine to the driven wheels, as on a real car.

## SuperDuty cams: negative torque below 2,500 rpm (#409)

Cause: the owner saw negative power curves on the Hauler and the MC. A VM
probe assembled the 24 stock racers (`vehicle_spawn_stock`) on private copies
of the stock MWM game and read the host dyno: with the stock Java in SI units
every curve is positive from 1,000 rpm; with the #203 patch the Hauler's
SuperDuty 500 and Extra 750, the Prime DLH 500 and the MC GTLE are negative up
to 2,000–2,500 rpm. Their eight SuperDuty cams declare a closed lift of 1.27 mm
(0.050 in, the duration-measurement lift). The stock X²/V law made that leak
negligible; the #203 linear curtain law makes it 12 % of the open flow.

Fix: closed lift 0 in those eight cams (data re-spec, as every other cam). No
coefficient and no change to the flow law.

Validation: the eight sources rebuild the stock classes (only one-ULP float
constants differ). The probe re-run changes exactly those four cars; their
curves are positive from 1,000 rpm with the stock peak region (figures in
[patch](../../patch/README.md#superduty-camshafts-seated-closed-valves-409)).
Not checked in game. Their output now exceeds the real engines (Hauler 500
342 PS / 561 Nm peak against a Ram 5.9's 248 PS / 454 Nm): left to the engine
re-spec ([planning](../planning/stock-respec.md)).

## Fuel blends and knock (#407)

Cause: reviewer feedback on the #203 fuel model. The three gasolines used one
stoichiometric ratio (14.7) although pump 95 is E5 and 98 is E10; their stock
`knock` values (1099500/1100000/1100250) left octane without effect; the
mixture clamp and the tuning slider stopped at 8:1, above methanol's
stoichiometric 6.47:1, and methanol's "optimal" was 16:1. The FT_GAS_95 branch
had no braces. The compression window (6.8–17:1 at the best mixture) was too
wide to model knock, and a strict octane window would refuse stock engines:
from their stock part lists, the Einvagen PerPro GTA reaches 11.75:1 and the
Duhen D18V 11.2:1 on 95.

Fix: blend-dependent stoichiometric ratio and heating value, real best-power
mixtures, a 4–20:1 mixture range, fixed per-fuel compression windows and a
knock limit sent to the host (`DynoData.knockCompression`), where the dyno
retards the spark above it, boost and intercooling included. Details:
[driving-model.md](driving-model.md) and
[patch](../../patch/README.md#fuel-heat-blends-and-knock-203-407).

Choices to revisit with the engine re-spec: knock limits 10.5/11.5/12.5/15,
2.5% heat per compression point, the knock state at intake temperature (no
boost heating, since DynoData has no intercooler), and methanol rail flow
0.0655. Fuel Revamp 1.2 (Gorgoil/slrr-javas) uses hard windows only
(95: 6.5–14.5, 98: –15, 100: –15.5, methanol 9.5–18); its maxima would refuse
stock builds up to the old 17:1, so this patch keeps them as a soft knock.

Validation: `port_flow` suite 5/5 on a private copy of the stock game with
`patch/parts` (fuel values at four mixtures, the 4:1 clamp, and the host dyno:
knock limit 8.5 costs 5.3% peak torque on the 10.5:1 synthetic engine, limit 4
costs 17%, 0.8 bar of boost makes a 10.6 limit knock, intercooling 0.9 reduces
it). Not checked in game.

## Stock engine re-spec (#411)

Goal (owner): realistic specs considering the real models and the base game's
performance, not pixel perfect, with no hardcoded power coefficient.

Findings: with the stock flow law (X²/V) the 24 stock racers reach 79–93 % of
the base game's displayed power (that display counted the cycle power twice);
the #203 curtain law moves each engine by −45 % to 0 % depending on its
valves, so the data had to be re-specced per engine. Reverting #203 was
declined.

Method: a throwaway VM probe assembles all 24 cars (`vehicle_spawn_stock`) on
a private copy of the stock game plus `patch/`, reads the host dyno in 4 s,
and a bisection adjusts one lever per car (a part only that car or its group
uses), in dependency order. Bore, stroke and fitments stay, so catalog parts
still fit. The coupling of the five SuperDuty-headed V8s needed one stock-list
change: the Haulers got the MC cams (the GTLE kept the SuperDuty cams at
8.8 / 6.2 mm lift). #417 reverted both when it re-specced the Hauler engine.

Validation: final probe on the branch, results and every changed value in
[patch](../../patch/README.md#stock-engine-re-spec-411). Every family keeps its
trim order. Not checked in game.

Left: WRZ, SuperTurizmo and GTK stay 10–18 % below their real power at
realistic boost (shared heads, no intercooler in the knock model); torque peaks
sit at higher rpm than real on several engines; owned turbo cars keep their
saved wastegate setting; owned Haulers keep their SuperDuty cams (335 PS
instead of 246).

## Superchargers: positive displacement, pulleys and belt (#415)

Cause: the owner found that the Hauler's SuperDuty Extra 750 supercharger
gave no felt power. Superchargers ran on the turbo bell curve
(`turbo_pressure`): +10 Nm at 1,000 rpm, +31 Nm at 1,500 rpm, peak near
3,300 rpm, no drive cost. The driver pulley's `surface_diameter` was never set
and the belt was only checked for presence.

Fix: positive-displacement law in the host (delivery with leakage, adiabatic
heating, drive power, belt slip), drive ratio from the crank and blower
pulleys, belt capacity from its width and condition; data re-spec of the E750
(0.31 bar) and GTK (0.8 bar, efficiency 0.65) blowers to keep #411's targets.
Details in [patch](../../patch/README.md#superchargers-positive-displacement-pulleys-and-belt-415).

Validation: `SuperCharger` and `Pulley` rebuild their stock classes byte for
byte before the edit; `port_flow` suite 6/6 (boost rises with rpm and beats the
turbo law at low rpm, a less efficient blower and a slipping belt cost torque,
no belt limit never holds back); the 24-car probe changes only the GTK and the
Extra 750. Not checked in game.

Left: the charge heating is bypassed (no intercooler part, #417); the leak speed,
efficiencies and belt rating are handbook values, not measurements; the
blower pulley is not a player tuning (no save-format change).

The portable `port_flow_test --synthetic` runs the dyno checks without
loading game data. The old comparison at 2,000 rpm predated #540. With the
test's 1.5 drive ratio, the turbo reaches its cap at (900 + 2,025) / 1.5 =
1,950 rpm. The blower reaches 70% of its gauge maximum at 2,000 rpm and
leads the turbo at 1,000 rpm. The tests now check both regimes, along with
knock, belt slip, cooling and efficiency.

## Hauler's SuperDuty engine re-spec (#417)

Cause: the owner found the Haulers far too weak (246 / 300 PS after #411) and
asked for at least double; the stock description promised "500 Nm and nearly
280 HP", the base game's dyno screen 388 / 529 HP. Their own parts capped them:
7.85:1 compression, 4,500 rpm redline, rods at 5,250 rpm, crank at 5,500,
gearbox at 6,000, and #411 had moved them to the small MC cams.

Fix: Hauler-only parts re-specced (redline 6,500, part limits 7,250 rpm,
10.4:1 pistons), SuperDuty cams back on the Haulers at stock lift, E750 0.35
bar; supercharger charge heating bypassed (`charger_intercooled` defaults to
1). Values in [patch](../../patch/README.md#haulers-superduty-engine-re-spec-417).

Validation: every patched engine source (39) rebuilds its stock class; probe:
SuperDuty 500 479 PS / 645 Nm, Extra 750 593 PS / 830 Nm, MC GTLE 459 PS
(shares the cams), GTK 154 PS (heating bypass); the other 20 cars unchanged;
`port_flow` 6/6. Not checked in game.

Left: the Extra 750 plateaus near 590 PS (knock on its 10.4:1 pistons, shared
with the 500, then belt slip above ~0.6 bar).

## Pacejka tyre with camber (#418)

Report: the Baiern CoupeSport GT III (255/25 and 295/20 R19 soft compound)
felt like soap sideways.

- Cause 1, the low-speed caps. `tire_forces` capped the lateral force at
  0.95 x load per m/s of lateral speed (0.85 longitudinal) at every speed.
  In slip-angle terms that bounds the cornering stiffness to 0.95 x road
  speed per radian: 16 at 60 km/h, below the stock tyre's 17.7 and the GT
  III's 40. Stiff tyres were mushy at small slip angles. The cap gain now
  grows with road speed above 2 m/s.
- Cause 2, the curve. `Tyre.java` gives every low-profile tyre its
  stiffness clamp of 40, so the #383 curve peaked at 4.3 degrees and fell
  off. The slope above the stock 17.68 now enters as a square root (40 acts
  as 26.6; GT III rear peak 1.56 at 6.4 degrees).
- No camber effect existed: camber only scaled the load by cos^2. Static
  camber does reach the hub (`Suspension.setSuspensionGeometry`, e.g. GT III
  front -1 degree), and body roll adds to it.
- New model: MF 5.2-style pure lateral/longitudinal curves, friction falling
  with load (-0.12 per dfz at load smoothing 0.4), saturating cornering
  stiffness, camber thrust (shift + force shift) and camber grip loss,
  combined slip by normalised slip. See
  [driving-model.md](driving-model.md#intended-driving-model-revision-8ac2ba9).
- Physics Lab, 1000 Hz, before -> after:
  - saloon: skidpad 0.985 -> 0.977 g, 100-0 43.0 -> 40.4 m, step-steer yaw
    peak 0.62 -> 0.69 s, burnout wheel speed 11.8 -> 4.4 m/s (the stock tyre's
    peak at 3500 N rises from 1.07 to 1.14 now the arctangent load
    efficiency is gone, so 235 Nm hardly breaks the rear loose);
  - CoupeSport sport suspension: skidpad 0.994 -> 1.018 g;
  - GT III: skidpad 1.245 -> 1.317 g, 100-0 34.3 -> 31.6 m, step-steer yaw
    peak 0.50 -> 0.28 s, power-oversteer rear slip 8.9 -> 6.4 degrees.
- Tests: `vehicle_dynamics` 45/45 (golden value, stiffness ratio, unrated
  load, heavy-car feedback share and reverse-sliding wheelspin margin
  updated; new camber test). `physics_recovery` 9/9. `race_vehicle` still
  fails its first ROC lap (max error 11.0 m against 9), as on `main` (12.2 m);
  the second lap improves from 7.5 m in 131.7 s to 3.5 m in 108.4 s.
- `src/physics/sl2_pacejka.cpp` (recovered SL2 formula, boot self-check
  only) is unchanged and still unused by the solver.
- Not validated in game yet.

## Stock anti-roll bars: per-car rates (#419)

- All 48 stock bar classes had `force = 25000`, `damping = 2500`. With the
  host couple a bar adds 2k per wheel in roll, so on 44 kN/m springs
  (SunStrip 1.5, Einvagen 110 GT, Focer 200) it more than doubled the roll
  stiffness.
- New rates come from the real bar diameters (OEM part listings, bushing
  sizes, forums; many low-confidence, see the table in
  [patch](../../patch/README.md#per-car-bar-rates-419)) through the solid
  torsion-bar formula with one assumed geometry per suspension type.
  No published wheel rate or roll stiffness was found except Nismo's R34
  catalogue. Race cars (GT III, Racing SunStrip, GT II), the GC8 front, the
  Golf III rear (torsion beam, equivalent bar), the R34 stock bars and the
  Prime DLH 500 are assumptions.
- Compile: `build/swaybar-compile-root` with the patched `Swaybar.class`,
  sources in `parts/running_gear/scripts/sways/src`,
  `compile_game_sources.exe <root> parts/running_gear/scripts/sways`, with
  the stock bar classes in place so `--float-mode auto` (#420) picks their
  float conversion. The unmodified `sources/` bars then rebuild all 48 stock
  classes byte for byte, and the patched ones differ only in force and
  damping. Before #420, the MC GT-B/GT-LE bars (`brand_prestige_factor` 1.90,
  2.65) came out one float ulp off and the Focer 200 pair one byte off.
- Tests: `swaybars` patched-car case passes with the new values. Run from a
  view whose `game` is stock (`build/stock-view` still has bars on its stock
  cars, so tests 1-2 fail there, and tests 3, 4, 6, 8 fail on the two-ticks
  expectation that predates the 1000 Hz solver, as on `main`).
- Not validated in game yet.

## Tyre pressure (#424)

Cause: the pressure reached the physics, but only through `setStiffness`.
The installed MWM `Tyre.class` has the same `SetInflation` as `sources/`
(it recompiles byte for byte), so the script was not at fault. In the
original law (nicolas-found42/sl-remastered, `evaluateWheelCurve`) the curve has
no peak (C = sliction = 0.81, D = 1.77 Fz), so a lower stiffness lowers the
force at every slip the car uses: about 30 % less at 8 degrees when the stock
tyre goes from 17.7 to 8. The #383/#418 curve has a peak of 1.15 that does
not depend on the stiffness: a softer tyre reaches the same grip a few
degrees later, so a deflated tyre felt the same. The stock script also caps
the pressure at its optimum and lowers the rolling resistance when the tyre
is under-inflated.

A host law tying grip to stiffness does not work: every stock tyre has at
least the stock 17.7 at its optimal pressure (195/50 21.1, 245/40 29.3,
295/20 40), so a law referenced to the stock stiffness would either miss the
low-profile tyres or change every car's grip at the optimal pressure. The
pressure is judged against each tyre's own optimum, which only the script
knows.

Fix: patched `Tyre.SetInflation`
(`patch/parts/scripts/rgearpart/reciprocatingrgearpart/src/Tyre.java`) with
p = pressure / optimum:

- pressure from 0.5 bar up to 1.5 times the optimum (the tuning slider too);
- friction times 0.5 + 0.5 m below the optimum (m is the stock misinflation,
  0.6 p³ + 0.4), times 1 - 0.3 (1 - 1/p) above it (smaller contact patch);
- stiffness: the stock formula below the optimum, its pressure factor
  1 + 0.2 (1 - 1/p) above it;
- rolling resistance min_rollres / sqrt(p) (was m × min_rollres);
- relaxation length 0.3 / sqrt(p) m through a new native
  `WheelRef.setRelaxation(F)V` (patched `WheelRef.java`), read by
  `VehicleDynamics` per wheel instead of the fixed 0.3 m.

Stock 205/55 (optimum 2.0 bar):

| Pressure | Friction | Stiffness | Rolling res. | Relaxation |
| --- | --- | --- | --- | --- |
| 0.5 bar | ×0.705 | 8.0 | ×2.00 | 0.60 m |
| 1.0 bar | ×0.738 | 8.3 | ×1.41 | 0.42 m |
| 1.5 bar | ×0.827 | 11.5 | ×1.15 | 0.35 m |
| 2.0 bar | ×1 | 17.7 | ×1 | 0.30 m |
| 2.5 bar | ×0.940 | 19.1 | ×0.89 | 0.27 m |
| 3.0 bar | ×0.900 | 20.1 | ×0.82 | 0.25 m |

At the optimal pressure every tyre keeps its previous values, so cars at
their default pressure drive as before.

Validation:

- Compilation: `slrr_host` Release builds; `Tyre.java` and `WheelRef.java`
  from `sources/` first recompiled byte for byte to the MWM classes (float
  mode D for Tyre, header bytes 9-11 aside), then the patched sources
  compiled (18,536 and 1,850 bytes).
- In game: a Baiern bench drive in Valo City on a scratch game copy with the
  two classes called `setRelaxation(0.3)` on the four wheels, without
  errors. Driving at another pressure has not been tried yet.

Limitations: the coefficients are OpenSLRR choices, not measured tyre data;
the pressure does not change the rolling radius, the contact patch length
or the longitudinal relaxation; without the patched classes the host keeps
0.3 m and the stock behaviour.

## A sideways slide swung back like a spring (#426)

Cause: the low-speed lateral cap (0.95 × load per m/s of sliding) used the
relaxed lateral speed, which lags the patch's real sliding by relaxation /
1.5 m/s (0.2 s) once the car has stopped rolling. A car that came to rest
in a slide kept being pushed by its tyres after it stopped, the other way
and back: a lagged damper, about 1 Hz. It was reported on the Baiern GT III.

Fix (`src/physics/tire_model.cpp:tire_forces`): `VehicleDynamics` also
passes the patch's actual lateral speed, which bounds the low-speed force;
below 3 m/s (the camber thrust's fade) a force pushing along the slide is
scaled down to zero at rest. Above 3 m/s nothing changes.

Validation:

- `tests/test_vehicle_dynamics.cpp:a_sideways_slide_stops_without_swinging_back`
  (braked car let go at 4 m/s sideways): the contact patches swung back at
  0.787 m/s before, 0.004 m/s after; 46 tests pass. What remains at the
  centre of mass (0.2 m/s) is the body rolling back on its springs.
- Physics Lab at 1000 Hz: every scenario unchanged except the side kerb
  bump, 1.11 g against 1.12 g.
- In game: a GT III bench drive in Valo City runs without errors. The stop
  itself has not been judged in game.

## A lowered car rode on its exhaust (#426)

Cause: `rebuild_body_support` took the lowest mesh vertex of every installed
part except running gear and hinged panels. On the Baiern GT III the stock
exhaust pipe (under the front floor) and `muffler_12` (behind the rear axle)
hang 3-4 cm below the side skirts and touched the road at rest: they carried
up to 1.5 kN, about 13 % of the car's weight, and slid on it at the body's
0.4 friction. Under power the rear tyres got 2,517 N each instead of about
3,000 N, so the rear broke loose with a little throttle and the car went
sideways at full throttle; it also bounced on the contacts, which felt like
springs without dampers.

Fix (`src/resources/part_runtime.cpp:rebuild_body_support`): parts that are
a `java.game.parts.EnginePart` (exhaust pipes, tips and mufflers, the engine
itself) are no longer body supports. The GT III's supports are now its side
skirts, bumper and anti-roll bar; at rest and under power the four tyres
carry the whole weight (rear 3,018 N each while accelerating).

Validation: `slrr_host` Release; GT III bench drive in Valo City with a
temporary log of the support points and tyre loads. The handling has not
been judged in game yet.

Limitations: an exhaust or sump hanging lower than the body now passes
through kerbs and the ground instead of scraping (scrape points since
[#467](#hanging-parts-and-tall-kerbs-467)).

## Weight distribution and centre of gravity (#430)

Cause: the assembly's mass properties sum each installed part's CFG `body`
lines (`src/resources/part_runtime.cpp:subtree_mass_properties`). The stock
data, not the host model, puts the centre of gravity too far back and too
high: summing the same bodies as point masses (the stock game's method) gives
the same result within 1-2 cm and 1-2.5 points of front share. On every
racer the chassis CFG holds 450-1,300 kg in one `_phys_chassis_frame` body
whose centre lies behind mid-wheelbase, so the chassis alone has 31-43 % of
its weight on the front axle. 101 part CFGs had no `body` at all (springs,
dampers, struts, trailing arms, brakes, anti-roll bars, batteries, NOS
bottles, exhausts, mufflers, radiators, intercoolers, aftermarket seats,
steering wheels, wings, two camshafts) and the 29 tyres weighed 0.06-0.13 kg.
Measured parked (each hub at its loaded spring length): front shares
43.8-54.7 % on front-engined cars (Duhen SunStrip 51.4 %, real del Sol about
61 %) and heights of 0.53-0.59 m on the compacts; the MC (0.47 m) was the
only low car, hence its better stability. Static rollover threshold
track / 2h: Duhen 1.17 g, Focer 1.18 g, MC 1.55 g.

Fix (patch data only, no engine change): every massless part gets one
`body ... sphere 0.1` + `nocollision` at its origin, the tyres get a mass from
their size, and the 24 chassis CFGs are rebalanced at constant total car mass
(the chassis gives up what its parts now carry, then frame mass moves to a
`nocollision` box ahead, and cockpit/roof/trunk mass to a `nocollision` floor
box). Values and per-car results: [patch README](../../patch/README.md#weight-distribution-and-centre-of-gravity-430).
The ballast boxes go just before `# total mass`, after the chassis bodies'
`noclick` lines, which apply to the body line above them.

Validation: `slrr_host` Release with a temporary report in `dynamics_configure`
(host and point-mass centre, parked ground from `part_parked_spring_length`
and `wheel_pose`), all 24 racers spawned with `--spawn-car <pack>.rpk:<id>`
on a copy of the game with the new CFGs; total masses unchanged, front
shares on target, heights within 0.01 m except the Nonus Street GT
(0.517 m: the solver keeps 40 % of the high bodies). Bench drives of the
Duhen, Enula and SuperDuty: no NaN or suspended body. Not yet driven in game.

Limitations: the real-car targets are typical published figures, not
measurements, and the Prime has no real counterpart (52 %, 0.47 m chosen).
Part masses sit at the part origin, so a part whose origin is far from its
own centre (an exhaust pipe) is slightly misplaced. Unsprung mass is still
not simulated apart from the body: tyres and hubs only add to the rigid body.
The stock game exe still treats these parts as massless.

## Engine inertia was 2-3x a real engine's (#432)

Cause: `configure_drive` set the crank inertia to `0.28 + 0.01 ×
engine_inertia`. Stock `Chassis.engine_inertia` (the parts' sum, 0.09 per kg)
is 5.6–7.6, so every engine got 0.34–0.36 kg·m², mostly from the fixed 0.28.
That is a truck engine: road-car crank + flywheel + clutch is roughly
0.10–0.22 kg·m². In first gear (17:1 overall on the Baiern CoupeSport) it
added about 1,080 kg of equivalent mass to a 1,490 kg car, the engine rose
from idle to redline in about 1.3 s in neutral, and a flywheel swap changed
almost nothing. SLRR_rev uses the same formula.

The original game is lighter still. From SLRR_rev's original-game telemetry
(`data/telemetry/original-game/2026-11-05`, neutral full-throttle rise against
each capture's torque curve, 10 Hz samples): Baiern 7.63 → ~0.07 kg·m², Duhen
SunStrip 5.61 → ~0.052, Einvagen 110 GTK 5.97 → ~0.05–0.057, i.e. about
0.009 × `engine_inertia`, like a race engine with a light flywheel.

Fix: `max(0.10, 0.02 × engine_inertia)`, a road-car range of 0.11–0.15
kg·m² on stock engines (owner's choice: a realistic feel, not the original's).
The installed parts now set the inertia; 0.10 is the smallest inertia the
stability fixture (`idle_and_limiter_stay_bounded_for_every_flywheel`) covers.

Limitations: the real-car figures are typical values, not measurements of
these engines. SLRR torque curves are below the real cars' (Baiern peak 178
N·m against about 245 N·m for its counterpart), so the cars stay slower than
their counterparts. Wheel inertia (1.6 kg·m² per wheel) is unchanged.

## A wheel had a dead zone near the centre at speed (#434)

Cause: `host_input_update_controller` reclassified steering every tick, and a
binding only counts as active past 1 % of its travel
(`input_mapping::steering_kind`, `steering_is_analog`). Below that the steering
was flagged digital, so `steering_filter` gave a wheel within 4.5 degrees of
centre (1 % of 900 degrees) the keyboard treatment: the speed window, the
steering help's curvature limit and the 2 rad/s return. At speed this scaled
the small angles down, a dead zone with the STEERING DEAD ZONE slider at 0,
then the full analog response came back at once past 1 %: a notch. Parked,
nothing narrows the input, so it only showed while driving.

Fix: when no binding is active, the analog flag and the steering class keep
the class that steered last; a wheel, stick or key now keeps its own filter
through the centre.

Limitations: a wheel touched first after a key is still treated as a key until
it passes 1 % of its travel. Not validated in game with a wheel yet.

## Brakes as hardware, ABS and ASR (#446)

Cause:

- ABS capped the service brake each substep so a wheel never turned slower
  than 85 % of the true road speed at its patch: no modulator, no pressure
  cycles, and a ground speed no controller can measure (SLRR_rev's
  `absBrakeStep` is the same law).
- ASR was a launch control only: a throttle cut in first or reverse below
  30 km/h, armed by a full-throttle start from rest.
- Stock brake torques: `DiscBrake` used a pad "friction" of 1.0-1.1 (real
  pads 0.35-0.5) with `BRAKE_FORCE_FINE_TUNE = 2`, then the host divided it
  by the engine CFG's `brake_inertia` (28-75, unrelated to brakes): the Focer
  RC braked 2.4 times harder than the SuperDuty, the heaviest car. Front
  discs gave 51-59 % of the torque (the MC 41-44 %), which #400 hid by
  redistributing to 70/30. Pads and rotors changed the torque by 5-15 % and
  nothing heated.

Fix:

- Patched `Brake`/`DiscBrake` ([patch](../../patch/README.md#brakes-as-hardware-446)):
  torque = 2 pad faces x pad friction (street 0.40, fast road 0.45, race
  0.50) x 100 bar x piston area (pistons per side x piston diameter) x
  caliper stiffness (1, 1.05, 1.10) x (rotor radius - 25 mm), times the stock
  wear factor. The balance acts like a valve (0.5 leaves both axles their
  torque). The 48 stock brakes are re-sized from the real cars of the
  [#419 table](../../patch/README.md#per-car-bar-rates-419). A new native
  `WheelRef.setBrakeSpec(pad, rotor, diameter)` sends the hardware; a wheel
  with a spec switches the host to physical brakes: no `brake_inertia` gain,
  no `distribute_brakes`, handbrake gain 2.
- `src/physics/brake_system.cpp`: rotor temperature per wheel (heat = the
  friction brakes' work, `0.5 I (w0^2 - w1^2)` of each application; cooling
  `h = 12 + 18 v^0.8` W/m^2K over the faces, plus 1.8 faces of vanes, plus
  radiation; capacity from the ring's equivalent thickness, iron or
  carbon-ceramic), pad friction curves against temperature (street works
  from cold and fades past about 400 deg C, race is weak cold and holds to
  650, carbon rotors move the fade up).
- Without ABS, a rear proportioning valve (full pressure to 30 % pedal, then
  0.3 of the rise), so the fronts lock first.
- ABS (`AbsModulator`): per-wheel follow/dump/hold/rebuild against a
  reference speed (`ReferenceSpeed`: the accelerometer, saturated at 1.5 g,
  integrated between the wheels; braking pulls it to the fastest wheel, a
  0.4 s stall without any wheel spinning up resets it), dump at 16 % slip
  (26 % at the lowest slider setting) or on a hard wheel deceleration, rear
  channels at 0.7 of that (electronic distribution, which replaces the
  valve), select-low rear axle, a front yaw-moment build-up delay of 0.8 s,
  off below 2 m/s.
- ASR (`TractionControl`): engine torque cut on the driven axles' mean slip
  past 8 % or 0.8 m/s (20 % or 2 m/s at the lowest setting), PI with a fast
  cut and a 0.12 s recovery, in any gear and at any speed, plus brake
  pressure on a single spinning driven wheel below 80 km/h. It replaces the
  launch control.
- Debug overlay (Vehicle tab): ABS/ASR state, reference speed, rotor
  temperature and caliper pressure per wheel. Physics Lab: `--abs`, `--asr`,
  `--respec` (the re-specced CoupeSport brakes) and the `fade` and
  `split_mu` scenarios.

Validation:

- Compilation: `slrr_host` and `physics_lab` Release. The stock `Brake`,
  `DiscBrake`, `DrumBrake`, `Wheel` and 48 brake classes recompile from
  `sources/` byte for byte (header bytes 9-11 aside), and the #424
  `WheelRef.java` rebuilds its class; then the patched sources compile in
  `build/brake-compile-root` (compile `parts/scripts` twice: `DiscBrake`
  needs the new `Brake` fields).
- `vehicle_dynamics` 54/54, eight of them new (ABS shorter than locked, cycles,
  select-low and yaw delay, off at walking pace, reference speed, ASR in
  second gear, ASR brake on one wheel, pad curves, a stop heating the
  rotors); `abs_releases_a_locked_wheel_while_the_road_moves` now locks the
  wheels after the car was seen rolling (an ABS cannot know a speed it never
  measured).
- Physics Lab, 1300 kg saloon, 1000 Hz (at 250 Hz the ABS stops are 3-4 %
  shorter, the rest within 2 %):

| | 2000 Nm, no spec | Re-specced CoupeSport |
| --- | --- | --- |
| 100-0, no ABS | 40.4 m, wheels locked | 49.1 m, wheels locked |
| 100-0, ABS 100 | 39.1 m | 39.9 m (rotors 62 / 74 deg C) |
| Ten stops 150-30, ABS | 81.0 m each | 81.9 to 82.5 m, front rotors 443 deg C |
| Split friction 100-0, ABS, driver steering | 84.4 m, 6.4 deg | 84.1 m, 6.2 deg (without ABS: 37 deg) |
| Power oversteer, rear slip angle | 28.8 deg; ASR 100: 7.3 deg | |
| 0-100 km/h | 7.31 s; ASR 100: 7.46 s | |

- In game (stock MWM copy with the whole patch, Baiern CoupeSport bench in
  Valo City, temporary env-gated hooks since removed): the wheels receive
  2409 / 1252 Nm with their specs (street pads, vented front, solid rear);
  car mass 1524 kg. Full brake from 43 km/h: without ABS the rear pressure
  stays at the valve's 0.51; with ABS the channels cycle between 0.03 and 1
  and the reference speed follows the car within 1 km/h, back to the pedal
  below 7 km/h. ASR did not intervene in the stock launch (no wheelspin).
  Not driven by hand, not tried on the other 23 cars.

### HUD lamps, temperatures and the first limitations (#446)

- HUD lamps: build 606 reads `osd_abs` / `osd_asr` (handlers 0x445520 /
  0x4455B0) and lights `led_ABS` (cars 0x61) and `led_ASR` (0x62) while the
  aid intervenes: car flags 0x1000000 / 0x2000000, set where the ABS / ASR
  factor drops (0x44E0E1, 0x44E290) and read at 0x452746 / 0x452779. The
  four lamps (`led_HB` 0x63 and `led_ER` 0x64 too) take the gauge plate's
  anchor (newosd 0x55, 3.24, -2.4, -3.59 at 0x446261; the lamps 3.24, -2.4,
  -3.58), each mesh placing its lamp on the plate. The host table had the
  handbrake lamp at -0.227, 0.925, by eye, so it never showed on the plate;
  all three now share the plate's anchor. `HudSlot::Abs` / `Asr` parse the
  CFG lines like the other slots.
- Tyre temperature (`src/physics/tyre_thermal.cpp`): a tread lump (8 % of
  the tyre's mass, the #430 tread and sidewall densities) heated by half the
  sliding work at the patch, a carcass lump heated by the rolling resistance
  and by the rotor through the rim (1.5 W/K), 25 W/K between them; convection
  growing with speed, and the road under the tread. The patched `Tyre` sends
  its compound (`WheelRef.setTyreSpec`); the grip follows the tread
  temperature on a curve per compound (street full from 40 to 90 deg C, the
  soft racing compound from 80 to 115, all weaker cold and overheated).
- Brake fluid: follows 45 % of the rotor's rise with a 40 s lag; past
  230 deg C (DOT 4) the pressure at the pads falls, to 0.4 at 290 deg C.
- OSD panel (host option 32, Options > Game > TEMPERATURES, on by default):
  a top view above the damage gauge, each corner a tyre bar and two
  readouts in the stock LCD font, the tread above and the rotor below a
  brake mark; blue cold, green in the window, yellow to red past it, a red
  mark while the fluid boils.
- ABS feedback: a 14 Hz force feedback vibration on a wheel, and a light
  rumble on the controller the brake is bound to.
- The race AI gets ABS on cars with physical brakes. A wheel without a
  spec on such a car keeps the stock law's gain.
- The ABS and ASR sliders describe what they do instead of "percent".

Validation:

- `vehicle_dynamics` 56/56 (two more: tyre heat and grip, fluid boiling);
  `options_retry` passes with option 32 in its every-id round trip (33 is
  now the unknown id). `Tyre`, `WheelRef`, `OptionsDialog` and `OsdxOptions`
  compiled in the compile root; HEAD's `OptionsDialog` rebuilt byte for
  byte, HEAD's `OsdxOptions` came out 24 bytes larger than the shipped
  class with the same strings (constant-pool order of a two-pass build).
- Physics Lab (`--respec` adds a sport tyre's heat): ten minutes at
  100 km/h, treads 34-35 deg C, carcasses 45-48; the skidpad ramp leaves
  the outer front at 88 deg C and the outer rear at 71; a burnout heats the
  rear tread by 17 deg C in 4 s.
- In game (Baiern bench, ABS forced on by a temporary hook): with every lamp
  forced on, ABS, ASR and the handbrake light on their plate spots; in a real
  ABS stop only the ABS lamp lights. The panel shows the four corners, clear
  of the damage gauge.

Limitations: the pad, tyre and cooling curves are typical published shapes,
not measured parts; the reference cars and some calipers are assumptions
(no published data for the race cars and the Prime). The sizing assumed
real-car masses; the game's CoupeSport weighs 1524 kg, not 1400. The tyre
temperature does not change the pressure, wear or the tyre's stiffness, and
there is no tyre smoke. Pads do not wear faster when hot. The ABS pulse is
a vibration, not a pedal kick (no device has one). The race AI has no ASR.
The emergency lamp (`led_ER`, `osd_emergency`) is not lit; what lit it in
build 606 is not traced. Braking hard with the automatic gearbox shifted
down to first at about 44 km/h with the auto clutch closed, and the engine's
reflected inertia pushed the rear wheels: fixed by #448 (next section).

## Hard braking in first: the engine pushed the rear wheels (#448)

Cause: with the automatic box and the auto clutch, a hard stop downshifted to
first (about 44 km/h on the Physics Lab car) with the clutch closed. A closed
clutch adds the engine's inertia times the ratio squared to the driven
wheels: 0.38 × 12.9² ≈ 63 kg·m² in first, against 1.6 kg·m² per wheel. The
rear brakes then mostly slowed the engine, which pushed the rear wheels: with
the real ABS of #446 (`physics_lab --scenario brake --respec --abs 1`) the
rear tyre force fell from about 4.7 to 2.7–3.4 kN (both wheels) below 37 km/h.
The `stall_risk` opening in `step_drive` only acts below 12 km/h with the
accelerator released, and `SLRR_rev:src/engine/driving-helping.ts:brakingClutchHelp` only near stall speed.

The same downshift rule made the engine braking odd when the accelerator was
released (Lab `coast`, lift-off at 100 km/h): the box downshifted at 2940 rpm,
as under power, back up to 4000–4650 rpm. The engine braking faded in third
(0.084 g at 90 km/h, 0.059 g at 62 km/h), then grew at every downshift, up to
0.16 g in first at 43 km/h, with a jolt each time.

Fix (`VehicleDynamics::step_drive`, `update_gear`):
- The auto clutch opens with the brake pedal while the accelerator is
  released (`braking_clutch_`: 0 at a brake of 0.5, fully open at 0.8), in
  every gear and at any rpm, since the reflected inertia loads the wheels in
  any gear. It opens in 40 ms and takes up again over 250 ms on release. A
  manual clutch (`auto_clutch` false) is unchanged.
- While it is open, the engine follows the road speed in the gear (between
  idle and 90 % of the limiter), as the shift blip does. The clutch takes up
  without a jolt when the brake is released at speed, and the engine idles at
  rest.
- Accelerator released (throttle ≤ 0.05), the automatic box keeps its gear,
  so the engine braking fades with the speed, and downshifts when the road
  speed's rpm falls below 1.6 × idle and the lower gear stays below 42 % of
  the limiter. It upshifts only to protect the engine, as under power. The
  road speed picks the gear, so a stop with locked wheels or the clutch open
  still ends in first. Under power the rules are unchanged.

Validation:
- `vehicle_dynamics` suite: 49 passed. Three new tests fail before the fix and
  pass after it:
  `hard_braking_declutches_so_the_engine_never_pushes_the_rear_wheels`
  (rear brakes too weak to lock stand in for the ABS; rear force 3.8 → 1.4 kN
  before, 4.3 / 4.2 kN after), `coasting_engine_braking_fades_with_the_speed`
  (0.085 g at 90 km/h and 0.130 g at 40 km/h, 4668 rpm after the downshifts
  before; 0.085 / 0.037 g and 2024 rpm after) and
  `releasing_a_hard_brake_at_speed_takes_up_without_a_jolt` (after 0.3 s,
  0.151 g in first before, 0.061 g in third after).
- Physics Lab at 1000 Hz on the #446 branch (`e35ff7b`) with
  `--respec --abs 1`: the rear force holds about 5 kN down to 10 km/h, and the
  100-0 goes from 40.76 m / 3.113 s to 39.79 m / 2.938 s. Launch unchanged.
- Physics Lab on main (no real ABS, the rear wheels lock): the 100-0 goes from
  40.43 m to 41.15 m, because the closed clutch had kept the locked rear
  wheels turning. The new `coast` scenario gives 0.084 g at 90 km/h (third,
  4274 rpm), 0.057 g at 60, 0.039 g at 40 (third, 1907 rpm) and 0.039 g at
  20 km/h (first). The other scenarios are unchanged.

Limitations: hard braking has no engine braking; it is small next to the
brakes. The rev match while declutched is a controller, not combustion
torque. Coasting at low speed still steps up a little at each downshift
(0.029 → 0.044 g at 25 km/h, 0.036 → 0.057 g at 17 km/h). The engine braking
itself (`pumping`, `engine_friction_torque`) is unchanged and not compared with
measured cars. The `race_vehicle` and `race_brain` suites need the game
folder and were not run; the race AI also coasts with these rules. Not
validated in game.

build 606 is not traced.

## Tyres and suspension geometry (#450)

Cause, suspension: the 96 stock `*_McPherson_strut` / `*_trailing_arm`
classes carry one geometry copied from the Baiern (strut lower arm 0.296 m
pivoted 3 cm above the CFG wheel centre; rear arm 0.42 m about an axis swept
50 degrees, pivot 0.182 m up). The host evaluates it at the spring's static
length, 16-23 cm above the CFG wheel centre (anchor 0.39 m, static length
about the springs' authored `restlength`), where:

- the front lower arm points 30-40 degrees up: +0.5 to +1.4 deg of camber
  per 25 mm of bump;
- the rear arm rotation is the absolute angle from horizontal times 0.77
  (the axis' longitudinal share): -2.9 deg per 25 mm, static camber +2.1 deg
  (MC GT) to -6.0 deg (Racing SunStrip); unloaded (0.265 m, a parked
  CoupeSport) it reached +5.3 deg;
- `setYpr` toe of -1 to -2.5 deg is toe-in (negative toe turns the left
  wheel's forward axis to +x, inboard), 1-2.5 deg per rear wheel;
- in strut mode (`setHub` mode 0) `solve_corner_geometry` replaces the hub
  rotation with the strut fit, so `setYpr` camber and toe never reach a
  strut wheel.

Fix: patched sources in `patch/parts/running_gear/scripts/*_susp/src`,
generated per car at the static length (spring free length minus the #430
corner weight / rate). Fronts: strut fit with the stock ball joint, kingpin
axis and arm length, the strut top 0.58 m up the axis, the hub tilted to the
static camber, the lower-arm slope solved for the camber gain. Independent
rears: arm with a longitudinal axis, pivot level with the wheel centre at
rest, length 0.025 m / gain (1.59 m for -0.9 deg/25 mm, 7.2 m for the Golf's
-0.2), factory camber and toe in `setYpr`. Live axles (MC, SuperDuty): arm
length 0, so `part_runtime` keeps no arm and the hub follows the body. Table
in [patch/README.md](../../patch/README.md#tyres-and-suspension-geometry-450).
`VICx/VICy/LICy/LICz` are unchanged (the solver does not read them).

Cause, tyres: `Tyre.SetInflation` multiplied the compound friction by
0.5 + 0.5 x width / 275 (mu 1.13 for a 195 sport, 2.05 for the 405 drag
radial), set every profile at or below about 45 to the stiffness clamp of
40, rolling resistance 0.0036 (sport) and a nominal load unrelated to the
size (23.7 kN for the 405). `setFrictn_x` and `setLoadSmooth` were sent as
1.0 and 0.4 whatever the compound. Fix in the patched `Tyre.java`: friction
per compound, nominal load from the width, stiffness from the aspect ratio
and carcass, real rolling resistance, relaxation length from the sidewall,
and the drag radial's longitudinal ratio through `setFrictn_x`. Values in
the patch README. `Math.pow(FF)F` is a new host native (`natives_lang.cpp`)
declared by the patched `system/Scripts/lang/Math.java`.

Validation:

- Compilation: `slrr_host` Release. The 96 stock suspension classes and
  `Math.class` first recompiled from `sources/` byte for byte (header bytes
  9-11 aside, float mode D auto), then the patched sources compiled in
  `build/brake-compile-root`.
- Geometry: the generated arguments, fed to the host's `wheel_pose` in a
  standalone probe at each car's static length, give the target camber, toe
  and gain on all 96 corners (left and right mirror).
- In game (bench drive in Valo City, patch copied into `build/needle-game`,
  temporary log): CoupeSport front -0.4 to -0.6 deg, rear -1.8 to -2.5 deg
  with 0.15 deg toe-in; MC GT front -0.1 to +0.2 deg while driving, rear
  0 (no arm); no script error, `Math.pow` resolves.
- Not validated: the handling itself, Physics Lab (its cars do not use the
  scripts), the other 22 cars in game.

Limitations: one hinge per corner cannot model an SLA's progressive gain
(the strut fit flattens past 2 cm of bump and reaches +3.8 deg at full
droop), anti-dive/anti-squat or bump steer; a live axle's camber follows the
body instead of the road; front toe is 0 (strut mode drops `setYpr`); the
static lengths are computed, not measured per car; the tyre coefficients are
typical values, not a measured tyre; stock tyre sizes are unchanged.

### Track width regression (#456)

Cause: the #450 generator put every hub on the CFG wheel centre at rest
(front ball joint straight above it, rear pivot level with it). The stock
arms do not: at the static length the stock strut arm leaves the front hub
9.3-10.9 cm inboard of the CFG centre, and the stock rear arm leaves the rear
hub 2.7-2.9 cm outboard (host `wheel_pose`, 96 corners). The stock wheels
and bodies are laid out for those positions, so after #450 the front track
was about 20 cm wider and the rear about 6 cm narrower: the front wheels
stood out of the arches and the balance changed.

Fix: the generator takes each corner's stock position at rest (the stock
`setArm`/`setHub` through `wheel_pose`) as its target. Fronts: the ball
joint moves inboard with the hub, and the lower-arm slope is solved again
for the gain. Rears: the pivot moves by the same offset, so the arm reaches
the stock position. Live axles get a 25 m arm (0.06 deg per 25 mm) instead
of no arm, which would put the hub on the CFG centre.

Validation: compilation of the 96 classes in `build/brake-compile-root`
(24 per corner, no failure). Host `wheel_pose` probe: lateral position
equal to stock on all 96 corners (within 1 mm), camber, toe and gain still
on target. Bench drive (CoupeSport, Valo City, `build/needle-game`) loads
and drives with no new script message. Handling not judged.

Limitation: with a near-flat lower arm the front hub stays at the spring
point's height, 0.4-1.6 cm above the stock arm's hub. Matching it as well
would need a steep arm, so a different camber gain.

## Ground surface friction and rolling resistance (#452)

Cause: every ground surface gripped and rolled like asphalt. The map SCM
named by the ground native was never read, and the host skipped the first
word of each PHYS collision face.

Findings:

- The ground native's `params` line is `render id, six numbers, SCM path,
  TRC path` (`params 0x00000010,0,0,0,0,0,0,maps\city\meshes\city.scm,
  maps\city\ai\city.trc`).
- A PHYS face is 28 bytes: the SCM material index, three vertex indices and
  the face normal. Dead_Island's faces use indices 2-4 of its 5 materials.
- SCM material i is the SCY material i (the modders' own note in
  Dead_Island's SCM), so the SCY texture names the material too.
- Text SCMs (city, city2, the Track Wizard addons) list `material i name`
  and optional keys; compiled ones (MP1, Physic_Lab, Caynon) are a count, a
  record size (0x24) and per material a texture id and a 32-byte name, no
  values.
- In the exe the keyword table at 0x610DC0 sends each key to a handler that
  writes every selected material's 0xAC-byte physics shape record:
  `friction` × `Config.ground_friction` at +0x50 (handler 0x462B00),
  `rollres` at +0x54, `collcoeff` at +0x58 (0x462BF0), the shape's bounce
  (default 0.2), then `skid_PS`, `skid_SM`, `skid_SMcolor`, `skid_SFX`.
  sl-remastered (`ground_config.cpp`, `physics_contact_geometry.cpp`,
  `wheel.cpp`): an unset material has friction `ground_friction` (1 when
  not positive) and rollres 0.001; `params name` selects every material of
  that name; a body contact takes the lower friction of its two shapes (a
  body's is 0.6) and their mean bounce; the tyre multiplies its D by the
  surface friction and subtracts `load × v × (surface + tyre rollres) ×
  0.01` from the longitudinal force.
- Only Dead_Island (Rock 0.8; Sand2 0.6, rollres 3, collcoeff 15, a grey
  mark) and Top_Gear_Track (grass 0.8 / 2, a grey mark) set values. In the
  stock city the lawns use `maps\textures\area.dds` (materials `Area`,
  `autopalyaszele`). No stock map sets `skid_SFX`, and no stock object CFG
  sets `friction`.

Fix:

- `ground_surface.cpp` reads both SCM forms into `GroundSurface`: friction
  factor, rolling coefficient, bounce, mark colour and slide sound.
  `friction` × `Config.ground_friction` (read by the ground native through
  `scene_instances_set_ground_friction`); `rollres` becomes a coefficient ×
  0.05 on the host's physical rolling law (chosen over the original's
  speed-proportional drag, which would brake 0.9 g on Dead_Island's sand at
  108 km/h). Unset keys fall back to a class from the material name, then
  the SCY texture (stock maps set no values): grass, sand, gravel, dirt,
  each with a mark colour. A paved name (road, asfalt, beton, sidwalk,
  kerb...) stays road; `area` and `fu` count only as the whole file name.
  `skid_SFX` ids resolve against the ground pack's dependency slots.
- `append_ground_collision` keeps each face's material index
  (`ScxGeometry::triangle_surfaces`), `attach_ground_surfaces` resolves it.
  `StaticMesh` keeps the table and, since its floor cells store vertex
  triples, a parallel list of surface ids per cell; `floor_test` returns the
  winning triangle's surface in `SceneFloorHit`, the car's floor patch keeps
  it per triangle; `GroundHit` carries it to the solver.
- `solve_linked` averages friction and rolling over the 13 tread samples
  (centre line and tread edges, not the sidewall), so a tyre half on the
  grass loses part of its grip; the rest comes from the centre sample. The
  single-point contact of unlinked wheels takes its one sample.
- `step_drive` multiplies the tyre friction (force law, sticking limits,
  metal and parked contacts) and adds the rolling coefficient to the
  wheel's rolling torque. A body contact uses min(0.6, ground friction) and
  scales its restitution by the mean of 0.2 and `collcoeff` over 0.2,
  capped at 0.5 (Dead_Island's 15 would throw a car).
- Tyre marks take the material's colour (`SkidMarkVertex::color`, alpha
  scaling the 0.62 opacity); the slide loop plays the material's `skid_SFX`
  at its scale over the default 0.6 and restarts when the ground changes.

Validation:

- Compilation: `slrr_host` and `physics_lab` Release; standalone test
  `tests/test_ground_surface.cpp` (6 tests: text and compiled SCM, `params`,
  name classes, values against fallback, effect keys and ground_friction)
  passes.
- Load logs (`build/Release/perf-roots/saved`): Dead_Island 2:Rock 0.80/0,
  3:Sand2 0.60/0.150 bounce 15 mark ff737373, 4:Sand 0.60/0.150 (fallback);
  Top_Gear_Track 2:Material #38 (Top_Gear_Grass.dds) 0.80/0.100 mark
  ff737373; city 3 lawns and city2 2 lawns at 0.65/0.080; garage and car
  lot shells all road.
- Bench drive on Top_Gear_Track's asphalt, 1/2/3 s at full throttle:
  14.7/38.3/62.1 km/h before and after. With the surface forced by a
  temporary hook: friction 0.6 10.6/24.6/39.0; rolling 0.15 9.4/23.8/43.4;
  both 7.5/17.1/28.4.
- Dead_Island bench start (temporary wheel log): the car rests on two
  diagonal wheels (4460 N and 3612 N against about 1600 N); the rear-left
  wheel lifts to full droop and spins at 241 rad/s through the open
  differential while the sand's drag holds the car. Without surfaces it
  already slowed there.
- Not seen: a coloured mark or a `skid_SFX` loop in game (the benches lay
  no mark on grass or sand, and no stock map sets `skid_SFX`).

Limitations: `skid_PS` (dust and smoke) needs a particle system, and
`skid_SM` (the mark's texture and skid config) textured marks, neither of
which the host has; objects stay road, as in the original (their faces have
no SCM; the object CFG `friction` key, used by no stock object, is not
read); the fallback values and mark colours are typical figures, not
measured; the race AI and traffic do not adapt to grass or sand.

## Tyre smoke, ground dust and textured skid marks (#454)

Cause: the host drew no tyre smoke or ground dust (raised since #381), and its
marks were flat, untextured strips. #452 read the map materials' friction but
left their `skid_PS` and `skid_SM` effects unread.

Facts:

- Stock ids. `particles.rpk` maps 2 and 0x101 to `particle_clouds/asphalt.cfg`
  (texture 0x15, asphalt.tga), 0x102 to grass, 0x103 to pebbles, 0x104 to sand
  (Dead_Island's `0x00030104 Sand smoke`) and 0x107 to red pebbles. It maps
  0xA and 0x201 to `skids/sliding/asphalt.cfg` (texture 9) and 0x202 to
  `grass.cfg` (texture 0xD). MW_Mod 0x47 is `MW_Mod\scripts\Skid_Grass.cfg`
  with `Skid_Grass.png`. The defaults 2 and 0xA are sl-remastered's
  `ground_config.cpp`, which also writes the default mark colour as
  0x80000000.
- Cloud format. The cfgs follow McAllister's Particle System API.
  - asphalt.cfg: 20 particles/s, 0.3 m growing to 2-5.25 m, 1.5-5 s, colour
    0.9 fading to 0.25-0.55 grey, gravity +2, damping 0.01, velocity
    `sphere 1 1 1`.
  - sand.cfg: 40/s, 3-6 m puffs living 4-6 s.
  - grass.cfg: `type 1` debris, 300/s, 1-4 cm, gravity -9.81, `velscale 2`,
    `sphere 0 0 0 0.1 2.5`.
  - Every `bounce` line is commented out. grass.cfg writes `move m0 0 0` for
    blades that still fly, so `move` is not read.
- Skid format. `maxcount 100`, `width min max`, `height` (metres per texture
  tile), `uv_end` and `uv_normal` (u0 v0 u1 v1), `fade`. Every texture is
  RGBA with a transparent background.

Fix:

- `ground_surface.cpp` reads `skid_PS` and `skid_SM`. The name fallbacks
  bring a stock cloud and the stock grass mark, and no longer a colour:
  grass gets 0x102, sand and dirt 0x104, gravel 0x103, all with mark 0x202.
  `attach_ground_surfaces` resolves the ids against the ground pack's slots,
  and a fallback's `0xffff....` against particles.rpk.
- `surface_effects.cpp` reads the RPK entry and its cfg once, then registers
  the cloud or the mark style.
- `particle_cloud.cpp` parses the clouds and runs the emitters and the shared
  pool. The emitter is shaped like the stock natives.
  - A three-number sphere is an ellipsoid of radii around the origin, not a
    fixed velocity. With five numbers it is a centre and a shell between the
    two radii.
  - Damping relaxes toward a 1.2 m/s breeze rather than toward rest. Clouds
    get slow eddies. A puff stays 0.3 radius above its emission ground, and
    debris lands and slides to rest.
- `emit_tyre_dust` and `tyre_dust_strength` (`part_runtime.cpp`) set the
  thresholds and rates described in
  [driving-model.md](driving-model.md#tyre-smoke-ground-dust-and-skid-marks-454).
  The emitters run in `update_skid_marks`, once per host frame;
  `particles_update` runs every frame in `finish_physics_frame`. Map unload
  clears both.
- `fs_particle.sc` and `draw_particles` draw the volumetric impostors.
  - Density is the sphere's thickness eroded by two fbm layers that roll
    upward over time. The edges are softened so neighbouring puffs merge.
  - Lighting: an optical depth toward the sun (`exp(-1.5 * across * ...)`),
    HG g = 0.6 rims, sky ambient lighter from above, plus 0.1 × sun of
    multiple scattering. It is capped at a white surface facing the sun.
  - The colour is lifted 25 % toward white, so a grey cfg colour reads as
    tyre smoke rather than oil smoke.
  - The cfg's alpha ramp is eased (t^1.5), with a 0.15 s fade-in.
  - The AO prepass depth gives soft intersections. Without it, the ground
    plane still softens the base, and puffs within 1.5 m of the camera fade.
- `draw_skid_marks` draws one batch per style through the particle program
  in mark mode. Textured tracks split at their tiles (`add_mark`), and the
  finish re-caps the last tile with `uv_end` mirrored (`set_uv`).

Validation:

- Compilation: `slrr_host` Release builds. The standalone tests pass:
  `tests/test_tyre_effects.cpp` (6 tests: stock asphalt and grass cfgs,
  domain sampling, emission and lifetime, debris landing, skid cfg, textured
  tiling and the end cap) and `tests/test_ground_surface.cpp` (7 tests,
  including the new `skid_effect_ids`).
- Load logs (`build/needle-game`):
  - ValoCity registers asphalt smoke (00470002), the asphalt mark (0047000a),
    grass debris and the grass mark.
  - Dead_Island resolves Sand2 to `[ps 00470104 sm 00450047]`, which is
    sand.cfg and MW_Mod's Skid_Grass (`width 0.10-2.00 tile 0.70`). Sand
    falls back to `[ps 00470104 sm 00470202]`.
- In game, with temporary env-gated hooks since removed:
  - ValoCity, real slide: a bench drive with handbrake and full lock from
    5 s slid the car. The pool grew to 1100 particles with 454 mark quads,
    textured marks on the road, and dirt marks and clippings on the lawn.
  - ValoCity, forced rear-wheel smoke for the screenshots: a lit grey cloud
    behind the car, merged and soft at the ground.
  - Dead_Island bench (no hook): the spinning rear wheel raises a rolling
    sand column and lays the Skid_Grass mark.
  - GPU cost (`--perf-log`, 2560×1440): `gpu_world_ms` 5.6 and 6.4 against
    3.6 and 3.9 while about 300 puffs filled the screen near the camera.
    The frame stayed near 140 FPS.
- Not seen: night lighting (the smoke takes no headlight or lamp light), the
  pebbles and red-pebbles clouds, and a map that sets `skid_PS` to another
  pack.

Second pass (the first pass's limits):

- Lamps and headlights. `draw_particles` sums the scenery lamps and car
  lights (`scenery_lamps_`, up to 64, headlights included) at each particle
  on the CPU and passes the sum in the vertex normal. It uses
  `scene_shadow.sh`'s lamp law (window, attenuation, spot cone, low-beam cut)
  without the facing term, distance floored at 1 m, weighted by
  Henyey-Greenstein g = 0.55 toward the camera (capped at 3×) × 0.6, the sum
  capped at 1.2. A per-pixel `lampLighting` under dozens of overlapping
  puffs was the cost to avoid. The first night run, before the caps, filled
  the screen with lamp-lit beige smoke.
- Sun shadow. `vs_particle.sc` takes four taps of the sun cascades per
  vertex (`shadow2D` is a level-zero compare, valid in a vertex shader),
  10 cm bias, interpolated across the puff; `bind_scene_shadow(true, 3)`
  binds them. Direct sun and its rims are scaled by it, and the ambient's
  share of the sun drops from 0.1 to 0.04 in shadow.
- Depth without AO. `update_ambient_occlusion` runs the depth prepass
  (view 140) while particles live even with AO off (`scene_depth_active_`)
  and skips the AO passes; `RenderDebugOverrides::soft_particles` turns it
  off.
- `maxcount`. Each skid style keeps its own ring of `maxcount` × 14 quads
  (`skid_mark_capacity`, at most 16000 per style and 24000 in all): a style
  past its cap reuses its own oldest quad.
- Natives. `ParticleSystem.init` gives the script object its `id` but no
  render type, so the entry's SMOKE.SCX mesh is not drawn as an object.
  `setSource` and `setDirectSource` map pos/rmin/rmax and vel/vmin/vmax to
  two spheres (the cfg's `velscale` still applies). `setFreq` multiplies the
  rates, `stop` stops the sources, `delAction` removes one action, and
  `setCounter`/`getCounter` count the cloud's particles in a sphere.
  `ResourceRef.destroy` drops the system; its particles finish their lives.
  Script particles have no ground plane (zero normal).
- Traffic. `update_skid_marks(rec, dt, 60)` runs for native traffic: marks
  and smoke within 60 m.
- Cost. The noise drops to 3 + 2 octaves (from 4 + 4). Puffs whose centre is
  nearer than 0.35 m are not drawn: their billboard is at zero alpha. The
  near fade lengthens with the puff's radius.

Validation (second pass):

- Compilation: `slrr_host` Release builds. `tests/test_tyre_effects.cpp`
  passes 8/8 (new: per-style rings, script domains without a floor).
  `tests/test_ground_surface.cpp` passes 7/7.
  `scripts/render_native_coverage.py --check` reports 367 bodies, 3 no-ops,
  6 missing.
- In game (temporary forced-smoke hook, since removed), all on
  `build/needle-game` unless stated:
  - ValoCity at 22:00: the smoke takes the street lamps' warm light and some
    red near the tail lights, no longer saturated.
  - `perf-roots/noao` (AO off): `gpu_ao_prepass_ms` is 0 without particles
    and about 0.2 ms with smoke, which stays soft.
  - Worst second with the camera inside the cloud, 2560×1440:
    `gpu_world_ms` 10.6 ms before the octave cut, 4.8–5.6 ms after. Other
    builds were running on the machine, so the figures are noisy.
- Not seen in game: a script-driven `ParticleSystem` (no stock caller
  outside commented-out `Osd` code), traffic sliding near the camera, and
  smoke under a building's sun shadow.

Third pass (the second pass's limits):

- Lamp shadows. The lamp sum moves from the CPU to `vs_particle.sc`. It
  reads the light data texture and, per shadowed lamp, its scenery and
  car-only tiles in `s_fixtureShadow`, or a headlight's tile in
  `s_headlightShadow`: four taps each, a 10 cm offset toward the lamp, no
  receiver gradient. The gain drops to 0.4, and the per-vertex sum is
  capped at 0.8: from inside a lamp-lit cloud at night, the first try still
  gave a bright beige wall.
- Indoor sun. With no cascades, `sunVisibility` uses the fitted field
  (`u_staticShadowMtx`) and its distance fade.
- Smoke shadows. `update_smoke_shadow` (`bgfx_shadows.cpp`) runs right after
  the car depth map, with its view and projection: sun-facing discs of every
  cloud particle within 20 m.
  - Output: RGB 1 − 0.75 × alpha × density, blended by DST_COLOR, ZERO;
    alpha the light depth of the puff's front, `gl_FragCoord.z` − radius ×
    z / 48, blended by MIN.
  - `bind_baked_light` binds the map at stage 14 and sets
    `u_carDepthParams.w`.
  - `fs_mesh.sc` takes `mix(1, rgb, smoothstep(front ± 0.01, depth))`. It
    scales the dynamic sun, or the baked light through `mix(0.55, 1, ·)`
    like the car shadow.
- `move`. PAPI `pMove(velocity, rotation)`: `move m0 0 0` in grass.cfg is
  read as "the engine moves this type 1 debris itself". A cloud with
  velocity 0 stays put; debris always integrates.
- `bone`. `character_bone_world` (`character.cpp`) returns a bone's pose
  (centimetres to metres). The source natives resolve the name with
  `character_find_bone` on the parent's render, and the action follows that
  bone (`script_particles.cpp`).
- `modePermanent`. Its handler 0x47F150 sets or clears bit 0x20000000 of
  the node flags at +0x6C. The node updates (0x520D60 and its two siblings)
  clear 0x80000000, let the children set it, then set the idle bit
  0x40000000 unless 0x80000000 or 0x20000000 is set; 0x451525 and 0x451876
  clear the idle bit again. Read as "permanent nodes never go idle": the
  host keeps permanent systems emitting at any distance, and lets the
  others idle past 200 m of the camera.
- Traffic slide loop. `update_slide_audio` runs for native traffic within
  40 m, with at most two traffic voices at once.

Validation (third pass):

- Compilation: `slrr_host` Release builds; `tyre_effects` 8/8 (now also
  checking the move flags), `ground_surface` 7/7. Native coverage and
  knowledge refs check clean.
- In game, ValoCity at 13:00 with forced smoke and temporary hooks (since
  removed):
  - With the smoke itself hidden, a debug tint in `fs_mesh` showed the
    smoke shadow's footprint confined to the ground behind the car.
  - Without the tint, that footprint measured 92 against 125-127 (±1
    between runs) with the shadow map off.
  - An earlier whole-frame darkening between runs was run-to-run sky
    variance, not the shadow.
- ValoCity at 22:00: lamp-lit smoke from outside; from inside the cloud, a
  dim fog with the scene visible through it.
- Not seen in game: lamp shadow tiles cutting the light in smoke, a bone
  source and the idle distance (no stock caller), a traffic slide loop,
  indoor smoke.

Fourth pass (the smoke shadow's reach):

- The map no longer rides on the car depth map. `update_smoke_shadow(video)`
  runs every frame after it, with its own orthographic box from the held sun
  direction, fitted to every cloud particle (light-space bounds plus 1 m,
  sides clamped to 2-200 m, depth the smoke's span plus 2 m). It is 1024 px,
  has its own matrix (`u_smokeShadowMtx`) and a half-metre depth tolerance
  (`u_smokeShadowParams.y`). It needs the shadows on and the sun above the
  horizon.
- `smokeShadowTransmit` in `scene_shadow.sh`, bound by `bind_scene_shadow`
  at stage 14, is read by `fs_mesh.sc` (as before) and by `fs_vehicle.sc`,
  where it scales the sun's diffuse and specular.
- Validation: in game, ValoCity at 13:00, forced smoke hidden and a debug
  tint since removed (red in `fs_mesh`, blue in `fs_vehicle`). The
  footprint reached the start burnout more than 30 m behind the car and
  tinted a pedestrian standing in it. The car's rear, inside its own smoke,
  turned blue.

Fifth pass (from the exe instead of host choices):

- The wheel's effects (0x453680, per wheel with load and a ground shape):
  - The ground record keeps `skid_PS` as a link at +0x5C (handler 0x462C60),
    `skid_SFX` at +0x6C, `skid_SM` at +0x7C (0x462E00) and `skid_SMcolor` at
    +0x8C (0x462FA0).
  - σ ≤ 0.05 or σ − 0.4 ≤ 0 releases both of the wheel's systems.
  - Above that, the wheel creates the `psws` particle system from the
    `skid_PS` link, with callback 0x451280, and the `smws` mark from the
    `skid_SM` link, with callback 0x451540.
  - σ is the wheel's +0x154, written by the tyre force (0x4561B2,
    0x456426) as √(sin² a + (cos a × k × scale)²). sl-remastered's
    `calculateTireSlipForce` has the same magnitude.
- `psws` (0x451280):
  - frequency (+0xC) = max(1, (σ − 0.4) × 0.2); a positive value clears the
    idle bit.
  - The source sits on the tread, ±0.15 of its width at random, lifted to
    0.1 m above the ground along the normal.
- `smws` (0x451540):
  - The point is the contact point plus 0.04 × the normal.
  - Its alpha is A(`skid_SMcolor`) × min(load / wheel+0x214, 1) × the same
    max(1, ...) factor.
  - 0x521620 keeps a ring of `maxcount` points per wheel's system.
- `updateWheelSlip` constants (0x60E02C-0x60E048): limits 1 and 1,
  relaxations 0.3 and 0.5, transition 0.1, threshold 0.1 m/s, damping 0.1
  and 0.2. Its relaxed branch's steady state is slip / 15 and lateral / 50,
  about 20 ms to settle, so `tyre_combined_slip` takes it once per frame.
- Host changes:
  - `tyre_combined_slip`, `tyre_effect_frequency` and
    `tyre_effect_intensity` (`skid_marks.cpp`) replace the SLRR_rev and
    OpenSLRR thresholds and the soft ground's rolling dust (the exe has
    none).
  - Marks take the exe's gate and alpha (the load fraction, against half the
    tyre's `maximum_load`, 4000 N when unset). Their width follows the exe's
    intensity min(σ − 0.4, 1).
  - The extra density is option 33, `tyre_smoke_density`.
- `modePermanent`, the idle trigger traced:
  - The source actions (0x51C050 and siblings) set the active bit
    0x80000000 when they run.
  - On an idle system, a source action is marked done and dropped
    (0x51C061). An idle system with no particle left is finished (0x51B3B0).
  - `script_particles_update` now drops an idle system's sources and wakes
    it on a positive `setFreq` or a new source. The 200 m rule is gone.
- Validation: `tyre_effects` 9/9, with `original_effect_law`: a standing
  burnout gives σ 1; a 22° drift without wheelspin gives 0.37, under the
  gate, and a little wheelspin crosses it. In game, a ValoCity handbrake
  slide (temporary hook) raised up to 769 particles and 370 mark quads, and
  the Dead_Island bench (no hook) raised sand dust and marks.

Sixth pass (Elias's test: "the smoke makes little balls"; asked for an
amount from the tyre's state and smoke from the wheel arches, as in CSP):

- Amount: `emit_tyre_dust` now takes the friction power at the patch,
  |Fx slip| + |Fy lateral| (the thermal model's sliding heat). Rubber smoke
  gets the cfg's rate per 15 kW, times 0.08 + 0.92 × smoothstep of the tread
  surface temperature from 110 to 230 °C (Elias's burnout read 318 °C on
  the HUD). Loose ground and debris get the rate per 30 kW, with no
  temperature. The exe's emission gate (σ > 0.4) is dropped for smoke and
  kept for marks; `tyre_smoke_density` defaults to 100 % again.
- Place: `ParticleSystem::due` and `emit` place each particle. Smoke is born
  round the tyre, at angle 1.7 × u^1.6 from the patch up the side the tread
  runs to, ±half the tread width across, and at least 1.6 tyre radii wide.
- Motion: each particle leaves with 0.6 × the car's speed, 0.3 × the slip
  speed (capped at 18 m/s) along the tread, 0.4-1.8 m/s outward from the
  arch and a little up. It swirls about the axle at 0.12 × the wheel's
  spin, capped at 10 rad/s, fading in 0.35 s. The pool grows to 6000.
- Look:
  - Each puff's own normal bends 55 % toward the sky, and the self-shadow
    and diffuse contrast are lower, so a cloud shades as one body.
  - The rims soften from r² 0.1, and alpha × 0.55 (from 0.85) lets more
    puffs overlap.
  - A grey cfg colour is lifted 60 % toward white, scaled down by its
    saturation, so sand keeps its colour.
  - The shadow map keeps at most 40 % of the sun per puff.
- Validation: `tyre_effects` 10/10 (with `placed_emission_swirls`);
  `options_retry` passes. In game (temporary hooks, since removed):
  - The handbrake drift heated the tread to only 40-75 °C, so it made
    little smoke, as the law intends.
  - With 80 kW forced on the rear wheels, smoke rose from the rear tyre and
    its arch as a white continuous cloud, a whiteout around the camera as
    in Elias's CSP reference.

Seventh pass (Elias's test: too little smoke, "small drops pulled up far too
fast"):

- Tyre smoke and dust feel 15 % of their cfg's gravity
  (`Particle::buoyancy`): asphalt.cfg's +2 m/s² with damping 0.01 lifted
  puffs at about 2 m/s.
- `particle_width` grows a puff by the square root of its age fraction, so
  it swells within its first second.
- Smoke gives the cfg's rate per 8 kW, a quarter of it cold and all of it
  from 160 °C (ramp from 60 °C); puff alpha × 0.7.
- `patch/particles/scripts/particle_clouds/asphalt.cfg` (Elias ships the
  patch):
  - puffs born 0.6 m wide that swell to 4-7.5 m and live 4-9 s;
  - lighter greys, gravity 0.6, damping 0.15, 30 per second.

Eighth pass (Elias: "top", but a slide under 80 km/h filled the track):
smoke gives the cfg's rate per 20 kW (from 8), a tenth of it cold, all of it
from 200 °C (ramp from 80 °C): about a third of the smoke for the same
slide.

Ninth pass (Elias: no sparks or water, sand raised almost nothing, "an
orange smoke"):

- Sand and loose ground:
  - Dust gives the cfg's rate per 8 kW of sliding power (from 30), plus up
    to 0.8 × that rate from a wheel rolling faster than 3 m/s (0.3 for
    debris).
  - `attach_ground_surfaces` decodes each loose ground's SCY texture on the
    CPU (`ground_texture_color`, `paint_image_from_texture`, cached by path)
    into `GroundSurface::dust_color`. The dust takes 80 % of it (debris
    50 %) and is born 1.2 tyre radii wide.
  - Dead_Island's bench raised an orange column.
- Sparks:
  - The stock spark.cfg (particles:0x106) has a new `emissive` flag (set for
    a cfg named spark*).
  - `draw_particles` adds sparks after the smoke as streaks along their
    screen motion (25 ms of travel, at least 2 cm wide), fs_particle.sc mode
    4, blended ONE + ONE.
  - A rim on the road sprays them at 0.3 × min(speed / 15, 2) of the cfg's
    rate, with 0.85 × the car's speed and up to 3.5 m/s up the normal.
  - A hit faster than 4 m/s (`emit_impact_sparks`, beside
    `play_impact_audio`) bursts (speed − 4) × 5, at most 60, along the
    contact normal.
- Water:
  - The three missing GroundRef natives are bound (`natives_particles.cpp`
    to `water.cpp`). `setWater(level, ...)` and `setWater(point, normal,
    ...)` set the surface plane (and forget the last limits);
    `addWaterLimit` removes water on the side its normal points to.
  - The water belongs to the GroundRef that set it and goes when that
    object does.
  - A wheel whose bottom is under the water throws water.cfg spray
    (particles:0x105) at the surface, more with speed and depth.
  - Native coverage: 370 bodies, 3 explicit no-ops, 3 missing (the welder
    leftovers).
- Validation:
  - `tyre_effects` 12/12 (new: `water_plane_and_limits`, `tinted_dust`).
  - In game, with temporary hooks since removed: sparks forced on the rear
    rims showed yellow streaks under the car at night; the Dead_Island bench
    raised orange dust.
  - Not seen in game: water spray (Valocity's sea needs a car off the
    quay), and impact sparks (the test crash rolled on grass, under 4 m/s
    on a hard surface).

Tenth pass (Elias: twice too much dust on sand; the smoke still looks like
little drops instead of an irregular shape):

- Dust: the cfg's rate per 16 kW and up to 0.4 × it from a fast rolling
  wheel (0.15 for debris), half the ninth pass.
- Shape:
  - `fs_particle.sc` reads its noise in world space, at a point inside the
    puff (0.32/m body, 1.15/m detail), drifting slowly up. Neighbouring puffs
    share the field and read as one irregular volume.
  - The same field eats each puff's outline (no round rim).
  - Elias kept the first world-noise shape and asked for it less
    opaque. The squared density of a second try left almost no smoke in
    his 250 °C burnout. Each puff's alpha is × 0.4 (from 0.7), and grey is
    lifted 60 % toward white.
- Smoke shadow: each puff keeps 20 % of the sun (from 40 %), and a texel
  lets at least 60 % through; the first try left near-black patches on the
  road.
- In game (forced smoke, temporary hook since removed): irregular
  translucent wisps over the road, light ground shading.

Options screens (Elias: put the density in the Options menu):

- `OptionsDialog.CMD_TYRE_SMOKE` (537) sets option 33 from a TYRE SMOKE
  slider (0-400 %, steps of 50) on both screens: the Graphics tab's WORLD
  column (`OsdxOptions`) and Advanced Video Options (`OptionsDialog`). It is
  not a preset setting, so moving it keeps the preset.
- Compiled with `compile_game_sources` in `build/opts454-root` (a real copy
  of `sl` and `system` with the patch's classes, the other folders as
  junctions to a stock root). HEAD's four `sl/Scripts/game` sources first
  rebuilt the shipped classes byte for byte. `OsdxOptions` needs a second
  run once the new `OptionsDialog.class` carries the constant.
- Not checked in game yet.

Limitations:

- Water has no physics: no buoyancy or drag from its density and viscosity.
  (Since #748 it floats and drags car bodies; see the scripting notes.)
- The tyre's longitudinal scale in σ (wheel+0x218) is taken as 1; its
  source field is not traced. The nominal load of the mark alpha
  (wheel+0x214) is taken as half the tyre's maximum load.
- The marks keep their own rings (`maxcount` × 14 quads per style, not
  `maxcount` points per wheel) and a 1 cm lift instead of the exe's 4 cm,
  which would float on this renderer's flat quads.
- The mark width's driver in the exe is not traced.
- Rendering constants of the volumetric model have no original
  counterpart: the colour lift, the lamp gain and caps, and the 0.8 m width
  cap.

## Tyre aligning torque (#458)

Cause: the tyre model gave no aligning torque (Mz). Force feedback stood in
for it with a fixed lever on the lateral force (a 3.5 cm pneumatic trail
fading linearly to zero at 1.5 times the peak slip angle, plus 1.5 cm of
caster), and nothing applied it to the car. The wheels steered about the
hub's vertical, whatever the strut.

Findings:

- No stock front strut authored caster: the 48 `*_FL/FR_McPherson_strut`
  classes (stock and the #450 patch) gave `setHub` a strut axis and top with
  z = 0, so the steering axis had no side-view inclination (0.3 degrees from
  the hub offset). A trail read from it would be zero on every stock car.
- The host fits a strut hub by the shortest rotation from the hub-frame
  strut line (`S L - HP`) to the body's (ball joint to strut top). That
  rotation is the wanted camber only if its axis is square to the line:
  leaning both lines back by the caster added up to 0.28 degrees of toe
  (Baiern GT III).

Fix:

- `tire_forces` returns `TireForces::aligning`: the pneumatic trail times
  the slip part of the lateral force (the camber thrust acts at the patch
  centre), plus the longitudinal force at the patch's lateral offset
  (`TireForces::offset`). The trail follows MF 5.2: Dt = R0 × Fz / Fz0 ×
  (0.09 - 0.01 dfz), at most 0.2 R0, times cos(1.4 atan(Bt α_eq)) cos α.
  R0 is `TireParameters::radius` (the solver sets the wheel's; 0.31 m when
  unset). Bt puts the zero at 1.5 times the lateral peak's slip (9.6 per
  radian on the stock tyre, near MF's typical 10). α_eq is the combined
  slip on the lateral curve, so wheelspin or braking lightens the torque.
  The low-speed caps scale it with the force.
- Pressure: the trail scales with the relaxation length over 0.3 m (0.5 to
  1.5). The patched Tyre script sets it to 0.3 sqrt(sidewall / 113 mm /
  pressure ratio), the only pressure signal the host gets, so an
  under-inflated tyre's longer patch has a longer trail.
- Offset: the lateral force moves the patch by Fy × relaxation / cornering
  stiffness (the stretched string's sigma = C_alpha / C_y, about 200 kN/m on
  the stock tyre), capped at 5 cm. Braking at that offset turns the wheel
  into the turn and lightens the steering, traction does the opposite;
  `step_drive` corrects it after its own longitudinal clamp.
- `step_drive` applies Mz to the body about the patch normal
  (`RigidBody::add_torque`): the steering holds the wheel, so the car takes
  the moment.
- Caster in the patch ([README](../../patch/README.md#tyres-and-suspension-geometry-450)):
  each front strut leans back by its real car's factory figure where one
  was found (E36 325i +3°50' and M3 +6°38' from BMW TIS, Golf III +1°45',
  Impreza 3°, Lancer Evolution VIII 3°55' for the Evo VI, 4th-generation
  Camaro +3°, Ram 1500 2WD +3.4°), a typical one otherwise (del Sol 2°,
  R34 5.5°, the race cars, Prime). The generator solves the hub's pitch and the hub-frame strut
  lean (two equations: the fit's rotation axis square to the line, the body
  line at the caster), so camber, toe, camber gain and the wheel's position
  at rest are unchanged; the ball joint and the arm pivot move by under
  1 mm along z.
- Kingpin steering: `solve_corner_geometry` returns the hub-frame kingpin
  (`CornerFrames::steer_axis`, the fitted strut line); `WheelState` keeps it
  beside `hub_rotation`, and the solver (heading, footprint, camber, parked
  contacts) and the rendered wheel turn the hub about it
  (`wheel_steering(axis, angle)`). The angle is raised by 1 / cos(lean) so
  that the heading on the road is still the steering angle. Other wheels
  keep the hub's vertical.
- Kingpin swing and jacking: `wheel_pose(wheel, length, fitted, steer)`
  swings a strut's hub origin about the kingpin, so the steered wheel
  centre moves on its arc and the inclination lowers it either way: the
  solver's contact (linked and unlinked wheels, footprint, `sync_wheels`)
  and the rendered wheel use it, and the car rises on its springs (1.5 mm
  at 20 degrees of lock on the stock Baiern strut, parked). The steering is
  kinematic, so the weight's push on the rack only reaches the driver:
  `kingpin_lift_rate` gives how fast the tyre's lowest point drops as the hub
  turns, and `SteeringFeedback` adds -load × rate (from 0.5 m/s, without
  the tyre torque's 3 m/s fade). The stock strut's ball joint sits 7.7 cm
  outboard of the wheel centre, so its kingpin meets the ground about 17 cm
  outside the patch and the wheel would rise as it steered: the swing and
  the rate use the fit's axis direction through a road car's ground point
  (the caster trail ahead and a 1 cm scrub radius outboard,
  `kTypicalScrubRadius`). Moving the ball joint itself would move the
  rendered arm.
- `SteeringFeedback` uses the tyre's Mz plus a caster trail times the lateral
  force, normalised as before. The trail comes from
  `caster_trail(WheelConfig, length)`: where the kingpin meets the ground
  ahead of the patch, when it leans at least 1 degree in side view;
  otherwise 1.5 cm (`kDefaultCasterTrail`).
- `more_grip_corners_harder` measured yaw rate times speed of a car sliding
  at 0.2-0.3 of tan slip, where the aligning torque's tens of N m moved the
  1.25-grip car's figure from +10 % to +3 %. It now compares the tyres'
  lateral force over the mass (+31 %).

Stock tyre at 3500 N (Baiern, 0.31 m): trail 2.4 cm at small slip, 1.6 cm
at 4 degrees, 0.5 cm at the 8.2 degree lateral peak, -0.6 cm at 20 degrees;
Mz peaks at 57 N m at 3.4 degrees. At 4 degrees with 20 % brake slip it is
-23 N m (the offset term turns the wheel into the turn). The trail at 1
degree is 1.4 / 2.4 / 3.3 cm at 2000 / 3500 / 5000 N.

Validation:

- Compilation: `slrr_host` and `physics_lab` Release; the 48 patched front
  strut classes in `build/brake-compile-root` (48 of 48). Standalone
  `vehicle_dynamics` 63/63 with four new tests (Mz sign, lever, peak, load,
  combined slip, offset, pressure and wheel size; `caster_trail` on an
  untilted and a tilted strut and a trailing arm; the Nonus GT II strut's
  kingpin, trail, camber at 20 degrees of lock, road heading and jacking;
  the kingpin's centring in force feedback while rolling, not parked; the
  hub's swing); `missing_support` 17/17 with a new test (the stock Baiern on
  struts, parked and steered 20 degrees, rises 1.5 mm and does not move);
  `physics_tick_rate` 9/9.
- Geometry: the 96 patched corners through the host's `wheel_pose`:
  position at rest within 1 mm and camber within 0.01 degree of #456, toe
  within 0.06 degree; caster trails 1.2-3.8 cm; jacking 22-38 N m per
  wheel at 20 degrees of lock under 3500 N.
- `physics_lab --hz 1000` against main (its car has no strut, so this is
  Mz alone): skidpad 0.977 g at 0.122 rad of steer before, 0.968 g at
  0.136 rad after; step steer steady yaw 0.338 to 0.318 rad/s, peak at
  0.57 s instead of 0.69 s; power oversteer rear slip 28.8 to 24.8 degrees;
  launch, brake, coast, burnout, curbs and tyre curves unchanged.
- Bench drive (Baiern CoupeSport, TestTrack, patch classes in
  `build/needle-game`, 15 s full throttle): loads and drives, no script
  message (three times: the typical and the factory casters, then the hub
  swing). It meets the track's end wall at about 9-10 s, as the previous
  classes did.
- Not checked in game in a turn or on a force feedback wheel.

Limitations: no camber moment in Mz (the brush model puts the camber thrust
at the patch centre; MF's Mzr needs turn slip, not modelled, and its
coefficients); the trail and offset coefficients are MF's typical values,
not a measured tyre, and the pressure acts only through the script's
relaxation length; the del Sol, R34, race-car and Prime casters are typical
figures; the kingpin's ground point uses a typical scrub radius because the
stock ball joint sits outboard of the wheel; the steering is kinematic, so
the jacking torque reaches the force feedback, not the steering angle of a
keyboard or pad player; the swing was not looked at in game at full lock
(the bench drives straight), where the wheel moves several cm along the
arch.

## Tyre temperature: pressure, stiffness, wear, punctures and flat spots (#461)

Cause: the tyre temperature (#446) changed only the grip, through each
compound's curve, and tyres never wore: `Part.setMaxWear` was stored, but
nothing consumed it. Neither sl-remastered nor SLRR_rev recovers how the exe
spent it. These are OpenSLRR mechanics, beyond the original.

Findings:

- `Tyre.SetInflation` gives a tyre `(0.15 + 0.85 × rubber_rigidity^4) ×
  50000000000.0 × misinflation`. The original compiler kept that literal as
  2755359744 (5e10 mod 2^32): the stock MWM `Tyre.class` has the same float
  in its constant pool. The game sees 1.95e9 for a sport tyre at its
  optimal pressure.
- Body parts give `kmToMaxWear(km) = km × 1000`, so the exe's unit for those
  is a metre; a street tyre's 2.76e9 would be 2.8 million km, so the tyre's
  unit is not a distance.
- The host never had the pressure: the Tyre script derives every value from
  `inflation` / `optimal_inflation` (bar, gauge, 2.0 on the stock tyres).

Fix:

- `tyre_pressure_effect` (`tyre_thermal.cpp`): the cold `inflation`, read
  from the corner's Tyre object (`corner_tyre`, cached while its parent is
  the corner's rim), set at ambient, follows the carcass temperature (ideal
  gas, constant volume): 2.0 bar is 2.57 at 80 °C. Against the pressure at
  the compound's working carcass temperature (street 40, sport 50, soft
  racing 80, drag radial 60 °C), where the scripted values hold, it scales
  the relaxation length and the rolling resistance by pressure^-0.5 and the
  nominal load by pressure^0.25 (the patched script's own laws), and the
  cornering stiffness by pressure^0.3 × the rubber's
  1 - 0.002 (tread - working tread) (0.85-1.05; working tread 65 / 75 / 97
  / 85 °C). A cold sport tyre is at 0.88 of its working pressure: longer
  relaxation, more drag, about the scripted stiffness (cold rubber is
  stiffer).
- `effective_tyre` (`vehicle_dynamics.cpp`) builds the tyre of each step,
  in the force law and the sticking limits alike: temperature grip, ground,
  wear grip, and the pressure effects. `WheelState::tyre_pressure` keeps the
  hot pressure.
- Wear: `step_drive` adds the sliding power × `tyre_wear_weight(tread)` ×
  dt to `WheelState::wear_work` (1 up to 100 °C, e^((T-100)/59): 30 at
  300 °C). After each committed batch `update_tyre_wear` charges its growth
  to the tyre part's wear against `max_wear × kWearJoulesPerUnit` (0.077:
  street 210 MJ, sport 150, soft racing 88, drag radial 48); parts that
  never call `setMaxWear` keep 1 and do not wear, and charges under 1e-5
  wait (the wear is a float). Tyres cannot be repaired
  (`repair_max_wear = 0`), so a worn tyre is replaced. Under 15 % the cords
  show and the grip falls to 0.6 at 0; the stiffness rises by up to 15 % as
  the tread thins.
- Vertical rate and rolling radius: the tyre's vertical rate
  (`tyre_vertical_rate`, the stock 250 kN/m at the working pressure) is 30 %
  carcass and 70 % air, so it follows the pressure ratio; `solve_linked`
  uses it. The wheel rolls on `rolling_radius`, the free radius less a third
  of its static deflection (load / rate, at most the 6 cm rim stop): 0.5 cm
  on a 3500 N corner. Slip, drive and brake torques, the ABS wheel speeds,
  the gearbox's road speed and the parked wheels use it, so the gearing is
  about 1.5 % shorter than on the free radius.
- Punctures (`update_punctures`): a tyre squashed to its rim stop while
  closing faster than 2.5 m/s × sqrt(rate / 250 kN/m) counts a rim strike
  (`WheelState::rim_strikes`) and pinches (a slow leak); one worn to 0 or
  with its carcass past 160 °C blows out. The puncture sets the tyre part's
  tear to 0.05; a tear at or under 0.1 is flat (a crash that tears the tyre
  that far flattens it too), and a garage repair that raises the tear
  inflates it again. `DriveWheel::puncture` (1 leak, 2 blowout) drives
  `WheelState::deflation` to 1 with a 6 s or 0.15 s time constant. Flat:
  friction × 0.45, stiffness × 0.25, relaxation × 3, rolling resistance
  +0.06, vertical rate × 0.25, so the corner drops onto the folded sidewall
  and, on bumps, the rim stop.
- Flat spots (`update_flat_spot`): a wheel locked while the car slides on
  (under a tenth of the road speed, above 2 m/s) grinds the place of its
  tread on the ground: the weighted sliding work over `kFlatSpotEnergy`
  (1.7e8 J per metre of depth). A lock at the same place (within 0.2 rad of
  rotation) deepens the spot, a lock elsewhere grinds a new spot that
  replaces the old one once deeper. Rolling, the spot passes under the patch
  once a turn: `WheelState::flat_drop` takes up to its depth off the tyre's
  support (`tyre_error` in `solve_linked`) over its chord's arc plus the
  patch's 0.12 rad, so the suspension, and through it the steering's road
  feel, get a thump per turn; the rolling radius loses the same drop then,
  so the wheel speed and the drive and brake forces pulse with it. A spot
  ground to the cords (6 mm) blows the tyre out.
- The flat spot belongs to the tyre: the patched `Tyre.java` has
  `flat_spot` (m) and `flat_spot_angle`, saved with save version 2 (the
  JSON save names them `flatSpot` and `flatSpotAngle`; version 1 saves still
  load) and cleared by its `repair()` override. `store_flat_spots` writes
  the solver's spot into those fields after each committed batch;
  `configure_drive` passes them on (`DriveWheel::flat_spot`,
  `flat_spot_angle`) and bumps `flat_serial` when they change behind the
  solver (another tyre, a loaded game, a garage repair), and the solver
  then takes them.
- Debeading: a flat tyre (deflation over 0.9) pushed sideways by more than
  half its load, or run flat for 3 km, comes off its rim: it is released
  through `settled_wheel_releases` and breaks off as a loose part with the
  next collision pass (`detach_panel`, which also reruns the rim's script,
  so the wheel takes the rim's radius). The corner then runs as metal
  contact until a tyre is fitted to it again.

Validation:

- Compilation: `slrr_host` and `physics_lab` Release; standalone
  `vehicle_dynamics` 65/65 with two new tests (hot pressure, the effect at
  the working, cold and hot temperatures, an overheated tread, no effect
  without the patched Tyre; wear weights, a hot ten-second burnout taking a
  tenth of a sport tyre, wear grip and stiffness, the solver's wear work and
  a worn-out tyre's lower cornering force), `missing_support` 17/17,
  `physics_tick_rate` 9/9.
- Bench drive (Baiern CoupeSport, TestTrack, `game\` with the patch, a
  temporary log): every corner reads `inflation` 2.00; the hot pressure
  stays 2.00 with the carcass at 25 °C; 9 s of launch wheelspin wore the
  rear tyres by 2e-3 with the first constant (4.2e-3; about 1e-4 with the
  final 0.077).
- Bench drive with a temporary hook (front left punctured at the start,
  debeading after 20 m): the tyre blew out, came off its rim and broke off;
  the car drove on (30 / 50 / 64 km/h at 3 / 5 / 7 s) with no script
  message, and the HUD damage outline shows the corner red. Without the
  hook, no puncture in a normal drive.
- `vehicle_dynamics` 67/67 with a puncture test (a pinch at about 0.15
  after 1 s, a blowout flat within 1 s, the corner 5 mm lower and still
  carrying, full again once repaired) and a flat spot test (a locked stop
  from 100 km/h without ABS: 0.75 mm front, 0.49 mm rear; rolling at
  60 km/h the support dips once a turn and the spot does not grow; a new
  tyre has none; a tyre's saved spot is taken, and dropped after a repair);
  `save_json` 7/7 with a version 2 Tyre (`flatSpot`, `flatSpotAngle`) and a
  version 1 one, `save_io` 25/25.
- `Tyre.class` recompiled in `build/brake-compile-root` (the 2755359744
  literal unchanged). Bench drive in `build/needle-game` with it and a
  temporary hook setting a 3 mm spot on the front left Tyre: the solver
  took it (the support dipped by up to 2.9 mm, once a turn while rolling)
  and wrote it back to the field the Tyre saves.
- `physics_lab --hz 1000` (rolling radius only; its tyres have no spec):
  0-100 km/h 7.313 to 7.299 s, coasting rpm about 1.4 % higher at the same
  speed, the rest unchanged.
- Not checked in game: a warm-up long enough to raise the pressure (the
  bench reaches the track's end wall in 10 s), a burnout, a worn tyre's
  feel.

Limitations: the pressure, wear and puncture laws are typical figures, not
a measured tyre; the wear is the sliding work only (SLRR defines no ground
abrasiveness); a flat spot does not change the tyre's look; a save and
reload and a garage repair were not run in game (the save tests and the
bench hook cover them); flat spots and the debeading were not felt in game
(the bench neither brakes nor turns); a debeaded tyre is not seen breaking off in a bench
shot (the shots are taken at the start); the HUD temperature view does not
show the pressure or the wear (the garage shows the tyre's condition).

## Hanging parts and tall kerbs (#467)

Cause: two contact limitations left by #426 and #380. Engine hardware
(exhausts, mufflers, the sump) was taken out of the body supports in #426
(rigid like the floor, a lowered GT III's exhaust carried up to 1.5 kN at
rest), so it passed through kerbs and the ground. And the 2.5D tyre
footprint stops at the sidewall bulge (2 cm outside the tread edge, 10 cm
up): a kerb taller than that, taken from the side, was seen only once its
edge passed under the bulge sample, and lifted the wheel by its excess in
one step.

Findings:

- Baiern GT III (`Baiern.rpk:0xFD`), lowest point per sector: centre pipe
  (z 0.25), front pipe (z -0.73), sump and front pipe (z -1.07), the two
  mufflers behind the rear axle (z 1.79). At rest on TestTrack the centre
  pipe stood 1.1 cm into the road, but the TestTrack spawn straddles a
  change of slope (front contacts 13.4 cm above the rear): the ground rises
  under the middle of the car. The springs sit at the parked estimate's
  lengths within 1 mm (front 0.164 m, rear 0.191 m), which are the scripts'
  authored lengths (`restlength` 6.5" / 7.5" at the designed 1141 kg; the
  car weighs 1167).
- Clearance audit of the 24 racers on level ground (the plane through the
  tyre contacts at the parked spring lengths): the lowest scrape point is
  -1.0 cm on the GT III (front pipe) and -2.9 cm on the Nonus GT II (front
  pipe), 2.2 to 3.7 cm on the Enula WR SuperTurizmo and the three MC, 3.2 to
  10.7 cm on the others; the lowest body point 1.6 cm (GT III sills), 4.6
  (WRS) and 5.7 (GT II), 6.2 to 14.9 cm on the others. The ride heights are
  the authored ones (the GT II 3-4 mm lower: 1490 kg against the designed
  1437): the two race cars' exhaust meshes reach below the ground in the
  original layout.

Fix:

- Scrape points (`VehicleDynamics::scrape_points`, from
  `rebuild_body_support`: the lowest point of `EnginePart` meshes per
  sector, as the body supports are for the rest): a compliant contact, never
  a support. 20 kN/m over the first 3 cm (rubber hangers, engine mounts),
  then 1 MN/m (the pipe or the pan; the suspension in series then lifts the
  car), 4000 N s/m, sliding at 0.35, the drag fading below 0.5 m/s so a
  parked car is not pushed.
- A point the ride height puts into level ground is raised to 5 mm above it
  (`scrape_lift`, from the parked estimate in `lift_scrape_points`): it
  scrapes only when the body comes lower than at rest (bumps, dives, squat,
  kerbs). A version that also measured the ground once the car had rested
  was dropped: it measured the ground's shape under the car (the TestTrack
  crest) rather than the ride height.
- Walls (`solve_linked`): beside the hub (the tread edge, the bulge and the
  refined edge across), ground more than 12 cm above the centre sample
  bears on the sidewall. Those samples, and every lateral sample on the kerb
  on that side, leave the vertical support; a horizontal spring and damper
  (200 kN/m, the carcass' lateral rate, and 2000 N s/m) pushes the body at
  the kerb's edge, by how far the face is inside the tyre's outer face. A
  kerb ahead is still rolled onto: the centre line, reaching further ahead,
  finds it first.
- The push is square to the kerb: where its edge crosses the tyre's side
  0.4 R ahead of and behind the hub (bisected across, and only where the
  ground under the centre line is still low) gives the edge's direction,
  or one of them with the edge beside the hub. The overlap beside the hub is
  measured along that push. A face met more from ahead than from the side
  (less than 45 degrees off the wheel's axis) is rolled onto instead.
- The rim stop past 6 cm of tyre squash stays rigid (a rim on the road is
  metal); since #461 a fast hit on it pinches the tyre.

Validation:

- Compilation: `slrr_host` and `physics_lab` Release. Standalone
  `vehicle_dynamics` 71/71 with four new tests: drifting at 1.5 m/s into a
  13 cm kerb beside the right wheels pushes the car back (lateral speed to
  -0.44 m/s), the body rising 25 mm as it rolls on the impact (main: 76 mm,
  the wheel jumping onto the kerb), while an 8 cm kerb is climbed (45 mm);
  the same kerb closing in at 20 degrees at 6 m/s pushes square to itself
  and slows the car by 2.1 m/s (0.04 parallel) before the tyre climbs it;
  an exhaust 2 cm clear over a ramped 7 cm hump goes 4.1 cm into it instead
  of 5.0 and slows the car from 4.95 to 4.46 m/s; an exhaust 1 cm into the
  road drags on a straight, raised 1.5 cm it does not.
  `missing_support` 17/17, `physics_tick_rate` 9/9.
- `physics_lab --hz 1000`: the four kerb cases (square, fast, 20 and 8
  degrees) unchanged within 0.02 g. A first square-to-the-kerb version
  measured the overlap with the lower sidewall's length along the wheel
  (up to 18 cm on a kerb met 40 degrees off the axis, the push saturating at
  38 kN) and read the edge's direction from kerbs already under the centre
  line: the 8 degree case braked at 2.8 g.
- Bench drives (TestTrack, `game\`): CoupeSport unchanged (30.8 / 55.4 km/h
  at 3 / 5 s). GT III: 48.6 km/h at 3 s against 50.4 without scrape points
  (46.3 without the lift): it starts across the crest, and under full
  throttle the tail squats and the mufflers scrape up to 1.8 cm.

Limitations: a kerb's direction comes from two points of its edge, so a
curved or broken kerb pushes along a chord; the scrape points are one per
sector (8), from the mesh's lowest vertex, with no sparks or sound; the GT
III's mufflers scrape under full throttle (its authored ride height is
low); the lift uses the parked estimate, so a car whose springs or weight
change in the garage gets it again only when its body supports are
rebuilt.

## Anti-dive and anti-squat (#469)

Cause: braking and drive forces acted on the body at the contact patch and
the whole longitudinal load transfer went through the springs, as if every
arm were level: the car dived and squatted fully. The scripts'
`setInstantCenter` side-view centres (`LICy`, `LICz`) are stored but
inactive since the 8ac2ba9 baseline; the recovered exe (sl-remastered)
copies them without using them, and their frame is unknown (one reading
gives the CoupeSport 13 % anti-dive, another an instant centre 1.4 m above
the wheel).

Fix (OpenSLRR, typical values chosen over the original's data):

- `VehicleDynamics::update_jacking`, at the start of each step from the last
  step's tyre forces: a wheel's longitudinal force F moves F x h / L of load
  (h the CoM's height above the tyres, L the wheelbase). `anti_brake` and
  `anti_drive` are the usual percentages, the share of the axle's transfer
  the arms carry at the car's own split (the front axle's share of the
  brake torques the brake scripts give, 70 % without any; the drive on the
  driven axles, halved on four-wheel drive), which fixes each arm's
  side-view slope; each wheel's arms push by its own force times that slope
  (`WheelState::jacking`). Braking is a force against the wheel's spin.
- The push adds to the suspension force between body and wheel in the three
  support paths (the quarter-car solve, the massless linked wheel, the
  unlinked one), so the tyre still carries the whole transfer while the
  spring takes less of it.
- The shares come from the suspension's script, so mods can set them:
  `WheelRef.setAnti(braking, driving)`, a new native declared by the
  patched `WheelRef.java`. The 96 patched stock corners call it with typical
  shares for their real car (table in the
  [patch README](../../patch/README.md#anti-dive-and-anti-squat-469); the
  #450 generator writes the line). A corner whose script does not call it
  gets typical shares by suspension type in `dynamics_wheels`: linked fronts
  15 % anti-dive and 10 % anti-lift driving, independent rear arms 30 %
  anti-lift and 40 % anti-squat, live axles (the #456 25 m arm) 30 % and
  80 %; corners without arms none.

Validation:

- Compilation: `slrr_host` Release; `WheelRef` and the 96 suspension
  classes in `build/brake-compile-root` (all compiled), the generator's
  output identical to the edited sources. `vehicle_dynamics` 72/72 with a
  new test (the test saloon, its brakes split 50 / 50, braking from 20 m/s:
  dive 2.42 to 1.99 degrees, the stop 21.4 m either way; launching: squat
  1.41 to 1.18 degrees, the undriven front still rising),
  `missing_support` 17/17, `physics_tick_rate` 9/9.
- `physics_lab` unchanged (its car has no shares).
- In `build/needle-game` with the new classes: the MC reads its scripts'
  0.20 / 0.10 front and 0.40 / 1.00 rear. Bench drives on Tsukuba (flat;
  the TestTrack start straddles a change of slope, where the MC rests on its
  body with all four wheels in the air): CoupeSport 8.74 / 34.9 km/h at 1 /
  3 s either way, GT III 14.9 / 49.5 against 14.8 / 49.2, MC 9.94 / 40.4
  either way.
- Not checked in game: the pitch under braking and launch, its feel.

Limitations: the stock shares are typical figures for the real cars, not
their measured geometry; the slope follows the car's current brake split,
so a balance change in the garage keeps the stated percentage instead of
moving it as a fixed arm geometry would; the push follows the last step's
force; the scripts' instant centres stay unused.

## Tyre surface stays hot after a slide (#472)

Cause (Mark, direct-drive wheel, latest `main`: tyres heat far too fast,
the DevilSport has no grip): the #446 tread lump was 8 % of the tyre (two
or three millimetres) and set the grip. Wheelspin (40-60 kW into a rear
tyre) heated it to 150-200 deg C in seconds, as a burnout does, but it then
cooled only through the air, 25 W/K into the carcass and 8 W/K into the
road: 15-40 s, during which the grip stayed 10-20 % low, so the car slid
again and heated more. Measured on Tsukuba with temporary hooks:

- The heat input is not the cause: the sliding work with the raw lateral
  slip speed differs from the relaxed one by about 3 %.
- The DevilSport's balance in a gentle slalom at 58 km/h is sound (slightly
  understeering, like the CoupeSport). Full throttle on a straight, its
  330 Nm in first (realistic for the E36 M3, no ASR) spin the rears at
  10-15 m/s for 2 s and the car swaps ends near 57 km/h; the CoupeSport
  launches at 0.9 m/s of slip. A wheel spinning that much has almost no
  lateral grip: realistic, but it feeds the heat.

Fix (`tyre_thermal.cpp`):

- Three lumps: the skin (3 % of the tyre, its outer half millimetre) takes
  half the sliding work; the tread bulk (20 %) is fed by it through 160 W/K
  per square metre of tread band (0.25 W/m K over about 1.5 mm) and feeds
  the carcass (77 %) through 50 W/K/m² (about 5 mm). The skin loses heat to
  the air as before and to the road as 4 x sqrt(speed) W/K: the patch's
  contact is shorter, so its gradient steeper, the faster the tyre rolls.
- `tyre_grip_temperature` (the mean of skin and bulk) sets the grip, the
  cornering stiffness's rubber term and the HUD's tread readout; wear and
  rubber smoke follow the skin. `TyreTemperature` gains `tread` (the bulk).

Validation:

- Compilation: `slrr_host` and `physics_lab` Release. `vehicle_dynamics`
  72/72 (the tyre heat test adds a 4 s, 40 kW wheelspin on a 275/40R19
  sport tyre: after 4 s rolling at 15 m/s the grip temperature keeps less
  than 60 % of its rise, the bulk at least 10 deg C), `missing_support`
  17/17, `physics_tick_rate` 9/9.
- Lumped model alone (275/40R19): a 4 s, 40 kW burnout peaks at about
  82 deg C either way; 4 s later the grip temperature is 53 deg C against
  73, at 20 s 37 against 51. Three minutes at 3 kW of sliding: 45 deg C
  against 50 (slower warm-up). Ten minutes at 100 km/h: carcass 56 deg C.
- In game (`build/needle-game`, DevilSport on Tsukuba, temporary hook: 3 s
  full throttle then lift): the rear tread rubber peaks at 64 deg C either
  way; 1.5 s after the lift 54 against 61 deg C; 10 s after, 42-46 against
  55-62.
- Not checked in game by a driver: the feel of the grip after a slide, the
  HUD readout.

Limitations: the conductances and the road term are estimates from rubber
properties, not a measured tyre; the share of the sliding work the tyre
takes stays at half. The DevilSport still spins its rears and swaps ends on
a full-throttle launch without ASR: that is its torque, not the heat. The
#461 tyre save keeps no temperatures (unchanged).

## ABS force feedback pulses (#474)

Cause (Mark, direct-drive wheel, latest `main`: the ABS vibration is far
too strong): `update_force_feedback` forced the wheel's vibration to at
least 0.3 at 14 Hz while `abs_active()`, twice the tyre scrub's maximum
(0.15), and `abs_active()` stays true while any channel modulates,
including the rebuild up to 0.3 s after the last lock: in practice the
whole stop. The pad the brake is bound to got a 35 % rumble re-sent every
frame, not scaled by the vibration option.

Fix:

- `AbsModulator::releases(i)` counts each time channel i opens its outlet
  valve (the move to `dump`); `VehicleDynamics::abs_releases` exposes it.
- `update_force_feedback` feels the releases, not the state: a front
  release gives the wheel a knock of 0.15 (the scrub's maximum) at 20 Hz
  decaying in 40 ms; any release gives the pad a 0.3 pulse of 50 ms, at most
  every 0.1 s. Between releases nothing shakes.
- `host_input_brake_pulse` scales the pad's pulse by the vibration option
  (Options, force feedback vibration, 50 % by default), as the wheel's.

Validation:

- Compilation: `slrr_host` Release. `vehicle_dynamics` 72/72 (the ABS cycle
  test counts the icy wheel's releases, 2 to 19 in 0.4 s, and none on the
  grippy front).
- Not checked in game: the feel on a wheel and a pad.

Limitations: the knock is a vibration effect, not a torque kick along the
steering axis; the rear channels' releases reach the pad only. The values
(0.15, 40 ms, 0.3, 50 ms) are chosen, not measured.

## Camber gain (#481)

Cause: a wheel's camber change with travel came only from the single hinge
each patched corner has (#450). The front strut fit is regressive: about
-0.65 deg per 25 mm in droop, -0.4 at rest, nearly 0 past 50 mm of bump
(host `wheel_pose`, 48 fronts). That suits a strut, but the short-long arm
and multilink fronts (del Sol, Camaro, R34, Prime, Ram) used the same fit,
so they lost camber gain in bump where a real one gains more, and a rolling
car's outer front wheel went towards positive camber against the road. The
rear swing arms are linear (1 / length).

Fix (OpenSLRR, typical values where no data was found):

- Each wheel has a camber curve about its static ride height:
  gain x bump + progression x bump^2 / 2 (`WheelConfig::camber_gain`,
  `camber_progression`). `wheel_pose` turns the arm fit's hub about the
  body's longitudinal axis by the curve's change minus the fit's own change
  from the static height, about the hub centre. The tyre's camber input
  (#418), the rendered wheel and the kingpin (#458) all read that hub, so
  they follow the curve; the static camber stays the fit's.
- The static height: `VehicleDynamics::update_static_references`, each
  step, puts the car's weight on its springs (front / rear by the centre of
  mass between the axles, then across each axle, less the wheel's own
  mass) and keeps the spring length there with the fit's camber and gain
  (`update_static_reference`). On the CoupeSport it gives 0.2126 m front and
  0.2192 m rear, the #450 generator's static lengths.
- The curve comes from the suspension's script, so mods can set it:
  `WheelRef.setCamberGain(gain, progression)`, degrees per 25 mm of bump at
  the static height and the change of that gain per 25 mm (negative:
  progressive, as short-long arms; positive: fading, as struts), a new
  native declared by the patched `WheelRef.java`. 86 of the 96 patched
  corners call it (the #450 generator writes the line; the live rear axles
  do not): struts -0.4 / +0.15 (close to the fit), del Sol, R34 and Prime
  fronts -0.9 / -0.15 (race cars -1.0), Camaro -0.8 / -0.15, Ram -0.6 /
  -0.10; rears E36 -0.9 / -0.05, double wishbone and multilink -0.7 / -0.10,
  Golf torsion beam -0.2 / 0, Impreza strut -0.4 / +0.10. Table in the
  [patch README](../../patch/README.md#tyres-and-suspension-geometry-450).
- A corner whose script does not call it gets typical values by suspension
  type in `dynamics_wheels`: a front strut fit -0.5 / +0.1; other front arms
  their geometry's gain at rest, clamped to -1.5..-0.2 (a copy of the stock
  Baiern arm, which gains positive camber in bump, gets -0.2), growing by
  0.1; independent rear arms their geometry's gain, clamped, linear. Live
  axles (the #456 25 m arm) and corners without arms keep their geometry.

Validation:

- Compilation: `slrr_host` Release; `WheelRef` (byte-identical before the
  change) and the 96 suspension classes in `build/brake-compile-root` (all
  compiled; the 10 live rear axles unchanged byte for byte), the
  generator's output identical to the edited sources.
- `vehicle_dynamics` 74/74 with two new tests: the curve on the patched
  Nonus GT II strut (static camber unchanged, -1.075 / -2.3 / +0.925 deg at
  +25 / +50 / -25 mm for -1 / -0.15, mirrored on the right, the geometry's
  gain when none is set, none without a spring); and the test saloon on
  1.6 m swing arms in a steady left turn at 16 m/s with 4.5 deg of roll: the
  outer front wheel 5.1 deg positive against the road with no gain, 2.0 deg
  with -1 / -0.15. `missing_support` 17/17, `physics_tick_rate` 9/9.
- Probe (`wheel_pose`, the patched corners' arguments at their static
  lengths): from -75 to +75 mm, the del Sol front goes +2.0 / 0 / -3.4 deg
  (before +2.2 / 0 / -1.2), the R34 -0.9 / -1.1 / -4.5 (before +1.1 / -1.1
  / -2.3); the struts within 0.2 deg of the fit.
- In `build/needle-game` with the new classes, bench drives on Tsukuba
  (straight line, so little roll): CoupeSport 8.74 / 34.86 / 71.98 km/h at
  1 / 3 / 6 s with and without the curve (temporary switch); the script
  values reach the host (0.40 / 0.15 front, 0.90 / 0.05 rear); MC 9.97 /
  40.52 km/h at 1 / 3 s either way (the MC slows after 4 s on that start
  either way).
- Not checked in game: cornering, its feel, the other cars.

Limitations: the curve depends on the spring's travel only, so a live
axle's camber still follows the body (and the 25 m arm), not the other
wheel; bump steer is not modelled; the curves are typical figures for the
real cars, not their measured kinematics; the static height follows the
car's current weight (fuel, parts), so the curve's centre moves with it
instead of staying where the arms were laid out; the hub turns about its
centre, so the track does not change with the camber as a real upright's
would.

## Bump steer, static toe and compliance steer (#484)

Cause: a wheel's toe stayed at its static value whatever the travel. The
single hinge each patched corner has (#450) adds almost none (its axis runs
along the car), and #481 curves only the camber. Real corners steer with
travel: a front whose track rod is not on the lower arm's line toes out in
bump, and independent rears are laid out to toe in as they compress, so the
loaded outer rear wheel steers the car out of the turn (roll understeer).

Fix (OpenSLRR, typical values):

- A toe curve about the static ride height of #481: bump steer x bump +
  progression x bump^2 / 2 (`WheelConfig::bump_steer`,
  `bump_steer_progression`, positive toe-in). `wheel_pose` turns the hub
  about the body's vertical by the curve's change minus the fit's own, after
  the camber's turn. The tyre's heading (`wheel_forward`) and the rendered
  wheel follow it. The static references are renamed for both curves:
  `WheelConfig::static_length`, `update_static_reference`,
  `VehicleDynamics::update_static_references`.
- Camber and toe are now measured from the hub's axle: a strut fit's hub is
  pitched for its caster (#458), so the old reading of its up axis moved
  with the toe. The static camber the curves keep is the same reading on
  both sides, so nothing moves at rest.
- Moddable: `WheelRef.setBumpSteer(toe, progression)`, degrees of toe-in
  per 25 mm of bump and its change per 25 mm, a new native declared by the
  patched `WheelRef.java`. 86 patched corners call it (the generator writes
  the line after `setCamberGain`; live rear axles do not): road fronts
  -0.05 (Ram -0.10), race fronts 0; rears E36, Lancer, R34 and Prime +0.10,
  del Sol, Impreza and the race cars +0.05, Golf +0.03. Table in the
  [patch README](../../patch/README.md#tyres-and-suspension-geometry-450).
- Without it, `dynamics_wheels` gives linked fronts -0.05 and independent
  rear arms +0.10; live axles and corners without arms keep their geometry.
- Static front toe: a strut fit replaced the whole alignment, so the
  script's `toe` (setYpr's yaw) never reached a front wheel. `arm_frames`
  now turns a strut fit's hub by that yaw about the body's vertical (its
  camber stays the fit's). The patched fronts get their factory toe-in:
  E36 0.10 deg per wheel, Golf 0.08, Camaro and Prime 0.05, Ram 0.06,
  Impreza, Lancer, del Sol and R34 0, race cars 0.05 of toe-out (the stock
  fronts all had 0 but the Golf GTA's -0.5, which the patch already reset).
- Compliance steer: the bushings let the tyre's forces steer the wheel.
  `VehicleDynamics::update_compliance_steer` turns each wheel by its
  compliance times the last step's cornering force pushing the patch
  inboard and its braking force (driving reverses that part), clamped to
  2 deg and settling over 30 ms (`WheelState::compliance_steer`, added to
  the driver's steering in `steered_hub`). Moddable through
  `WheelRef.setComplianceSteer(lateral, braking)`, degrees of toe-in per kN;
  86 patched corners call it: road fronts -0.10 / -0.03 (understeer, Ram
  -0.15 / -0.05), race fronts -0.03 / -0.01; rears E36 0 / 0.05, del Sol and
  Impreza 0.03 / 0.05, Golf 0.02 / 0.03, Lancer, R34 and Prime 0.05 / 0.08,
  race cars 0.01 / 0.02. Without it: linked fronts -0.10 / -0.03,
  independent rear arms 0.03 / 0.05; live axles and corners without arms
  rigid.
- Bushing give: the same forces move the hub, along the steered wheel's
  own side and heading (inboard under the cornering force, back under
  braking), at most 15 mm each way, settling with the toe
  (`WheelState::compliance_offset`, body frame). The solver's poses
  (`state_pose`) carry it, so the patch and the contact move with the
  wheel. Parking (`park_chassis`) clears it with the compliance steer, and
  the support estimate of a running car adds it. Moddable through
  `WheelRef.setBushingCompliance(lateral, longitudinal)`, mm per kN; 86
  patched corners call it: road fronts 0.30 / 1.00, rears 0.20 / 0.80 (E36
  1.00 fore and aft, Golf's torsion beam 0.30 / 1.20), Ram 0.50 / 1.50,
  race cars 0.05 / 0.10. Without it: linked fronts 0.3 / 1.0, independent
  rear arms 0.2 / 0.8; live axles and corners without arms rigid.
- The rendered wheel (`pose_wheels`) shows both: the hub moves by the give
  and turns by the compliance steer on top of the driver's.

Validation:

- Compilation: `slrr_host` Release; `WheelRef` and the 96 suspension
  classes in `build/brake-compile-root` (all compiled, the 10 live rear
  axles unchanged), the generator's output identical to the edited sources.
- `vehicle_dynamics` 76/76 with two new tests: the toe curve on the patched
  Nonus GT II strut (+0.25 / +0.6 / -0.15 deg at +25 / +50 / -25 mm for
  0.2 / 0.1, static toe and camber unchanged, mirrored on the right); and
  the test saloon on swing arms in a steady left turn at 16 m/s: rears
  toeing in by 0.3 deg per 25 mm put the outer rear at +0.63 deg and yaw at
  0.445 rad/s, toeing out -0.81 deg and 0.563 rad/s. The #481 tests still
  pass. Two more: a strut keeps a degree of script toe (camber
  unchanged); and compliance steer: fronts toeing out by 0.15 deg per kN
  put the outer front at -0.43 deg in the steady turn and yaw at 0.469
  rad/s against 0.499 rigid, and rears toeing in by 0.1 deg per kN of
  braking toe in by 0.24 deg alike under braking, the car running
  straight; with 0.3 mm per kN sideways and 1 mm per kN fore and aft, the
  outer front gives 0.86 mm inboard in the turn, square to its steered
  heading, and a braked front 3.8 mm back. `vehicle_dynamics` 78/78, `missing_support` 17/17,
  `physics_tick_rate` 9/9.
- In `build/needle-game` with the new classes, Tsukuba bench (straight
  line): CoupeSport 8.74 / 34.86 / 71.98 km/h at 1 / 3 / 6 s with and
  without bump steer, and 71.99 / 71.97 at 6 s with and without compliance
  steer (temporary switches), 71.99 with the bushing give; the scripts'
  values reach the host. Elias
  drove the bump steer in game (before the compliance steer and static toe
  were added) and liked it.
- Not checked in game: the compliance steer, bushing give and static toe,
  their feel and their look on the rendered wheel (a few millimetres and
  under a degree).

Limitations: the values are typical figures, not the real cars' measured
toe curves or bushing rates; toe changes with the spring's travel only, so
a live axle's roll steer (its whole axle yawing as the body rolls) is not
modelled; compliance steer and give follow the last step's force with a
fixed 30 ms lag; they are a few millimetres and under a degree, hardly
visible on screen.

## Live axle camber, roll steer and roll centres (#490)

Cause: the live rear axles (MC, SuperDuty) were two independent corners on
a 25 m swing arm (#456). Each wheel's camber followed its own travel only,
about 0.06 deg per 25 mm, so in roll both wheels leaned with the body (the
outer rear about +4.5 deg against the road in the test turn) instead of
staying square to the beam that joins them, and the axle never steered as
the body rolled.

Fix (OpenSLRR, typical values):

- `WheelConfig::live_axle` marks a corner as one end of a beam;
  `VehicleDynamics::update_live_axles` finds the other end on the same
  axle and, from the last step's spring lengths, tilts the beam by
  atan(length difference / track). Both wheels lean towards the drooping
  side (`WheelState::axle_camber`: positive on it, negative on the other),
  so against the road they stay near upright in roll.
- Roll steer: the beam yaws by `roll_steer` times its tilt
  (`WheelState::axle_steer`, the same for both wheels), towards the turn
  for a rear axle (roll understeer), away for a front one. It adds to the
  driver's steering in `steered_hub` (`steer_total`).
- `state_pose` (moved to `suspension_geometry`, now also used by the
  rendered wheel) applies the tilt with the bushings' give, so the tyre's
  camber input, the contact and the rendered wheel follow the beam.
- Moddable: `WheelRef.setLiveAxle(rollSteer)`, degrees of axle steer per
  degree of axle roll, a new native declared by the patched `WheelRef.java`.
  The patched MC rears call it with 0.05 (torque arm and Panhard rod) and
  the SuperDuty rears with 0.10 (leaf springs). Without it, the 25 m arm
  corners are live axles with 0.08.
- Roll centres (every corner, not only live axles): the tyre's cornering
  force reached the body at the patch, as if every roll centre stood on
  the ground, so the whole roll moment went through the springs. In
  `update_jacking`, each wheel's arms now turn its cornering force into a
  push of force x roll centre height / half track (`WheelState::jacking`,
  as #469's): the outer wheel's force, towards the car's middle, lifts the
  body; the inner one's pulls it down. That share of the roll moment skips
  the springs; the tyres still carry the whole load transfer.
  `WheelConfig::roll_center_height`, moddable through
  `WheelRef.setRollCenterHeight(height)` (metres above the ground, 0 to
  0.6), a new native; all 96 patched corners call it: fronts 5 to 8 cm
  (Ram 10), independent rears 8 to 15 cm (Golf's torsion beam 15), race
  cars 3 / 6 cm, the Camaro's Panhard rod 36 cm, the Ram's leaf springs
  45 cm. Without it: linked fronts 7 cm, independent rear arms 10 cm, live
  axles 38 cm; corners without arms at the ground, as before.

Validation:

- Compilation: `slrr_host` Release; `WheelRef` and the rear suspension
  classes in `build/brake-compile-root` (all compiled; the 10 live-axle
  classes changed, the others byte for byte the same), the generator's
  output identical to the edited sources.
- `vehicle_dynamics` 79/79 with a new test: the test saloon in a steady
  left turn at 16 m/s, outer rear wheel against the road +4.48 deg
  independent, +0.37 deg on a live axle, +0.28 with 0.15 roll steer, which
  steers the axle 0.45 deg towards the turn; yaw 0.499 / 0.474 / 0.435
  rad/s. Both ends of the beam agree. A second one, the roll centres: in
  the same turn the body rolls 4.48 deg with them at the ground, 3.77 at
  7 / 10 cm, 3.65 with a live axle's 38 cm at the rear; per newton of
  cornering force 17 % and 40 % less, and the high rear centre takes more
  of the load transfer at the rear, so the car turns tighter (13.2 kN of
  cornering force against 9.8). `vehicle_dynamics` 80/80,
  `missing_support` 17/17, `physics_tick_rate` 9/9.
- In `build/needle-game` with the new classes, Tsukuba bench (straight
  line): without traction control the MC spins its wheels at the limiter
  after 4 s and hits a wall (Elias), as before this change. With ASR
  forced on (temporary switch): MC 10.20 / 42.51 / 83.20 km/h at 1 / 3 / 6
  s, SuperDuty 11.61 / 47.97 / 90.27, the same within 0.01 km/h with the
  live axle and roll centres switched off; CoupeSport 71.99 km/h at 6 s
  unchanged; no script error.
- Not checked in game: cornering on a live axle and with the roll
  centres, the balance (the live axles' high rear centre adds oversteer)
  and the look.

Limitations: the beam is kinematic: the wheels' own vertical travel is
still two springs, so no axle tramp, wrap-up under drive or the beam's
mass shared between the wheels; a single tilt from the two spring lengths,
not the axle's locating links' geometry (the Panhard rod's lateral shift
with travel); the roll centres stay at their static height (no migration
with travel or roll); the roll steer coefficients and roll centre heights
are typical figures.

## Unsprung masses and live axle beam (#494)

Cause: every wheel's unsprung mass was the CFG spring's `type 10 sphere`
value, 10 kg on every stock car, about a third of a real corner. The parts on
a corner carry their own masses (in game: rim and tyre 16-19 kg, brake 8 kg,
the suspension part, arms and upright, 10-12 kg, damper 2.5 kg, spring
2 kg), and a live axle also has its housing and differential, shared by its
two wheels, and winds up on its leaf springs or links under drive (axle
wrap, the cause of wheel hop).

Fix (OpenSLRR, typical values):

- `dynamics_wheels` sums the corner's parts: its wheel slots' subtrees and
  the brake (slot 111 + corner) whole, the suspension part (121 / 131) six
  tenths (all of it for a live axle's half), the damper, spring and lower
  arm (301, 311, 351) half. The CFG mass stands in only for a corner with
  none of them, and zero still selects the massless ray.
  `WheelRef.setUnsprungMass(kg)` overrides the sum. In game: CoupeSport
  34.5 kg front and 33.3 rear, MC 33.8 / 39.6, SuperDuty 40.5 / 53.3.
- Live axle beam: `WheelConfig::axle_mass`, `WheelRef.setAxleMass(kg)`,
  50 kg without it (patched: Camaro 55, Ram 1500 80, 2500 95). A uniform
  beam carries half its mass at each end in heave but a sixth in roll: in
  the quarter-car solve each end has a third of it alone and feels a sixth
  through the other end's last acceleration (`WheelState::axle_coupling`,
  `travel_acceleration`).
- Axle wrap: `WheelConfig::axle_wrap_rate` / `axle_wrap_damping`,
  `WheelRef.setAxleWrap(kN per mm, damping ratio)`, 0.4 and 0.15 without it
  (patched: Camaro 0.8 / 0.25 on its torque arm, Ram 0.3 / 0.10 on leaf
  springs). `update_compliance_steer` integrates each end's fore-and-aft
  wind-up under the tyre's longitudinal force implicitly (the end's mass:
  half its parts and a quarter of the beam), at most 4 cm
  (`WheelState::wrap`, `wrap_offset`). Its velocity adds to the patch's in
  the tyre's slip, so the wind-up feeds back into the grip. The pose, the
  contact and the rendered wheel carry the offset; parking clears it.
- The static ride height of the camber and toe curves (#481) no longer
  takes the wheels' weight off the springs: in this solver the springs carry
  the whole car (the wheels have no weight of their own), which the 10 kg
  hid.

Validation:

- Compilation: `slrr_host` Release; `WheelRef` and the rear suspension
  classes in `build/brake-compile-root` (the 10 live-axle classes changed),
  the generator's output identical to the edited sources.
- `vehicle_dynamics` 81/81 with a new test: a 4 cm bump under the left rear
  alone shakes the right rear at 9.1 m/s^2 with independent ends and 19.4
  through a 60 kg beam; a full-throttle launch winds a 0.3 kN per mm, 5 %
  damped axle up 19 mm, then it swings between 10 and 15 mm. The earlier
  tests unchanged. `missing_support` 17/17, `physics_tick_rate` 9/9.
- In `build/needle-game` with the new classes, Tsukuba bench with ASR
  forced (temporary switch): CoupeSport 71.99 km/h at 6 s unchanged, MC
  83.14 (83.20 before), SuperDuty 90.23 (90.27); the masses above read
  from the parts; no script error.
- Not checked in game: the ride and kerbs with the heavier wheels, wheel
  hop on a launch without traction control, their feel.

Limitations: the wheel's spin inertia stays the fixed 1.6 kg m^2 (not from
the rim and tyre); the parts' shares (six tenths, half) are typical, not
each layout's; the beam's coupling uses the other end's last acceleration
(explicit); the wrap is a fore-and-aft mode of the beam's end, not the
housing's rotation with the pinion, and does not change the load on the
springs; slot ids 111 / 121 / 131 / 301 / 311 / 351 follow the stock
chassis, so a mod laid out otherwise gets only its wheel parts or the CFG
mass.

## Roll centre migration, Panhard rod and wheel inertia (#496)

Cause: the #490 roll centres stayed at their static height. A real one
moves with the travel: a strut's drops about twice as fast as the body,
short-long arms' and multilinks' about as fast, so in roll the outer
(loaded) corner's centre drops and the inner one's rises. A live axle on a
Panhard rod also moves sideways as the body rises and falls over it, the
rod's axle end swinging on its arc.

Fix (OpenSLRR, typical values):

- `WheelConfig::roll_center_migration`: each corner's arms swing about a
  front-view instant centre fixed in the body, on the static force line
  (patch to roll centre) at -half track / migration from the patch (inboard
  when the centre drops in bump, outboard when it rises). In
  `update_jacking` the force line runs from the patch as it is now to that
  point, so its slope (the centre's height) follows the corner's travel and
  the body's roll, not linearly, and the outer and inner centres part in a
  turn (the centre's sideways migration). At the static height it is the
  #490 slope; the static ride height is the #481 one, which
  `WheelConfig::needs_static_length` now also wants for a migration or a
  rod. The centre stays within ±0.6 m of the ground. Moddable through
  `WheelRef.setRollCenterMigration(rate)`; all 96 patched corners call it
  (struts -2.0, short-long arms and multilinks -1.0, E36 rear -1.5, Golf
  torsion beam -0.5, Impreza rear strut -2.0, Camaro Panhard axle -0.5, Ram
  leaf axle 0). Without it: front strut fit -2, other front arms -1,
  independent rears -1.5, live axles -0.5.
- Wheel inertia: the fixed 1.6 kg m^2 per wheel becomes
  `WheelConfig::spin_inertia`, from the corner's parts in `dynamics_wheels`:
  the tyre an annulus from the bead (0.65 of its radius) to the tread, the
  rim's mass near the bead, the brake rotor (six tenths of the brake, a disc
  of the patched spec's diameter, 28 cm without it) and 0.03 for the hub.
  In game: CoupeSport 0.93, MC 0.75 front and 1.00 rear, SuperDuty 1.46 /
  1.76. The drive train's reflected inertia sums weight^2 / inertia and the
  differential evens two spins by their reduced inertia (both the same as
  before for equal wheels); without a rim, 1.6.
- Panhard rod: `WheelConfig::panhard_length` / `panhard_side`,
  `WheelRef.setPanhardRod(length, side)` (patched Camaro: 0.95 m, body end
  on the left). Level at the static height, the axle moves towards the rod's
  body end by bump^2 / (2 L) of the axle's mean travel, at most 2 cm, both
  ends alike (`WheelState::axle_shift`, carried by `state_pose`, so the
  contact and the rendered wheels follow).

Validation:

- Compilation: `slrr_host` Release; `WheelRef` and the 96 suspension
  classes in `build/brake-compile-root`, the generator's output identical
  to the edited sources.
- `vehicle_dynamics` 84/84 with three new tests: on swing arms in the
  steady turn with 10 cm centres, roll per kN of cornering force 0.375 deg
  fixed, 0.392 dropping 2 m per metre, the outer front centre at 5.3 cm and
  the inner at 14.0; a live axle on a 0.95 m rod pushed 4 cm into bump or
  droop moves 0.842 mm towards the rod's body end, both ends alike; one
  brake step slows a 0.9 kg m^2 wheel in the air 1.8 times as much as the
  generic 1.6.
  `missing_support` 17/17, `physics_tick_rate` 9/9.
- In `build/needle-game` with the new classes, Tsukuba bench with ASR
  forced (temporary switch): with the migration and rod alone CoupeSport
  71.99, MC 83.14, SuperDuty 90.23 km/h at 6 s, as with #494; with the
  wheels' own inertia CoupeSport 75.32, MC 86.18 (lighter wheels spin up
  faster), SuperDuty 90.33; no script error.
- Not checked in game: cornering, braking and launches with the lighter
  wheels (ABS, lock-ups), the feel.

Limitations: the instant centre is placed from the roll centre and its
migration rate, not the arms' real pivots; the rod is level at rest and its
shift does not steer the axle; the rates, the bead radius and the parts'
shares in the inertia are typical figures.

## Longitudinal tyre relaxation (#498)

Cause: the tyre's lateral force built over its relaxation length (#383,
scaled by pressure and temperature since #424 / #461), but its longitudinal
force followed the slip at once: a braking or driving force appeared in the
same step as the slip that made it, with no fore-and-aft wind-up of the
tread. The limitation was listed in #383 and #424.

Fix (OpenSLRR): `VehicleDynamics` relaxes the slip ratio like the slip
angle, implicitly: `WheelState::slip_ratio` follows slip speed / reference
speed with a lag of length / speed, the length being
`kLongitudinalRelaxation` (0.5, a tyre's usual ratio) times the lateral
relaxation length, so it follows the same pressure and temperature scaling
and the scripts' `WheelRef.setRelaxation`. The tyre curve gets the relaxed
slip; the step's force limit, the heat, the wear and the low-speed
longitudinal cap (`tire_forces`' new `slipping_speed`, the #426 lesson)
keep the real slip. The relaxation fades out from 5 m/s down to 1 m/s, so a
stopping or parked car is not pushed back and forth by a lagged force.

- Scripted length: `TireParameters::longitudinal_relaxation`, set by
  `WheelRef.setLongitudinalRelaxation(m)` (a new native declared by the
  patched `WheelRef.java`), scaled by the pressure, temperature and
  puncture like the lateral one; zero keeps half the lateral length. The
  patched `Tyre.SetInflation` gives a drag radial 0.75 of its lateral
  length (its soft sidewall winds up far fore and aft at a launch) and
  sends 0 for every other compound, which also clears a drag radial's
  length when another tyre replaces it on the corner.
- Load: both lengths now scale with the load as the tyre's cornering
  stiffness does (the carcass' stiffness stays):
  `relaxation_load_factor`, 1 at the nominal load, about 0.7 at half of it
  and 1.15 at 1.5 times, 0.3 to 1.5.
- The aligning torque already follows the relaxation: `tire_forces` takes
  its pneumatic trail and its offset x Fx part from the relaxed slip angle
  and slip ratio it is given. The patch's offset (#458), lateral force x
  relaxation / cornering stiffness, now uses the load-scaled length: the
  carcass' compliance stays the same at any load, where the unscaled
  length made a light wheel's patch move further for the same force.

Validation:

- Compilation: `slrr_host` Release; `WheelRef` and `Tyre` in
  `build/brake-compile-root` (the patched `Tyre` first recompiled byte for
  byte from its source).
- `vehicle_dynamics` 85/85 with a new test: braking hard from 25 m/s, a
  0.05 m and a 0.4 m longitudinal length give 782 / 489 N of front braking
  force after the first frame, 3820 / 3848 N once built, stops of 33.7 /
  33.8 m, and a scripted 0.4 m with the short lateral length the same as
  the long one (491 N); at walking pace the relaxed slip equals the real
  one; the load factor is 1 at the nominal load, below 0.8 at half, above
  1.05 at 1.5 times; the patch offset per newton is the same (within 2 %)
  at half the nominal load as at it. The other tests unchanged (dive 2.43 deg against
  2.42). `missing_support` 17/17,
  `physics_tick_rate` 9/9.
- Tsukuba bench with ASR forced (temporary switch): CoupeSport 75.32, MC
  86.13, SuperDuty 90.35 km/h at 6 s (75.32 / 86.18 / 90.33 before); the
  CoupeSport the same without ASR.
- `build/needle-game` had the stock `Math.class` with an older `Tyre`:
  the patched `Tyre` calls `Math.clamp`, which only the patched `Math`
  declares, so with the stock one its pressure and relaxation came out 0
  (0.05 m after the host's clamp) and the CoupeSport spun its wheels. With
  the patched `Math`, `Tyre` and `WheelRef` copied there (as in `game/`):
  lateral length 0.300 m read from the script, longitudinal 0 (a sport
  tyre), CoupeSport 9.29 / 36.88 / 75.32 km/h at 1 / 3 / 6 s, no missing
  method.
- Not checked: ABS and ASR cycling and launches in game, their feel; a
  drag radial in game; the #383 wheelspin runaway at 120 Hz.

Limitations: street, sport and soft racing tyres keep half their lateral
length (only the drag radial sets its own); the load factor follows the
model's cornering stiffness, not a measured carcass (there is no measured
data for these tyres).

## Nonlinear dampers (#502)

Cause: `suspension_force` damped with one coefficient per direction (the
scripts' `WheelRef.setDamping`, bump and rebound), so the force grew
linearly with the shaft speed. A real damper's valving is digressive: firm
at low speed, where the body rolls, pitches and heaves, and much softer past
a knee, where kerbs, bumps and wheel hop move the wheel fast. A linear
coefficient firm enough for the body passed kerb strikes straight into it.

Fix (OpenSLRR):

- `WheelConfig::bump_knee` / `rebound_knee` (m/s) and `bump_high` /
  `rebound_high`: up to the knee the damper gives the scripted
  coefficient, past it the force goes on from the knee's at `high` times
  that slope (`damper_line`, `damper_force`). High 1 is the old linear
  damper and is the kernel default, so kernel callers and the Lab keep their
  behaviour. The top-out fade of rebound near full extension is unchanged.
- The linked quarter-car solve (`solve_linked`) stays implicit: the damper
  is linear on each of its four pieces (bump and rebound, below and above
  the knee) and rises overall, so the solve computes each piece's root and
  takes the one that lies in its own piece. This replaces the two or three
  fixed-point passes that chose between bump and rebound. Fixed-travel
  contacts pass the curve's secant coefficient to the joint support solve;
  the massless ray and the non-linked paths read the force from the curve.
- `WheelRef.setDampingCurve(kneeBump, highBump, kneeRebound, highRebound)`, a
  new native declared by the patched `WheelRef.java` (knees 0.01 to 1 m/s,
  slopes 0.05 to 2 times setDamping's). It shapes the curve only, so the
  stock shock tuning menu's `setDamping` still sets the low-speed
  coefficients and the call order does not matter; it is cleared with the
  damping on every `updatevariables` pass.
- Fallback (`dynamics_wheels`): the corner's 301/311 `ShockAbsorber`'s
  `whats_inside`. Gas (every stock shock): 0.45 past 0.10 m/s in bump, 0.55
  past 0.13 m/s in rebound; oil (twin-tube) 0.6 / 0.7 past 0.15 / 0.18 m/s;
  gas-oil 0.4 / 0.5 past 0.10 / 0.13 m/s. Typical road and sport valving,
  not data from the game. The inline traffic wheel stays linear.
- An overload in absolute values for mods,
  `setDampingCurve(slowBump, fastBump, kneeBump, slowRebound, fastRebound,
  kneeRebound)`, N/(m/s) and m/s: it sets the slow slopes as the
  `setDamping` coefficients and the fast ones as their ratio.
- Bump stop: `WheelConfig::bump_stop_length` / `bump_stop_rate` and
  `bump_stop`, a progressive rubber stop over the last centimetres above
  `minimum`, force k x (1 + x / L) (k as it touches, 3 k fully squashed).
  It adds to the spring and damper in `suspension_force`, so every support
  path feels it, and `solve_linked` linearises it about the step's start
  like the spring. Set by the new `WheelRef.setBumpStop(length m, rate
  N/mm)`; without it there is none, as before (the tyre takes a bottomed
  wheel, then the rigid stop).

Validation:

- Compilation: `slrr_host` and `physics_lab` Release; `WheelRef` in
  `build/brake-compile-root`, copied to `patch/` and `build/needle-game`.
- `vehicle_dynamics` with a new test: on 4000 N s/m dampers, the
  curve's values and continuity at the knee; at 15 m/s over a 5 cm, 20 cm
  kerb under the left track, the body's largest vertical acceleration 5.20
  m/s^2 linear against 3.87 digressive (the wheel moves faster, 1.50 / 1.98
  m/s); a slow steering ramp rolls the body 1.351 / 1.356 deg. At 120 Hz
  (`SLRR_VEHICLE_PHYSICS_HZ=120`) the same test passes (8.36 / 5.66 m/s^2,
  1.470 / 1.470 deg); the two other failures there are on main too.
  A second test lands the test saloon flat at 1 m/s with 2 cm of bump
  travel left: no stop, 36 steps (of 240 at 240 Hz) at the rigid limit and
  an 11310 N peak tyre load; a 2 cm, 150 N/mm stop, none and 8953 N (20 /
  0 steps, 10294 / 8345 N at 120 Hz). On a 13 ms kerb strike a stop
  matters little: it is for sustained compressions (landings, big dips).
  `vehicle_dynamics` 87/87, `missing_support` 17/17, `physics_tick_rate`
  9/9.
- Tsukuba bench (CoupeSport 0x6, temporary env switch to force the linear
  damper): fallback read 3300 N s/m with knees 0.10 / 0.13 m/s and slopes
  0.45 / 0.55; 9.29 / 36.88 / 75.32 km/h at 1 / 3 / 6 s with both dampers
  (the bench's straight is smooth), no missing method; the same with the
  bump stop code (no stock part sets one).
- Not exercised in game: the two new natives from a script (no part calls
  them yet); their dispatch follows `setDamping`'s overloads.
- Not checked: the feel on kerbs and over bumps in game, Mark's wheel.

Limitations: the knees and slopes are typical values, one set per shock
type, not per car; no stock or patched part calls `setDampingCurve`, and the
stock tuning menu cannot change the curve or the stop; no blow-off or
hysteresis, and the damper has no temperature fade; the stop has no
typical default and no rebound loss of its own (its energy returns, the
damper takes it).

## Ignition and starter (#504)

Request: two new game controls, IGNITION and STARTER; the car starts with
the engine off; a command keeps a way to put a car in a running state for
bots and tools. First part of the drivetrain stage (then differentials,
clutch and driveline compliance, race gearbox).

Cause: the solver cranked the engine for up to 2 s whenever the
accelerator was pressed with the engine stopped (`starter_remaining_`), so
there was no ignition and no starter for the player to work.

Fix (OpenSLRR):

- `DriveInput::ignition`, `cranking`, `auto_start` (`step_drive`). Without
  the ignition the engine stops firing at once and cannot start; the
  starter turns it with or without the ignition (`4 x starter` Nm, as
  before), and it fires past the same rpm as before only with the ignition
  on. A push start with the manual clutch also needs the ignition.
  `auto_start` keeps the accelerator crank. The kernel defaults (ignition
  on, auto start) leave tools and the Lab unchanged.
- With the ignition off the closed-throttle pumping loss applies whatever
  the pedal; before, an open throttle left only the small friction term
  and a dead engine spun on for seconds.
- Host (`configure_drive` in `part_runtime.cpp`): the player's car starts
  with the ignition off (`Record::ignition`); IGNITION toggles it on
  each press, STARTER cranks while held. Opponents and other driverless
  cars, the benchmark drive (`--bench-drive`) and the `engine auto`
  command keep the ignition on and the accelerator crank.
- The `engine` chassis command (`GameRef.command` / `queueEvent`):
  `off`, `ignition`, `starter` (a crank until the engine fires, at most
  3 s), `start` (ignition and starter), `auto`, or 0-4.
- Controls: the patched `ControlSet` has 130 controls (was 118) and 12 car
  controls; IGNITION and STARTER (virtual axes 64 and 65, unused by the
  stock `Input`) take slots 118-129, a primary and a secondary per device
  class (`carSlot`). Defaults: I and E on the keyboard, the other slots
  empty. An older control file keeps these defaults; the stock reader
  skips the extra slots. CAR CONTROLS in OSD v2 (`OsdxOptions`) shows the
  two rows on each class's page.
- Starter sound: while the starter turns the engine
  (`VehicleDynamics::starter_turning`), `update_engine_audio` loops the
  chassis' `SFX_ignition` (stock sound:0x0A, `sound/wav/engine/ignition.wav`,
  0.86 s) at the engine, pitch 0.8 + 0.2 x rpm / `sfx_starter_rpm` (stock
  200) up to 1.4; it stops when the engine fires or the key is released.
  The stock scripts declare both fields but never used them; the bench
  resolved the chassis' id to that file.
- Cranking time (Elias's test: the engine fired after about 0.1 s, the
  starter was barely heard): `DriveInput::crank_rpm` and `crank_time`. The
  starter's torque falls linearly to zero at `crank_rpm`, so it turns the
  engine at about 200 rpm instead of spinning it to the firing rpm; with
  the ignition on, after `crank_time` s of cranking above 30 % of
  `crank_rpm` the cylinders catch: combustion runs at full strength from
  cranking speed and pulls the engine up to the firing rpm (the
  `combustion` ramp alone gives too little torque at 250 rpm). Releasing
  the starter before that resets the count. The host sets 250 rpm and 1 s
  for the player's car (typical warm start values); 0 (kernel default,
  driverless cars, the bench) keeps the instant start.
- Key sound: each IGNITION press, and an `engine` command that changes the
  ignition, plays `sound/wav/engine/ignition_key.wav` (1.23 s, mono 16-bit
  44.1 kHz, supplied by Elias; a first synthesized click was replaced),
  shipped in `patch/sound`. The stock sounds have no key sound. Since #526
  it is the patch `sound.rpk`'s `ignition_key` entry (0x2f).
- Engine sound when switched off: `update_engine_audio` stopped the engine
  and exhaust loops the moment the engine stopped running. They now go on
  while the engine spins down (above 100 rpm, not while the starter turns),
  at half gain times rpm / idle and with the exhaust at its closed-throttle
  level, so the sound winds down with the engine.

Validation:

- Compilation: `slrr_host` and `physics_lab` Release; `ControlSet` and
  `OsdxOptions` in `build/brake-compile-root`, copied to `patch/` and
  `build/needle-game` (the recompiled `InputDevices` and `OptionsDialog`
  are byte-identical to the committed ones, so the new constant values are
  not inlined into other classes).
- `vehicle_dynamics` 88/88 with a new test on the test saloon: the
  accelerator alone no longer cranks; the starter turns the engine with the
  ignition off without firing it (at 120-250 rpm with a 250 rpm starter);
  with the ignition on it has not fired after 0.6 s of cranking, has after
  1.2 s (`crank_time` 0.9 s), and idles once the starter is released;
  switching the ignition off stops it at
  full throttle; auto start still cranks on the accelerator.
- Tsukuba bench (CoupeSport 0x6): the benchmark drive starts by itself,
  9.29 / 36.88 / 75.32 km/h at 1 / 3 / 6 s, the same as #502.
- Not checked in game: the IGNITION and STARTER keys, the CAR CONTROLS
  page with its two new rows (layout and capture), the `engine` command
  from a script; the starter, key and spin-down sounds by ear.

Limitations: the classic Options screen does not show the two controls
(like the pad and wheel slots); no dashboard lamp; the
starter has no duty limit or battery, and the cranking time does not depend
on the engine's temperature or the part (a typical 1 s for every car); one
key sound for every car; scripts that expect the player's
car to be running (a race start, a test drive) do not start it, the player
does.

## Differential types (#506)

Request: the drivetrain stage's differentials, moddable, with typical
fallbacks: open, clutch-pack LSD (1, 1.5, 2-way, preload, ramp angles),
viscous, Torsen (bias ratio).

Cause: `step_drive` had one differential for every driven axle, a pass after
the drive impulse that moved impulse between the two wheels up to
`35 x lock x dt + |drive impulse| x axle share x lock x ramp`, the lock from
the stock `Transmission.diff_lock` (0 to 1) and the ramp 1 when the impulse
was positive, 0.4 otherwise (a 1.5-way unit; in reverse the power side used
the coast ramp). The centre of an AWD car was always open (the drive
weights' split).

Stock data: `Transmission` carries `diff_lock` (min / max / default, the
"Limited slip differential lock rate" tuning slider) and `drive_front`; the
stock values run from 0.10 to 0.90. Nothing names a type, a preload or a
ramp. SLRR_rev (`mechanical-system.ts`) has no differential model to port.

Fix (OpenSLRR):

- `Differential` (`vehicle_dynamics.hpp`): type (open, clutch pack,
  viscous, Torsen, locked), preload (Nm), power / coast (a clutch pack's
  locking fractions, a Torsen's bias ratios) and a viscous coupling (Nm per
  rad/s). `DriveInput::axle_differential` (front, rear) and
  `center_differential`, open by default.
- `differential_transfer`: the impulse moved from the faster side to the
  slower one in a step, never more than evens them. Locking torque T (the
  largest torque difference between the sides) moves at most T dt / 2: a
  clutch pack's preload + fraction x input; a Torsen's preload + input x
  (bias - 1) / (bias + 1), nothing with no input; a viscous unit's coupling
  x speed difference, implicit over the step so a stiff unit cannot
  overshoot; a locked unit evens the sides. "Power" is now the engine driving
  in the gear's direction (`drive_impulse x ratio > 0`).
- `step_drive`: the centre first (when both axles are driven), on the axles'
  inertia-weighted mean spins, each axle's wheels moved by the same amount
  per unit inertia; then each driven axle on its two wheels, its input the
  drive impulse times its share of the drive weights.
- `clutch_pack_lock(angle)`: 0.5 / tan(angle), clamped 0 to 1, 90 deg none
  (typical ramp geometry; 45 deg about 50 %).
- Natives (patched `WheelRef`, cleared on every `updatevariables` pass):
  `setDifferential(type, preload, power, coast)` for the wheel's axle,
  `setDifferentialRamps(preload, powerAngle, coastAngle)` and
  `setCenterDifferential(type, preload, power, coast)`.
- Stock cars (Elias asked for each car's real unit): `stock_diff`, a host
  table keyed by the installed transmission's class name (found by
  `dynamics_wheels` in the part tree), gives each stock transmission its
  real counterpart's typical differentials, and each centre-differential
  extension of the AWD boxes its centre (and the rear it drives). A
  clutch pack marked `slider` takes its power locking from the
  Transmission's tuning slider (`diff_lock` as the lock fraction, its real
  meaning, no longer doubled) and its coast as a share of it. No Java is
  patched (the MWM transmission classes would have to be rebuilt and
  checked one by one):

  | Transmission (car) | Front | Rear | Centre |
  | --- | --- | --- | --- |
  | Baiern Tourist 5-sp (CoupeSport) | - | open | - |
  | Baiern Devils Tourist6 | - | clutch 2-way 25 %, 40 Nm | - |
  | Baiern Devils RaceMan6 (race) | - | clutch 1.5-way, slider, coast 0.5, 80 Nm | - |
  | Emer StreetGT (Nonus) | - | clutch 1.5-way 25 / 12.5 %, 50 Nm | - |
  | Emer MotorSport GT2 (race) | - | clutch 1.5-way, slider, coast 0.6, 100 Nm | - |
  | Duhen D15V, D22V (SunStrip) | open | - | - |
  | Duhen D20CV | Torsen 2.5 | - | - |
  | Duhen D20CV RWD extension | - | clutch 1.5-way 40 / 20 %, 60 Nm | viscous 30 |
  | Einvagen 110 GT, GTK | open | - | - |
  | Einvagen PerPro GTA (140 GTA) | clutch 1.5-way, slider, coast 0.5, 30 Nm | - | - |
  | Einvagen GTA centre differential | - | open | viscous 25 |
  | Faktun Tran6 (Enula) | clutch 1.5-way, slider, coast 0.5, 40 Nm | Torsen 3 | - |
  | Faktun Tran6 centre differential | - | Torsen 3 | viscous 35 |
  | Shimutshibu RC-T5600R1 (Focer) | Torsen 2.5 | clutch 1.5-way 40 / 20 %, 60 Nm | - |
  | Shimutshibu RC-X8550SR5 centre | - | clutch 1.5-way 40 / 20 %, 60 Nm | viscous 30 |
  | MC GT / GT-B | - | clutch 2-way 30 %, 60 Nm | - |
  | MC GTLE | - | clutch 2-way 40 %, 80 Nm | - |
  | Prime DLH | - | clutch 2-way, slider, 80 Nm | - |
  | Hauler's SuperDuty 500 | - | clutch 2-way 30 %, 60 Nm | - |
  | Hauler's SuperDuty Extra 750 | clutch 2-way 30 %, 60 Nm | same | - |

  (viscous in Nm per rad/s; "-" an undriven axle, or the open centre.)
  The counterparts are the usual reading of the stock cars (Baiern a BMW
  3-series, Duhen a Honda Civic, Einvagen a Golf, Enula an Impreza, Focer a
  Lancer Evolution, MC and Prime American V8s); EDL, AYC and other
  brake- or electronically-controlled systems are not modelled.
- Fallback for any other transmission (a mod's that calls no native):
  `diff_lock` becomes a clutch pack with preload 70 x lock Nm and power /
  coast locking 2 / 0.8 times the lock (1: locked), exactly the old
  limiter; the centre stays open.

Validation:

- Compilation: `slrr_host` and `physics_lab` Release; `WheelRef` in
  `build/brake-compile-root`, copied to `patch/` and `build/needle-game`.
- `vehicle_dynamics` 90/90 with two new tests: `differential_transfer`'s
  limits for each type (open, locked, a 1.5-way and a 1-way clutch pack, a
  Torsen with and without input torque, a viscous unit at a moderate and a
  huge coupling, the ramp angles); full throttle from rest with the left
  rear on ice (friction x 0.1), speed after 2 s and the rear wheels' spin
  gap: open 1.63 m/s, 101.5 rad/s; clutch pack 60 Nm, 0.5 / 0.25: 3.68,
  72.1; Torsen 3: 3.42, 77.4; viscous 30 Nm s/rad: 3.72, 15.3; locked 3.70,
  0.6.
- Tsukuba bench: the CoupeSport 0x6 found `Baiern_Tourist_transmission`
  (now an open rear) and the Enula 0x6 `Faktun_Group_Tran6_transmission` and
  its centre extension (a temporary trace); CoupeSport 9.29 / 36.88 / 75.32
  km/h at 1 / 3 / 6 s, the same as before (a straight launch on even grip
  does not load the differential); Enula 45.48 km/h at 3 s.
- Not checked in game: the natives from a script (no part calls them),
  the feel of each type on Mark's wheel, the cars other than those two.

Limitations: the stock units are typical values for the real counterparts,
not data from the game, and they replace the 1.5-way limiter every stock
car had (some cars now have an open differential); no
active or electronic differentials, no viscous hump, no clutch wear or
heat; the tuning slider only moves the clutch packs marked `slider` and
the fallback, not a scripted differential; a Torsen's bias acts on the input torque only (a braked
wheel does not load it).

## Clutch capacity and driveline compliance (#508)

Request: the drivetrain stage's clutch (friction torque capacity, slip,
engagement) and driveline compliance (torsional stiffness and damping
between the engine and the wheels: shunt on throttle changes), stable from
120 to 1000 Hz.

Cause: `step_drive` coupled the engine and the driven wheels by an impulse
that evened their speeds in one step (0.999 of it), scaled by a grip
fraction (the pedal, the auto clutch's engagement rpm, the low-speed stall
guard, the braking declutch). A closed clutch never slipped whatever the
torque, and the driveline was rigid.

Stock data: `Clutch.maxF` (500 on every stock clutch) and
`Flywheel.surface_roughness` (a friction multiplier, 1.0) exist, and
`Flywheel.fillDynoData` multiplies them into a value whose assignment to
the car is commented out. SLRR_rev's port treats `ClutchF` as no torque cap
(EXTERNAL_RESEARCH.md section 4), so neither is used as Nm.

Fix (OpenSLRR):

- `DriveInput::clutch_capacity` (Nm), `driveline_stiffness` (Nm per rad
  of windup at the driven wheels) and `driveline_damping` (damping ratio);
  `VehicleDynamics::clutch_slipping`. Kernel defaults 0 / 0: the old rigid
  exchange, identical (every printed figure of `vehicle_dynamics` is
  unchanged).
- `step_drive`: the torque a holding clutch passes is solved implicitly. With
  a driveline spring (k = stiffness / ratio^2 at the clutch, c = 2 zeta
  sqrt(k I), I the engine and reflected wheels' joint inertia) it is
  k phi + (k dt + c) times the end-of-step speed difference; without one
  the rigid exchange. The clutch passes that up to its capacity and slips
  beyond it. Holding, the windup phi follows the two sides' end-of-step
  speeds; slipping, the spring carries the capacity and relaxes toward it
  through its damper; with the clutch open or no gear it unwinds (20 ms).
  The windup is kept at the wheels, so a gear change does not jump it.
- Capacity: `clutch_capacity` times the pedal's bite (smoothstep from 15 to
  85 % of the pedal's travel). The auto clutch keeps its rules as torque
  limits: never pulling the engine below its engagement rpm (the
  capacity becomes (engine speed - engagement speed) x inertia / dt, as
  the old grip did), the low-speed stall guard and the braking declutch
  scale it.
- Host (`configure_drive`): `DynoData.clutch_torque`, `driveline_stiffness`
  and `driveline_damping`, new fields of the patched `DynoData` (cleared
  by `clear()`) that a part's `fillDynoData` may set; without them a clutch
  good for 1.6 times the engine's peak net torque (sampled every 250 rpm),
  times the stock clutch's `maxF / 500` and the flywheel's
  `surface_roughness` (`dynamics_wheels`), at least 50 Nm; 10000 Nm/rad at
  the wheels; damping ratio 0.2. Typical road values, not data.

Validation:

- Compilation: `slrr_host` and `physics_lab` Release; `DynoData` in
  `build/brake-compile-root`, copied to `patch/` and `build/needle-game`.
- `vehicle_dynamics` 92/92 with two new tests:
  - Rolling at 40 km/h in second, full throttle for 1 s: a 150 Nm clutch
    slips and the 235 Nm engine runs 1271 rpm above the road; a 400 Nm one
    holds (35 rpm).
  - A throttle step from 15 % to full at 40 km/h in second: the rigid
    driveline's surge peaks at 0.98 of the settled pull; at 1000 Hz with
    10 kNm/rad it peaks at 1.29, half a period 0.183 s (a 2.7 Hz shuffle),
    within 5 % after a second. At 120 Hz it stays finite and settles (0.97,
    within 3 %): there the tyres' own longitudinal response is slow (the
    rigid driveline also takes 0.3 s to build the pull), so the shunt is
    hardly seen; at 240 Hz it peaks at 1.21.
- Tsukuba bench: CoupeSport 0x6, the host's figures 240 Nm peak, 384 Nm
  clutch, 10000 Nm/rad (a temporary trace); 9.29 / 36.87 / 75.34 km/h at 1 /
  3 / 6 s (was 9.29 / 36.88 / 75.32). Enula 0x6: 13.94 / 45.49 / 73.54
  (45.48 at 3 s before).
- Not checked in game: the shunt and a slipping clutch by feel, the manual
  pedal's bite, nitrous past the capacity.

Limitations: no clutch heat or wear (capacity does not fade), no judder;
one stiffness for the whole driveline (no separate half-shafts per wheel,
no propshaft whip); the flywheel's inertia stays in the engine's; no
stock part sets the new fields; at 120 Hz the shunt is mostly lost to the
tyre response.

## Tyre grip: temperature, slide and compounds (#510)

Request (Mark, direct-drive wheel, latest main; DevilSport, MC GT, Prime
DLH, Duhen SunStrip 2.0): the tyres warm up normally but lose too much grip
with it, which keeps the player from driving ("lower the penalty by 90 %");
they do not grip enough; there is no sense of compound hardness; and once a
tyre slides it "gives up", it no longer tries to grip.

Cause: the full temperature curves (`tyre_grip_factor`) took up to 8 % off a
cold street tyre and 8 to 30 % off a hot one; a slide heats the skin at
once (`tyre_grip_temperature` is the mean of skin and bulk), so a sliding
tyre lost 20-30 % more on top of its slide drop: the "giving up". The
curve's own shape (C from the scripts' sliction 0.72-0.76, E = -1) kept
0.86 to 0.81 of the peak at 3 to 5 times the peak slip. Compound peaks were
1.00 / 1.10 / 1.30 (street / sport / soft racing).

Fix (OpenSLRR):

- `tyre_grip_factor` applies a tenth of each compound curve's loss
  (`kTemperatureGripShare`): a street tyre keeps 99.3 % at 0 deg C and 98 %
  at 180.
- `shape` (`tire_model.cpp`): 60 % of the script's slide drop applies
  (`kSlideDropShare`): the stock 0.74 keeps 0.84 of the peak in a full slide
  (road tyres keep 0.85-0.9); the peak slip angle of the stock 205 tyre at
  3500 N moves out a little (inside the 6-10 deg its test checks).
- Patched `Tyre`: compound peaks street 1.10, sport 1.25, soft racing 1.45,
  drag radial 1.15 (x 1.35 lengthwise), was 1.00 / 1.10 / 1.30 / 1.05: 10 %
  more grip on street tyres and a wider step between compounds.

Validation:

- Compilation: `slrr_host` and `physics_lab` Release; `Tyre` in
  `build/brake-compile-root`, copied to `patch/` and `build/needle-game`.
- `vehicle_dynamics` 92/92. Updated: the temperature test's bounds, the
  pinned Magic Formula sample (-3936.64 N, was -3973.60), the sliction
  test (sliction 0.4 now keeps 0.64), and the ABS test: a locked tyre keeps
  more grip, so ABS stops 37.75 m against 38.45 m locked from 100 km/h (it
  had to gain 1 m).
- Tsukuba bench (CoupeSport 0x6): 9.29 / 36.87 / 75.40 km/h at 1 / 3 / 6 s
  (75.34 before; the launch is clutch- and engine-limited).
- Not checked in game: the feel (Mark).

Limitations: the values follow one test driver's notes, not data; on dry
tarmac ABS now gains little over a locked stop (its control lets the
wheels slip past the peak; a separate tuning); the compound spread is in
peak grip only (no separate wear rates or heat build per compound beyond
#472's).

## Brakes lock too early (#511)

Request (Mark, with #510's notes): the brakes lock too early, probably too
much force.

Cause: with the patched `DiscBrake` (#446) the pedal is the line pressure,
100 bar at full travel; a floating 54 mm caliper on a 300 mm rotor then
makes about 2.3 kNm (2 faces x 0.4 pad x 22.9 kN x 0.125 m), against the
1.4 to 1.7 kNm a road tyre's front holds under braking: the fronts locked
at about 60 % of the pedal.

Fix (OpenSLRR): `configure_drive` applies 0.8 of the hardware torque
(`kPhysicalBrakeGain`); with #510's 10 % more grip the fronts lock near 80
to 85 % of the pedal. The scripts' torques, the brake balance valve, the
rear proportioning valve, ABS and the handbrake gain are unchanged; brakes
without the patch keep their gain.

Validation: `slrr_host` Release; `vehicle_dynamics` 92/92 (the solver is
not touched); not checked in game.

Limitations: one gain for every car (a big race caliper keeps its margin
over a small one); the lock point is an estimate from the hardware
figures, not measured per car.

## Suspension wheel rates and travel (#512)

Request (Mark, with #510's notes): no suspension travel; no feeling of the
car leaning on its suspension; a big input and the rear lets go.

Cause: the host applied the stock springs' `setForce` and the dampers'
`setDamping` as wheel rates, and their lengths as the wheel's travel.
Measured on the four test cars (a temporary trace of the corner
configuration at the parked loads):

| Car | Body frequency F / R | Bump F / R | Droop F / R |
| --- | --- | --- | --- |
| Baiern DevilSport | 2.7 / 2.3 Hz | 44 / 34 mm | 38 / 49 mm |
| MC GT | 1.6 / 1.5 Hz | 63 / 82 mm | 86 / 99 mm |
| Prime DLH 500 | 2.0 / 2.0 Hz | 57 / 48 mm | 54 / 60 mm |
| Duhen Racing SunStrip 2.0 | 3.0 / 3.3 Hz | 24 / 25 mm | 39 / 38 mm |

Road cars run 1.2 to 1.8 Hz at the wheel with 70 to 100 mm of bump; the
stock rates read as the springs' own, before the installation lever.

Fix (OpenSLRR, `apply_wheel_rates`, after every `dynamics_wheels`):

- The wheel feels the spring's and the damper's rates times the motion
  ratio squared: the new `WheelRef.setMotionRatio(ratio)` (0.3 to 1.2), or
  for every stock spring 0.71 (ratio^2 0.5, a typical coil-over
  installation). The damping ratio falls by 1 / sqrt(2) with it (0.46 to
  0.33 on the DevilSport's front, 0.59 to 0.42 on the SunStrip's).
- The free length grows so the parked spring length (`park_chassis`'s,
  at the assembly's centre of mass; kept in `Record::rate_parked` and
  reused each tick) is the same: the ride height does not change.
- Without a scripted ratio a corner gets at least 65 mm of bump and 55 mm
  of droop travel from that parked length.

After it: DevilSport about 1.9 / 1.6 Hz, MC GT 1.15 / 1.05, Prime 1.4 /
1.4, SunStrip 2.1 / 2.3; DevilSport front 66 mm bump / 54 mm droop,
SunStrip front 64 / 56. With the springs halved the bars' share of the roll
stiffness grows; the front bars being the larger, the RWD cars understeer
more.

Validation:

- Compilation: `slrr_host` and `physics_lab` Release; `WheelRef` in
  `build/brake-compile-root`, copied to `patch/` and `build/needle-game`.
- `vehicle_dynamics` 92/92 (the solver is not touched).
- Tsukuba bench at 6 s: DevilSport 107.8 km/h, MC GT 87.1, Prime 106.2,
  SunStrip 109.7 (the same as with the stock rates within 0.5 km/h).
- Not checked in game: the feel (Mark).

Limitations: one installation ratio for every stock corner (real struts
are near 0.9-1, wishbones 0.6-0.7); the extra travel may let a tyre
touch its arch on some bodies; the anti-roll bars are unchanged.

## Stock differentials: open on the stock boxes (#513)

Request (Elias and Mark, after #506): the stock cars oversteer, while stock
road cars should understeer; the MC GT drives as if its differential were
fully locked, while it should be fully open: the stock values are wrong.

Cause: #506's table gave each stock box its assumed real counterpart's
unit, which put clutch packs on street boxes (MC GT 2-way 30 %, GTLE 40 %,
Baiern Tourist6 2-way 25 %, Emer StreetGT, the SuperDutys) and Torsens on
the Duhen D20CV and Shimutshibu fronts. A 2-way 30 % pack on the MC's V8
in first or second passes over a kilonewton-metre of difference between
the rear wheels, so it does act nearly locked. The legacy fallback was
stronger still (power locking twice the slider's value).

Fix (OpenSLRR, `stock_diff` in `part_runtime.cpp`):

- The stock boxes with a fixed lock rate (`diff_lock_min == diff_lock_max`,
  no tuning slider) have open axle differentials: Baiern Tourist and
  Tourist6, Emer StreetGT, Duhen D15V / D20CV / D22V, Einvagen 110 GT /
  GTK, Shimutshibu RC-T5600R1, MC GT and GTLE, the SuperDuty 500 and Extra
  750.
- The boxes whose slider moves have a 1.5-way clutch pack on their driven
  axle, power locking the slider's value and coast half of it: Baiern
  RaceMan6 (80 Nm preload), Emer GT2 (100), Einvagen PerPro GTA (front,
  30), Prime DLH (60), Faktun Tran6 (rear, 40).
- The AWD centre extensions keep a viscous centre (Duhen 30, Einvagen 25,
  Faktun 35, Shimutshibu 30 Nm s/rad); the rear they drive keeps the main
  box's unit.
- Any other box's `diff_lock`: a 1.5-way clutch pack, power the lock, coast
  half, preload 50 x lock Nm (it was 2 / 0.8 times the lock, 70 Nm).

Note: the "Duhen 2.0" of the test (Racing SunStrip 2.0 CDVC, `Duhen.rpk`
0x128) carries the D20CV box and its RWD extension: it is an AWD car with
35 / 65 % of the drive front / rear, not a front-wheel drive.

Validation: `slrr_host` Release; a temporary trace showed the four test
cars' boxes (DevilSport `Baiern_Devils_Tourist6`, MC GT `MC_GT`, Prime
`MC_Prime_SuperDuty`, SunStrip 2.0 `Duhen_D20CV` and its extension), now
open, open, the slider's pack (default 0.35) and open with a viscous
centre; `vehicle_dynamics` 92/92. Not checked in game.

Limitations: a stock road car that really had an LSD now has none; the
balance (understeer) also depends on the anti-roll bars and the tyres,
which this does not change.

## Suspension knocks at the end of its travel (#518)

Request (Mark, retesting #510-#513): the suspensions knock a bit too much.

Cause: since #512 the stock springs act at half their rate with at least
65 mm of bump, and no stock corner has a bump stop (#502: none without
`WheelRef.setBumpStop`), so a big compression ends on the rigid limit; the
dampers were halved with the springs, the damping ratio falling to about
0.22 on the MC GT.

Fix (OpenSLRR, `apply_wheel_rates`, stock corners only, without a scripted
motion ratio): the dampers keep 0.7 of their scripted rate (1.0 since #776)
(`kStockDamperShare`; the damping ratio is then about 0.84 of the
original's, the MC GT's front 0.26); a corner without a scripted stop gets
a progressive one over its last 25 mm of bump, 1.5 times the wheel rate as
it touches (#502's law: 3 times that fully squashed).

Validation: `slrr_host` Release; `vehicle_dynamics` 92/92 (the solver is
not touched; #502's bump stop tests cover the law). Not checked in game.

Limitations: one stop length and rate for every stock corner; the top-out
(full droop) keeps its existing rebound fade.

## Baiern GT III spins its wheels (#519)

Request (Mark, retesting #510-#513): the CoupeSport GT III, meant to be a
full-grip GT car, still spins its wheels too much.

Cause (a temporary trace on `Baiern.rpk:0xfd`): 1167 kg, 416 Nm, soft
racing tyres 255 / 295, the Baiern Devils RaceMan6 box (2.7 ... 1.0 x 2.73:
1st is 7.37 overall, good for 130 km/h) with its slider at its default and
minimum 0.10, so #513's pack locked 10 %. In 1st the 3.07 kNm at the wheels
(10.2 kN) passes what the rear tyres hold (about 2 x 3400 N x 1.45 x 1.05,
9.9 kN, with the load transfer); past the peak a tyre keeps 0.84 of it, so
the wheels ran away: on the Tsukuba bench 72 km/h at 7345 rpm in 1st (the
road's 4690), then a spin (13 km/h at 6 s).

Fix (OpenSLRR):

- `stock_diff`: the race boxes' (RaceMan6, Emer GT2) slider spans race
  locking, power 0.35 + 0.65 x slider and coast half of it
  (`StockAxleDiff::base`): the default 0.10 gives 41 / 21 %.
- Patched `Tyre`: the soft racing compound peaks at a slick's 1.65 (was
  1.45); street 1.10, sport 1.25 and drag radial 1.15 are unchanged.

Validation: `slrr_host` Release; `Tyre` in `build/brake-compile-root`,
copied to `patch/` and `build/needle-game`; Tsukuba bench GT III 22.4 /
48.9 / 75.0 / 100.5 / 118.6 / 134.3 km/h at 1 to 6 s (0-100 km/h in 4.0 s,
the engine about 9 % above the road in 1st, no spin); with the pack alone
it still spun. Not checked in game.

Limitations: the GT III's gearing (a very long 1st) and power-to-weight are
the stock data; every car on soft racing tyres gains the same grip.

## ABS on dry tarmac (#522)

Request (Elias): after #510, ABS on dry tarmac barely beats locked wheels.

Cause: from 100 km/h the test saloon stopped in 37.75 m with ABS and 38.45
m locked. The test tyre (205, 3500 N, 20 m/s) peaks at 16 % slip (3988 N)
and still made 3647 N locked, 0.91 of the peak: #510's slide share keeps
0.84 at an infinite slip, and a locked wheel is only some six times past
the peak. A real tyre locked on dry tarmac keeps about 0.75-0.85, as rubber
grips less the faster it slides; the best constant pressure without
locking (a scan of brake torques) did no better than the ABS, so the
modulator was not the limit.

Fix (OpenSLRR, `tire_forces`): both forces fall with the patch's sliding
speed (the slip speed and the lateral sliding speed combined), nothing up
to 2 m/s, then linearly to 12 % less at 22 m/s and beyond
(`kSlideSpeedLoss`). The curve then gives 3917 N at 20 % slip, 3568 N at 50
% and 3253 N locked (0.82 of the 3962 N peak). A drift at 20 deg and 80
km/h (8 m/s sideways) loses about 3 %; the pinned 5.7 deg sample (2 m/s)
does not change.

Validation: `vehicle_dynamics` 92/92: the ABS test now requires a 2 m gain
(37.89 m with ABS, 42.07 m locked: 10 % shorter); the sliction test allows
the full loss on its 116 m/s slide; the other printed figures move by less
than 3 %. `slrr_host` Release; Tsukuba bench (launch, no braking)
unchanged: CoupeSport 9.30 / 36.88 / 75.41 km/h, GT III 22.37 / 74.97 /
134.27 at 1 / 3 / 6 s. Not run: `physics_tick_rate`. Not checked in game.

Limitations: the loss does not depend on the compound, the temperature or
the surface; the ABS modulator is unchanged.

## Live axle lifts the body in a turn (#524)

Request (Mark, MC GT, perhaps not only that car; mostly felt on soft
suspensions): loaded sideways, the rear lifts; the car pitches but does
not roll.

Cause: `update_jacking` (#490) applied the roll centre's push per wheel, as
independent arms do: each tyre's cornering force along its line to the
roll centre, the outer wheel's larger force lifting the body more than the
inner one pulls it down (the jacking of a high roll centre). A live axle is
one beam located sideways by a near-level Panhard rod or links: its roll
centre moves load from the inner wheel to the outer one with the same
anti-roll moment but no net lift. The MC GT's rear (live axle, roll centre
0.36 m, half track 0.71 m, a temporary trace) got about 1.3 kN of lift at
1 g, some 3 cm on its #512 springs; every live-axle car did the same.

Fix (OpenSLRR, `update_jacking`): the per-wheel push and slope are kept;
on a live axle each wheel of the pair takes half the pair's push in
opposite directions on the pair's mean slope, so the anti-roll moment is
unchanged and the net lift zero. Independent corners keep their jacking.

Validation: `vehicle_dynamics` 93/93 with a new test: the test saloon in a
steady left turn at 16 m/s, 18 kN/m rear springs and a 0.36 m rear roll
centre: the rear rises 59.3 mm as independent arms, 3.0 mm as a live axle,
which rolls 3.05 deg. `slrr_host` Release; Tsukuba bench MC GT 87.13 km/h
at 6 s, unchanged. Not checked in game.

Limitations: the Panhard rod's own angle (a lift or pull as it tilts) is
not modelled.

## Race gearboxes and realistic shifting (#526)

Request (Elias, drivetrain stage part C): race gearboxes (straight cut,
sequential, ignition cut); no shift without the clutch; more realistic
shifts.

Before: every box cut the drive for 0.12 s on an upshift and 0.22 s on a
downshift and changed gear whatever the clutch did, even with the manual
clutch pedal. A press made during a shift was dropped. Only the automatic
box cut the throttle and matched the engine over a shift; a manual shift
with the auto clutch let the engine flare on the open throttle.

Change (OpenSLRR, `update_gear`, `step_drive`, `gearbox_shift_time`):
- `DriveInput::gearbox`: synchromesh, dog H or sequential, its shift times
  (0.12/0.22 s, 0.08/0.11 and 0.05/0.07 by default), ignition cut and
  auto-blip.
- Presses queue (up to 3, for 0.4 s), so two quick presses go down two
  gears.
- With the auto clutch, every shift is a robot's: the throttle is cut and
  the engine settles at the new gear's road speed in a third of the shift
  (at most 70 ms).
- With the clutch pedal: a synchro box shifts, and engages reverse, only
  with the pedal down (`clutch` < 0.5); otherwise it grinds
  (`shift_grinds`) and stays in gear. A dog or sequential box also changes
  between forward gears (or out to neutral) with the clutch closed once the
  throttle is below 0.2, or flat out on an upshift with an ignition cut,
  which cuts the spark for the shift (`ignition_cutting`). A press made
  under load waits for the lift. Engaging a gear from neutral or reverse
  still needs the clutch.
- A downshift is blipped by the auto clutch or a box with an auto-blip.
  Without it, the clutch yanks the engine up to the new gear's speed and
  drags the driven tyres.

Host (`configure_drive`, `stock_gearbox`, `update_engine_audio`):
- The box comes from the patched `DynoData` (`gearbox_type` and the rest)
  or from a table by transmission class:
  - the RaceMan6 is a straight-cut dog H box (its description names
    straight-cut gears);
  - the Emer GT2 is a sequential box with ignition cut and auto-blip;
  - the Faktun Group Tran6 is a rally sequential box with ignition cut;
  - every other box is a synchromesh box.
  These are typical choices, not game data.
- The `gearbox` chassis command overrides the box.
- The sounds are entries of the patch's `sound.rpk`. They sit under its
  "vehicles" folder (id 4), next to the stock engine sounds: `gear_whine_acc`
  0x2c, `gear_whine_dec` 0x2d, `gear_grind` 0x2e and `ignition_key` 0x2f
  (#504's key, until then a loose file).
  - `scripts/build_patch_rpks.py` appends them to the stock `sound.rpk`.
    The stock entries keep their ids, and the header's highest id becomes
    0x2f.
  - `sound_rpk_wav` reads their `sourcefile`. With the stock `sound.rpk`
    they are silent.
- A refused shift plays `gear_grind` (synthesised).
- Straight-cut gears play two loops supplied by Elias, both mono 16-bit
  48 kHz:
  - `gear_whine_acc` under power (2.18 s, a mesh tone near 1.3 kHz);
  - `gear_whine_dec` on the overrun (4.35 s).
  The throttle mixes them, and both are pitched on the input shaft's speed
  (1.0 at 4400 rpm).

Validation:
- `vehicle_dynamics`: 99/99, with six new tests:
  - synchro: closed clutch, the box stays in 2nd with 1 grind; pedal down,
    it shifts to 3rd;
  - dog box: flat out it stays in 2nd, then reaches 3rd on the lift with no
    grind; a press held past 0.4 s is dropped; engaging from neutral
    grinds;
  - flat shift: the sequential box with ignition cut reaches 3rd with about
    51 ms of cut, then accelerates at 2.4 m/s^2;
  - clutchless downshift from 3rd to 2nd at 60 km/h: peak rear slip 0.302
    without a blip, 0.004 with the auto-blip;
  - robot shift at 6500 rpm: the rpm peaks at 5311 and ends 4612 (3rd's
    road speed 4489);
  - 6 s flat out from 30 km/h: synchro 103.8 km/h, sequential 105.2 km/h.
- Build: `slrr_host` Release.
- Tsukuba bench at 6 s:
  - GT III (now dog H): 135.5 km/h, was 134.3; 0-100 km/h still 4.0 s;
  - CoupeSport (synchro): 75.2 km/h, was 75.3.
- Not checked in game.

Focer WRC rally box (Elias: a real rally box for the Focer WRC, with a
backfire on the ignition cut):
- The WRC shared the road Focers' RC-T5600R1 (RC 200 and RC 300; the
  block's WRC branch only changed the end ratio to 2.955).
- It now gets a new part, `Shimutshibu_RC_S6R_transmission`, entry 0x149
  of the patch's `parts/engines/Einvagen_Duhen_Ishima_Focer.rpk`
  (`scripts/build_patch_rpks.py`). It is a Transmission (parts.rpk 0x23b)
  on the RC-T5600R1's CFG, mesh and slots.
  - The box: sequential, 40 ms up and 60 ms down, with ignition cut,
    auto-blip and straight-cut gears, set through `DynoData` in its
    `fillDynoData`, as a mod would.
  - Ratios 2.92 / 2.13 / 1.72 / 1.41 / 1.19 / 1.03 with a 4.06 final: 78 km/h
    at the 7500 rpm limit in 1st, 223 km/h in 6th (the old box: 327 km/h).
  - Differentials (`WheelRef.setDifferential`): front 1.5-way plate LSD
    (50 Nm, 0.35/0.15), rear plate LSD (80 Nm, 0.5/0.3), and a centre that
    locks under power (80 Nm, 0.45/0.2) for an active centre. The split
    is 45 % front.
- The patched `Shimutshibu_RC_B94S200_block` (WRC branch) and
  `kit_Focer_WRC_engine` install it. Their stock sources compile
  byte-identical to the installed classes, apart from the header bytes 9-11.
  A WRC already bought keeps its RC-T5600R1.
- With an ignition cut the auto clutch also shifts flat
  (`begin_shift`); only the pedal driver who presses the clutch shifts
  without the cut. Each cut counts in `ignition_cuts`, and the host plays
  one of three backfires (sound.rpk 0x30-0x32), at full volume and full
  gain to 15 m (the engine's: 6 m). They come from the same pack as the
  whine, made mono and compressed (x3 into a tanh limiter, about +7 dB
  RMS) after Elias found them too quiet.
- The Options ENGINE volume (`Sound.setVolume` channel 2) was stored by
  the native but applied to nothing. It now goes to
  `host_sfx_set_engine_volume`, and `update_engine_audio` scales every
  engine sound by it: the engine and exhaust loops, the starter, the
  nitrous trigger, the whine, the grind, the backfires, and the traffic
  engine loops.
- Pause (Elias: the whine looped in the pause menu): the whine loops were
  stopped on pause like the one-shots, and `update_engine_audio`, which
  keeps running while paused, started them again. They are now paused
  like the engine loops (`part_pause_engine_audio`).
- Validation: `vehicle_dynamics` 99/99 (the flat-shift test also checks
  the auto clutch with and without the cut). Tsukuba bench, Focer WRC:
  the car spawns with the RC-S6R; 0-100 km/h in about 5.5 s; 131 km/h at
  8 s in 4th.

Limitations:
- The keys are sequential up/down, so an H box cannot skip gears in one
  move; it can be pressed twice.
- No backfire flames yet (their own issue: new exhaust flags, a particle
  flame that lights its surroundings); no overrun backfires.
- The synchro's time does not grow with the speed difference.
- No dog or synchro wear, missed shifts or false neutrals.
- The grind is a synthesised placeholder.
- The automatic box keeps its shift points.

## Exhaust backfires and flames (#528)

Request (Elias, after #526): engine backfires, a flame on the ignition cut,
a real irregular particle flame that casts light (not the NOS texture),
emitted at the NOS exhaust outlets. Two new flags mark emitters. Every car
can backfire, and tuned cars (turbo and the like) more often.

Change (OpenSLRR, `update_backfires`, `backfire_pop`, `flame_emitters`):
- Events, per committed frame for released scripted cars:
  - Every ignition-cut shift (`ignition_cuts`, #526) bangs at strength 1.25.
  - Lift-off: the throttle shut (below 0.12) within 0.25 s of being past
    0.5, above 55 % of the limiter. A pop has a 0.07 x tune chance (at most
    0.65), and a 0.1 x tune chance of one or two more within 0.26 s.
  - Overrun crackle: throttle below 0.05, above 45 % of the limiter, with
    the exhaust hot. Pops come at 0.15 x tune x heat per second. The heat
    follows throttle x rpm/limit, rising in 0.8 s and falling in 2.5 s;
    below 0.25 there are no pops.
  - Limiter: throttle past 0.5 while the limiter cuts: 0.4 x tune per
    second.
- Proneness (`backfire_tune`, `configure_drive`):
  - 1 for a stock engine;
  - +2 for a turbo (`P_turbo_max` > 0, `charger_type` 0), +0.7 for a
    supercharger;
  - up to +2 for the specific output past 55 kW/l (+2 at 125, from the
    torque curve and `DynoData.Displacement`);
  - +0.5 for a nitrous kit;
  - at most 5. The Focer WRC (turbo, 380 hp from 2.0 l) is at 5.
- A pop:
  - plays one of sound.rpk's seven backfires (0x30-0x36): volume
    0.35 + 0.55 x strength, pitch lower for a big one. 4-7 come from Elias's
    EngineSounds `Fx` folder: trimmed of their trailing silence, made mono and
    levelled to the RMS of the first three (5 is a volley of pops). #532
    removed 5-7 and fixed the ignition cut's sound to backfire_4;
  - throws one jet of fire per outlet, and half the time a second, shorter
    one 30-80 ms later. A jet is 0.25-0.9 m x strength long and 0.1-0.2 m
    in half-width (a quarter of them are short round puffs of 0.16-0.3 m and
    0.16-0.23 m in half-width), lives 0.07-0.16 s and stays anchored to the outlet. It also throws 2 + 6 x strength embers at 6-16 m/s
    plus the car's velocity;
  - flashes the outlets' light for 0.05 + 0.07 x strength s
    ([rendering](../rendering/lighting.md#exhaust-backfire-flames-and-their-light-528)).
- Outlets (`flame_emitters`), taken from the cfg `render` children of the
  car's installed parts:
  - render flag 512 marks engine-backfire emitters and 1024 ignition-cut
    emitters; no stock cfg uses either;
  - without them, the NOS flame children (flag 256: the 21 stock mufflers
    and 15 racer exhausts) are used;
  - position and direction come from the part's drawn matrix and the
    child's pose. The flame leaves along the child's z axis, pointing away
    from the car, and never above 0.05 upward (the stock children are
    tilted about 15 deg);
  - flag 512/1024 children create no mesh: they are markers only.
- The ignition-cut sound moved from `update_engine_audio` to
  `update_backfires`.

Validation:
- Build: `slrr_host` Release.
- Focer WRC on Tsukuba at 22:00, with a temporary loop of pops (removed):
  - two outlets found 2.1 m behind the body, pointing back;
  - the flame is an irregular tongue of fire, and the rear bumper takes its
    orange light. The low outlets sit under the HUD in the chase view.
- Not checked in game by Elias yet.

Limitations:
- The odds and rates are typical guesses, to tune in game.
- One light per car (the mean of its outlets), unshadowed.
- Flames do not heat or light the smoke; no anti-lag.
- Native traffic cars do not backfire.

## Engine sounds from the EngineSounds samples (#532)

Request (Elias): give the I4 engines better sounds, with turbo whistles and
blow-offs, and enrich SfxTable (reverb, echo). The ignition cut's backfire
must be one fixed sound, the other backfires random. Java must be able to
override these sounds.

What was tried, then dropped:
- Elias's EngineSounds samples (Idle, RevUp, RevDown, Exhaust per brand),
  driven by a generated helper. Elias found them muffled, then preferred his
  old install's sounds.
- An upsampling and exciter pass on them; Elias preferred the plain samples.
- A host turbo model (a spool proxy, a generic whine and three random
  blow-offs). A random blow-off is not a game feature; each turbo must have
  its own, as the modders did.

What stays: Mark's tables. Elias's old install (Street Legal Racing Reborn)
has the seven stock I4 blocks with SfxTables Mark made with FMOD at the time.
- Each block computes a `stage` from the turbo on its exhaust header's slot
  53 (`getStage`, `instanceof`). Per stage it fills table 0 with the "on"
  loops (onverylow, onlow, onmid, plus the turbo's whistle when
  `P_turbo_waste` > 0), table 1 with the idle, the high deceleration loop and
  the turbo's blow-off (from 4000 rpm), and table 2 with nothing but the
  exhaust's minimum volume.
- A blow-off file is about 1 s of blow-off followed by about 12 s of
  silence. As a loop in the off-load table, it plays once per lift.

Change:
- `scripts/port_old_engine_sounds.py`:
  - copies the 31 sounds the old blocks name for the engines (old ids
    0x1000-0x1019: the duhen, Einvagen, Ishima and Focer folders) and for the
    game's six stock chargers (0x1506-0x1516: BoostMaster, GTK 9psi,
    SuperTurizmo, Ishima WRZ, M3FCR15W7, MWFCR22W12);
  - makes them mono (the engine voices are placed in 3D) at their own rate
    and length, at their old paths under
    `patch/parts/engines/Einvagen_Duhen_Ishima_Focer/sounds/`;
  - lists them in `scripts/old_engine_sounds.txt`. `build_patch_rpks.py`
    declares them as entries 0x14A-0x168 of the patched engines RPK, under
    its sound folder 0x5;
  - ports each block: its stock source (the B94S200's #526 patch) gains the
    old `stage` field, `getStage` and the body of `if (the_car)` in
    `updatevariables` (the tables per stage), with the ids renumbered.
  - The mod turbos the old blocks also name (diesel WRA/WRB/WRZ,
    turbocharger_1-6, twin) are not in the game. Their branches, sounds and
    the `if` that guarded each sound are left out.
- Host (`update_engine_audio`), as the original game plays them:
  - with table 1 filled, table 0 fades in with the throttle (0.05 to 0.25,
    smoothed over 0.1 s) and table 1 out;
  - the stock blocks leave table 1 empty, and their table 0 plays at any
    load;
  - neighbouring items cross-fade only within their layer (load window and
    variant).
- SfxTable (patched class): `addItemLoad` (a throttle window and a stock or
  prepped variant), `setReverb` and `setEcho`, tables 0-4
  ([natives](../scripting/natives.md#sfxtable-effects-load-windows-and-backfire-tables-532)).
  The effects run per voice in `host_sfx` (a delay line, and a small
  Schroeder reverb with Freeverb tunings) on the mixer thread, in the track's
  cooked callback; the voice destroys its track before its effects.
- Backfires (`backfire_sound`):
  - the ignition cut always plays backfire_4 (sound.rpk 0x33) or SfxTable
    4's first sound, at one pitch;
  - the other pops pick at random among SfxTable 3's sounds, else among
    backfire_1-3;
  - the three backfires #528 added last (5-7) are removed.
- Lift detection (lift-off backfire): the throttle below 0.15 within 1.5 s
  of being past half. The controls smooth a released key over a second or
  more (Elias's trace: 0.63, 0.36, 0.21, 0.12 at 0.33 s steps); a 0.25 s
  window missed every lift.

Validation:
- Build: `slrr_host` Release. The seven blocks compile; the six
  stock-sourced ones were checked byte-identical before the port, apart from
  the header bytes 9-11.
- Focer WRC bench: no missing sound.
- Not heard in game yet with Mark's tables.

Limitations:
- Mark's volumes run 1 to 9 (FMOD); the host clamps an item's gain to 1, so
  they mostly play at full volume.
- Only the I4 blocks. The I6 and V8 blocks keep the stock tables, and only
  the stock chargers have their own whistle and blow-off.
- The effects are the same for every voice of a table.

## Realistic I4 sound tables (#538)

Request (Elias): keep Mark's samples, but make the tables realistic, a
sound that fits each engine.

Cause:
- Mark's tables (#532) gave each loop a wide rpm range and volumes of 1 to
  9 on FMOD's scale. The host clamps a gain to 1, so everything played at
  full volume with no dynamics, and the loops were pitched far from their
  recording.
- The off-load table held only the idle and the high loop, so lifting off
  changed the engine's sound rather than softening it.
- The host cross-faded each item with its table neighbours, so the turbo
  whistle listed after the loops faded the last loop out under it.

Change:
- `scripts/gen_i4_sound_tables.py` rewrites the seven blocks' tables after
  the port, keeping Mark's `getStage`.
  - Pitch reference: each sample's firing frequency x 30, from its
    spectrum's harmonic comb, at the octave nearest Mark's own reference.
    Results, idle then onverylow, onlow, onmid, onhigh:
    - Duhen: 1118, 2782, 4665, 6045, 7425 rpm;
    - Einvagen: 952, 3578, 4148, 6525, 7710;
    - Ishima: 810, 2055, 3570, 4920, 7185;
    - Focer (B94S200): 758, 3000, 3998, 5512, 7005.
  - Table 0 (on load): the idle up to 1.8x its reference, then the four
    loops, each from 0.95x the previous reference to 1.3x its own (the last
    to the limiter). The volume rises with the rpm, and each sample's level
    is evened out to an RMS of 0.45.
  - Table 1 (off load): the idle, then the same loops at 0.45 of their
    on-load volume, and the turbo's blow-off from 3500 rpm (0.8-0.9).
  - Turbo stages: the whistle in table 0 (0.05 to 0.35 with the rpm); the
    GTK supercharger's whine in both tables (0.15-0.4 on load, 0.05-0.12
    off). As Mark did, a turbo's sounds need `dynodata.P_turbo_waste` > 0.
- Host: neighbouring items cross-fade only when their pitch references rise
  in the table's order, so a whistle or blow-off is a layer of its own.

Validation:
- Build: `slrr_host` Release; the seven blocks compile.
- Not heard in game yet.

I6 and V8 (Elias: "on attaque les I6 et V8"; his choice: the EngineSounds
samples). Mark made no sounds for them; his tables there only raised the
stock volumes past 1 and swapped an exhaust loop.
- `scripts/gen_i6_v8_sound_tables.py convert` takes the EngineSounds loops of
  each brand: Baiern and Emer (I6); MC, Prime and Superduty (V8). Each brand
  has Idle, RevUp, RevDown and Exhaust; Prime adds RevDownLow; Baiern, MC and
  Superduty add `_Tuned` loops.
  - The loops are made mono, at their own rate, levelled to an RMS of 0.25,
    with no other processing.
  - They go into `patch/parts/engines/<pack>/sounds/es/<brand>/`, listed in
    `scripts/es_engine_sounds.txt`.
  - `build_patch_rpks.py` declares them under each pack's sound folder: the
    patched `Baiern_Emer.rpk` takes 0xE3 on, `MC_Prime_SuperDuty.rpk` 0x10A
    to 0x11E.
- `... tables` writes the seven blocks' tables, reading the ids by alias:
  - which blocks: Baiern Devils 6SFi 3.6 and KraftWerk 2.5, Emer MotorSport
    GT2 and StreetGT, MC GT, Prime DLH (104er), SuperDuty 5.4;
  - the five not yet patched compile byte-identical from `sources/`.
  - Pitch reference: the firing frequency x 20 (I6) or x 15 (V8), at the
    octave nearest a typical value (idle 850, rev loops 4000 on an I6 and
    3500 on a V8, exhaust 3000).
  - Table 0: the idle up to 1.8x its reference, fading out, and RevUp from
    1.2x the idle reference to the limiter (0.25 to 0.95).
  - Table 1: the idle, and RevDown (0.2 to 0.6); Prime plays RevDownLow below
    the middle of the range.
  - Table 2: the exhaust (0.35 to 0.8), louder with the throttle; the
    exhaust minimum volume is 0.5.
  - `_Tuned` loops are variant 2 (prepped engine), the stock ones variant 1.
- The generator keeps the body's `the_car.x = ...` settings: the four I6
  blocks set `starter_torque` there (30 for KraftWerk and StreetGT, 40 for
  Devils and GT2), and the first build dropped it, so their cars reported
  "problem with the starter" (Elias). The V8 blocks set nothing there;
  their transmissions set the starter torque.
- Ignition cut sound (Elias): `sound/wav/engine/backfire_4.wav` is now his
  `f2_doohanMonza_int_upshift2.wav`, made mono at its 48 kHz rate.
- Checked: CoupeSport (Baiern I6) and MC GT (V8) benches run with no
  missing sound.

Limitations:
- The references come from a spectral measure and may be an octave off
  where the comb is ambiguous; Mark's values, or a typical value for the
  I6/V8, decide the octave.
- No dedicated overrun samples for the I4s: their off-load loops are the
  on-load ones, quieter. The I6/V8 have one rev loop each way, pitched over
  the whole range.

## Turbos and intercoolers for the stock I4 and I6 (#540)

Request (Elias): the stock I4 and I6 engines have no turbo or no
intercooler; mods add them but must be picked and merged by hand. Add the
missing parts, rework the turbos and add the intercooler logic. The V8s keep
their old-style superchargers with no intercooler; their driver pulley was
missing from the catalog.

Cause:
- DynoData had no intercooler: `prepare()` heated a turbo's charge by
  T × sqrt(PR), about a 0.6-efficient compressor with no cooling, and the
  knock state used the intake temperature so stock turbos would not knock.
  `AirCooler` parts (the Enula WRZ intercooler) did nothing.
- The turbo law was a tent peaking at the middle of the working band, so the
  wastegate held only a few hundred rpm (the WRZ reached 1.0 bar only around
  5,200 rpm). #411 raised stock wastegates to make up for both.
- The catalog's belts page asked for `parts:0x00BE` only; the pulleys'
  category (`parts:0x023D`) was never listed.

Change:
- Host (`src/physics/dyno_model.cpp`):
  - `turbo_pressure()`: the working band is a compressor map: boost builds
    from `from`, full a quarter of the band later, falls to half at `to`
    (compressor choke), then to a fifth; the wastegate caps it.
  - `charge_temperature()`: adiabatic compressor heating with
    `charger_efficiency` (0.7 when a turbo gives none), less
    `charger_intercooled` × that heat (0 without an intercooler, the host's
    default for a missing field too). Density follows PR × T_in / T_charge,
    for turbos and superchargers.
  - Knock uses the charge temperature.
  - `SLRR_DYNO_LOG=1` prints each dyno run (`src/resources/part_runtime.cpp`).
- Java (`patch/parts/scripts`):
  - `DynoData.charger_intercooled` (reset, cloned; the better bank wins).
  - `AirCooler.efficiency` (0.7 by default) sets it from `fillDynoData`.
  - `TurboCharger.compressor_efficiency` (0.7) sets `charger_efficiency`.
  - `SuperCharger.built_in_intercooler` (0): the GTK's scroll blower sets
    0.7 (the G60's side-mount cooler) and now gives 1.0 bar (0.8 before) to
    keep its power. The V8 Roots blowers keep none.
  - `AirCooler`, `TurboCharger` and the two stock turbo sources patched here
    rebuild their stock classes byte for byte before the edit.
- Parts, `scripts/merge_turbo_parts.py` (assets → build_patch_rpks → parts):
  - Meshes and textures copied into `parts/engines/<pack>/meshes/t540` and
    `textures/t540`, declared in the patched pack RPKs (meshes 0x1,
    textures 0x2, renders 0x3, click shapes 0x4; parts under the
    turbochargers, headers, intake and manifold categories). The modded
    Focer pack reuses some ids across types; resources are looked up by id
    and type.
  - I4 (Einvagen_Duhen_Ishima_Focer.rpk, 0x1A6-0x1BC), renamed to fictional
    brands: six single turbos (SL Tuners T22 and F2, Ishima WR RH5,
    Einvagen PerPro K39 and K43, Duhen Racing TD4), the SL Tuners twin-turbo
    set and header, a turbo intake manifold, six intercoolers (factory
    top-mount 0.65 and hidden 0.60, SL Tuners front-mount FWD/RWD 0.80,
    twin-turbo FWD/RWD 0.85) and eight air filters for the turbo's inlet
    (slot 59, which the stock turbos leave open; free flowing like the stock
    filters).
  - Sources: the modded Focer pack from Elias's SLRR Reborn install; MP_i6
    from his SLRR Light Edition (the Reborn copy has every slot at the
    origin and heavier header, turbo and downpipe meshes).
  - I6 (Baiern_Emer.rpk, 0x10E-0x117): the SL Tuners inline-6 twin-turbo
    kit (header on the four I6 heads, turbos, downpipe, intake pipe, filter,
    charge pipe) and four intercoolers (0.62 to 0.86).
  - The stock turbo pipes accept the new turbos; the Duhen SolarWind turbo
    header fits the Einvagen heads (their own headers have no turbo slot).
  - Turbo data reworked from the mods' (the MP kit's 40-bar compressor and
    copies of one curve): each turbo has its own band, compressor
    efficiency (0.70 to 0.76) and adjustable wastegate.
- Stock turbo cars whose real model has an intercooler get one when built
  (the turbo's `addStockParts` fits it instead of the charge pipe): Enula
  WRZ and SuperTurizmo (factory top-mount), Focer RC 300 (hidden), Focer
  WRC and Duhen Racing SunStrip CDVC (front-mount). With the intercooler
  their wastegates go back down (#411 had raised them): WRZ 0.8 bar, RC
  M3FCR15W7 0.65, RC MWFCR22W12 0.8, BoostMaster 0.3.
- Catalog: the belts page is "BELTS & PULLEYS" and lists `parts:0x023D`.

Validation:
Measured with `SLRR_DYNO_LOG=1` on spawned stock cars (`--spawn-car`), on
the #411 targets:

| Car | Before (#411/#415/#417) | After | Target |
| --- | --- | --- | --- |
| Ishima Enula WRZ | 195 PS / 265 Nm | 217 / 319 | 218 / 290 |
| Ishima Enula WR SuperTurizmo | 230 / 292 | 279 / 420 | 280 / 363 |
| Shimutshibu Focer RC 300 | 283 / 327 | 283 / 353 | 280 / 373 |
| Shimutshibu Focer WRC | 298 / 420 | 306 / 453 | ~300 / 500 |
| Duhen Racing SunStrip 2.0 CDVC | 260 / 241 | 260 / 246 | ~260 / 260 |
| Einvagen 110 GTK | 154 / 248 | 151 / 246 | 160 / 225 |
| Hauler's SuperDuty 500 (no charger) | 479 / 645 | 477 / 645 | ~500 |
| Hauler's SuperDuty Extra 750 | 593 / 830 | 528 / 680 | ~650 |

- Build: `slrr_host` Release; both packs' scripts, `parts/scripts` and
  `Catalog` compile. A standalone build of `dyno_model.cpp` checked the
  synthetic cases (an intercooler adds torque and lowers knock; the WRZ
  turbo holds 1.0 bar from 4,000 to 6,500 rpm).
- Not checked in game: the new parts' looks, fitting and catalog pages.

Limitations:
- The mod meshes keep their authors' positions; the I6 header was made for
  the Devils and GT2 heads and is also allowed on the KraftWerk and StreetGT
  heads without a visual check.
- Owned cars keep their charge pipe and their saved wastegate setting.
- The compressor map is the same shape for every turbo; there is no spool
  lag beyond what the dyno curve gives.
- The Extra 750 loses 11% (528 PS): its Roots blower's heat now reaches the
  charge, with no intercooler as asked. Its boost was not raised.
- The `port_flow` suite's new intercooler test was not run (it needs a stock
  `data/game`); a standalone build of `dyno_model.cpp` checked the same cases.

## Engine kits for the stock engines (#542)

Request (Elias): engine kits for about every engine. The catalog's ENGINE
KITS page held only the Focer WRC kit and two Ishima head/intake kits.

Change:
- `scripts/gen_engine_kits.py` reads one spawn log per stock car
  (`SLRR_DYNO_LOG=1 slrr_host --spawn-car ...`): after the spawned car's
  chassis (the one whose next part is an engine part; the dealer creates
  every chassis first), the engine-pack parts the host created, mapped to
  their pack by the `[rpk] openLib` indexes, and the dyno run logged nearest
  that chassis for the power.
- One `Set` per stock car model, `kit_<car>_engine` in its block's pack,
  named "<power> HP <car> engine kit"; `build()` inserts every part as the
  factory fits it (block to transmission, charger, intercooler and pulleys
  included). 23 kits: every stock racer and the two Haulers; the Focer WRC
  keeps its stock kit.
- RPK: `build_patch_rpks.py` appends them after the #540 parts (their ids
  stay) under the "Engine" kit category (parts.rpk 0xF23C): Focer pack
  0x1BD-0x1C8, Baiern_Emer 0x118-0x11C, MC_Prime_SuperDuty 0x11F-0x124.

Validation:
- Build: the three engine packs compile (60, 22, 29 classes).
- Not checked in game: buying a kit and assembling the engine.

Limitations:
- The kits copy what a new stock car gets, with #540's factory intercoolers;
  their power is the stock car's dyno, not a value of the kit.
- The spawn logs are not in the repository; regenerating needs them again.

## Turbo lag (#547)

Request (Elias): the boost followed the static dyno curve, so a turbo made
its full boosted torque the instant the throttle opened, with no lag.

Change:
- `src/physics/dyno_model.cpp`: for a turbo (not a positive-displacement
  blower), the session keeps the naturally aspirated table (the same bank
  with the turbo off), the static boost at each row and the rpm the working
  band starts at; `dyno_turbo()` hands them out as immutable copies.
- `VehicleDynamics` (`src/physics/vehicle_dynamics.cpp`): a live boost
  moves toward static boost × throttle. Spool time constant 0.3 s ×
  (band start / 2,500) × (3,500 / rpm), 0.08 to 2.5 s; a closed throttle
  dumps it in 0.1 s (blow-off), a partly closed one in 0.25 s. Torque =
  naturally aspirated + (boosted - naturally aspirated) × the share of the
  static boost held.
- `src/resources/part_runtime.cpp`: the drive gets the curves; the HUD
  boost gauge reads the live boost; a turbo's whistle (table 0 layer)
  follows its share of the peak boost and its blow-off (table 1 layer)
  sounds after a lift at the share dumped, fading in 0.5 s.
- `SLRR_BOOST_LOG=1` traces rpm, throttle and boost.

Validation:
- Build: `slrr_host` Release.
- Bench, Enula WRZ (`--bench-drive 40`): at full throttle in first, 0.02 to
  0.25 bar (its static boost there) in about 1.25 s at 3,000 rpm; 0.37 bar of
  0.78 at 3,500 rpm, 0.73 of 0.80 at 4,700, then the wastegate's 0.8 bar.
- Not felt in game yet.

Limitations:
- One spool law for every turbo, scaled by its band; no turbine inertia or
  exhaust energy model, no anti-lag.
- Part throttle: the boosted share of torque goes with throttle squared
  (the boost follows the throttle, and the torque is then scaled by it).
- Superchargers have no lag (belt driven), as before.

## Body panel aerodynamics, ground effect and slipstream (#549)

Request (Elias): ride-height and pitch sensitive downforce and drag, and a
slipstream. SLRR's aero works from the body mesh (the Invictus Aero 3ds Max
calculator writes each body part's faces as CFG `wing` lines); modders had
to make very aggressive meshes to feel it, because the original panel law
is weak (suction 0.25, speed^0.666). His choice: realistic panels from the
mesh.

Cause: OpenSLRR read only the wing (airfoil) lines; the body was a box
(Cd 0.32, CL 0.25 on the frontal area), so its shape, a kit, the ride
height and the pitch changed nothing.

Change:
- `rebuild_aerodynamics` collects the installed body parts' surface lines
  (type 4, exponent 0.666) as `AeroPanel`s (25-50 per stock car: doors,
  bumpers, hood, roof, windows, the chassis' underbody).
- `each_aero_force`: each panel pushes along its normal with ½ρAv² Cp, Cp
  from the flow's incidence (stagnation 1.0 c², suction 0.2 along it, base
  0.2 behind); an underbody panel has suction 0.15 at 0.30 m over the
  ground, inversely with its height (0.3 to 3 times). Fitted on five stock
  cars' panels; the bounds' drag and lift remain only for a body without
  panels; the slender-body side force stays.
- `VehicleDynamics::apply_aero` sets the ground under the car from the
  wheels' contact patches.
- Slipstream: `prepare_batch` snapshots the cars moving faster than 5 m/s;
  `slipstream_air` adds to a car's air the strongest wake ahead of it (35 %
  of the leader's velocity close behind, fading over 15 m, as wide as the
  car and spreading 5 cm per metre, up to 40 m).
- `SLRR_AERO_LOG=1` traces speed, drag, lift, pitch moment, panel count and
  underbody height.

Validation:
- Build: `slrr_host` Release.
- Bench, Baiern CoupeSport at 58 km/h: drag 103 N, lift 78 N (Cd A 0.65,
  CL A 0.49 m², about Cd 0.33 and CL 0.26); underbody panel 0.31 m at rest.
- Not felt in game yet; the slipstream was not measured.

Limitations:
- One pressure law for every panel; no flow separation, diffuser or splitter
  model beyond the panels' angles; the side force is still the slender-body
  term.
- Ground effect uses the panel's centroid height and the wheels' mean contact
  plane, not the ground right under each panel.
- The slipstream snapshot is taken once per physics batch.
- The `vehicle_dynamics` suite's aero cases were not run here.

## Fully adjustable suspension on the race versions (#551)

Request (Elias): the race versions get fully adjustable suspension: camber,
caster and toe, slow and fast rebound, damping, ride height, and adjustable
anti-roll bars.

Change (`scripts/gen_race_suspension.py`):
- For the Baiern CoupeSport GT III, Duhen Racing SunStrip 2.0 CDVC, Shimutshibu
  Focer WRC and Emer MotorSport Nonus GT II, each running gear part gets an
  adjustable subclass `<class>_adj` (same CFG and catalog category, in the
  patched parts.rpk 0x379 on): 40 parts, each with its own tuning menu.
  - Struts and trailing arms: camber (-5 to +1 deg) and toe (-0.5 to +0.5
    deg); the front struts also caster (-2 to +3 deg on the factory value).
    The trailing arms take camber and toe through the stock `Suspension`
    fields (`setYpr`). A strut's hub is fitted along the strut, which
    overrides `setYpr`'s camber (Elias saw no change in the garage), so its
    camber and caster move the top mount alone as camber plates do, inboard
    and rearward (the strut's `setHub` again with its top point shifted by
    `Math.tan` of the offsets, 0.84 of the strut height for camber); its
    `setYpr` keeps the factory camber. Moving the strut's direction in the
    hub frame too had cancelled most of it (1.3 deg for 4 asked).
  - Shock absorbers: bound damping (0.5 to 2 times factory), slow rebound
    (the stock rebound factor, ±60 %) and fast rebound (30 to 100 % of the
    slow slope past the valve's knee, `WheelRef.setDampingCurve`).
  - Springs: ride height, -60 to +30 mm, the spring perch of a coilover:
    the rest, shortest and longest lengths move together (bounded by the
    spring's own travel, the GT III's could drop only 25 mm).
  - Anti-roll bars: stiffness from 0 (disconnected) to twice the factory bar
    (the host reads `force` on every batch).
- Garage (Elias: no change shown, even for the springs): a parked car's
  physics does not step, so its wheels kept the pose of its last parking.
  `Chassis.forceUpdate` (which `endTuningSession` calls) now parks a parked
  car again where it is (`park_chassis`, no shift): the tuned geometry and
  spring length show at once.
- Reset to factory defaults: the menu's Reset item is a button, and the OSD
  calls its handler's `osdCommand(0)`, not `handleMessage`, so the reset never
  ran (the stock shocks' handleMessage reset has the same gap). Each part's
  `resetDefaults()` runs from both and sets the sliders (knob and value
  label) through the menu's Osd.
- Saving: only the new subclasses write their settings, in a versioned block
  after their parent's, so cars saved with the stock parts load as before.
- The four cars' factory parts lists and their running gear kits (#545)
  name the adjustable parts; an owned race car keeps its stock parts.

Validation:
- Build: the 40 parts, the four cars and the kits compile.
- Bench: a spawned GT III builds with its ten adjustable parts, no error.
- `SLRR_WHEEL_LOG=1` (each corner's static camber and toe from the fit): a
  Focer WRC whose front left strut asks 4 deg more negative camber gets
  4.0 deg (the right side unchanged), and its rear left arm 4 deg.
- Not tuned in game yet.

Limitations:
- Camber and toe are static offsets on the factory geometry; the camber
  gain and bump steer curves stay the factory ones.
- Caster only on the front struts; the rear trailing arms have none.
- Moving a strut's top mount adds about 0.07 deg of toe per degree of
  camber (the fit's shortest rotation); the toe setting compensates.


## Radiators and coolant temperature (#553)

Request (Elias): radiators modelled in 3D, a radiator class, the water
temperature on the HUD, the starter and backfires depending on it;
performance radiators too. Without a radiator the engine overheats.

Change:
- Parts (`scripts/gen_radiators.py`): every car pack gets a stock and a
  performance radiator, a mesh generated by the script (a finned core, two
  end tanks and two hoses; the performance core twice as thick) in centimetres like every car mesh, with a generated texture
  atlas (fins; black plastic or aluminium tanks; rubber or blue silicone
  hoses), in the chassis' radiator slot
  (Baiern 32, Duhen 31, Einvagen 32, Enula 30, MC 40, Nonus 30, Prime 30,
  SuperDuty 24; the Focer had none: slot 32 added in front of the engine,
  before the bumper's slot line so the bumper keeps its `compatible` line).
  Each pack's radiator is sized and placed from its front bay, measured over
  every model and every hood, bumper and headlight variant: its top 3 cm
  under the hood's underside, its bottom at the bumper's lower edge but at
  most 10 cm under the body shell's front floor, its face 1 cm behind the
  bumper, up to the pack's core size (Baiern 0.60 x 0.19 m, Nonus 0.62 x
  0.28, MC 0.70 x 0.40, SuperDuty 0.75 x 0.55).
  Each part's Java class extends `Radiator`, which now has `cooling` (kW/K at
  100 km/h); the stock one is sized from the pack's most powerful engine
  (PS × 0.7355 / (1.6 × 72)), the performance one 1.7 times that. New cars
  carry the stock radiator, the four race versions the performance one.
- Catalog (Elias: no radiator in the catalog): the parts are filed in a new
  parts.rpk folder 0xF300 "Radiators" (`build_patch_rpks.py`), which the
  catalog's ENGINE > RADIATORS page (`Catalog.java`, command 950, past every
  command range) lists. They had been in parts.rpk 0x8, which no page reads.
- Physics (`VehicleDynamics`): the coolant model of
  [driving-model](driving-model.md); the drive's `cooling_model`,
  `radiator_cooling` and `heat_capacity` come from `configure_drive`.
- Cold start (`part_runtime.cpp`): idle +250 rpm, crank time 1 to 2.5 s and
  backfire tune ×1 to ×2.5 from 70 C down to 20 C.
- HUD (`bgfx_osd.cpp`): a thermometer mark, a bar from 40 to 130 C and the
  reading in the LCD font, above the brake and tyre temperatures panel; blue
  while cold, green from 75 C, yellow to red past 100 C. The LCD font has
  digits only.

Validation:
- Build: `slrr_host` builds; the radiator parts and the car classes compile.
- Bench (Baiern CoupeSport, `SLRR_COOLANT_LOG=1`): radiator 2.47 kW/K, heat
  capacity 76 kJ/K; at the limiter standing still the coolant goes from 20 to
  67 C in 42 s. The gauge shows the reading (screenshot).
- The same equation run offline: idling, 72 C after 12 minutes and 95 C (the
  fan) after an hour; 84 C cruising at 100 km/h on 25 kW; 90 C flat out at
  200 km/h on 285 kW (87 C with the performance radiator); without a radiator
  it overheats after 5 minutes at 100 km/h and 29 minutes idling.
- First in-game test (Elias): the radiator was invisible and untextured. The
  meshes were in metres (car meshes are in centimetres: 100 times too small)
  and the MC cooler texture is plain grey noise. Fixed; the catalog's
  RADIATORS page now shows them at size.
- Second test (Elias): too big or too high (GT III through the grille, Nonus
  above the bumper) and the Focer's front bumper gone. The slots sit near
  the hood (the Nonus' 0.24 m above the bay's middle); the radiators were
  centred on them and up to 0.45 m tall. The Focer's added slot line came
  after the bumper's slot and took its `compatible` line, so the bumper had
  no slot. Fixed as above; garage captures with the hood and bumper off show
  the GT III's and the Nonus' radiators inside the bay, and the Focer WRC
  installs its bumper again.
- Not tested in game yet: the radiator's look in the garage, an owned
  car without a radiator.

Limitations:
- Cars bought before this change have no radiator and will overheat until
  one is fitted (Elias's choice).
- No coolant loss on damage beyond the radiator's wear and tear. The
  temperature is not saved: a loaded car starts cold, as it would after a
  night (Elias agreed).
- Parked cooling (follow-up): while a car's physics does not run (garage,
  parked), `settle_coolant` (`src/resources/part_runtime.cpp`) cools its
  coolant toward the ambient air with the game time that passed, through the
  block's 30 W/K: a hot Baiern (76 kJ/K) loses two thirds of its excess in
  about 42 game minutes. The game clock (`game_seconds`) follows the sun
  time and adds a day when it jumps back by more than an hour. It catches up
  each frame in the world and just before a car is released to drive.
## Gentler pinch flats and slanted kerbs (#559)

Problem (Elias): almost any knock punctured a tyre, and a pavement could not
be climbed at an angle.

Causes:
- The solver counts a rim strike when the tyre is squashed to the rim while
  closing faster than 2.5 m/s, and the host punctured the tyre on every
  strike: a 15 cm kerb at about 20 km/h already did it.
- A kerb taller than 12 cm beside the hub became a wall against the
  sidewall (#467) whenever its face was more than 45 degrees from the wheel's
  heading, so the wheel could not roll onto a pavement met at a slant.

Fix:
- The solver keeps the last strike's closing speed
  (`WheelState::rim_strike_speed`); `update_punctures` pinches the tyre with
  a chance rising from 0 at 4.5 m/s to certain at 9 m/s (a 15 cm kerb at
  about 20 and 40 km/h) and logs each strike with its chance.
- The wall needs the face within 20 degrees of the heading
  (`kWallParallel`, cos 20 deg); a face met at a larger angle is rolled onto,
  scrubbing.
- `physics_lab` gains `curb_slant` and `curb_graze`: the 15 cm kerb at 30
  and 15 degrees between heading and kerb line (the older `curb_angle` and
  `curb_side` angles are from square, 70 and 82 degrees from the line).

Validation (physics_lab, 20 km/h, 120 Hz): at 30 degrees the car climbs with
0.82 g of peak deceleration instead of 1.60 g (it struck the wall); at 15
degrees it scrubs along without climbing, as before; the square and near
square cases are unchanged. In game (Elias): kerbs and knocks fine.

### Grass wore tyres through

Problem (Elias, Focer): five minutes of driving on grass blew three tyres.

Cause: the tread heat and wear take the patch's sliding power, |Fx slip| +
|Fy lateral|, whatever the ground. Wheelspin on a lawn slides fast at a low
force for minutes, so the skin reached 400 deg C and `tyre_wear_weight`
(e^((T - 100)/59)) wore a sport tyre through: `physics_lab grass_hoon --respec`
(six seconds of full throttle weaving, three of braking, for five minutes on
friction 0.65, rolling 0.08) used 130 % of a 150 MJ sport tyre on the driven
wheels, so `update_punctures` blew them out (wear at 0).

Fix: on loose ground the slip shears the soil and the rubber barely slides,
so the solver divides the sliding power by 1 + 100 x the surface's rolling
coefficient before the heat, the wear and the flat spots take it: a ninth
on grass (0.08), a quarter on gravel (0.03), a sixteenth on sand (0.15).
Roads (rolling 0) are unchanged.

Validation (physics_lab, 120 Hz, `--respec`): `grass_hoon` now peaks at a
74 deg C tread and 38 deg C carcass with no measurable wear; every other
scenario prints the same figures. In game (Elias): fine.

### Chamfered kerbs stopped the car dead

Problem (Elias, MC): a Valo City pavement could not be climbed.

Cause: those kerbs are 12 cm high with a 5 cm bevel at about 67 degrees.
Every ground contact took the face it sampled as a plane: the tyre's
footprint samples, the body's low points (`body_supports`), the scrape points
and the deep-penetration stop. On the bevel the plane's normal is nearly
horizontal (0.92 across, 0.38 up). The MC's front lip, 12 cm up, reached
the bevel before the tyres, and its stiff body support pushed it straight
back: in a bench drive at 25 % throttle (`SLRR_TMP_THROTTLE` hook, not
committed) the car lost 5.6 m/s in one 1/120 s step and stayed against the
kerb. The tyres on the bevel met the same near-horizontal normal. The
physics_lab kerbs were square steps (only flat faces), so they never showed
it.

Fix: `face_normal` takes a face steeper than 45 degrees (`kSteepFace`) as a
step: its height is kept and its normal is up. The tyre then meets the
step's edge and is pushed from the edge to the hub (`contact_normal_at`),
as on a square kerb. The lip is lifted and scrapes over the kerb. A ground
whose own normal is within 3 degrees of horizontal is still skipped by the
body points, as before.

Validation:
- physics_lab `curb_chamfer` (12 cm kerb, 5 cm bevel, lips 12 cm up,
  20 km/h): before, it climbed with a 14.8 g bump, 11 g of deceleration and
  0.66 s airborne; now 1.85 g and 1.3 g, never airborne. Every other
  scenario prints the same figures. The new `curb_creep` / `curb_creep_full`
  (15 cm square kerb from rest at 30 % / full throttle) climb.
- Bench drive (MC, Valo City start, 25 % throttle): it used to stop dead on
  the first pavement at 20 km/h; now it rolls over it at 20 km/h.
- In game (Elias, MC): fine.

## Anti-roll bars never reached the tyres (#564)

Problem (Elias): the cars slid too easily; with a gamepad a quick left-right
lost the rear, and a big steering input always did. The Duhen showed it most.

Measurements on the new flat test map (`maps/Addon_Maps/Flat_Test`,
[world notes](../world/notes.md#a-flat-test-map-564)), bench drives with
temporary steering hooks (not committed):
- Steady circle, Duhen SunStrip (1228 kg, 62 % front, bars 13.2 kN/m front
  and 3.4 kN/m rear, equal springs): front and rear slip angles nearly equal
  up to 0.75 g (2.8 and 2.5 degrees), and the rear axle moved as much load
  as the front (inner rear 1.2 kN, outer 3.4 kN).
- Gamepad slalom at 77 km/h (stick thrown left and right every 0.6 s): the
  inner rear wheel unloaded to zero at the first turn-in and at every
  reversal.

Cause: `solve_anti_roll` applied the bar as a couple on the body after the
tyres were evaluated (after SLRR_rev 77b0fb6). The body rolled less, but no
tyre load changed: the roll moment the bar took never passed through the
tyres, so a stiff front bar could not make a car understeer, and the axle
loads came from the springs alone.

Fix: the bar's force goes into each corner's suspension, with the
anti-squat and roll-centre pushes (`VehicleDynamics::update_jacking`): the
compressed side's body is pushed up and its wheel down onto the tyre, the
other side the reverse. Same deflection, damping and cap as before, from the
last step's travel.

Validation (Duhen steady circle): at 0.73 g the front axle now moves 2.0 kN
from the inner to the outer tyre (was 1.1 kN) and the rear 1.3 kN (was 1.1),
and the front slips 0.6-0.8 degrees more than the rear. physics_lab prints
the same figures (its car has no bars). The anti-roll tests in
`tests/test_vehicle_dynamics.cpp` were rewritten for this model afterwards
([stale tests](#stale-anti-roll-and-swaybar-tests-564-380)).

Not fixed: roll damping is low. The dampers were softened for Mark's
feedback (#512 x0.5, #518 x0.7): the Duhen's roll damping ratio is about
0.2 (real cars 0.3-0.5), so in a fast slalom the body overshoots in roll and
the inner wheels still unload. Whether to firm the dampers back up is left
to Elias. Done in #776: see "Stock dampers back to full rate".

## Gamepad steering assist (#564)

Problem: a stick went straight to the wheels at 6 rad/s, inside a lock
window narrowed with speed by the speed-sensitivity option (50 % by
default): a flick put 23 degrees on at 90 km/h within 0.1 s, far past the
tyres' peak, and nothing brought the wheels back when the rear stepped out.

Fix: `pad_steering` (part_runtime.cpp), used when a gamepad stick steers
(`InputKind::Pad`), in the spirit of pad-first driving games that emulate a
force-feedback wheel:
- the centred stick lets the wheels align with the front axle's travel, as a
  released wheel's aligning torque turns it: in a slide they countersteer by
  themselves;
- the stick sets the front slip angle from there, up to 0.13 rad (about the
  tyre's peak); below 8 m/s it blends to the plain lock window (what a 1.2 g
  turn needs plus 7 degrees);
- the wheels return towards the travel direction at 8 rad/s and move away
  from it at 6 rad/s at rest, 2.3 at 90 km/h.
Wheels and keyboards keep their paths; the steering help and speed
sensitivity options do not apply to the pad. Two options in Options >
Controls > Response set the assist (host options 36 and 37, saved with the
others): PAD COUNTERSTEER (0-100 %, default 100: the share of the front
axle's travel the wheels follow; 0 is the raw stick inside the plain window)
and PAD STEERING RANGE (4-12 degrees of front slip at full stick, default
7). #774 replaced both: see "Pad steering geared like a road wheel". STEERING HELP still shapes the keyboard (the curvature limit) and, for
keys and wheels, the slide correction; STEERING SPEED SENS. now narrows only
a steering wheel's lock. Their descriptions say so.

physics_lab `pad_slalom` (env PAD_ASSIST, PAD_SENS, PAD_RATE, PAD_HALF,
PAD_KPH, PAD_SLIP, PAD_THROTTLE) and `balance` (a steady circle with the
speed creeping up; front and rear slip angles at each 0.1 g) were added.
The lab car is neutral (equal slip angles to 0.9 g) and still spins in a
slow pad slalom with the assist: a neutral car with no bars gives up its
rear in transients whatever the steering does.

## Bump stop fields for modded springs (#780, from #747)

Problem (#747 §2): every stock corner without a scripted stop gets one
bump stop, 25 mm at 1.5 times the wheel rate (#518). Elias kept it for the
stock cars (fine in game with #776) and asked for it to be settable in
Java, as `rideFrequency` (#778).

Change: the patched `Spring` (`patch/parts/scripts/rgearpart/src/Spring.java`)
gets `bumpStopLength` (m, 0 to 0.1) and `bumpStopRate` (N/mm at the wheel
as it touches, 0 to 1000, three times that fully squashed); with both above
0, `updatevariables` calls the existing `WheelRef.setBumpStop`, which the
host keeps in place of its own stop. Both 0 in every stock spring. No host
change.

Validation: `Spring` compiled in a full game copy (4,946 bytes). Bench
(Flat Test, Duhen, frame-locked): a test `Spring` at 0.04 m and 80 N/mm
gave the four corners that stop (in place of 25 mm and 33.1 kN/m); the
shipped `Spring` gives `[fingerprint]` lines at 4, 5 and 6 s identical to
the original class's. Not checked in game with a modded car.

Limitations: the rate is absolute, not a multiple of the wheel rate (the
native's units), so a modder changing `force` or `rideFrequency` sets the
stop again.

## Ride frequency for modded springs (#778, from #747)

Problem (#747 §2): every stock corner gets one installation ratio, 0.71
(#512), where real struts are about 0.9-1. It is a calibration: the stock
springs' rates, taken at the wheel, gave 2.3-3.3 Hz of body frequency
(race-car values) where road cars run 1.2-1.8 Hz. Elias kept 0.71 for the
stock cars and asked for the setting to live in Java for modders.

Change:
- `Spring` (patched, `patch/parts/scripts/rgearpart/src/Spring.java`, from
  `sources/`): a `rideFrequency` field in Hz, 0 by default; above 0,
  `updatevariables` passes it to the wheel. A modded spring sets it in its
  constructor or `calcStuffs`. Typical values: road 1.3-1.6, sporty
  1.8-2.2, race car 2.5-3, heavy downforce 3.5 and up.
- `WheelRef.setRideFrequency(hz)` (patched `WheelRef.java`, host
  `apply_wheel_rates`): the corner's ratio^2 is (2 pi f)^2 m / k for its
  parked share m of the car's mass, between 0.09 and 1.44; travel, stop
  and dampers as a stock corner. Kept per corner when the car is parked
  (`Record::rate_share`). `setMotionRatio` wins.
- No stock spring sets it: stock cars keep 0.71.

Validation:
- Compilation: `slrr_host` Release. The stock `Spring` from `sources/`
  recompiled to the MWM class byte for byte (header bytes 9-11 aside); the
  committed `WheelRef.java` rebuilt its class at the same size; then both
  patched sources compiled (4,604 and 2,964 bytes) in a full game copy.
- Bench (Flat Test, Duhen, frame-locked, full game copy): with a test
  `Spring` at 2.0 Hz the host gave the four corners ratio^2 1.34, 1.36,
  0.84 and 0.85 (375 / 379 / 236 / 239 kg on 44.1 kN/m): 2.00 Hz each. With
  the shipped `Spring` (0) the `[fingerprint]` lines at 4, 5 and 6 s are
  identical to the original classes'.
- In game: not checked by a modded car.

Limitations: the frequency uses the corner's whole parked share of the
mass, unsprung included (a few percent low on the sprung frequency); one
frequency per spring part, front and rear springs being separate parts.

## Stock dampers back to full rate (#776, from #747)

Problem (#747 §2): the stock dampers were cut with the springs for Mark's
"the suspension knocks" (#512 x0.5, then #518 back to 0.7 of the scripted
rate, `kStockDamperShare`). The Duhen's roll damping was about 0.2 of
critical (road cars 0.3-0.5): in a fast slalom the body overshot in roll.
The knocks themselves came from the end of travel, which the #518 bump
stops now take.

Fix (Elias's choice, 2026-12-11): `kStockDamperShare` 0.7 -> 1.0
(`src/resources/part_runtime.cpp`). Stock dampers keep their whole scripted
rate while the springs act at half theirs: the damping ratios rise by
1 / 0.7 (Duhen roll about 0.29, MC GT front about 0.37). Corners with a
scripted motion ratio (#551 race parts) are unchanged.

Measured on Flat Test (Duhen SunStrip, `--bench-map Flat`, a temporary
hook held 76 km/h and threw the wheel left and right for six half-periods,
not committed), before -> after:
- half-period 0.8 s, 0.1 of lock: steady roll 4.30 -> 4.35 deg, peak 4.52
  -> 4.48 deg (overshoot 5 % -> 3 %), swing past zero after the last
  reversal 0.36 -> 0.31 deg.
- half-period 0.4 s, 0.15 of lock: peak 5.41 -> 5.05 deg (overshoot 8 % ->
  none), swing past zero 0.57 -> 0.41 deg. The inner rear still unloads to
  zero at each reversal, before and after: that is roll stiffness and load
  transfer (bars, springs), not damping.

Not fixed: not felt in game. Firmer dampers pass more of a bump to the body
and may bring back some of the harshness Mark reported; the stops only
cover the end of travel. One share for every stock car.

## Pad steering geared like a road wheel (#774, from #747)

Problem (feedback on a gameplay video, reported by Elias): with a gamepad
the car snapped straight back and allowed no slide at all, too violently,
and at high speed it barely turned. Elias's direction: the pad assist must
not be a stability control but fold a road car's gearing (about 900
degrees lock to lock) into the stick so it does not turn too hard; any
countersteer help is an option. A viewer also found the cars a little
understeery.

Cause: with the stick centred the wheels followed the front axle's whole
travel (PAD COUNTERSTEER 100 %, the default) and returned there at 8 rad/s.
Every rotation of the rear was countersteered at once: no drift, and an
understeering car could not be turned from the rear at speed, which left
only the front's 7 degrees of slip around that travel.

Fix (`pad_steering`, `src/resources/part_runtime.cpp`):
- the stick sets the wheel angle, centred is straight ahead; full stick
  reaches what a 1.2 g turn needs plus PAD STEERING RANGE (option 37, now
  1-8 degrees, default 3): full lock at low speed, 5.3 degrees at
  100 km/h, 3.9 at 160. Towards a slide the end opens to the front axle's
  travel plus that margin, so full opposite stick holds a drift;
- the wheels follow at 6 rad/s towards the centre, and away from it at
  6 rad/s at rest falling to 2.3 at 90 km/h, as a hand turns a geared
  wheel; STEERING GAMMA (the axis power) still shapes the stick;
- PAD COUNTERSTEER ASSIST (option 36, off by default) moves the centre
  towards a slide: the turn's geometry (front minus rear axle travel), and
  the rear's slip past 8 degrees, fully from 18.
Both options are saved under new keys (`input.pad_countersteer_assist`,
`input.pad_steering_margin`), so the #564 values every save holds (100 %
and 7 degrees of slip) are not carried over. The two descriptions in
`patch/sl/Scripts/menus/src/OsdxOptions.java` were rewritten; the class was
rebuilt in a compile root copied from `game/` (sorted layout, other
`sl/Scripts` sources set aside) after it rebuilt the committed class byte
for byte.

A first version (same PR) kept the assist at 100 % and only let slides
under 8 degrees through: better, but a large drift still could not be
held. Then the #564 margin of 7 degrees, with the centre no longer on the
travel, spun the physics_lab car at a third of the stick at 160 km/h,
hence 3.

physics_lab (`pad_assist` mirrors the host: `PAD_OLD=1` the #564 steering,
`PAD_ASSIST_PCT` the option, `PAD_SLIP` the margin), neutral lab car,
1000 Hz, before → after:
- `pad_turn` (stick held 3 s, speed held), half stick: 100 km/h 47.7 deg
  of heading at 0.72 g → 57.8 deg at 0.86 g; 160 km/h 31.7 deg at 0.73 g →
  48.1 deg at 0.86 g (rear slip 14.7 deg). Full stick goes past grip and
  spins the lab car, before and after.
- `pad_drift` (70 km/h, 1.2 rad/s yaw kick, stick 0.3 into the turn): rear
  slip back under 2 deg within 1 s → a drift held at 18 deg mean over the
  last 2 s, no spin. `PD_HOLD` (a crude driver holding an angle) is there
  for later tuning; it is not a human.
- `pad_slalom` (90 km/h, full stick thrown each way): rear slip max 28.8
  → 16.2 deg.

Not fixed: not felt in game. The lab car is neutral with no bars; the
3-degree margin, the rates and the assist thresholds need a pad on the
stock cars. The general understeer the viewer noticed is the §2 roll and
suspension work.

## SLRR_rev soft-body solver imported, project relicensed to GPL-3.0-only (#571)

Decision (Elias): port SLRR_rev's damage solver, whose Rigs of Rods path is
GPL-3.0-only, so OpenSLRR moves from MIT to GPL-3.0-only. `LICENSE` is the
official GPL-3.0 text (gnu.org, md5 1ebbd3e3...), the MIT notice of the code
written before stays in `LICENSES/MIT-before-GPL.txt`, and `NOTICE.md`
credits SLRR_rev and Rigs of Rods.

`src/physics/ror_soft_body.cpp` (`RorSoftBody`) is SLRR_rev
`native/soft-body/solver.cpp` at 33fc65e099bfe96e2d51c94674ef82255403cca9,
with the same equations. Its freestanding WebAssembly form (one global
instance, `exp` and `box_contact` imported from the host) became one
instance per panel with `std::exp` and a `box_contact` callback. Buffers keep
SLRR_rev's layouts (beam: a, b, initial, plastic rest, lambda or stress,
stiffness; mount: broken, force, overload time, node count, node indices;
box: min, max, restitution, friction; contact plane per node).
- XPBD path (SLRR_rev's own): `predict` (gravity, damping toward the anchor
  velocity), `solve` per iteration (beams, mounts at compliance 1e-7, ground
  and swept boxes), `release_mounts` (all mounts break after 2/240 s over
  strength), `finish` (rest lengths creep past the yield strain at 120/s,
  0.5-1.5 x the initial length).
- Rigs of Rods path (`advance_ror`, from RoR `ActorForcesEuler.cpp` at
  ebf31a21...): explicit beam forces with damping 0.1 sqrt(k m), plastic
  yield moving the rest length (0.2-3 x), semi-implicit integration in
  sub-steps of at most 0.5 ms bounded by each node's load, mounts as stiff
  springs (k up to 1e7), ground and per-node contact planes, mounts released
  on a sustained (0.04 s) or a 3 x peak overload.

physics_lab `ror_panel` builds SLRR_rev's 7 x 9 two-layer panel (126 nodes,
1075 beams, as its benchmark), 15 kg on three mounts, hits its middle at
ROR_HIT m/s and runs 2 s at 240 Hz (ROR=0 for the XPBD path): dents of
1 / 2 / 18 / 94 mm at 8 / 20 / 40 / 80 m/s with the RoR path (60 sub-steps
per 1/240 s), stable, mounts held. The game does not use it yet: the
existing `DeformationCage` (XPBD, adapted earlier from SLRR_rev's panel)
still drives the dents. Wiring it in comes with the crash bench (#570) and
the suspension bending.

## Crash bench: two cars into each other (#570)

`--bench-crash` (src/boot/boot.cpp, docs/platform/build-and-run.md) sets up
a two-car crash at known speeds for the damage model work. At the drive's
first frame it spawns the other car (`vehicle_spawn_stock`), parents it to
the track's map and places it relative to the player's car (heading from the
car's local -Z), with `setMatrix`'s tyre-contact convention: the track's
`posStart` height, then `part_park_chassis` lifts it onto its wheels. Half a
second later both are launched with `part_launch` (sets the body velocity
and releases it without placing it again; `part_apply_state`, the
`setState` path, places it again and dropped the cars 0.8 m).

A driverless car with no engine drive was parked: its tyres held it, so the
oncoming car braked from 50 to 6 km/h before the hit. `part_set_free_rolling`
(DriveConfig::free_rolling) lets the bench's car roll; other parked cars are
unchanged.

Results (Duhen against Duhen, Flat Test, 50 km/h each): head-on, both at
46 km/h at the hit, down to 3-7 km/h, two and one parts off (hoods open,
bumpers off, sparks); offset (0.9 m), a corner hit that turns the other car;
T-bone, the hit car spins away at 18 km/h, a door opens; rear, the parked
car is pushed to 23 km/h. These are the reference runs for the suspension
bending and impulse-driven crush that follow.

## Bent suspensions follow the dented body (#574)

Problem (Elias): in a hit the body deformed but the suspension did not follow
it; a crushed rear rose in the air on wheels that stayed on the ground, the
springs, arms and discs drawn where they were, as if the suspension were
apart from the shell during the impact.

Cause: the chassis cage (`DeformationCage`) moved the body's render and
collision meshes and the body parts, but nothing moved the wheel
hardpoints: the physics hub, the spring's body point and the running gear
drawn from `state_pose` stayed at their CFG places. Only the mount condition
(wheel loss) read the cage.

Fix:
- `WheelConfig::bend_offset`, `bend_toe` and `bend_camber`, applied at the
  end of `wheel_pose` (hub and arm origin moved, the hub turned about the
  same axes as the camber and toe curves) and to the spring's body point in
  `solve_linked` and the rigid path. The tyre contact, the spring and the
  drawn hub, disc, arm and strut (`pose_wheels`) all follow.
- `update_wheel_bend` (part_runtime.cpp), after every chassis cage step
  (`advance_deformation`), not only once it settles: the cage's displacement
  at the wheel centre moves the corner (at most 25 cm); the sideways
  difference 20 cm ahead of and behind the hub gives its toe (at most 0.15
  rad), 15 cm above and below its camber (0.2 rad). Each is measured from
  the displacement when the wheel was fitted (`wheel_bend_base`).
- A direct hit on a wheel (`damage_wheel_mounts`): past 4 kJ at the wheel
  (0.5 m fall-off), each kJ pushes the hub 1 cm along the hit (at most 8 cm),
  turns it toe-out when its front is pushed in, toe-in for its back, and its
  top in (`wheel_bend_hit`).
- A failing mount (below 10 % strength) leans the wheel in by up to 0.4 rad,
  as SLRR_rev suspension-3d.ts deform (77b0fb6).
- Refitting a wheel takes the current dent as its new baseline; repair
  straightens everything. `SLRR_BEND_LOG` prints each corner's bend.

Validation (crash bench #570, Duhen, Flat Test, `SLRR_BEND_LOG`): head-on at
60 km/h the front-left wheel goes back 5 cm; T-bone at 60 km/h the hit rear
wheel takes 0.7 degrees of toe; head-on at 100 km/h the rear corners rise
5 cm with 1.2 degrees of toe and 0.4 of camber. The values are small because
the current cage is coarse (5 x 2 x 7) and dents little round the wheels:
step 3 replaces it with SLRR_rev's finer per-panel cages and impulse-driven
crush (RorSoftBody, #571).

### Cars flipped onto their nose in frontal hits

Elias's test (about 85 km/h into Flat Test's container wall) left the car on
its rims with two tyres off. The crash bench's new `wall` mode
(`--bench-crash wall`, `--crash-at x,z`, else 25 m before the wall's east
end) showed why: the car stood up on its nose against the wall, fell back on
its tail (rim strikes at 10 m/s pinched both rear tyres, which then came off
their rims), and head-on at 100 km/h one car was thrown up on its nose, with
or without the bend.

Cause: the wall and car-to-car contacts stop the body in one impulse at the
hit's point. The wall probes stand above the lowest 30 % of the body (so
kerbs do not stop it) and the car boxes' overlap is centred above the
centres of mass, so that instant stop pitched the car nose up. A car's crush
load goes through its rails and bumpers, about at the centre of mass's
height.

Fix: `crush_point` (part_runtime.cpp, collide_chassis) and the car-to-car
contact (vehicle_contacts.cpp) apply a mostly horizontal push (normal within
30 degrees of horizontal) no higher than the centre of mass (the lower one
for two cars); the reported impact point, for damage and sound, is
unchanged.

Validation (crash bench): wall at 85 km/h, the car stays on its four wheels
against the wall, no rim strike, no puncture; head-on at 100 km/h both cars
stay on the ground and lose their front wheels; T-bone at 60 km/h as before
(both cars at 27-28 km/h after the hit).

Not fixed: the bend is not saved yet (step 4).

## Structured crash: load paths instead of a pancake (#576)

Problem (Elias): a hit crushed the whole chassis round the contact like a
pancake; a door went through the seat, and a hit on the front-left fender
dented everything evenly instead of the fender taking the hit and passing
the rest on.

Model (`include/slrr/crash_structure.hpp`, `src/physics/crash_structure.cpp`):
the car is a list of `CrashMember` boxes in the chassis frame, of four kinds:

- Panel: bumpers, hood, doors, fenders, quarter panels, side skirts and
  trunk, from the installed parts' file names and collision shells.
- Rail: the front and rear crush zones (from the body's end to its axle
  +0.15 m, below 60 % of its height) and the two sides between the axles.
- Cabin: what is left between them.
- Hard: the engine, the wheels and the seats.

`crash_load_path` follows the push from the hit's point along its normal,
through the members within 0.3 m of that line, met at their own faces:

- Every deformable member the crush front has reached resists at once (the
  skin and the rail under it crush side by side, their forces add) until it
  has crushed through its travel.
- Empty space between members crushes for free; air before the first
  member is not a dent.
- A hard face takes all the energy left. An engine or a wheel is pushed
  back by its travel (0.35 m and 0.2 m) before the dent stops; a seat
  stops it at once. The members behind it still take the energy without
  deepening the dent.
- The cabin takes whatever remains.

Average forces (OpenSLRR choices for a 1.2 t car, scaled by mass, 0.5 to 3
times): bumper 60 kN over 10 cm, other panels 25 kN over 25 cm, crush zones
300 kN over 55 cm, sides 180 kN over 25 cm, cabin 2 MN. Crush accumulates
per member (`Record::crash_crushed`, cleared on repair), so a dented member
has less left for the next hit.

Damage (`damage_chassis`, part_runtime.cpp):

- The hit's energy is the impulse's (J²/2m, else `contact_impulse_energy`)
  times the deformation option.
- The path's point is the contact's, no higher than the centre of mass for a
  mostly horizontal push (as `crush_point`): a wall touched at the top of
  the hood loads the rails and the engine, not the windscreen.
- The chassis cage crushes by the path's depth (`DeformationCage::crush`)
  and cannot go into the engine (`set_obstacles`).
- Each panel crushes by its own share; doors cannot enter the seats and the
  hood cannot enter the engine.
- The energy that reaches a wheel bends its mounts; the energy that reaches
  the engine strains its mounts. Both are scaled by the internal damage
  option.

`SLRR_CRASH_LOG=1` prints each hit's path (point, push, depth, each
member's energy, crush and entry); `=2` also prints the members.

Validation (crash bench #570, Duhen, Flat Test, `SLRR_CRASH_LOG=1`):

| Hit | Energy | Depth | Path |
| --- | --- | --- | --- |
| Wall at 30 km/h | 12 kJ | 3 cm | Bumper and crush zone |
| Wall at 60 km/h | 107 kJ | 31 cm | Engine reached (24 kJ) |
| Wall at 85 km/h | 225 kJ | 59 cm | Engine stops the dent; cabin takes 44 kJ |
| T-bone at 60 km/h | 26 kJ | 10 cm | Skirt, side and door; the seat is not reached |
| T-bone at 110 km/h | 123 kJ | 12 cm | Seat 0 stops the door 16 cm in; cabin takes 64 kJ |
| Head-on at 60 km/h | 139-174 kJ | 43-53 cm | Engine struck in both cars |

In every case the car stayed upright.

### Finer cages

`DeformationCage` sizes its grid from its box: a chassis about one node
every 0.3 m (at most 9 x 4 x 15), a panel every
0.2 m, two layers across a thin side, instead of 5 x 2 x 7 for every part.
Each beam's compliance is scaled by sqrt((nx-1)(nz-1)/24)(ny-1), so the
cage keeps the stiffness it was tuned with. The chassis mounts stay a third
and two thirds along and a quarter in from each side. Head-on at 60 km/h,
the hood folds and the fenders crumple round the engine instead of a smooth
bowl; physics took 4.2 ms per frame on average in the second of the hit.

### The floor no longer dents a car on its rims

The cage's floor projection pushed out every node below the floor. A car
resting low on its rims had its lowest nodes under the floor at rest, so
each cage step dented the shell up, which bent the wheels and sank the car
further. A node may now stay as deep as its rest place already is; the
floor only stops what the crush drives into it.

### Glass cracks and shatters

Windows and lights no longer fall off like a panel:

- Each hit near the glass takes condition by its speed past 2 m/s (a light
  is gone past about 6 m/s, a window past 8; hits add up).
- A pane also breaks when the body round it is bent out of shape: the
  chassis cage's displacement spread across the pane's corners (its own
  move taken out), from 1.5 cm, 9 cm being all of it; the crack starts at
  the most bent corner.
- The cabin's glass breaks when the cabin takes what the crash path leaves
  (the pillars and the roof buckle): from 15 kJ, 215 kJ being all of it, the
  windscreen fully, the other windows 60 %. Head on at 85 km/h the Duhens'
  windscreens are half to fully cracked, fully at 120.
- The windscreen (`glass_laminated`: "windshield", not `R_` or "rear") is
  laminated: it crazes but never falls out. The rear window and the side
  windows are tempered.
- The first hit sets the crack's centre (`Record::glass_impact`) and a seed;
  `show_glass` hands it to the render nodes (`GameRefState::glass_crack`, in
  the uploaded mesh's space, and `glass_seed`, negative for laminated
  glass).

Drawing (`fs_vehicle.sc`, `glassCrack`), in the glass plane round the
impact, from the fragment's world position: no glass UV or normal is used,
so no car mesh needed changing.

- Laminated glass: two to eight impacts as the damage grows, of uneven size,
  scattered over the pane, each one of the eight impacts of the crack atlas
  turned, mirrored and stretched by its seed, plus a long wandering crack
  from each.
- Tempered glass: a mesh of small fragments of uneven size (0.8 to 3 cm, a
  Voronoi pattern with some edges hidden) round an atlas impact.
- The atlas (`parts/textures/glass_crack.png`,
  `scripts/build_glass_crack_atlas.py`) is procedural: 4 x 2 tiles of 512
  px, each a chipped core and 25 to 45 straight radial cracks with sudden
  kinks and branches, and a few broken arcs near the centre. The renderer
  uploads it as an 8-bit mask whose mips keep mostly the brightest texel,
  so a one-pixel crack does not vanish at a distance (stage 15,
  `s_glassCrack`; `render_set_glass_crack_texture`). A CC0 texture
  (TextureCan Imperfection 0001) was tried first; its mask is chips and
  blobs, not cracks, and it is not used.
- It applies to glass (0x33) and lens (ColorMixTex) groups; a light whose
  lens is an opaque texture (no glass group, `glass_opaque`) cracks on its
  opaque groups.

Once the condition is gone tempered glass shatters: glass groups are
discarded (a light keeps its housing, a window its frame), an opaque lens
goes dark, and the lamp goes out (`part_lamp_power`). `throw_glass` sheds 60
to 400 small shards (0.8 to 3 cm) over the pane from the glass cloud
(particles.rpk 0x3B glass_shards atlas, 0x3C glass.cfg;
`scripts/build_debris_atlases.py`), red from tail lights, amber from
indicators. A crack sheds a few.

A light still comes off with the body it sits in (Elias, 140 km/h: the
headlights stayed on a crushed front): when the chassis cage under it is
pushed in past 20 cm, or the light itself is struck past 14 m/s, its glass
shatters and the part is released. Crash bench: wall at 40 km/h the lenses
crack or shatter in place, at 85 km/h both headlights come off.

`SLRR_GLASS_TEST=<amount>` (0 to 1 cracked, 2 shattered) cracks the bench
car's windows and lights at the crash bench's launch. `SLRR_CRASH_LOG=2`
prints each pane's frame spread.

### Wheels stop the dent; the engine leaves only in the hardest hits

Elias's test (120 km/h, a hatchback): the front arch crushed into the wheel,
the body showing inside the rim. The wheels, where they are now (a bent one
has moved) and 3 cm larger, are now obstacles of the chassis cage and of
every panel cage, like the engine. A node whose rest place is already
inside an obstacle is no longer pushed out (the cage is a box round the
whole body, and the engine and the wheels sit inside it): an obstacle only
stops what the dent drives into it.

The path hands the engine all the energy left when the dent reaches it, and
the cabin takes it too, so the engine mounts now feel half of it: the
engine stayed in at 85 km/h into the wall and head on (it used to leave the
car), and leaves one of the two cars head on at 120 km/h.

### Harder hits crush further, and flat

Elias's test (120 km/h into the wall): the car looked barely deformed. The
engine stopped the dent at its face plus 35 cm whatever the speed, and the
chassis cage crushed round the hit point, leaving the front corners almost
intact. Now:

- A hard member may have a push force (the engine: 900 kN, mass-scaled):
  past its free travel the dent goes on by the energy left over that force,
  up to 1.3 times the travel, while the members round it keep taking the
  energy (`crash_load_path`).
- A push along the car (|z| > 0.8 in the chassis frame: a wall, another
  car's front or back) crushes the cage flat (`DeformationCage::crush_flat`):
  every node within the depth of the face the push meets first goes back to
  that depth, fully within 30 % of the body's width of the push's line and
  fading over as much again, with a 12 % buckle so the face is not planed.
  Side and slanted hits keep the round dent.

Depth (Duhen, crash bench): wall 60 km/h 31 cm, 85 km/h 71 cm, 120 km/h 73
cm (the cabin takes 121 kJ), head on at 120 km/h 85 and 97 cm; the front is
flattened back to the wheels.

The glass impacts were also made bolder: two to eight impacts, 30 to 75 cm
across, crack mask gain 2.4.

### Front wheels come off in the hardest frontal hits

Elias's test (wall, high speed): the front wheel was pushed into the arch
but stayed on. The path followed a 0.3 m band round the push's line, so a
frontal hit never reached the wheels (0.7 m to the side), and since the
wheels stop the cage the hardpoint barely moved. Now a push along the car
takes in every member across the face (path radius half the body's width),
the wheels get a 400 kN push force like the engine's, and a wheel's strut
feels 40 % of the energy the path hands it (against SLRR_rev's 55 kJ).
Crash bench (Duhen): 60 km/h the wheels stay, 85 km/h they are bent (17 cm
back, 2 degrees of toe), from 100 km/h both front wheels come off.

### The radiator crushes and comes off

Elias: the radiator neither deformed nor came off. An installed Radiator
(#553, `java.game.parts.enginepart.Radiator`) is now a crash member behind
the bumper (20 kN over 12 cm, mass-scaled) with its own dent cage. Its
condition, and with it its cooling (`radiator_cooling`), falls with the
share of its depth crushed; crushed through and pushed 15 cm on into the
engine bay, it is released. Crash bench (Duhen, wall): 50 km/h the dent
(11 cm) stops short of it, 60 km/h it is crushed flat (no more cooling) but
stays on, 85 km/h it comes off. `SLRR_CRASH_LOG` prints `[radiator]`.

### Crash damage is saved

Each part's damage goes in `<save>.damage` beside the save file, one line
per base `Part.save` frame, in order (natives_io.cpp `save_frame_enter`),
read back on the matching `Part.load` frames:

- `cage <DeformationCage::serialize>`: grid, construction and each node's
  offset; `restore` holds that shape as its plastic rest.
- `glass crack shattered x y z seed`, `crush <member> <m> ...`,
  `bend <offset toe camber mount strut> x4`.

The stream the scripts read is unchanged. A part's damage is applied once
it is drawn (`apply_pending_damage`, each physics frame), then the wheel
bends are recomputed. A save of an undamaged car removes the file.
`tests/test_crash_structure.cpp` checks the load path and the cage round
trip (built by hand with cl; tests are not in CMake).

Not fixed:

- The members are boxes, and the cage is still a lattice, not SLRR_rev's
  per-panel RorSoftBody beams.
- Saving was checked by the round-trip test only, not through a career save
  and reload in game.
- Shards are particles; they do not collide with the car.

## Stale anti-roll and swaybar tests (#564, #380)

Problem: on main (0847f9d, and PR #350 after merging it) `vehicle_dynamics`
failed 5 of 99 tests and `swaybars` 4 of 9.

Cause: both suites asserted behaviour that was changed on purpose.
- `vehicle_dynamics` tests 93-95, 98 and 99 checked the bar as a body couple
  added after the tyres (no tyre load changed, exact couple momentum in the
  first step). #564 (7a138c7, PR #565) moved the bar into each corner's
  suspension (`update_jacking`), from the last step's travel, so it now
  moves tyre load. Tests 91, 92, 96 and 97 still passed, but only because a
  fresh state has no contact and the bar never acted in their single step.
- `swaybars` (`SwaybarFixture::advance` and the paired-car advance) expected
  two solver substeps per 1/60 s host tick. #380 (5e76c8e, PR #382) moved
  the solver to `SLRR_VEHICLE_PHYSICS_HZ` (1000 Hz by default) and updated
  the nitrous and contact suites to `part_physics_steps_ahead`, not this one.

Fix (tests only, no engine change):
- The anti-roll tests seed one step (or settle a linked fixture and seed with
  the bar off), then check the step under test: the left corner's `jacking`
  rises and the right one's falls by exactly the bar force from the last
  step's travel; on massless corners the tyre loads move by that force, the
  axle total and the body's linear momentum stay the same and the body gets
  their couple; damping on linked wheels loads the compressing tyre and takes
  roll momentum out; front and rear stay independent; ineligible corners,
  invalid coefficients and zero heave leave the car bit-identical; huge
  coefficients stop at half the weight and stay finite, with the tyre's
  no-pull floor; an engineless coasting car moves load on both axles.
- `swaybars` counts the substeps of each tick with `part_physics_steps_ahead(1)`.

Validation: `vehicle_dynamics` 99/99 and `swaybars` 9/9
(`scripts/run_save_io_tests.ps1`). Against the pre-#564 `vehicle_dynamics.cpp`
(`-BaselineRef 7a138c7~1`) the rewritten tests 91, 93-96, 98 and 99 fail.

Not fixed: massless wheels (`unsprung` 0, traffic's inline wheels) never
store a travel rate in `WheelState::speed`, so since #564 a bar's damping
does nothing on them; its stiffness still acts. Fixed by #770.

## Dent cages on Rigs of Rods beams (#580)

The dent cages (`DeformationCage`, chassis and panels) now step on
`RorSoftBody::advance_ror`, the Rigs of Rods beam solver SLRR_rev runs its
panels on (imported in #571), instead of the XPBD projection. What SLRR_rev
does (read from `SLRR_rev:src/engine/deformable-panel.ts`, `vehicle-damage.ts`,
`vehicle-3d.ts`, `ror-beam.ts` on its main branch):

- Cages are boxes over the render samples, 3 x 3 x 2 per panel and 5 x 7 x 2
  for the chassis, coarser than ours (#576: a node every 0.2 to 0.3 m); the
  fluid look comes from the solver, not the grid.
- Beams: in-plane neighbours and diagonals, 2-apart bending beams at 30 %,
  and all 3 x 3 cross-layer links; stiffness 1.08 MN (chassis) or 240 kN
  times min(1, m / 15) (panels), yield strain 0.016 / 0.04.
- Mounts: four "central-four" mounts on the chassis, three per panel (two
  at the slot +/- 0.32 width, one at the far edge), two nodes each; anchor
  springs kMount = min(1e7, 0.4 m_node / 0.0005^2).
- advance_ror: explicit beam forces with damping 0.1 sqrt(k m), plastic
  yield moving the rest length, sub-steps of at most 0.5 ms bounded by each
  node's stiffness, drag exp(-12 h), mounts released past their strength.

OpenSLRR keeps its own grid, beams, mounts (grouped into at most four RoR
mounts: the chassis' four corners, a panel's three anchors), yield strains
and mount strengths, and the structured crash of #576 (the path's depth
crushes the cage, flat for lengthwise pushes; hard parts are obstacles).
Each cage step (120 Hz) hands nodes, velocities and beams to the solver
with beam stiffness 1 / compliance, gravity 0 (the cage rides in the part's
frame), the floor as one static contact plane per node held as deep as the
node's rest place already is, then takes them back, applies the hood stops
and keeps nodes out of the hard parts. A panel whose mounts the solver
releases comes off as before. `SLRR_CAGE_XPBD=1` keeps the former solver.

Crash bench (Duhen): the same depths and detached parts as XPBD (wall 60
km/h, head on 120, T-bone 60), physics at most 12.5 ms per frame in the
head-on second for both; head on at 120 km/h the hood now buckles up into a
fold instead of moving back as a block. `tests/test_crash_structure.cpp`
passes on it.

## Glass shards land on the car (#581)

Shards (#576) were particles with no gravity at all (`throw_glass` set
`buoyancy` 0, which scales the cloud's gravity), and their floor was a
world height minus a local one, far below the road: they rose and drifted
away, and were never seen on the car or the road. Now:

- `buoyancy` 1: they fall with glass.cfg's gravity.
- Their floor is the map's floor under the pane
  (`scene_instances_sample_floor`), else the tyres' contact patches.
- The car's top is a particle surface (`ParticleSurface`,
  particle_cloud.hpp): when a car first sheds glass, `car_top_surface`
  takes the highest render vertex of its installed parts (not its glass or
  lights) over 8 cm cells in the chassis frame, fills gaps from three or
  more filled neighbours, and registers it; `move_car_top_surface` moves it
  with the body every frame. A debris particle crossing that top from above
  lands on it: a quarter of its fall bounces back and it slides to rest.
- glass.cfg: shards 1.5 to 5 cm (0.8 to 3 were not visible at a game
  distance), lying 12 to 20 s.

Crash bench (`SLRR_GLASS_TEST=2`, which now throws shards too): shards
settle on the seats, the trunk lip and the road round the car.
`SLRR_CRASH_LOG` prints `[glass-surface]` and `[glass-shards]`.

## Crash forces calibrated on six cars (#582)

The structured crash (#576) was tuned on the Duhen only. On the crash bench
(wall, `SLRR_CRASH_LOG=1`, which now prints the car's mass) five other cars
crushed 34 to 81 cm at the same 85 km/h. The forces were not the cause
(they scale with mass): the energy was. Into the world, the energy came
from the reconstructed contact impulse (`contact_impulse_energy`), which
put 40 to 74 % of the car's kinetic energy into the crush depending on
where the contact fell. Now:

- Against the world (no pair impulse), the crush takes
  `kWallCrushShare` (0.85) of the car's kinetic energy along the push,
  times the deformation option. Against another car the pair impulse's
  |J|^2 / 2m stays.
- The cabin's crush force is 1.2 MN (was 2 MN), and a wheel's free travel
  0.3 m (was 0.2): at 120 km/h the front wheels capped the dent at the
  same depth as at 85.

| Wall | 60 km/h | 85 km/h | 120 km/h |
| --- | --- | --- | --- |
| Duhen (1228 kg) | 26 cm | 70 cm | 85 cm, front wheels off |
| Einvagen (1331 kg) | 26 cm | 82 cm | 104 cm |
| Focer (1482 kg) | 27 cm | 79 cm | 103 cm |
| Baiern (1531 kg) | 22 cm | 75 cm | 94 cm, front wheels off |
| MC (1910 kg) | 23 cm | 73 cm | 94 cm, one wheel off |
| SuperDuty (2438 kg) | 25 cm | 80 cm | 103 cm, front wheels off |

At 85 km/h every car loses its headlights and radiator; at 60 km/h the
radiator is crushed (61 to 120 mm) and stays on. The T-bone is unchanged
(car to car: the pair impulse).

## Rollovers crush the roof and corners (#583)

Elias rolled a car over several times and its body did not deform. The
crash bench's new `roll` mode (`--bench-crash roll --crash-kph N`: thrown
sideways at N km/h, up at 4 + N/36 m/s, spinning about its length at
5 + N/18 rad/s; `SLRR_GROUND_LOG` prints each ground hit) showed why:

- On its side or roof the body met the ground only at its bounding box's
  eight corners, the upper four in the air above the ends of the hood and
  the trunk: the car rolled like a box and its roof never touched.
- The roof was part of the cabin member (1.2 MN), and every horizontal push
  was lowered to the centre of mass (meant for walls), so a pillar's hit
  went to the door.

Fixes:

- `VehicleDynamics::hull_points`: the highest and the widest render point
  of each side's four lengthwise sectors (`rebuild_body_support`, dented as
  the body is) replace the box corners once the car is past 60 degrees, so
  it rolls on its roof, pillars and sides.
- A `roof` member above the waist (70 kN, mass-scaled, 30 cm; about three
  times the car's weight, as a roof crush test asks), the cabin below it.
- Ground hits (`normal_impulse` < 0, normal up in the world) are taken where
  they touch. One pressing the top down loads the roof (and the panels),
  not the rails, crush zones or cabin; one on the floor below 8 m/s (a jump,
  a kerb) does not crush.
- The space between members resists at 150 kN (mass-scaled,
  `kGapForce`) instead of crushing for free: once the members a path
  skips were gone, a 35 kJ hit dented a meter.
- A member's entry along the push is its slab entry over the axes the push
  mostly runs along, not its nearest corner's projection, which made a
  seat off to the side stop a roof hit at once.

Crash bench (Duhen): roll at 90 km/h, ground hits of 7 to 13 m/s crush the
rear corners 29 to 44 cm and a roof hit 23 cm until the seat stops it; the
car lands back on its wheels. Wall 60/85/120 km/h 27/66/85 cm and head on
at 120 km/h 92 cm, close to #582's.

## SLRR_rev's cage builder values (#585), test in CMake (#586), shard surface refresh (#587)

#580 moved the cages onto SLRR_rev's solver. Its builder
(`SLRR_rev:src/engine/deformable-panel.ts`, `vehicle-3d.ts` register)
turned out to have the same beam layout as OpenSLRR's for two layers:
in-plane neighbours and diagonals, bending beams two nodes apart at 30 %,
every 3 x 3 cross-layer link, and the panel's three mounts (two at the
slot +/- 0.32 of the width, one at the far edge, a node per layer). What
differed were its material values, now ported (`DeformationCage`):

| | Beam stiffness | On SLRR_rev's grid | Yield strain | Mount strength |
| --- | --- | --- | --- | --- |
| Chassis | 1.08 MN | 5 x 7 | 0.016 | never fails |
| Hood | 117 kN | 5 x 7 | 0.04 | 225 kN x 1.1 |
| Other panels | 240 kN x min(1, m / 15 kg) | 3 x 3 | 0.04 | max(12 kN, 2000 m) x 1.6 x 1.1 |

- `set_stiffness` carries each value to OpenSLRR's finer grid (beam
  compliance times sqrt of the cell count ratio, times the layers less
  one), so the cage is as stiff as SLRR_rev's; a bending beam keeps its 0.3
  (`Beam::scale`).
- The chassis mounts are SLRR_rev's "central-four" (`anchor_layers`): the
  centre +/- 0.32 of the width and +/- 0.12 of the length, the nearest node
  on the bottom and on the top layer of each.
- Kept from OpenSLRR: the adaptive grid (0.2 to 0.3 m), the structured crush
  of #576, the obstacles and the saving. Not ported: SLRR_rev's impulse
  spreading onto the panels (`damageImpact`: share of |J|^2 / 2M over 2.5 to
  17.5 kJ, Gaussian weights round the hit), which the structured crash path
  replaces.

Crash bench (Duhen): head on at 120 km/h the front is crushed as before and
the hood folds a little less; wall at 85 km/h and T-bone at 60 unchanged in
detached parts; physics at most 11.7 ms per frame.

`tests/test_crash_structure.cpp` is now built under `BUILD_TESTING`
(`crash_structure`, with the physics sources it steps on) and runs in
ctest (#586).

The car's shard surface (#581) is rebuilt after new dents (#587):
`publish_deformation` marks it dirty and `refresh_car_top_surface` builds it
again, at most four times a second, keeping where it is
(`particle_surface_reshape`). In a roll at 90 km/h it was rebuilt five
times.

## Stock car bodies show their polygons (#593)

Reported as a dented, faceted front wing on a damaged car in the garage.
The damage model is not involved: the `Elias-1` Baiern CoupeSport has no
saved crush cage, `publish_deformation` never runs during the garage load,
and a freshly spawned Baiern (`--spawn-car cars/racers/Baiern.rpk:0x6`)
shows the same "dent" (the stock fender flare) and the same facets.

Cause: the stock SCX normals. Copies of a point (UV or material seams) carry
split normals; on `Baiern_data/meshes/FL_quarterpanel.scx` all 75 duplicated
points do, many of them 20 to 70 degrees apart inside the panel. The
original game's vertex lighting hid these hard edges; the per-pixel
environment reflection of `shaders/fs_vehicle.sc` shows each one as a break.

Fix (stock assets, not a load-time change): `scx_smooth_normals`
(`src/resources/scx_mesh.cpp`) welds the copies of each point by exact
position and joins, round each point, the triangles that share an edge
through it and meet at less than the crease angle. Each vertex takes the
corner-angle weighted normal of the groups its own triangles belong to, so
every copy in a group gets the same normal; a result facing away from the
authored normal keeps the authored one. The crease is 60 degrees: door
shuts, flanges, arch lips and the backs of double-sided panels stay sharp.
`scx_rewrite_smooth_normals` rewrites only the normal bytes of a file, and
`tools/scx_smooth_normals` (target `scx_smooth_normals`) runs it over a
folder. The 604 meshes of the stock MWM `cars/racers`, `cars/traffic`,
`cars/fake_racers` and `cars/misc` were rewritten into `patch/cars`:

    scx_smooth_normals "<MWM>/cars/racers" patch/cars/racers

(and the same for the other three folders). `cars/meshes` (dashboard LEDs,
OSD quads, lamp glow) and the `_phys*` collision meshes are left alone.

Validation: garage captures of the `Elias-1` Baiern at the same camera
before and after. The reflection now runs continuously over the front wing
and the door, and the crease above the wheel arch is gone. The edges of
more than 60 degrees at the back of the arch stay sharp, as authored.
Only the Baiern was checked in game.

## Parallel car steps (#627)

Cause: in career on Valo City with dense traffic (100 streamed cars, 6-12
racers, 6-12 police), the vehicles thread stepped 15-17 physical cars one
after another: 0.33 ms per solver step, 6.8 ms per frame, and the host waited
about 2 ms per frame for it after `render.flush()`.

Fix:

- `StepTeam` (`src/platform/step_team.cpp`): a caller and up to three helper
  threads run a round of indices, claimed one at a time through a ticket that
  holds the round number, so a helper that wakes late cannot run an index of
  another round. Helpers spin 100 µs between rounds, then sleep.
- `simulate_step` lists the cars it steps, runs their `sim_step_car` on the
  team (four cars or more), and merges each car's impacts and prop wake boxes
  (`SimBatch::StepOut`) in car order before the pair contacts. The listing
  order, then the live-id sort, is the serial one.
- `prepare_batch` copies only the body of a kinematic lane car (#620), not its
  whole `VehicleDynamics`.

Validation: career e-1 on the recorded Valo City drive, same session, serial
(`SLRR_PHYSICS_THREADS=1`) against the team (24 logical processors, three
helpers): solver step 0.33 -> 0.10 ms, vehicles thread 6.8 -> 3.4 ms per
frame, host wait 2.0 -> 0 ms, host physics 5.7 -> 4.4 ms, 66 -> 76 FPS.
`vehicle_contacts_runtime` (12), `traffic_runtime` (11), `physics_position`
(4) and `race_vehicle` (2) pass. Not yet validated in game.

Not fixed: `prepare_batch` (about 1 ms per frame, mostly the 20-odd active
cars' drive and steering setup on the host) and the serial pair, loose-body
and free-body passes (about 0.1 ms per step).

## Physics host cost: loose bodies and crush cages (#634)

Cause, from the in-game debug report (#632; Valo City, free-running, 106
cars in the batch, 91 of them kinematic traffic, 40 FPS):

- **Loose bodies.** 21 loose bodies took 2.4 ms per frame on the physics
  thread, and up to 26 ms in spikes. `sim_loose_bodies` tested every body
  against every car of the batch three times per solver step: near, far, and
  near again before the collision. Each `sim_near` call took the length of
  the car's extent and of its velocity.
- **Crush cages.** After impacts, the crush cages stepped one after another
  in `commit_batch`, and the commit took 9 to 16 ms in spike frames.

Fix:

- `sim_loose_bodies` computes each car's terms once per solver step
  (`SimReach`). It refreshes them only for the cars a body was tested
  against, since only those can change. The first loop stops once near and
  far are both settled, and the body's speed is taken again only after a hit.
  The arithmetic and its order are unchanged, so the results are the same.
- `commit_batch` reads the frames of the active cages, steps the cages on the
  worker pool (`jobs_parallel_for`, `step_deformation`), then publishes them
  serially in the former order: part cages first, then car cages with their
  wheel mounts (`deformation_advanced`). A cage step only reads the scene's
  floor; the physics thread is paused during the commit.
- New stats:
  - `Physics/Sync/Commit batch/Crush cages` and `Physics/Cages/Active`;
  - `Physics/Sync/Prepare batch/Cars/{Kinematic, Drive and wheel setup,
    State copies}`.

Validation:

- **Frame-locked career bench** (`--bench-career`, replayed drive): the 1355
  `[bench]` trace lines are identical with and without the change.
- **Crash bench** (`--bench-crash head`, 60 km/h): it is not reproducible
  between runs (two runs of one build differ by as many lines), so it
  measures cost only. The commit in spike frames drops from 7.4 ms on average
  (9.2 at most) to 3.3 ms (5.6 at most).
- **Real-time career bench**: 20 loose bodies cost 0.39 ms per frame, where 5
  cost 0.36 ms before the change, about three times cheaper per body.
- **Test suites**: `vehicle_contacts_runtime`, `physics_recovery` and
  `frame_profiler` pass.
- **In game**: not yet validated.

Not fixed:

- With one or two cars, a crash still costs 2 to 5 ms of cage steps: the pool
  only helps when several cages run.
- The loose bodies' own collisions with the scene and with cars are
  unchanged.
- `prepare_batch` is only measured (0.6 ms in the bench: setup 0.25 ms,
  kinematic cars 0.22 ms).
- The feedback, flaps, poses and particles pass (1.8 ms in game) is
  untouched.

## Car setup and parking cost (#636)

Cause:

- The in-game report after #634 gave 1.45 ms per frame for the active cars'
  setup in `prepare_batch`. New timers split it in the real-time career bench
  (7 active cars, about 80 streamed cars):
  - `configure_drive` is almost all the race AI (`race_drive_input`,
    0.15 ms);
  - `dynamics_wheels` walked the installed parts twice per call;
  - `Jvm::tree_instance_of` climbed the class chain with a string copy and
    a class lookup at each level, and the clutch and flywheel class names
    were built anew for every part;
  - `stock_diff` and `stock_gearbox` copied the class name for every part.
- `dynamics_wheels` ran 85 times per frame, and the setup accounted for few
  of these calls. Streamed traffic's `publish` calls `part_park_chassis`
  for every visible car on every frame, which reruns wheels, mass centre,
  loaded springs and wheel poses: 1.05 ms per frame, half the traffic tick.

Fix:

- `Jvm::tree_instance_of` keeps its results by class name and type.
  - Classes are only ever added, each with its whole superclass name, so a
    resolved chain never changes.
  - A result that met a class that failed to load is not kept.
- `dynamics_wheels` walks the parts once, with constant class names.
  `stock_diff` and `stock_gearbox` compare a view of the name.
- Every active car runs `dynamics_wheels` on every frame. In game, with 19
  active cars, its part walk cost 0.77 ms per frame. The walk's results
  (clutch grip, stock differentials and gearbox) are now kept with the
  `part_tree_revision` they were computed at. The walk runs again:
  - when that revision changes;
  - after a `dynamics_configure`;
  - every 64 calls, for part fields a script writes directly.
- Parking a car on its lane:
  - `park_chassis` keeps the chassis-local ground point it computed
    (`part_park_contact`).
  - A lane car whose parts have not changed gets only the shift and the
    flags (`part_park_shift`), with the same arithmetic.
  - `part_tree_revision` changes on a part install or detach, a wheel setter
    (`WheelRef`), a physics-dirty mark, and a switch to or from external
    motion. Traffic parks in full again when it changes, when the car
    changes, or when the car leaves its lane.

Validation:

- **Real-time career bench:**
  - park 1.05 to 0.02 ms per frame (8260 shifts and 14 full parks per
    second);
  - traffic tick 1.93 to 0.86 ms;
  - part tree walks 0.60 to 0.35 ms with the single walk, then 0.01 ms with
    the kept walk;
  - about 97 to 113 FPS.
- **Frame-locked career bench:** the 1355 `[bench]` trace lines are identical
  to main.
- **Test suites:** `traffic_runtime`, `vehicle_contacts_runtime`,
  `physics_recovery`, `vm_lookup`, `class_lifetime`, `race_vehicle` and
  `physics_position` pass. `swaybars` fails 8 of 9 cases at
  `tests/test_swaybars.cpp:183` both before and after the change; that
  failure is pre-existing (fixed by #770: the stock cases read a patched
  game).
- **In game, first build (19 active cars, 100 streamed, 2560x1440):**
  - traffic 2.8 to 1.04 ms;
  - the part walk of the active cars still cost 0.77 ms, which led to
    keeping the walk.
  - The frame stays bound by render flush (10.3 ms) and physics sync
    (7.4 ms).
- **In game, with the kept walk (20 active cars, 100 streamed):**
  - part walks 0.77 to 0.09 ms;
  - physics sync 7.4 to 5.4 ms;
  - about 47 to 50 FPS.
  - The main thread is still the limit: render flush 9.0 ms, GPU 6.5 ms.
  - Full parks still run about 480 times per second (0.2 ms per frame,
    worst 2.5 ms). Any spawn's part installs bump the global revision, which
    re-parks every lane car.

Not fixed:

- A script that changes a lane car's part fields directly (not through a
  `WheelRef` setter or an install) takes effect at its next full park. That
  park happens when the car leaves its lane or when anything else bumps the
  revision.
- The race AI's `race_drive_input` (about 16 to 20 us per autonomous car
  per frame) is unchanged.
- `part_tree_revision` is global: a streamed car's spawn re-parks every
  lane car once. A per-car revision would remove that.
- A clutch or flywheel field written directly by a script reaches the drive
  within 64 frames.
- `GameRef.getPos` on a car still parks in full (about 100 us per call); the
  scripts call it about twice per frame.

## Race AI of far cars (#647)

Cause:

- In career (19 active cars: 12 racers, 4 police) the host physics costs
  about 1.2 ms more per frame than in the car selector. Most of that
  scales with the number of AI cars: AI input (+0.37 ms), wheels, the
  batch commit and engine audio.
- `race_drive_input` ran for every autonomous car on every frame, however
  far from the player. Only native traffic has a reduced solver rate
  (`traffic_stride`); racers and police have Java part trees and step at
  the full rate.

Fix:

- `prepare_batch` stores in each AI car's record (`Record::ai_stride`) the
  `traffic_stride` of its distance to the player: 125 Hz beyond
  `kCoarseDistance` (60 m), 60 Hz beyond `kFarDistance` (150 m). This
  covers racers and police, not only native traffic. The next frame's
  `configure_drive` reads it.
- A car at the 125 Hz rate keeps its last `RaceDriveInput` for one frame,
  a car at the 60 Hz rate for three. The next call gets the elapsed time
  since the last one as its `dt`, so the AI's timers keep the same pace.
- A car near the player (stride 1), the player's car and any car without a
  valid last input call the AI every frame, as before.

Validation:

- Frame-locked bench (`--bench-career save/carrer/e-1`, seed 3, recorded
  drive): the `[bench] t=` lines match main exactly (1355 lines). That
  bench has no car at a reduced rate (the racers start about 1.5 km away
  and are not simulated), so it only shows that near cars are unchanged.
- In game, career at 2560x1440 with VSync (19 active cars, 16 at a
  reduced rate, 12 racers, 4 police, 100 streamed cars): AI input
  0.214 ms per frame (worst 0.333), against about 0.37 ms more than the
  car selector before. The frame stays at the VSync limit (60.7 FPS,
  16.2 ms).
- The main thread then spends 5.1 ms in physics sync (collision prepare
  1.3 ms, prepare batch 1.4 ms, feedback 1.3 ms), 7.8 ms in render flush
  and 1.2 ms in traffic, with periodic traffic ticks of 4.6 to 5.6 ms.

Not fixed:

- Wheels, the batch commit, engine audio and feedback still run per frame
  for far cars.
- An AI car switches between the reduced and the full rate when it crosses
  60 m; its input is at most 1/15 s old at that moment.

## Per-frame loops over every part record (#652)

Cause:

- `records` holds one entry per part: about 2000 on the career bench, more
  in game with twelve racers. Each `Record` is large, so each visit is a
  cache miss: on the bench a loop over all of them took 0.07 to 0.085 ms.
- About a dozen per-frame loops on the main thread visited every record to
  keep only the car chassis: race AI peers and the car loop of
  `prepare_batch`, `publish_render_poses`, `pose_steering_wheels`,
  `pose_cockpit_needles`, the engine audio loop and its slide count in
  `finish_physics_frame`, and both loops of `update_traffic_engine_audio`.

Fix:

- `car_records()` returns the chassis records ("car" kind) in `records`'
  iteration order. Every insertion into or erasure from `records` marks
  the list dirty, and it is rebuilt on its next use. Its order is
  therefore always the map's, and the batch order, the AI peers and the
  physics stay identical.
- A loop holds the shared list it started with. A record created inside the
  loop builds a new list and leaves the loop's list intact (records keep
  their addresses in the map).
- `prepare_batch` no longer resets the batch flags of non-car records: only
  cars enter the batch or have those flags set.
- The list is used only on the main thread. Renderer-side loops
  (`part_flame_jets`, `part_car_lights`) still visit every record.

Validation:

- Frame-locked career bench: identical to main (1355 lines).
- Real-time career bench, two runs against two runs before: physics sync
  1.44 and 1.54 ms (was 1.96 and 1.97), prepare batch 0.52 ms (0.73 and
  0.77), engine audio 0.12 and 0.14 ms (0.25 and 0.24), feedback block
  0.44 and 0.49 ms (0.58 and 0.55).

Not fixed:

- `advance_flaps`, `part_car_lights`, `part_flame_jets`, the crush cage
  scan and `commit_batch` still visit every record.
- In game, career at 2560x1440 with VSync (20 active cars, 12 racers,
  100 streamed cars), against the report before: physics sync 3.69 ms
  (3.94), prepare batch 1.17 ms (1.34), AI peers 0.04 ms (0.11), engine
  audio 0.18 ms (0.30), render poses 0.01 ms (0.04); 70.8 FPS, 13.65 ms
  per frame (69.8 FPS, 13.93 ms). The feedback block stays at 1.30 ms
  (1.34): its cost is elsewhere. It is now split in the debug menu
  (force feedback, flaps, render poses, steering wheels and needles,
  driver, pedestrians, particles) to find it.

Force feedback's tyre probes (found with that split):

- In game, `Force feedback` cost 0.68 ms of the block's 1.25 ms. Timers
  around the device call showed it at 0.001 ms: the cost was the
  computation. `SteeringFeedback::update` probed the Magic Formula 360
  times per frame: 120 slip angles per front wheel for its peak (the
  vibration's threshold) and 120 for the full steering moment at the
  reference load (the torque's scale).
- Both results now stay cached across frames. The peaks are probed again
  when their wheel's load moves by more than 2 %, the full moment when the
  smoothed reference load moves by more than 1 %, and either when the tyre
  or the caster trail changes. The torque and vibration differ from the
  exact probe by at most that tolerance's effect on the curve.
- A first attempt moved the device writes to their own thread; it was
  reverted because the device call was not the cost.
- Frame-locked bench identical (1355 lines): the force does not feed the
  physics.

## Crush cage publish spikes (#654)

Cause, from the in-game report after #652 (career, 118 cars in the batch):
`Physics/Sync/Commit batch/Crush cages` reached 2 to 8.6 ms on single frames
after crashes, half of the logged spikes. The cage steps already ran on the
worker pool (#634). `publish_deformation`, which moves every vertex of the
part's collision and render meshes by the cage (three cage probes for each
moved render vertex, for its normal) after copying each render mesh, ran
serially on the host, every 3 substeps for a part's cage and at 20 Hz for a
car's.

Fix:

- `publish_deformations` publishes a frame's cages together: it gathers the
  meshes on the host, copies the render meshes on the worker pool (one job
  per mesh), moves the vertices in chunks of 2048 (`jobs_parallel_for`), then
  hands the results to the nodes and places the children on the host, in the
  former order (parts' cages, then cars'). `publish_deformation` publishes one
  part the same way (the saved damage restore).
- New stats: `Physics/Sync/Commit batch/Crush cages/{Step, Publish}`.

- In game (Tsukuba, one car into a wall), the split showed the step, not
  the publish: `Step` 2.1 to 13.8 ms in spike frames, `Publish` at most
  0.35 ms. Every cage node asked `scene_instances_sample_floor` for the
  floor in every cage step, and that query scans every floor mesh of the
  scene (420 nodes for a chassis cage). The cage's own beams cost 0.7 ms a
  step (an isolated 420-node chassis cage, no floor).
- Each active cage now gets a floor patch (`deformation_floor_patch`,
  `SceneFloorPatch` as the cars' wheels use, #380) over its nodes' box, 3 m
  wider, built on the host before the step and kept across frames while it
  covers the cage within a metre. The nodes query the patch; a query outside
  it falls back to the scene query. Ties between equally high triangles may
  pick another one's normal, as for the wheels.

Validation:

- **Frame-locked career bench**: the 1355 `[bench]` lines are identical. It
  has no crash, so it only shows the rest is unchanged.
- **Crash bench** (`--bench-crash head` and `wall` on Flat): the cars do not
  move on the current main, so it could not measure the cages.
- **In game**: the publish split is measured (above); the floor patch is not
  yet validated.

Not fixed:

- The crash bench's launch no longer moved the cars (works again on main,
  checked in #770).
- The cage's beams still cost about 0.7 ms per 120 Hz cage step on one
  thread: RoR's explicit sub-steps.
- The cage scan still visits every record each frame (0.1 ms).


## Driver pose cost (#662)

In career, `Physics/Sync/Feedback, flaps, poses, particles/Driver` cost 1.1 ms
on every frame, against 0.05 to 0.1 ms in the bench.

Cause: `pose_driver` aims the spine and solves both arms with
`character_aim_bone` and `character_solve_limb`. Each solve rebuilds the
pose (`rebuild` in `src/resources/character.cpp`), and with a clip on the
character each rebuild sampled it again with `clip_sample`, which looks every
bone's track and length donor up by name: about a dozen samples a frame at the
same clip time.

Fix: the character keeps the clip as last sampled over the bind locals, keyed
on the clip, the bind and length skeletons and the clip time. A rebuild at the
same key copies it; the blend and the stored bone locals are applied after, as
before, so the pose is the same.

Validation:

- **Frame-locked career bench**: the 1355 `[bench]` lines are identical.
- **In game** (career, Valo City, 2560x1440): `Driver` went from 1.15 to
  0.06 ms per frame on average, which confirms the clip.

Not fixed:

- Some frames still spend 1.1 to 1.25 ms in `Driver`. Their cause is not
  known; the next step is sub-timers in `pose_driver`.
- Each solve still rebuilds the whole skeleton.

## AI input spikes (#668)

In career, `.../Drive/AI input` averaged 0.55 to 0.63 ms per frame, with
isolated frames of 6.5 to 17.5 ms.

Cause:

- Sub-timers under `AI input` and a temporary per-call log on the career
  bench (real time) showed every slow call was a pursuer's route: a police
  car in `AI_follow` replans every 0.5 s with `pursuit_route`. Over the
  bench, 91 calls above 1 ms, average 6.1 ms, worst 17.5 ms; 85 of them in
  `direct_route` (average 5.6 ms, worst 16.0 ms), the rest in the road query
  (0.8 to 1.9 ms).
- `pursuit_route` built the direct route first on every replan, even when it
  then used the road route. Each of its up to seven obstacle rays
  (`clear_distance`) called `scene_instances_pick`, which collected the whole
  world list again (`scene_instances_collect_root`). That collection cost
  about 6 ms with about 2500 instances, 5 ms of it in the skin palettes of
  about 1000 walker meshes, which a pick does not use. The ray itself was
  unbounded and looked up every instance's matrix again: 0.5 to 1.5 ms.
- The road query (`RoadRoutes::between`, Dijkstra) scanned every edge at each
  node it settled.

Fix:

- `pursuit_route` builds the direct route only on the paths that return it.
- `ScenePicker` (`include/slrr/scene_instances.hpp`) casts several rays
  against one collection of the world. It collects only what a pick tests
  (`collect_pick_root`: the same nodes and meshes as `collect_root`, a
  walker's bind mesh when its palette would build, decided by
  `character_skin_palette_ready` without posing it), keeps each instance's
  matrix and inverse after its first ray, and stops a ray at a maximum
  distance. `clear_distance` gives it the distance its caller compares, plus
  1 m: a nearer mesh is found as before, and a farther one gave a distance
  that compares the same as INFINITY.
- `RoadRoutes` keeps the edges leaving each node in edge order
  (`outgoing_`); the search visits them in the same order, so it finds the
  same routes. Scripts' `findRoute` and `getRouteLength` use the same search.
- New stats under `AI input`: brain lookup, halted check (street and lane
  projections), traffic route (and calls per second), pursuit route (with
  obstacle rays and road query, and calls), enter traffic, following speed,
  lane change, reverse.

Validation:

- Frame-locked career bench: the 1355 `[bench] t=` lines match main. That
  bench replans pursuits (about ten obstacle-ray calls), so the bounded rays
  and the lean collection give the same AI decisions there.
- Real-time career bench, same temporary per-call log: `direct_route` went
  from 5.6 ms average and 16.0 ms worst (85 calls) to 0.85 ms average and
  1.5 ms worst (18 calls); no AI input call above 1.6 ms remained (before:
  91 above 1 ms, worst 17.5 ms). The collection went from 6.2 to 0.4 to 1.1
  ms, the first ray from 0.9 to 0.2 to 0.4 ms.
- In game: not yet validated.

Not fixed:

- A replan still collects the world once (0.4 to 2 ms on the bench) and
  walks its pose tree; several police replanning in the same frame add up.
- Walkers' animation time is no longer advanced by a pursuer's pick (the
  palette is not built); it advances from the next render or pick as before.
- `race_traffic_halted` occasionally takes 0.5 to 0.9 ms for one car.

## Physics tools and stale docs (#770, from #747)

Checked on main `e6ade02e` for #747 §1 and §13.

- **Crash bench.** It launches the cars again: the launch had been fixed by
  later work, not here. Re-run on Flat Test with the Duhen
  (`--game --root game --spawn-car cars/racers/Duhen.rpk:0x6 --bench-map Flat
  --bench-drive 4`, `SLRR_CRASH_LOG=1`); the #576/#582 numbers hold:

  | Hit | Then | Now |
  | --- | --- | --- |
  | Wall at 60 km/h | 26 cm | 101 kJ, 27 cm, radiator crushed 120 mm |
  | Wall at 85 km/h | 70 cm | 212 kJ, 66 cm, radiator torn off |
  | Head-on at 60 km/h | 139-174 kJ, 43-53 cm | 139 / 174 kJ, 38 / 50 cm |

  `wall` and `roll` no longer print `[crash] cannot set up` (they need no
  other car; `src/boot/boot.cpp`).
- **`swaybars` suite** (1 of 9 since #636). Cause: its stock cases read
  `game/`, which carries the patch (openslrr-data), so the "stock" cars
  install the patched bar lists and fail the no-bar check
  (`tests/test_swaybars.cpp`). Fix: the stock cases read the unpatched MWM
  from `SLRR_STOCK_GAME_ROOT`, else `clean/game`, and fail with that message
  when it is missing. The patched case keeps `game/` plus `patch/`.
- **Bar damping on massless wheels.** Wheels with `unsprung` 0 never stored a
  travel rate in `WheelState::speed`, so a bar's damping (#564) read 0 there.
  Now the unlinked ray path keeps the damper's rate (the hard point's
  velocity along the contact normal), and the massless linked path keeps
  its step's travel once it was already on the ground
  (`src/physics/vehicle_dynamics.cpp`). Player cars (linked, with unsprung
  mass) are unchanged.
- **`tests/test_vehicle_dynamics.cpp`** is built and run by
  `scripts/run_save_io_tests.ps1 -Suite vehicle_dynamics`; the "stale, not
  built" entry in #747 was out of date.
- **Docs.** The 120 Hz / 60 Hz substep statements (KNOWLEDGE_BASE,
  ENGINE_CONTRACT, physics-tick), "XPBD cage", "one combined-slip curve",
  the leftover #448 paragraph, driving-model's hardpoint sentence and
  MILESTONES M1 (wall collision player-only, telemetry comparison) now match
  the code. Comparison with original-game telemetry is not a criterion
  (Elias, 2026-12-11).

Validation:

- Compilation: `slrr_host` Release builds.
- Tests: `swaybars` 9/9; `vehicle_dynamics` 99/99, and against main
  (`-BaselineRef HEAD`) the extended
  `anti_roll_damping_resists_the_roll_rate_through_the_tyres` fails on the
  massless cases (closing rate 0) and now passes (868 N of bar damping).
- Bench: the three crash runs above.
- In game: the massless-wheel damping (traffic) is not felt in game.

Re-checks of the other #747 §1 items:

- **#383 wheelspin runaway at 120 Hz: no longer reproduced.**
  `physics_lab --scenario power_oversteer` (40 km/h turn, then full
  throttle): rear slip angle 26.9° at 120 Hz, 25.4° at 1000 Hz, no spin (a
  `physics_lab.exe` built before #770 still spun at 120 Hz, 90°). Burnout
  and skidpad match within 15 %. The GT III (`--gt3`) is rate sensitive:
  20.2° at 120 Hz against 6.5° at 1000 Hz, without spinning. The adaptive
  rate never goes below 250 Hz; 120 Hz is only reached with `--physics-hz`.
  The Lab cars have no scripts (no struts or bars), and the car was not
  driven at 120 Hz in game.
- **"non-finite vehicle contact result": not reproduced.** Four 40 s Valo
  City drives at full traffic density (`--bench-traffic 1`, seeds 1 and 2),
  with kinematic traffic and with `SLRR_TRAFFIC_FULL_PHYSICS=1`: no
  suspended chassis. The message also covers a non-numeric case:
  `pair_overlap` (`src/physics/vehicle_contacts.cpp`) throws it when the
  box test finds an overlap one way and not the other, or when the contact
  point of either order is not finite; which check failed is not printed.
- **Test Track start: the car rolls, as it should.** `Track.enter()` only
  places the player's car (`setMatrix`, `reset`); `controllable` then
  releases it, engine off and in neutral, with no brake. The start
  (189.2, -3.8, -1417) is on a slope of about 0.75 %, steeper than the stock
  tyres' rolling resistance (0.002 to 0.0055 in `Tyre.java`): every car
  rolls at about 0.04 m/s², about 8 m during `TestTrack.enter()`'s 14 s of
  intro texts, into `Exit_Trigger` (193, -4.5, -1427, 3 m). The script then
  opens its modal "Go back to the garage?" dialog, and everything waits for
  an answer. Kept as it is (Elias, 2026-12-11): the rolling is physical and
  the dialog is the map's script. A chassis sleep was tried and dropped as
  unrealistic. The SuperDuty stood on two wheels at that start, not looked
  into.
- **The bench during a map's `enter()`.** While `enter()` sleeps, the
  script pumps the frames (`Thread.sleep`, `Object.wait`) and the bench's
  loop does not run, so a bench on Test Track starts after the intro texts
  whatever its start condition. An earlier commit of this PR changed that
  condition; it had no effect and was reverted.

Not fixed: the non-finite contact's cause.

## Stage A revalidated at 1000 Hz (#782, from #747)

[dynamics-plan](dynamics-plan.md) stage A (brake hold, two frequencies,
long-frame catch-up) predates the 1000 Hz solver and the free-running
physics thread (#380). Checked on main:

- Brake hold: `preapplied_brakes_hold_against_drive_in_both_directions`
  (6 kNm and 1 MNm brakes, forward and reverse, ABS off and on) is in the
  `vehicle_dynamics` suite, which passes 99/99 at 1000 Hz.
- Long frames: realtime benches (`--bench-realtime`, Flat Test, Duhen, full
  throttle 14 s) with a temporary hook (not committed) that slept the main
  loop after a frame. The physics thread keeps stepping the open batch while
  the host stalls, so game time stays on wall time:

  | Injected stall | 100 km/h at | Solver steps/s | Dropped |
  | --- | --- | --- | --- |
  | none | 11.4 s | 1012-1018 | 0 |
  | 40 ms every 10 frames | 11.4 s | 988-1063 | 0 |
  | 90 ms every 30 frames | 11.3 s | 992-1033 | 0 |
  | 250 ms every 60 frames | 11.5 s | 978-1026 | 0 |

  The differences are within the `[bench]` lines' spacing (0.1-0.3 s with
  stalls). Inputs stay those of the last host tick during a stall.

Not covered: a stall of the physics thread itself (it then drops the time
beyond 0.1 s, `PhysicsClock`), native traffic and AI cars, and time warp.

## Props pass through cars (#784, from #747)

Elias, in game: bollards sank into the car and passed through it, with an
odd, late contact, jerky motion and no damage.

Cause: `collide_loose_with_car` (src/resources/part_runtime.cpp) sweeps only
the eight corners of a loose body's box, as 3.5 cm spheres, against the
car's shell meshes; nothing tests the car against the body's faces. That
suits a car panel, but a tall thin map prop hit mid-face was entered until a
corner touched a shell, then thrown out: the jerks. The late impact moved the
car by a few cm/s, far under the 2 m/s damage threshold. And a pair impact's
severity is the car's own speed change (`body_pair_impact`) and its energy
|J|^2 / 2M: against a light prop both are a small fraction of the energy the
hit takes out.

Fix, in `sim_loose_bodies`, for promoted map props (`native_dynamic`) only:
- They meet the chassis OBB with `resolve_swept_vehicle_contact`, as the
  script boxes and spheres of `sim_free_bodies` already did. Car panels keep
  the corner sweep against the shells.
- The impact carries the hit's energy, half the reduced mass times the
  closing speed squared, in the new `Impact::crush_energy`, which
  `damage_chassis` spends instead of the impulse's; its speed is at least the
  wall speed that spends that energy, the closing speed times
  sqrt(m / (m + M)). A prop hit loads the 0.3 m band round its line, never
  the car's whole end. Car-to-car and wall hits are unchanged.

Validation (bench, Duhen, Flat Test, 1000 Hz):

| Case | Before | After |
| --- | --- | --- |
| Bench drive through the 18 m cone slalom, overlap of a cone with the chassis box beyond 2 cm | 3,621 steps, up to 0.97 m | none |
| `--bench-crash wall --crash-at 0,-460` (50 kg bin) at 50 km/h | car speed change 0.52 m/s, no impact | wall speed 2.6 m/s, 3 kJ, bumper dented 13 mm |
| `--crash-at 10,-490` (70 kg hydrant) at 50 km/h | 0.71 m/s, no impact | 3.1 m/s, 5 kJ, dented 15 mm |

A 4 kg cone stays under the threshold (about 0.8 m/s at 50 km/h). The
`vehicle_dynamics` suite passes. In the game, the drawn pose of loose bodies
is not interpolated, but in the free-running mode neither is the cars'
(`free_running_sync` publishes with alpha 1): a realtime bench logged a
cone's drawn position changing on every frame, so the jerks came from the
contact above.

Not fixed: the dents come from the crush members tuned on walls, so a
heavy prop leaves a small dent; car panels and engine blocks that fall off
still use the corner sweep; in-game check by Elias pending.

## Physics Lab as a solver-only tool (#786, from #747)

The Lab's cars are filled in by hand and use no game data or scripts, so
the strut hinges (#450), anti shares (#469), anti-roll bars (#564) and the
wheel-rate assembly printed unchanged there (see the validations of those
issues above). Elias chose to keep it a solver tool rather than give it a
scripted car. [physics-tick](physics-tick.md) now lists what it measures,
what it does not see, and the Flat Test bench to use instead; the header of
`tools/physics_lab.cpp` says the same.

## Physics standalone tests in CI (#790, from #747)

Ten physics tests were built only by hand (each file's header gave a `cl`
line) or through `run_save_io_tests.ps1 -Suite vehicle_dynamics`, although
they need nothing but the `src/physics` sources. `CMakeLists.txt` now
compiles those sources once into `slrr_physics_test_lib` (under
`BUILD_TESTING`) and registers `physics_tick_rate`, `vehicle_dynamics`,
`vehicle_contacts`, `wheel_mount`, `flap_hinge`, `dynamic_response`,
`mass_properties`, `missing_support`, `scene_collision` and `water_load` in
CTest; the CI builds and runs them. Locally all ten pass in 23 s
(`missing_support` 14 s, `vehicle_dynamics` 7 s). The `vehicle_dynamics`
suite of `run_save_io_tests.ps1` still works.

Not in CI: `swaybars` and `nitrous` (they run scripts in the VM), `port_flow`
(VM and the shipped parts; also its intercooler `printf` at
`tests/test_port_flow.cpp:240` has a raw line break in a string literal and
does not compile), `physicsref`, `vehicle_contacts_runtime` and the other
suites that link the full `slrr_host` objects.

## CFG damage as part strength (#793, from #747)

346 stock part CFGs carry `damage <strength>`: lights 0.10 (taillights of
one car 0.15, rally lamps 0.33), mirrors, neons, number plates and
speakers 0.20, rims and tyres 3.0, suspension and engine parts 10.0. The
MWM EXE (StreetLegal_Redline.exe) stores it at part +0x11d8 (handler
0x46CF50). Without the line the part constructor (0x46E320) gives 1.0. Each
impact takes impact × `external_damage` / `damage` from the part's
condition (0x474E09, 0x458AE4). The impact's unit is still unknown.

The host keeps its own impact measures. `PartConfig::damage_scale` divides
the reference strength by the part's positive CFG value. An absent, invalid
or non-positive value leaves the original loss unchanged.

- Lights and windows scale the loss from the hit's speed near them against
  a reference of 0.10. A stock lens is unchanged and a rally
  lamp takes 3.3 times the hit. Windows have no line and keep the host's
  rate.
- A small exterior part with `damage` below the exe's 1.0 is fragile: its
  shell must reach within 8 cm of the body's bounds (mirrors, plates,
  neons, work lights; a speaker or dice inside stay). It loses condition
  like a lens, with no glass, and comes off at zero or when the body under
  it is pushed in past 20 cm, as a light.
- The suspension on chassis slot 121 + corner (as in
  `Chassis.updatevariables`) and the engine block found by `chassis_engine`
  scale the load reaching their mounts against 10.0. Stock parts keep the
  SLRR_rev thresholds of 55 kJ and 240 kJ. A strength of 20 halves the loss
  on that mount. The energy bending the arms and the displacement of the
  chassis hardpoints stay independent of mount strength.

Validation, Flat Test, Duhen, `--bench-crash tbone --crash-aside 1.2`
(the new option moves the parked car along its length, so the bullet car
strikes its side at the mirror, at z −0.65):

- The mirrors are taken as fragile; nothing inside the car is.
- 50 km/h: the hit is 7.8 m/s, 3.6 m/s at the mirror (it sits above the
  load point), and the mirror drops to 0.80.
- 80 km/h: the side is pushed in 23 cm, and the mirror drops to 0.49. Two
  such hits take it off.
- Head-on and offset runs are unchanged: lenses crack and shatter as before.

Repeat on an isolated MWM install, Release, seed 3, 90 km/h head-on.
`SLRR_CRASH_LOG=1` reports the energy before scaling and condition after
each hit. On the first car the front struts took 79.1 kJ each and failed
at stock strength. With `damage 20` on the installed McPherson struts they
retained 0.281. The block took 95.9 kJ. Its mount retained 0.600 with
the stock CFG (no line), 0.800 at 20 and 0.201 at 5. The 50 and 80 km/h
side hits reproduced 0.80 and 0.49 on the mirror in the same build.

Body contacts are boxes, so a mirror only feels hits on the body near it.
Rim and tyre strength do not affect the suspension mount. The
`external_damage` option is not mapped.
The crash runs are automated and headless. Manual play is unverified.

## Loose bodies collide with each other (#336, from #747)

Map props promoted to loose bodies, parts fallen off a car and free
`PhysicsRef` bodies collided with the cars and the scene only: a car
pushing one crate of a stack passed it through the others, a top crate
fell into the bottom one once both were loose, and two thrown boxes went
through each other.

- `sim_body_pairs` (`src/resources/part_runtime.cpp`) runs after the car and
  scene contacts of each solver step. Bodies are sorted along x by their
  swept bounding spheres; a pair whose spheres meet, and of which the step
  advanced at least one, goes through `resolve_swept_vehicle_contact` (the
  chassis OBB contact, 64-sample sweep). A push that leaves a body over
  5 cm/s wakes it; a resting contact keeps its sleep count. Touched bodies
  are published again. Parts fallen off the same car start inside each
  other and skip each other.
- Lane traffic (kinematic, #620) now wakes map props: `prepare_batch` adds a
  wake box of the car's box and where it is a quarter second on, plus
  0.5 m. Against loose and free bodies a lane car answers as a body a
  thousand times heavier and keeps its motion, as in the car pairs; until
  now it was kicked inside the batch like a normal car.
- `GameRef.setState` on a free `PhysicsRef` body gives it the velocities
  (parent frame, as `getVel` returns them); before, the body restarted at
  rest at the new pose. `GameRefState::state_velocity` carries it to the
  next `prepare_batch`.
- A script-created GameRef or GameType could still store a velocity with
  no solver to consume it. On `setState` the host checks the same cached
  positive-mass CFG geometry as native prop promotion and assigns the free
  solver. An older batch cannot overwrite a new launch. A type change
  clears the old shape. The v221 SLRR_rev reference (b4d2b4e,
  `game-type-native.ts` and `game-object.ts`) passes and stores both
  velocities but has no generic contact solver to migrate.

Validation:

| Check | Result |
| --- | --- |
| `physics_recovery`, 15 cases | The native throws a 1 m box at 12 m/s into another. The boxes stay on their respective sides and share momentum (-5.5 and -6.5 m/s). A lane car pushes a free box without losing its own motion. |
| Generic `setState` via the native registry | A positive-mass crate under a rotated parent translates and spins. Mixed, fixed, missing and non-colliding shapes, render nodes and triggers stay put. Changing type removes the moving body. A same-pose relaunch survives an outstanding batch. |
| `vehicle_contacts_runtime`, `vehicle_dynamics` suites | pass |
| Flat Test, Duhen at 50 km/h into the stacked crates (`--crash-at -19.2,-492`) | the front crates push the row behind at 9 m/s and the two levels touch (contacts at 0.92 m); 66 impacts, settled after 2 s, no fault |
| Valo City bench drive, 15 s | 14 loose props against 4 (traffic wakes them); no lane car hit a prop in 30 s; physics 2.59 ms a frame against 2.46 with the change off (one run each) |
| Windows Release rerun after integration | 78 CTest checks and 25 game-data programs passed. The optional Tsukuba map was absent. All 11 threaded and inline scene samples matched through impact. A 26 s Valo City drive ended with 23 cars and two impacts. The Flat Test crate run reproduced 66 impacts. |

### Limits worked after the first pass

- **Props woken by traffic settle again.** A loose prop goes back to
  scenery once it sleeps and no car can reach it; every lane car counted
  with the 40 m settle distance, and in Valo City the props it woke stayed
  loose (14 after 15 s and rising). A lane car now counts with its reach
  plus half a second of travel, twice the time it wakes props ahead:
  4 to 9 loose props over a 30 s drive.
- **Collision sounds.** The map objects' CFG line `material 0 0 <sound>
  500` (Hungarian comment: "sound on collision, from a force of 500") is
  read into `PartConfig::collision_sound` / `collision_force`; cars give the
  same field with three ids and no force (their collision sound). A loose
  prop plays it once a batch for its hardest hit, mass times the speed
  change of one step, from the car, another body or the ground, at most
  every 160 ms. The force is read as over a 100 Hz step (500 is 5 N s, a
  4 kg cone hit at 1.25 m/s): an assumption, the original's unit is not
  known. A speed change under 0.5 m/s is no hit, so the 0.1-0.3 m/s jitter
  of a resting body stays silent. Flat Test at 50 km/h: 114 crate hits,
  7 bin hits, 2 hydrant hits; nothing at rest.
- **Open panels meet the ground, loose and free bodies and other cars.**
  `flap_world_contact` adds the floor under the panel box's corners, the
  boxes of loose and free bodies (map props even when the car woke them;
  parts fallen off the same car are skipped) and other cars' chassis boxes,
  the deepest contact first. A struck body is pushed through
  `RigidBody::contact` against the car's body and woken, and the panel takes
  only its share m / (m + panel mass) of the approach speed and overlap: an
  8 kg cone met by an open Duhen door at 30 km/h tore the door off as a wall
  would. Flat Test, door opened by a temporary switch, cone at x 0: 30 km/h
  throws the cone at 4.4 m/s, 50 km/h at 10.3 m/s, the door stays on; a
  70 kg hydrant at 20 km/h moves at 0.9 m/s and turns the door.

- **The car feels its open panels.** A panel that swings away or tears off
  gives the car the momentum of the hinge's effective mass
  (mass × inertia / r², at most the panel mass) at the approach speed, with
  the hinge restitution; a blocked panel is a rigid point of the car
  (`RigidBody::contact`, the other car taking the opposite impulse). Applied
  on the host, the change broke `vehicle_contacts_runtime`'s side hit (the
  published yaw rate no longer matched the body), so it waits on the record
  (`panel_velocity`, `panel_momentum`) and `prepare_batch` adds it; lane and
  parked cars are not moved. Flat Test, open left door into the end of the
  container wall at 20 km/h: the door is pushed shut and the car loses
  0.12 m/s.
- **The objects' `damage 1000` line.** It is the part `damage <strength>`
  keyword of [EXTERNAL_RESEARCH §4](../research/EXTERNAL_RESEARCH.md)
  (MWM EXE handler 0x46CF50): the condition a part loses per impact is
  divided by it, and a part at zero condition breaks off. In objects.rpk,
  262 objects have 1000, including buildings with massless bodies, and two
  have 10 (a building facade and the traffic light `trlight`). Car parts
  have 0.10 (lights), 0.20 (mirrors), 3.0 (rims, tyres), 10.0 (struts,
  traffic templates). Against a headlight, 1000 is 10,000 times stronger,
  so map objects are effectively never broken. The impact measure's unit
  and what "breaks off" means for a map object are not known, and SLRR_rev
  and slrr-reverse have nothing on it. Damage between props is therefore not
  added.
- **Free PhysicsRef bodies play the sound too** when they are a resource
  body (`PhysicsRef.create`): its object's CFG through `configuration`. Boxes
  and spheres have no CFG and stay silent. Crate crash after the
  refactor: 58 sounds played.

Not fixed: body pairs are boxes, not meshes (a bin is its bounding box;
Elias: not a problem); no damage between loose bodies; panels do not collide with each other; the
blocked-panel case and the panel's ground and other-car contacts were not
exercised on the bench. The drives were automated. Manual play remains unverified.
