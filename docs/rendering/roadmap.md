# Renderer roadmap

State on `main` at `7ef5b1b5` (4 Dec 2026). Every item below was rechecked
against the code (#695), not copied from PR text. The trackers #201
(overhaul), #193 (HDR), #375 (performance) and #186 (Vulkan) are closed; open
rendering limitations are also listed in #44 (sections 3 and 9).

The state comes first, in two lists:

- **Real limitations**: something is missing, wrong, less faithful than the
  original, or not validated. Each is work still to do.
- **Assumed choices**: a deliberate decision, with its reason. They are not
  bugs; reopen one only with a new reason.

The delivered increments of the overhaul (#201) follow as history.

## Delivered since the overhaul increments

- HDR scene target, bloom, GT7 tonemap by default, compact RG11B10F target,
  optional GPU auto exposure, image options in the menu (#598-#609,
  [backend.md](backend.md)).
- Sun acne fix, the driver's shadow on the car, 2K/4K cascades (#595,
  [shadows-ao.md](shadows-ao.md)); street lamps fade in and out (#608,
  [lighting.md](lighting.md)).
- Weather presets, height fog, cloud cover and cloud shadows, fog shafts,
  sun flare (#612, [lighting.md](lighting.md)).
- Draw-call reduction: prop batches per mesh, texture arrays with
  multi-draw indirect, instanced car parts (#613-#631,
  [performance.md](performance.md)).
- Vulkan is the only backend: Direct3D 11 and 12, their shader profiles
  and `--renderer` are removed (#714, [backend.md](backend.md)).
- Render thread split: collection on the game thread, submission on its own
  thread that owns bgfx (#676, #689, #691, [performance.md](performance.md),
  ENGINE_CONTRACT §12).
- The interface gets no post-process: the under-world UI and the previews
  over it draw on the window after the present pass (#697,
  [backend.md](backend.md)).

## Real limitations

### Lights

- [Installed headlights](lighting.md#projected-headlight-patterns-713)
  use the `attH`/`attV` patterns with an estimated projection. The
  original angular mapping is still unknown. Streamed traffic
  has [headlamp and tail glows](lighting.md#traffic-headlamps-and-taillights-713)
  with short road pools. [Reverse and turn signals](lighting.md#turn-and-reverse-lights-746)
  use the authored channels.
- Lamp glass does not follow body dents (a side effect of the #284 lens
  snap).
- Scenery lights: no `lf_*` flares or glow, scenery spots are drawn as omni
  lights, lights do not follow a knocked-over lamp, traffic lamp 0x1D7 is not
  handled.
- [Garage emitters](lighting.md#script-fixtures-746) support narrow cones,
  multiple points and per-light shadows. Rectangle shadows use one central
  projection. Additional points need six free tiles per shadow.
- [Two-sided cards](lighting.md#two-sided-local-receivers-746) receive
  local, vehicle and fixture light on either side. Street lamps retain
  the ground approximation for cutouts.
- [ROC night lighting](lighting.md#work-bay-and-dealer-746) uses inferred
  work strips. The dealer has 15 active fittings and 12 shadow tiles.
- `GroundRef.setFog` near and far are not read; the weather fog density
  replaces them (the colour is used since #612).
- No HDR display output (HDR10, Jzazbz) and no lens dirt.
- [Movie frames](backend.md#movie-frames-746) and previews follow the raw
  interface path (#697), so their colours can differ from the graded world.

### Materials and reflections

- Stock SCX paint uses a dielectric clear coat (#713) and
  [roughness-filtered probes](materials.md#filtered-reflection-faces-746).
  Rectangular fixtures have finite extent. Baked detail remains in
  diffuse textures. The full linear-light pipeline, indirect lighting
  and optional material-format extension remain open (#287).
- No generic emitter authoring (SCX has no light format); outdoor punctual
  sources come from adapters only.
- [Reflection faces](performance.md#reflection-draw-lists-746) reach 300 m.
  The full probe, material and interior matrix still needs visual checks.

### Shadows and AO

- [Skinned casters](shadows-ao.md#interior-and-off-camera-casters-746)
  reach fixtures, point lights and interior daylight. Outdoor sun shadows
  retain the 100 m limit. Scenery lamp tiles remain separate.
- [Headlight and brake shadows](lighting.md#headlight-shadows-283) collect
  props in each beam and fade on tile changes. The atlas holds six beams.
- The sun normal offset (one texel) reaches about 1 m in the farthest 2K
  cascade, so thin far shadows may detach (cost of the #595 acne fix).
- [AO](shadows-ao.md#temporal-ao-746) still has one depth layer. High
  reprojects prior samples. The half-resolution fields need 8.79 MiB
  (14.94 MiB with history) at 2560×1440. Deinterleaving cost more in
  the city drive. Compute and Nsight profiling remain open.
- Pole-shadow scintillation and the glitches on deformed bodies still need
  an in-game check.

### LOD, draws and residency

- [Main-view LOD crossfade](performance.md#map-detail-transitions-746)
  uses the 10 % band. The radius and distance reading is inferred. The
  collection keeps both chain meshes.
- Pedestrians and lamps still draw separately. Fixture, point and
  interior daylight shadows can instance car parts. Missing and placeholder
  prop maps use the white array (#746).
- [Incremental residency](performance.md#incremental-residency-746) skips
  the sweep for pose-only changes. Changed membership still costs a sweep.
- Depth cells take about 54 MB on Valo City.
- Car instancing (fade-in, damage, lights, culling at the screen edge) is not
  validated in game.

### Backend

- One render thread: bgfx creates every resource on its own render thread.
  Since #719 the bgfx fork records offscreen views on up to four worker
  threads, but only with 8 processors or more: on 4 cores the workers made
  the frame slower. In the Valo City drive the frame is bound by the GPU on
  all cores and by the host on 4 cores, so the frame did not get faster; see
  [backend.md](backend.md) #714 and #719.
- Pipelines are still created at their first draw on the render thread. The
  disk cache of #714 makes that a driver lookup from the second launch on;
  the first launch after a driver or shader change compiles them again.
- Resources are still created on the render thread. Since the bgfx fork
  (#717) buffers and textures share 64 MB memory blocks and uploads stay in
  staging chunks, so the drive start spends 33 and 59 ms there (was 106 and
  358 ms on 4 E-cores); see [backend.md](backend.md) #717.
- The `scene_shadow_gpu` `ambient_occlusion` case fails on Vulkan (cause not
  found; it also failed on Direct3D 11 when run alone).

### Weather and effects

- Rain, snow and thunder are stored but have no effect; weather is not saved
  with the career; no game script calls `Weather`.
- Close clouds keep soft edges; fog shafts are subtle; no god rays outside
  fog.
- The sun flare keeps its last visibility when the sun leaves the screen.
- Tyre marks and smoke: the σ longitudinal scale and the mark nominal load
  are assumed, the original's mark width driver is untraced; the smoke colour
  lift, lamp gain and 0.8 m width cap are host constants with no original
  counterpart; no rolling noise; TYRE SMOKE sliders not checked in game.

### Camera and drawn poses

- Traffic, fake-racer and police cfgs keep the stock line. The
  [driving camera](../ui/camera.md) now applies the Config scales, attach
  point and per-view lens behaviour (#746). Without a rear-left wheel it
  estimates the anchor from the body box.
- [Drawn poses](../vehicles/physics-tick.md#drawing-between-ticks-746)
  include the running gear, column and loose bodies. A delayed pedestrian
  job blends on its own clock. The free-running solver draws the latest step.

### Main-thread frame cost

- The game thread walks the world list, applies skip decisions and poses
  the driver. It resolves chassis ownership in the same pass (#746).
  The powered night sample took 0.053 ms for the world snapshot.
- The HUD and button updates reuse unchanged layout and pictures (#746).
  Remaining game-thread work includes `part_lamp_lit`, loader
  slices, GC finalizers, occlusion and physics spikes, window pump spikes,
  occasional 1.1-1.25 ms `Driver` frames (separate timers added in #746,
  spike not reproduced).
- Entering the city: no frame of 100 ms or more on all cores; on four
  efficiency cores frames of 0.10-0.18 s (#699, #701, #703, #705: was
  0.4-0.5 s then two frames of 0.15-0.25 s, and 0.71 s then 0.41 s). Left:
  the render thread creating the new meshes and textures in the next
  `bgfx::frame` (about 60 ms), and the rest of the first traffic tick on four
  efficiency cores (about 53 ms; its part masses went from about 31 ms to
  4 ms in #707, its lazy collision prepare from 28 ms to none in #709). On four efficiency cores, a present-wait spike of 140-250 ms
  in the first second of driving, and the submission thread competes for
  cores (the frame gains 8-12 % only, against 23-29 % on all cores).
- [Off-camera walker palettes](shadows-ao.md#interior-and-off-camera-casters-746)
  are collected before the reflection and shadow passes.
- [Shell placements](performance.md#moving-ground-shells-746) stay fixed
  for the lifetime of the submitted frame.
- `clear_scene` and SCX garage parts upload or destroy on the game thread
  after waiting for the submission (only before the main loop).
- [Garage and menu replay](performance.md#garage-dealer-and-menu-replay-746)
  covers the paint strip, dealer and movie backdrop. The game thread pumps
  the movie and passes a snapshot to submission.
- The worker pool keeps one worker per processor minus one beside the
  dedicated threads; #691 is untested on a real four-core machine.

### Validation gaps

- `scene_shadow_gpu` has not run since #676; `scenery_lights` test 3 failed
  on the patched game folder when last recorded (#608).
- The [preview priority test](../ui/notes.md#osd-plates-over-preview-cameras-348)
  covers the garage parts strip, catalog, inset, and dialog order (#746).
- Not reported in game: free camera, F1 views and blends, shake at speed;
  night glow validated in game only, not by capture.
- No matched baseline scenes for dealer, garage and addon maps; cascade
  motion not validated on alpha foliage, moving casters and low sun.

## Assumed choices

| Choice | Reason | Source |
|---|---|---|
| One frame of display latency: the submission of frame N overlaps the game update of N+1; no option to submit on the game thread | Frame rate (bench 10.5 → 7.7 ms); one code path | Elias, 2026-12-03; [performance.md](performance.md) #676 |
| Variant B: collection N+1 waits for submission N, so backend members are not double-buffered; pool workers read the live LOD view | Same main-thread time as full double buffering with far less churn; full double buffering can come later | [performance.md](performance.md) #676 step 2b |
| The first frame after the debug menu opens draws no menu; the first tooltip is one frame late | ImGui is built in the collection and drawn by the submission | [performance.md](performance.md) #676 step 1g |
| Vulkan only; no Direct3D 11 or 12 fallback | Direct3D 11 cannot create resources or record commands on several threads; Vulkan can, and bgfx's Vulkan backend measured faster on the GPU than its Direct3D 12 one | Elias, 2026-12-04 (#714); [backend.md](backend.md) |
| Lighting stays in gamma space | The map and garage light colours were tuned in gamma; linear lighting would need them re-tuned | [backend.md](backend.md) #600 |
| GT7 tonemap by default; Assetto Corsa presets kept but look washed out; neutral grade | Elias's pick after comparing modes | Elias, 2026-12-02; [backend.md](backend.md) |
| HDR values above 1 survive until the present pass | Bloom and the tonemap need them | [backend.md](backend.md) #598 |
| The interface gets no post-process: the under-world UI, and the 3D previews and world inset drawn over it, go to the window raw | The interface must look as authored | Elias, 2026-12-04 (#697); [backend.md](backend.md) |
| Auto exposure off by default | Elias wants it off (at night it sits on its 1.8 limit) | Elias, 2026-12-04; [backend.md](backend.md) #605 |
| No post-process volumes or per-camera settings; no HDR display output | Volumes judged overkill; no HDR monitor to test (#605, #606 parked) | Elias, 2026-12-02 |
| Light budgets: 16 car lights (the street-lamp share shrinks so the array keeps 64), 12 garage fixtures, at most 6 shadowed lamps with 2 per object by default | The light array holds 64 entries and the lamp shadow atlas 8 slots; two shadows per object picked in game | Elias (#608); [lighting.md](lighting.md) |
| City buildings cast no lamp shadow | It would cost the building's whole mesh per lamp | `bgfx_shadows.cpp` |
| Pedestrians cast sun shadows from the main view's palettes only | Building palettes for off-screen walkers costs CPU | `bgfx_shadows.cpp` (#230) |
| Far cascades redraw on alternate frames while moving | Frame cost (#361); a far tile may hold casters one frame old | [shadows-ao.md](shadows-ao.md) |
| 3 s sky crossfade that reads two shadow atlases | A sun step moves the shadows smoothly (#371) | [shadows-ao.md](shadows-ao.md) |
| Facade lights switch on at 18:30 | User request | [lighting.md](lighting.md) |
| `Camera.setFog` colour replaced by the day and twilight sky colour | The fog follows the dynamic sky | Elias, 2026-12-04; [natives.md](../scripting/natives.md) |
| No fog on the GPS map, previews and reflection faces; particles get plain fog without shafts | Those views "look from elsewhere" than the driving view | [lighting.md](lighting.md) #612 |
| OptionsDialog High/Ultra still ask for six lamp shadows | OptionsDialog is not edited (it will be removed); the host options decide | [backend.md](backend.md) #609 |
| No per-car static merging; damaged, cracked, lamp and occupant parts stay single draws | A merge would be rebuilt on tuning, damage and flaps for a few hundred draws; those parts have per-part uniforms | [performance.md](performance.md) #625 |
| Skid marks lifted 1 cm (the original uses 4 cm) | 4 cm floats above this renderer's flat quads | [vehicles/notes.md](../vehicles/notes.md) |
| Scripts, the GPS and physics read the ticked pose; only drawing blends | Simulation and scripts stay on the fixed tick; only drawing depends on the display rate | `part_runtime.cpp` |
| A script camera that is not on the driven car (the stock TV view) leaves F1-F9 to the script | The stock script handles those keys for its own camera (F3 returns to the follow camera) | [ui/notes.md](../ui/notes.md) |
| Generated trees ship as assets in `patch`; regenerating them needs Node (`tools/tree_gen`) | Regeneration is rare, so the build needs no Node | [performance.md](performance.md) #613 |

## Next candidates

In the order the recent work points to; none is scheduled yet.
The engine-wide performance plan (hitches, threads, physics, traffic) is
in [planning/performance-roadmap.md](../planning/performance-roadmap.md)
(#713); item 1 below is its first candidate.

1. Game-thread cost left by #676: the city-entry frame, the e4 present-wait
   spike, the night chassis lookup, HUD and OSD sync, GC finalizers.
2. Weather, second step: rain, snow and thunder, weather in the career save,
   a script that uses `Weather`.
3. Check [reverse and indicator lights](lighting.md#turn-and-reverse-lights-746)
   on additional car packs.
4. Check the CFG LOD radius convention against the original engine.
5. Pedestrians in the lamp, fixture and reflection passes.
6. Multithreaded Vulkan in the bgfx fork (#717, Elias, 2026-12-04): memory
   sub-allocation and staging chunks (#717), parallel recording of offscreen
   views (#719, which covers the world: it is drawn into the HDR scene
   target, an offscreen view, and about 90 % of the frame's draws are
   recorded by workers), DXGI presentation on Windows (#729), smaller
   uniform blocks and a descriptor set cache (#733) and the pipelines built
   at load (#737) are merged. Left: resource creation on workers, and the
   render thread helping record the chunks it waits for (about 1 ms a
   frame). The plan is in [backend.md](backend.md) #714, #717, #719 and
   #729.
7. AO on layered geometry and moving receivers without velocity data.

## Delivered increments of the overhaul (#201)

These sections are history: they describe each increment when it landed. The
state above supersedes their "still open" remarks.

### First increment: coherent shadow reception

Previously vehicles received sunlight without sampling the map shadow, while
world reflection-capture views explicitly skipped shadow reception. Scenery and
vehicles now share one visibility function and CPU binding contract. Captured
world meshes and prop batches receive the same field as the main camera.
The existing garage shadow field identifies its local source; its occlusion
attenuates that lamp, not unrelated sunlight. Ambient/environment illumination
is preserved. Preview and emissive vehicle draws opt out; vehicle receivers do
not sample the separate car-depth map containing themselves.

The GPU regression uses a controlled depth field to isolate receiver behavior.
It verifies actual production shader output, including view 72 used for
reflection captures, not only program linkage. The city smoke exercises the
normal game path but is not a complete before/after visual or FPS comparison.

### Second increment: radial cascades and continuous sun updates

Outdoor shadows now use four camera-centred radii: 32, 100, 320 and 1,000 m.
A 4096-square D32F atlas contains four 2048-square tiles (64 MiB depth payload,
compared with 16 MiB for the prior outdoor map). The last 15% of each inner
radius crossfades to the next, and the outer shadow fades over 900-1,000 m.
Receiver filtering samples the selected level and its neighbour; bias is
expressed as 2 cm along the light depth plus the receiver-plane correction.

The light-space basis is independent of camera orientation. Its X/Y translation
snaps to tile texels, and the sun projection is refreshed every frame, replacing
the old eight-metre/angular cache gates. This removes those particular temporal
thresholds; complete motion/shimmer validation is still required in game.
These are radial distance cascades, not tightly fitted camera-frustum splits.

Shadow frusta collect/upload off-camera scenery casters. Their mesh cache entries
survive into the following frame to avoid upload churn and are released after
leaving shadow/main-view usage (with one frame of retirement overlap). Vehicle
casters still use the separate nearby vehicle-depth path; this increment does
not add distant cars or skinned pedestrians to the scenery atlas. Garage local
shadows retain their single map. The later scene-intent increment removes the
stock-ground format requirement for scripted exterior scenes. A 1 km receiver
range does not guarantee geometry streaming at that distance.

GPU tests cover distinct atlas tiles, radial selection at 10/70/220/700 m,
blend values, final fade and sub-texel camera stability/small sun changes.
A city smoke and captures exercise production submission. Four refreshed passes
increase CPU submission/collection work; see the validation evidence for measured
cost. They must not be described as a free quality/performance improvement.

### Third increment: CPU work and texture filtering

The cascade implementation now collects outer candidates once, skips unused
character palette completion and filters render-space bounds for each level.
Cached depth groups merge contiguous opaque index ranges across material
changes; cutout settings and transparent holes retain their boundaries. None of
these optimizations lowers the four cascade radii or their update frequency.

The comparison footprint is now a symmetric nine-tap tent to reduce thin-caster
aliasing. GPU tests include a one-texel stripe shifted across the footprint;
this does not establish that every reported temporal shimmer is resolved.

Anisotropic world-texture filtering is exposed in the patched video menu and
debug overlay, off/hardware maximum, default on, persisted through the existing
host options file. It is separate from shadow comparison filtering. See
scripting/natives.md for index 6 and assets/validation/shadow-performance-filtering.txt
for tests and measurements. Previous timing numbers remain historical evidence,
not the current performance claim.

### Stationary moving-sun edge follow-up

The user confirmed that stopping the clock stops the remaining shimmer. A
stationary far-origin numeric sequence reproduced almost a one-texel grid jump
from tiny sun changes. A nearby floating origin reduces that discontinuity;
caster model transforms and receiver coordinates now use the same origin. A
separate depth vertex shader avoids combined-MVP cancellation of large world
positions. Camera travel can rebase the origin on a common multiple of all
cascade texel sizes, preserving grid phase.

Comparison sampling also replaces raw interpolated-depth thresholding for the
nearby vehicle shadow. Exact unchanged-state atlas reuse avoids redundant draws
when matrices, origin and caster records agree, while any small sun/caster change
invalidates it. Real-map and pixel/projection regressions cover these contracts.
The user confirmed the fix on the reported stationary view. This is not a
complete moving-camera/asset acceptance. See
assets/validation/shadow-origin-stability.txt for evidence.

### Scene intent instead of stock terrain detection

The host forwards the existing Scene.java `internalScene` field to the scene
layer. Exterior sunlight, procedural sky and cascades no longer require a
registered stock ground-prop package. The shadow pass reads the root-scoped scene
light directly, so an ordinary SCX-only addon or a dealer is eligible even when
no ground is visible in the main view. Hidden/inventory/unrelated light roots
remain excluded by the existing light traversal.

An interior remains interior even when its script creates a skydome. Car previews
opt out of outdoor lighting. Callers with no section metadata retain the prior
ground-prop detection fallback; resources/scene transitions reset that metadata.
No Java patch or resource-format change is required. This increment does not
replace the garage's approximate neon emitter or add real interior/headlight
emitters. Actual dealer/addon assets still need visual acceptance.

### Dealer and garage follow-up after the scene-intent retest

Real CarMarket inherits an unassigned `internalScene` int, absent from the sparse
host field map. It does create `sun` through Scene.addSceneElements. The host now
recognizes that live sun parented to the selected world when explicit interior
metadata is absent; explicit `internalScene=1` still wins. This closes the gap
missed by the earlier fixture which explicitly assigned zero.

Garage.java deliberately disables the sun and instances a directional neon.
The garage map was active, but its visibility only attenuated a small added
point-light approximation; the fallback floor lighting remained unshadowed.
Garage world meshes now use their authored directional light, and its map
attenuates that direct source. The old duplicate point contribution is removed
from garage world/vehicle draws. Non-terrain furniture also casts; the room shell
stays a receiver so its ceiling does not blanket the room.

This remains one approximate 10 m orthographic bay map anchored above the
origin, not a complete real interior-emitter system. Multiple fixtures, complete
room geometry occlusion and generic interior metadata remain outstanding.

Validation now uses an isolated physical directory tree containing all resource
packs. The older junction-based benchmark root skipped nested packs during
open_all; its city runs were useful smoke checks but did not validate garage or
dealer light creation. Record this limitation when interpreting old evidence.

### Addon cascade coverage: decoded ground bounds

Drag Track's assembled POLY mesh had 71,008 vertices but an all-zero bounding
box. The cascade culler treated the entire map as a point at its origin, so
camera travel could remove it from a shadow level. This looked like a short
shadow draw distance despite the 1 km outer radius.

Compute the ground render bounds from its decoded metre-space positions once
at loading time. This fixes the shared POLY path without changing cascade range,
resolution or culling policy. A real Drag Track regression checks the bounds
against every vertex and inclusion in all four volumes at the reported map's
start region. The addon case is skipped when those optional assets are absent.
In-game acceptance at the user's reported views remains separate from those
asset/GPU checks. Large monolithic addon meshes can now correctly participate
in more passes; this is a correctness fix, not a measured performance gain.

### Real garage caster/receiver follow-up

A subsequent user retest still appeared to show only baked shadows. The previous
pixel tests proved visibility reception but not the complete real room. The bay
pass excluded every ground-POLY instance (including built-in interior geometry)
and used a fixed 20 m footprint, while the first stock room spans about 37 m.
Its legacy distance/UV fade also relit edges inside that footprint.

Fit the orthographic footprint to transformed room bounds plus a margin. Include
room POLY geometry: the existing near plane rejects ceiling geometry above the
emitter without removing legitimate room casters. Disable receiver distance/UV
fading for this fitted interior field (zero distance), keeping projection/tap
bounds. Directional neon ambient remains authored; this does not implement
multiple physical interior fixtures or replace baked detail in source textures.

New regression uses actual garage shell, furniture and floor triangles. With
textures held fixed, it compares shadow-enabled/disabled floor pixels and then
moves the furniture mesh, proving dynamic coverage. A wider real-script on/off
capture confirms floor shadows beneath furniture. Temporary camera/capture
instrumentation is removed from the production executable.

### First real positional source: interior point light

The user validated floor shadows but reported missing wall shadows, then requested
starting real light sources. A production vehicle-depth test under a deliberately
chosen sun angle shadows a vertical wall (4,456 pixels). This rejects a general
floor-only receiver restriction; it does not certify the user's exact outdoor
parking/sun configuration. The legacy garage neon pointed straight down, leaving
vertical walls on ambient fill with no direct source for their shadows to occlude.

`PointLight` now provides a common renderer record: owner, render-space position,
colour, intensity, range, ambient and a shadow flag. The first adapter converts
the existing garage neon into one punctual source. It retains its owner/colour,
uses a local 3.3 m anchor, intensity 18, range 32 m and 15% of the authored ambient.
This is a deliberate compatibility policy; actual ceiling fixture placement and
native/script authoring for new point/spot lights are not implemented yet.

Six 512-square perspective faces share a 1536x1024 D32F atlas (6 MiB versus the
previous interior map's 16 MiB). Light-relative caster transforms, dominant-face
comparison and four filtered taps support walls/floors/ceilings. View 64 is
reserved/reordered before world views so the sixth face is available in-frame.
The source has inverse-square falloff and a smooth radial cutoff. Its direct
light and vehicle highlights share visibility with captured scenery. The old
fixed/directional contribution is suppressed on the migrated interior path;
ambient is explicit and source-texture baked detail remains.

Cache reuse needs unchanged projection/caster state. Moving a light/caster or
changing geometry/range updates depth. Colour/intensity changes only update
shading. Scope/lifetime, option toggles and invalid-light values are tested.
Same-frame GPU tests cover every face, lateral blocker removal, a reflection
view, colour/intensity/range and exact depth reuse. Real garage geometry tests
continue to move furniture over actual floor materials. Game captures with a
source moved 3 m show the lighting/shadow/highlight response; the first source
leaves distant parts of the room darker. More lamps and visual tuning remain.

### Interior directional daylight and alpha windows

A separate directional sun now coexists with the first interior point source.
It follows the continuous clock, adds direct diffuse/specular light and keeps
ambient separate from the sky. A 1024-square depth field covers the room and is
shared by scenery, vehicles and captured scenery. The legacy `ablak` window
section supplies actual triangles/UVs and its alpha mask; frames/opaque shell,
roof and interior objects remain occluders. Coplanar shell masking is limited to
8 cm, one texture and 32 window triangles. This is alpha coverage, not physical
glass transmission or automatic support for arbitrary addon window materials.

GPU tests using the real garage show sunlight changes when only the clock
changes; replacing window alpha with an opaque mask blocks the corresponding
light. Flare ghosts/rays use camera-to-sun visibility from the same field; tests
cover visible glass versus blocked roof/frame. See
[interior-directional-sun.txt](../../assets/validation/interior-directional-sun.txt).
Stock g1 fixture placement and explicit white tube emission are implemented below.

### Stock garage ceiling fixtures

The g1 garage's nine paired fittings now drive nine neutral-white broad downward
sources. Positions are recovered from connected tube geometry, transformed with
the instance, rather than a central guessed anchor. Only the white tube faces
become self-illuminated; the existing texture and UVs stay intact. A bounded
12-tile, 12 MiB atlas uses one projection per fitting, cached while geometry and
sources are unchanged. Direct light/specular and captured scenery share the
same fixture visibility. Daylight remains a separate source/field.

Real-asset GPU tests cover all nine sources individually, occlusion, moved source,
exact depth reuse, reflection-view equality, rooted lifetime/option gating and
white tube pixels with lighting disabled. An isolated game capture was inspected:
white paired tubes align with the fittings and light reaches the surrounding
walls/floor. See [neon-fixture-placement.txt](../../assets/validation/neon-fixture-placement.txt).
A follow-up corrects grazing-angle fixture shadow acne: four texel-aligned
comparisons use the receiver's projected plane depth rather than one shared
reference for a hardware PCF footprint. A vehicle-panel regression goes from
9,724 affected pixels to zero; actual object occlusion remains covered. See
[fixture-shadow-receiver-plane.txt](../../assets/validation/fixture-shadow-receiver-plane.txt).
Other garage models still need explicit emitter metadata/adapters; this does not
claim a generic SCX authoring format, calibrated photometry or area-light softness.

### Interior seams, wall reception and probe occupants

Interior sunlight now requires projected alpha-window coverage as well as depth
visibility. The aperture field stores window depth/transmission, rejecting
windows behind a receiver and preventing shell seams from admitting sunlight.
The sun also uses aligned receiver-plane comparisons with a small residual bias.
Physical world positions are separate from the legacy normal-offset shadow
coordinates. Isolated captures confirm the highlighted corner/roof lines disappear
with direct window light and neon lighting retained.

Environment captures exclude vehicle-owned/attached subtrees, including seated
occupants, while independent pedestrians remain eligible. The main-view occupant
is preserved. A dedicated fixture-light test projects a vehicle shadow onto a
vertical wall and removes it by moving the blocker away. With high ceiling lamps,
a car farther from a wall may physically cast only onto the floor; no global
wall decal is substituted. See
[interior-seams-occupants.txt](../../assets/validation/interior-seams-occupants.txt).

### Ambient occlusion and quality controls (#193 / #201)

Main-view HBAO and GTAO are selectable in Video Options and debug Renderer,
with low/medium/high sampling tiers, strength and radius. A camera-matched
single-sample depth prepass drives stable spatial horizon sampling and bilateral
filtering/upsampling; AO attenuates indirect diffuse only. Off is the default.
This increment does not implement HDR, temporal AO, bent normals or the remaining
post-processing backlog. Reflections/previews/UI do not reuse the main AO field.

Shadow quality selects depth resolutions; sharp/soft/very-soft edge filters are
independent. Resizing invalidates cached depths; changing filtering reuses them.
The patched Java source and rebuilt TUFA container expose and persist all controls.
GPU tests verify flat planes, contact occlusion, method differences, all tiers,
indirect-only application, resize/off cleanup, changed shadow pixels and cache reuse.
Isolated garage captures and the Options layout were inspected; a representative
hardware/FPS comparison and the reported deformed-body artifacts still need broader
in-game validation. See [ao-shadow-options.txt](../../assets/validation/ao-shadow-options.txt).

### Still outstanding (23 Nov 2026)

Superseded by the state at the top of this document.

Scene.java was inspected: it selects discrete sky/light/fog/environment presets
and skips exterior sunlight setup for internalScene. No Java workaround is
needed for the receiver defects fixed here; the OptionsDialog patch ships the new graphics controls.

### Validation contract

Use copies of game data/saves for diagnostic runs. Report build, pixel tests,
manual visuals and timing separately. Do not close #201 on the strength of one
increment or turn an unvalidated screenshot into a compatibility claim.

### Continuous shadow edges

Fixture/interior sunlight Sharp retains anti-aliasing instead of exposing one
nearest depth texel. Very Soft now follows the fractional texel position with
a 4x4 tent, retaining receiver-plane depth correction and atlas isolation.
The regression previously had only two coverage values and an RGB jump of 78
when moving an edge in 1/32-texel increments; the corrected Sharp/Soft/Very Soft
paths have 11/14/7 values and maximum jumps 6/3/3 respectively. Contact shadows,
vertical receivers, AO isolation and cached depths remain covered. This changes
comparison filtering, not emitter positions or simulated volumetric beams.

### Outdoor banding and distant AO receivers

The reported large road stripes reproduce with AO disabled and disappear with
map shadows disabled. Outdoor PCF had one depth reference across a wide
footprint and a slope estimate with an absolute determinant threshold; this
created self-shadow moire on roads. Aligned, receiver-plane comparisons now
cover the full filter footprint, with continuous fractional weights and atlas
isolation. Only the blend region samples an adjacent cascade. Shadow coverage
and distance settings are unchanged. A production GPU test shades an inclined
receiver that is its own only caster: the old Soft filter darkens RGB sum
534 to 384; all corrected filters retain 534.

A separate AO test extends a plane to 1.5 km with a 5 cm camera near plane.
GTAO previously falsely darkened 1,396 of 6,640 visible pixels. Reversed-Z
camera depth and tangent-hemisphere rejection reduce that to 10 pixels in high
quality; medium/low have zero. HBAO has 37/6,640 at high and zero at lower tiers.
Contact occlusion and instanced props remain covered. These are numerical
regressions, not a claim of full GI or temporally accumulated AO. See
[ao-road-banding/README.md](../../assets/validation/ao-road-banding/README.md).

### Pedestrian sun shadows (#230)

Skinned characters were excluded from every shadow pass, so pedestrians had no
ground contact apart from AO. The outdoor cascades now draw visible characters
within 100 m with the existing skinned depth program, using the same origin
rebase as other casters. The atlas cache includes a bone-palette hash, so
animation redraws it. Off-screen characters, point-light and interior-daylight
fields, and the separate nearby car-depth map are unchanged. Characters now
also receive their own shadow; receiver-plane bias is expected to keep that
free of acne, which needs in-game confirmation.
