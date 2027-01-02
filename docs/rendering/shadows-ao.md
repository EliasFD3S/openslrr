# Rendering notes: shadows and ambient occlusion

Shadow cascades and receivers, pedestrian and lamp shadows, and AO.
Contract: [contract.md](contract.md#shadows).

## Shadow projection on visible surfaces (#713)

Formerly every participating fragment projected an unshifted and
normal-offset position for all four cascades. Crossfades repeated
that work for the previous sun. Differentiating a projection chosen
per pixel would pick up the change of tile across a pixel quad.
Instead, the shader differentiates the absolute surface once, ahead
of fade and alpha tests. Each selected orthographic matrix maps
those vectors without its translation. The camera radius selects a
single level plus the next only over the outer 15% of a transition.

The projection keeps the receiver's 20:1 slope limit, 2 cm bias,
grazing offset, comparison taps and final distance fade. Floating point
rounding can change a shadow edge. A GPU test covers opposite receiver
slopes on neighbouring tiles at all three filter widths. It also checks
a half-blend between two sun directions and the case where the previous
atlas fails to cover the primary receiver.

After resolving a two-sided card's sun-facing normal, a mesh with zero
direct cosine skips the outdoor comparison taps, car-depth field and
smoke shadow. Ambient and local contributions still apply. Vehicle paint
keeps visibility even at grazing angles for its separate specular path.
In alternating Valo City replays the world pass went from 3.80 ms to
3.29–3.30 ms with selected projection and 3.20–3.21 ms with the
zero-cosine skip. These are 1080p daytime averages over seconds 16–60
on an RTX 4060 Laptop GPU.

## Vehicle contact on the road (#713)

Traffic beyond the moving sun tile, or in an unlit street at night,
could look detached from the road. With outdoor dynamic lighting and
shadows enabled, the main ground mesh now receives soft underbody and
tyre contact shading. This works with screen-space AO off. It uses the
existing SCX bounds, fitted tyres and suspension poses. It does not
replace the directional, street-lamp or headlight shadow maps.

The host matches [drawn car poses](../vehicles/notes.md#vehicle-footprints-for-ground-shading-713)
to visible primary meshes. It fades out overturned and distant cars.
The nearest 64 fit into two 32-bit masks, fading to zero at the first
omitted car or 115 m. The per-frame light texture carries each oriented
box and four tyre bottoms plus X and Z masks over repeating 2 m intervals.
The shader checks the exact chassis-relative coordinates, so cells
repeated 256 m away cannot shade each other.

Only the primary view samples these rows. A steep face is excluded,
and the underside fades out over a drop of 1.35 m. This is approximate
contact on ground polygons. A drivable mesh stored as a standalone prop
does not receive it. Previews, vehicle materials and reflection captures
are unchanged.

The GPU fixture checks separate road levels, fading, the last bit in the
mask, wraparound, and a rotated off-centre chassis with an outboard tyre
on a banked road with no local lights. The camera looks down onto the
bank so multiple samples fall on the tyre even on SwiftShader. At the
street-level angle a pixel could span the entire contact patch.
Real city captures by day and night show the effect under the approaching
taxi and more distant traffic.

The moving vehicle depth map spans 28 m. Outside it, cars kept tyre
contact but lost their directional shadows. During daylight the renderer
projects the chassis box along the same held sun direction onto the plane
through the tyre bottoms. A spare texel per car holds the ray slope in
chassis space, half the projected box height and the contact margin.
The X and Z masks include the displacement and the receiver height
allowance. No new pass, sampler or physics query is needed.

The ground shader tests the swept rectangle along the two chassis axes
and perpendicular to the ray. It weights the result by the vehicle fade
and the uncovered fraction of the depth map, including the near and far
clip planes. A footprint can fill gaps at those planes. Existing depth
occlusion always survives, even if the only vehicle with a footprint is
elsewhere. The strongest overlapping silhouette affects only direct
sunlight. The original contact multiplier still applies after lighting.

This approximation uses 90% of the roof height and limits the displacement
to 4 m. It fades at low sun angles and on receivers more than 12 cm from
the tyre plane, reaching zero at 35 cm to avoid other road levels. Sharp
changes of gradient can shorten the shadow. Individual mirrors, panels
and wheel shapes remain the responsibility of the near depth map.
The banked-road GPU fixture checks the map handoff, reversed sun, fading,
separate road levels, grid wraparound and unchanged ambient contact.
It also fills the near tile with depth to check the clip planes. An
unrelated car left this tile unchanged on the RTX 4060 Laptop GPU and
SwiftShader. Both measured 112, 71 and 30 at the same lit, half-covered
and projected samples on the bank.

Four 1920 × 1080 daylight drives recorded the same 61
simulation samples in Valo City. After 900 of 3600 frames, the world
pass took 2.70–2.76 ms before projection and 2.73–2.75 ms with it.
Throughput stayed within 149–151 frames/s.

## Opaque sun casters and depth cells (#713)

The opaque scenery groups in a sun cascade used to run the same program
as cutouts. They now use the depth-only cell program with the original
position stream, floating origin, index ranges and coverage state. The
separate cutout path still samples the authored alpha channel. The
skinned and interior aperture passes keep their existing shaders.

The static cell builder remaps only vertices used by opaque groups.
The depth pass reads positions alone. Where SCX splits a position at
a texture, normal or material seam, `weld_depth_positions` keeps the
first occurrence with those exact three float bit patterns. The
per-mesh remap runs before placement transforms and preserves triangle
order, winding and repeated faces. The textured mesh is untouched.

A cell with up to 65,535 unique placed vertices stores 16-bit indices and leaves
the restart value unused. Each 256 m cell can emit several buffers, split
between whole placements. Only a single placement larger than the limit
needs 32-bit indices. Both paths keep 32-bit draw counts. The upload
budget counts the actual bytes and permits a single oversized cell to
progress by itself. [Moving or replacing a ground shell](performance.md#moving-ground-shells-746)
invalidates the buffers, including a bake still in progress.

On the Valo City drive the same 497 meshes kept 13,845,504 indices
across 390 cells. Narrow indices alone reduced the buffers from
110.5 to 86.9 MiB. Joining seams reduced the placed position count
from 5,037,025 to 2,739,842 and let 389 cells use narrow indices.
The buffers used 58.5 MiB before the placement split. With movable
meshes in the ordinary batches, the new grid uses 54.6 MiB in 135
buffers of positions and as many buffers of 16-bit indices. A promoted
prop invalidates the cached sun draw list without rebuilding the city.
The mesh test checks the bits
of every referenced position, invalid indices and the 65,535 boundary.
The real city readback with sun, AO and six cube
faces matched the full-range reference and worker submission matched
serial submission.

## Sun shadow filter cost (#713)

The 4 by 4 soft filter used to evaluate both axes of a cubic basis for
every tap. `shadowAxisWeights` now computes four weights once per axis
from the sub-texel phase. The shader also clamps four coordinates per
axis to the atlas tile. Each of the 16 samples still has its own
receiver-plane depth adjustment. The wide tent, cubic blend, previous
atlas and cascade transition use the same kernels as before.

## Shared shadow receivers (#201, first increment)

- `src/render/bgfx_lighting.cpp:LibBgfxBackend::bind_scene_shadow` binds the
  same field for scenery, vehicles and world reflection captures. Vehicle stage
  5 avoids the cubemap at stage 4. The source tag distinguishes the sunlight
  field from the existing garage-lamp field.
- `shaders/scene_shadow.sh` shares filtering/bias/fade across the mesh and
  vehicle shaders; only the associated direct light is attenuated. Ambient,
  environment reflection, emissive lamps and previews retain their own policy.
- `tests/test_scene_shadow_gpu.cpp` measures real D3D11 pixels: shadowed/lit
  receivers, disabled field, preview/emission isolation, capture-view parity and
  local-shadow isolation from sunlight. It does not validate full cubemap
  composition, cascades, addon light discovery or complete garage behavior.
- See rendering/roadmap.md and assets/validation/scene-shadow-foundation.txt
  for the current scope, evidence and remaining #201 work.

## Distance cascades (#201, second increment)

- `src/render/shadow_cascades.hpp:shadow_projection` builds camera-centred
  radial projections with fixed light-space basis and texel-snapped X/Y.
- `src/render/bgfx_shadows.cpp:LibBgfxBackend::update_static_shadow` renders
  four outdoor atlas tiles, keeping garage local shadows separate.
  Radial splits are 64/160/400/1,000 m since #371 (32/100/320/1,000 before);
  off-camera scenery participates.
- `shaders/scene_shadow.sh` selects adjacent levels and crossfades their
  visibility. See rendering/roadmap.md for memory/CPU cost, cache retirement,
  the separate short-range vehicle-caster path and scene-detection limits.
- `tests/test_scene_shadow_gpu.cpp` checks distinct atlas clears/selection,
  blends and the 1 km fade through actual shaders, plus projection stability.
- [Bounded camera motion](performance.md#reusing-sun-depth-while-driving-713)
  allows independent tile updates while tracking animated casters.
  On the direct path, far cascades can alternate while the camera moves
  (#361, renderer debug option "Far cascades on alternate frames while moving",
  `render_debug().cascade_alternation`). Cascade 2 (400 m) redraws on even
  frames and cascade 3 (1,000 m) on odd ones. The skipped tile keeps its depth and its
  `shadow_cascade_matrices_` entry, so receivers sample it with the matrix
  it was drawn with. Both far tiles reserve at least 4 m of movement
  at the outer edge and the inner caster exclusion. Larger jumps draw
  all four. `cascade_tile_valid_` drops every tile after an
  atlas re-creation, an origin rebase or a frame that did not reach the sun
  cascades (no sun, point light in the same atlas, shadows off). Consequence
  for later work: a far tile may hold casters one frame old.

## Sun steps, crossfade and cascade radii (#371)

- Flicker: the game clock moves the sun every frame (`GameLogic.time` x
  `timeFactor`). The cascade light basis then rotated a little every frame;
  texel snapping absorbs translation, not rotation, so caster edges flipped
  texels everywhere. With the clock speed at 0 the flicker stopped.
- `LibBgfxBackend::shadow_sun_direction` holds the shadow light direction
  until the sun has moved `render_debug().shadow_sun_step` degrees (0.05 by
  default, about every 3 s at `timeFactor` 4). The cascades and the car depth
  map use it; scene lighting keeps the live sun. A still camera can reuse
  the cached atlas again. Step 0 follows the sun every frame.
- Crossfade (`update_shadow_crossfade`): on a step, the atlas of the previous
  direction stays as drawn, with the matrices of its tiles
  (`shadow_cascade_prev_matrices_`); the two atlases swap and the new one is
  drawn in full. Receivers fade from the previous atlas to the new one over
  `render_debug().shadow_crossfade` seconds (3 s by default since #644, 0.75 before): the cascade
  sampling functions live in `shaders/scene_shadow_cascade.sh`, included
  twice by `scene_shadow.sh`, the second time on `s_staticShadowPrev`
  (stage 13 in `fs_mesh` and `fs_vehicle`) with `u_shadowCascadesPrev`.
  The previous atlas selects its split and overlap from the last displayed
  eye in `u_shadowBlend.yzw`. Its time weight remains in `u_shadowBlend.x`.
  A GPU fixture places the receiver 50 m from that eye and 66 m from the
  live eye, with two differently sloped depth planes. It checks the
  previous fine shadow, the overlap and the adjacent lit level during a
  half-fade. Where the previous atlas does not cover a receiver, the new
  atlas alone is used. A crossfade starts only from a complete atlas of the
  previous frame and stops if the shadow origin rebases. It costs a second
  atlas of the same size (64 MB at High) and a second cascade lookup only
  during the fade; no extra shadow rendering.
- Radii: the first cascade reached 32 m, beyond which thin shadows faded
  out as one texel grew from 3.4 to 10.7 cm (reported as shadows appearing
  and disappearing while driving). The radii are now 64/160/400/1,000 m
  (texels at 2048: 6.9, 17, 43 and 107 cm); each divides the 8,000 m common
  step of `shadow_rebase_origin`.
- The GPU harness runs with the crossfade off (captures are compared at
  once); `real_world_cache` tests the held direction, the step, step 0 and
  the crossfade swap and fade.

## Cascade CPU cost, filtering and anisotropy (#201)

- The outer shadow candidates are collected once per frame; the four levels
  cull their render-space bounds without rebuilding all scene records. Shadow
  collection opts out of character palette completion: these passes exclude
  skinned casters. Main/reflection character collection keeps the default.
- `src/render/scene_mesh_data.hpp:shadow_draw_groups` caches contiguous depth
  ranges across opaque material changes while preserving blend holes and
  cutout texture/channel/reference boundaries. Revision uploads rebuild them.
- Tent-weighted nine-tap bilinear comparison replaces the four-tap footprint.
  A thin-stripe GPU regression checks fractional response, but reported moving
  pole-shadow scintillation still needs manual validation; do not mark it fixed.
- `OptionsDialog.get/setRendererOption` index 6 controls anisotropic filtering
  (off/hardware maximum, default on), saved in openslrr_options.json and shared with
  the debug checkbox. World colour/detail samplers opt in, comparison maps and
  UI do not. Patched OptionsDialog source/container are shipped and installed.
- See assets/validation/shadow-performance-filtering.txt for measured changes;
  the previous cascade cost in scene-shadow-cascades.txt is historical.

## Stationary moving-sun shimmer follow-up (#201)

- User reports edge shimmer stopping when clock speed is zero. The numeric
  regression reproduces global-origin light-lattice jumps with a stationary
  receiver: see `tests/test_scene_shadow_gpu.cpp`. World-space UV thresholds
  and a wider PCF kernel alone did not address that projection defect.
- Cascades now rotate around a nearby shared origin, with caster model
  translations and receiver coordinates rebased consistently. The depth vertex
  shader separates model and view-projection transforms to avoid large-coordinate
  cancellation after rotation. Long-drive origin shifts align to all tile grids.
- An atlas is reused only when the sample matrices, origin and ordered caster
  stamps (geometry identity/revision, buffer handles, transforms) match exactly.
  Small sun changes and changed/moved casters invalidate it; no angular gate.
- Car shadows use comparison sampling before interpolation, not interpolation
  of raw depths followed by a binary step. GPU tests cover fractional edges,
  nonzero origin reception, origin rebase phase and real-map reuse/invalidation.
  See assets/validation/shadow-origin-stability.txt; manual user validation of
  the reported camera remains outstanding.

## Pedestrian sun shadows (#230)

Every shadow pass skipped `gpu_skin` instances: the scenery depth program has
no bone palette, and the outer cascade collection calls
`scene_instances_collect` with palette completion off to save CPU. Pedestrians
therefore cast nothing; only AO darkened the ground under them.

`src/render/bgfx_shadows.cpp:update_static_shadow` now takes skinned casters
from the main-view `instances_`, which are already palette-complete, within
`kSkinnedShadowRange` (100 m). At a low sun angle the root can be
outside a split while its shadow reaches well inside. For each caster,
find the point on the forward sun ray closest to the eye. Draw into
each cascade within three metres of that point using the AO prepass
depth program (`vs_skin` + `fs_static_shadow`). The GPU fixture reads
back the 64 m tile for a root at 68 m, then removes it, restores it
and reverses the sun. The sun cache checks the palette and
first participating cascade, then restores old silhouettes and redraws
current poses where [clean depth](performance.md#stationary-sun-depth-and-moving-characters-713)
is available.

Pitfalls: rest-pose bounds of skinned meshes do not cover animated limbs, so
cull by distance, not `shadow_bounds_visible`. `u_skinBones` reads 48 matrices;
only pass a palette of at least 48x16 floats, as the main draw does.
See the [secondary passes](#interior-and-off-camera-casters-746) below.

Validated in game by the user together with the AO tile fix: pedestrians cast
sun shadows in ValoCity and no AO streaks appear around them or the car. A
build without the AO fix showed the streaks again, which is a quick way to tell
the two problems apart. The synthetic `sun_skin_overlay` case checks the
depth of moving characters against uncached draws.

### CPU poses and animated cues (#746)

The [sun depth cache](performance.md#stationary-sun-depth-and-moving-characters-713)
kept GPU walkers separate from the scenery. CPU-skinned characters still
replaced a vertex buffer every frame. A rotating race marker changed its
transform as well. Both changes forced a redraw of all four city tiles.

The game thread now marks a cue when it animates it. Submission checks
these cues and CPU pose buffers separately from the static casters. They
keep their existing depth programs, alpha tests and cascade selection.
When a clean backdrop is available, the same worker records the scenery
and live draws for a tile. View order puts the scenery first, then the
depth restore and finally the live casters. Direct draws still include
every eligible caster on renderers without depth copies.

The first sun frame after a gap discards the previous depth. With a
stepped sun and moving reuse enabled, that frame records its new
projection and casters. If a character or marker is present, it draws
the clean scenery before adding the live silhouettes. The second frame
can then restore the first silhouettes without redrawing the city.
Fast camera movement in consecutive sun frames keeps the direct path.

The restore rectangle includes the current CPU vertices. The bind bounds
alone can miss a moving limb. Reject a projected sphere that misses the
tile before clamping the rectangle. Otherwise a distant actor extends a
nearby silhouette to a tile edge.

The Vulkan test moves a mesh past both sides
of its bind box, adds a GPU walker and removes both. It compares each
tile with a full redraw and checks that the backdrop remains unchanged.
It also moves a flags-640 marker, checks the nearest restore rectangle
with the marker 350 m away and checks the floor again after removal.
After a frame without sun, the test checks that all four tiles redraw
the floor once. It then moves the eye and a walker, compares the live
and clean depths with uncached draws and checks the scenery draw counts.
See the [city drive comparison](performance.md#animated-casters-at-city-entry-746).

### Interior and off-camera casters (#746)

The main camera used to decide which walkers got a palette. After light
selection the game thread now completes missing poses in range of shadows
or large enough for a probe. These stay out of the main colour and AO
draws. Secondary collections read the same frozen palette map as before.
No worker reads a live skeleton. The 100 m limit remains for outdoor sun
shadows. This does not add walkers to the car-only depth map.

The fixture atlas, dedicated point cube and interior daylight use one
caster selection. A pose change invalidates cached depth even at a fixed
world transform. Identical car parts draw together after culling their
individual placements against the light. The room keeps its aperture
test. A transient buffer shortage falls back to individual submissions.

Windows Release Vulkan, synthetic and MWM `scene_shadow_gpu` passed.
For the fixture wall and a face of the point cube, coincident car parts
in one instanced draw matched the original single draw byte for byte.
An identity palette matched that shadow. Moving only the first bone
changed the depth cache revision and cleared the silhouette. The garage
window mask still gated the directional sunlight. In two fixed 11 s city
captures the extra pose step measured .027 ms/frame at 13:00 and .025
at 23:00 in the final report. Those runs also tested a 300 m probe range.

## AO silhouette streaks around cars and pedestrians (#201)

Reported at `905dee4`: with HBAO or GTAO on, dark lines spread on the
ground beside cars (rear wheel, bumper) and pedestrians' legs; AO Off removes
them. Both methods in `shaders/ao_pass.sh` sampled every receiver at the same
radial distances (`(k+0.75)/steps`), and only varied the direction rotation
with interleaved gradient noise. That hash is built for temporal accumulation,
which this AO does not have; on its own it varies slowly along diagonals. The
5-tap Gaussian filter could not remove either pattern, so the occluder's
outline appeared as shifted copies on the ground.

The main pass now takes rotation and step offset from a 4x4 tile
(`shaders/ao_pass.sh:hbao`, `shaders/ao_pass.sh:gtao`), and the separable filter
uses [1,2,2,2,1]/8, one full tile period. This follows the HBAO+ approach
(per-texel rotation and jitter from a small tile, then a matched blur).
Assetto Corsa's Custom Shaders Patch, which the user named as a reference,
documents SSAO or NVIDIA HBAO+ over a pre-pass with real scene normals and
uses baked vertex AO for cars and tracks; it publishes no further algorithm
details. This host still reconstructs normals from depth and has no baked AO.

Validated at `b92f6c0`: Release build and `scene_shadow_gpu` (flat planes
0 darkened pixels, contact AO kept), `render_programs_gpu` and
`scene_mesh_cache` pass. The user retested the reported car and pedestrian
views in game and confirmed the streaks are gone. A numerical model of a box
on a plane with ideal normals had not reproduced them, so in-game checks are
the reliable test for this kind of pattern artifact. Pedestrians cast no sun shadow at all (#230); the
contact darkening under them comes only from AO.

## High AO at half resolution (#248)

- `src/render/bgfx_ao.cpp:update_ambient_occlusion` now sizes the AO buffers
  at half resolution for every quality; the debug "AO resolution scale"
  multiplies that half size (0.25–2, 2 = full resolution, the old High).
- Samples per pixel (`shaders/ao_pass.sh`, quality Low / Medium / High):
  HBAO directions × steps 4×3 / 6×4 / 10×6 (High was 8×6 at full res);
  GTAO slices × steps (× 2 sides) 2×4 / 3×6 / 5×8 (High was 4×8 at full res).
  High therefore keeps about 1.25× the old per-pixel samples on a quarter of
  the pixels, and 2.2× Medium's GTAO samples.
- Upsample unchanged: `shaders/ambient_occlusion.sh:ambientVisibility`, 2×2
  bilinear taps weighted by view-depth similarity. In the AO test (160×120,
  blocker on a floor) half-res High differs from full-res High by more than 12
  levels on 0.6 % (HBAO) and 0.15 % (GTAO) of pixels; the contact shading
  widens by about one half-res texel (HBAO 376 vs 246 contact pixels, GTAO
  135 vs 94) and does not cross the blocker silhouette.
- Harness timing at 2560×1440 (small scene, noisy between runs): GTAO High
  pass 1 0.26–0.29 ms vs 0.61–0.80 ms full-res (−55 to −65 %), HBAO High
  0.25–0.38 vs 0.55–0.79 ms. Applied to the in-game 2.6 ms that is roughly
  −1.5 to −1.7 ms; confirm in game with the debug menu.

## Street lamp shadow early-out and capped kernel (#250)

- `shaders/scene_shadow.sh:lampLighting` takes `dFdx/dFdy(world)` once per
  pixel, in uniform control flow, then skips each shadowed lamp whose range
  does not reach the pixel or that faces away (`dot(n, delta) <= 0`); both
  give zero radiance, so the skip is exact. The surviving lamps call
  `shaders/scene_shadow.sh:lampTileVisibilityFast`, which rejects pixels
  outside the tile before any tap and derives the receiver depth gradient
  from the world derivatives through the tile matrix (quotient rule on
  clip.xyz / clip.w, `receiverGradientFrom`) instead of `dFdx(p)`, so it can
  run after a per-pixel branch.
- Kernel: Sharp and Soft keep their 2x2 taps; Very soft uses the same 2x2
  taps on a two-texel grid (4 taps) instead of the 4x4 tent (16). Sun
  cascades and garage fixtures are unchanged.
- The #237 loop stays as a reference path behind
  `render_debug().lamp_shadow_reference` (u_lampShadowParams.w = 1; menu
  Passes, "Lamp shadow reference path").
- `scene_shadow_gpu` case `per_view_light_uniforms` compares both paths on the
  lamp, car-tile and block scene: Sharp and Soft are byte-identical (max
  channel difference 0); Very soft differs on shadow edges (max 35 levels,
  1.5 % of channels). Harness timing, 1920×1080, 8 road layers, 50 lamps,
  6 scenery + 7 car tiles redrawn every frame (noisy): lamp shadow cost over
  "no lamp shadows" Very soft 1.10 → 0.61 ms, Soft 0.69 → 0.65 ms, Sharp
  about 1.1 → 0.86 ms. The harness lamps all reach the visible road, so the
  range early-out saves more in the city, where most pixels are out of range
  of most shadowed lamps.

## AO geometry pass and depth fetches (#256)

- New view 141 (`src/render/bgfx_ao.cpp:update_ambient_occlusion`, shader
  `shaders/fs_ao_geometry.sc`, the `AO_GEOMETRY` branch of `shaders/ao_pass.sh`;
  its own program since #737) writes, at AO resolution, the linear view
  depth (R32F, 0 = no surface) and the 9-tap reconstructed normal (RGBA32F,
  w = valid) of the full-resolution depth texel under each AO texel centre.
  AO pass 1 and both filters read the centre position and normal from it
  (2 fetches instead of 10), and the filter taps read the linear depth once
  per tap; positions are rebuilt at the same full-resolution texel centres,
  so the filters and the centre terms are exact. AO passes moved to views
  142–144; the views ordered before the world now run 128–144
  (`draw_previews`).
- Pass 1 samples the AO-resolution linear depth (one fetch per sample, a
  quarter of the texels over the same radius) instead of reading the
  full-resolution D32F twice per sample. `render_debug().ao_reference`
  ("AO reference sampling") keeps the full-resolution depth, now with one
  fetch per sample, for comparison. Depth mips chosen by sample distance were
  not added (the half-resolution depth already removed most of the cost).
- AO test, reference vs new on the blocker scene: GTAO max 2–7 levels and no
  pixel off by more than 8 at every quality; HBAO max 48–55 levels on
  0.7–0.8 % of pixels (its few radial samples move to the coarser grid),
  contact area within ±10 %.
- Harness timing, GTAO High, 2560×1440, 3 m radius, a street scene filling
  the screen (400 m ground, 400 boxes): pass 1 1.61–1.93 ms → 0.57–0.74 ms;
  the new geometry pass costs 0.02–0.03 ms and the filters 0.09–0.15 ms.
  The old numbers match the 1.8 ms Elias measured in game.

## Compact AO normals (#746)

The geometry pass used 16 bytes per half-resolution texel for the normal
and a validity flag. It now folds the two hemispheres onto a square and
stores two 16-bit normalized components. Reserve zero for invalid geometry.
The reconstructed view depth stays R32F. Devices without a renderable
RG16 target retain RGBA32F storage. At 2560×1440 this saves 10.55 MiB.
The two spatial R8 fields, normals and linear depth together occupy
8.79 MiB, excluding the full-resolution depth prepass.

`scene_shadow_gpu --ao-timing` runs the asset-free AO checks and measures
both methods at each tier. The original 1440p street case (GTAO High,
3 m) took 0.267 ms for geometry and 11.995 ms for horizon evaluation.
Compact storage took 0.195 and 11.693 ms in a repeat. The flat floor,
grazing wall and blocker tests passed. The 11 s validation-1 city drives
at 1080p matched 12/12 fingerprints for each method, with differences
of at most 4/255 in captures at seconds 0 and 10.

Grouping the horizon evaluations by the 16 phases of the rotation tile
made them slower. Median GPU AO time in the city was 2.99 ms for GTAO
and 2.85 ms for HBAO, against 2.01 and 2.12 ms with compact normals in
raster order (2.04 and 2.06 ms originally). The renderer keeps raster
order. These measurements isolate spatial AO before temporal filtering.

## Shadow timing in fixed replays (#746)

TestTrack exposed a wall shadow of different widths in two captures
with the same vehicle positions. It changed with the wall time spent
during the two-second settling period, even with serial recording.
Submission now uses the host clock captured in the frame environment
for the previous sun atlas, headlight and brake tile fades and exposure.
Ordinary play and realtime drives still use elapsed real time. No
submission task reads the host's live replay counter.

The GPU test advances a 200 ms fade by 100 ms, checks the half weight
again without advancing and then checks expiry. In five fixed Baiern
runs at 13:00, wall time to t=0 ranged from 1.98 to 4.15 s over the
settling frames. At x=1820 on the 1920×1080 image the wall's shadow
edge (first green value over 115 below y=200) was at y=538 in every
run. It had ranged from 467 to 538 in the original comparison. All
five runs also agreed at 0.5, 1 and 1.25 s.

## Temporal AO (#746)

High keeps the previous filtered visibility and view depth in RG16F.
View 142 writes the other RG16F target, 143 filters into R8, and 144
writes the new pair over the raw field. Only 144 reads the old pair.
These fields and the compact geometry data occupy 14.94 MiB at 1440p.
Low, Medium, reference sampling and hardware without renderable RG16F
use the spatial R8 pair. AO off needs only the depth prepass while
soft particles are present.

The first frame uses all 10 HBAO directions or 5 GTAO slices. Consecutive
frames cycle four rotation and step offsets, with 7 directions or 3 slices.
Project the receiver from its current view space through the previous
camera, compensating for the full-resolution texel selected by the depth
pass. Reject off-screen samples, negative clip w and depth disagreements
over the larger of 3 cm and 0.2% of view depth. Clip the old visibility
to the current filter neighbourhood, reducing the history weight from
70% to zero for a large change. This also limits trails where a moving
occluder reveals a stationary road. There are no per-object motion vectors.

A skipped frame, new view, resize, method or radius change, large lens
change, camera cut or incomplete pass restarts spatial sampling. Compare
using **Temporal AO (High)** in the renderer debug menu.

On the 1080p validation-1 drive the median AO time for GTAO High fell
from 2.01 to 1.39 ms and for HBAO High from 2.12 to 1.33 ms. Both
11 s runs matched all 12 spatial replay fingerprints. The largest
channel change in the captures at seconds 0 and 10 was 9/255. Both
camera-key replays passed Vulkan synchronization validation. The GPU
test pans past a moving box, removes it and checks for stale shading,
then tests a cut, a frame gap and the spatial override.

At 1440p with the 400 boxes, view 142 took 7.78 ms with history,
down from 11.69 ms with the compact spatial path. For the city cache
comparison, set the graphics options before collecting the first frame
and restart the same 40-frame pose sequence for each sample. Previously
the first run enabled AO a frame late and used a shorter warmup. With
history this compared different sampling phases. After alignment the
largest cache or worker difference was 1/255 in four bytes or fewer.

## AO darkens large walls seen at a grazing angle (#274)

- Symptom (Elias, Valo City suburb, daytime): a house facade very dark with
  black blotches at wall bases and corners; normal with AO off or with "AO
  reference sampling" on, so the #259 AO-resolution path.
- Cause: every AO texel stands for one full-resolution depth texel, but at
  half resolution the AO texel centre lies exactly on the boundary between
  two full texels. The geometry pass picked the texel from its interpolated
  uv, the AO pass and its filters from integer AO texels
  (`fullTexelCentre(aoTexelCentre(t))`), and they did not always agree. The
  stored linear depth then belonged to one texel while the position was
  rebuilt at its neighbour. On a frontal wall the two depths are equal; at a
  grazing angle they differ a lot, so samples left the wall plane, became
  occluders and darkened open walls in bands.
- Fix: `shaders/ao_pass.sh` `aoFullCentre` picks the full texel with a
  quarter-texel bias (texel 2t at half resolution, t at full resolution) and
  every pass uses it: the geometry pass (depth, position, normal), the
  receiver and samples of the AO pass and the filter weights.
  `shaders/ambient_occlusion.sh` fetches the depth of the same texel for the
  depth-aware upsample weights.
- Test: `tests/test_scene_shadow_gpu.cpp` `ambient_occlusion`, a 30 m x 8 m
  wall alone and on a floor, frontal and grazing, near and far, AO High,
  geometry path against reference sampling. Before: open wall grazing near
  GTAO 2,817 of 8,257 pixels darkened (reference 0), HBAO 7,439. After: 0
  for both; every case within 2 % of the reference. The house itself was not
  located in the harness; the synthetic wall reproduces the fault.

### Distant contact shading on Metal and Vulkan (#55)

The asset-free wall test now refreshes the debug options that select the
full-resolution depth reference. It exposed a difference at the base of a
wall 40 m from the camera. At 160×120 the 1.5 m radius spans fewer than two
half-resolution texels. Many rays sampled the same depth and missed the
wall-floor contact. HBAO differed from the reference by over eight levels
on 229 of 10,110 visible pixels on Metal and 222 on software Vulkan.

For radii up to two AO texels, `sampleDelta` uses the original depth grid,
still with one fetch per tap. Wider radii keep the lower-resolution linear
depth path. Both renderers matched the full-resolution sampling in that
frontal case. The same test checks grazing angles, silhouettes, reflection
views, both algorithms and all three quality levels.

## Sun shadow acne, the driver's shadow and 4K cascades (#595)

Reported by Elias at Tsukuba and in Valo City: dashed shadows along wall
tops, barriers and car sides; lines along the terrain triangles of grass
banks that vanished up close (gone at cascade scale 0.25x, worse at 2x); a
blocky dark patch on the car's roof and pillar. AO off changed nothing; map
shadows off removed all three.

- Acne: the cascades compared each receiver with a 2 cm depth bias plus the
  receiver-plane gradient from `dFdx`/`dFdy`. Where a pixel quad straddles
  two triangles that gradient is wrong, and a receiver at a grazing angle
  to the sun spans more light depth per texel than either covers. The error
  grows with the texel, hence the far-cascade lines.
  `shaders/scene_shadow_cascade.sh` now samples each cascade one of its own
  texels off the surface along the face normal (`SHADOW_NORMAL_OFFSET`,
  defined in `shaders/scene_shadow.sh`), scaled by the sine of the sun angle,
  so a receiver facing the sun is not moved. `sceneShadowVisibility` builds
  the face normal from `cross(dFdx(world), dFdy(world))`. The receiver
  gradients still come from the unmoved position. At 2K the original
  offset reached about 7 cm in the first cascade and 1 m in the last.
- Distant contact (#746). A 30 cm gap to a blocker at 650 m gave the
  fully lit result with the old offset in the 1K GPU test. Cap the offset
  before angular scaling at the larger of 14 cm (one near texel at 1K)
  and the actual first cascade texel. The filter still corrects for slope
  over the full kernel. At 1K, 2K and 4K the blocker now yields the
  shadowed RGB sum of 75 and the unblocked plane stays at 534. The
  grazing-plane, opposing gradients, backlit card and probe tests pass.
  The validation-1 replays at 06:30, 13:00 and 17:45 matched all 12
  simulation fingerprints each. The changed midday pixels include distant
  scaffold and facade edges. No new bands were visible on the street
  in the samples. A coarse tile can still miss a sub-texel caster.
- Receiver orientation (#713). A reflection can see the opposite side
  of a wall from the camera. Biasing toward the camera pushed those
  samples into the wall. Solid receivers now orient the offset toward
  the current view, while cascade selection still uses the main eye.
  Authored two-sided cards receive sun on either side, so their offset
  follows the light direction of each atlas independently during a
  crossfade. The `scene_shadow_gpu` tilted-depth test lights both a
  reflected receiver and a backlit card, then moves a blocker in front
  of the card and checks that it stays in shadow.
- The driver: car bodies are not sun-cascade casters (the car depth map
  draws their ground shadow), but the seated driver was an ordinary caster.
  Nothing blocked its shadow, which landed on the car's roof, pillars and
  doors. `SceneInstance::occupant` (`GameRefState::occupant`, set when
  `part_runtime` seats a render, or a node aliased "driver") is left out of
  every pass that leaves car bodies out: the sun collection, its caster
  stamps, the cascade draw and the fixture lamp pass. The "Character shadow
  casters" switch did not help because the driver is posed on the CPU, not a
  `gpu_skin` instance.
- Resolution: host option 38 `shadow_resolution` (0 = 2K, 1 = 4K) sets the
  sun cascade tile and the car depth map (`scenery_shadow_resolution`); Low
  shadow quality keeps 1K. 4K makes an 8192 atlas, 256 MB, twice that during
  a sun-step crossfade. OptionsDialog shows it as SHADOW RESOLUTION; the
  Ultra preset picks 4K.

Validation: `scene_shadow_gpu` passes (29). Same-view Tsukuba captures
(`--bench-map Tsukuba --bench-time 13 --bench-shots`, the start pose is not
always the same, so compare only identical views): the roof patch stays with
AO off, reflections off and gpu-skinned casters off, goes with sun shadows
off and with occupants left out. 4K tiles ran without errors. Elias
confirmed in game that the dashes and the terrain lines are gone in the city.
Night blotches on the car body near the Tsukuba pits were the street lamp
tiles (Elias: "Street lamp shadows" off removed them). A tile spans a
150-degree cone in a few hundred texels and cars cast into it, so a curved
body shadowed itself through the fixed 3 cm push toward the lamp.
`shaders/scene_shadow.sh:lampNormalOffset` moves the receiver one tile texel
(measured through the tile projection at that point, at most 1 m) along the
face normal, scaled by the sine of the light angle, in both the fast and the
reference lamp paths. That alone did not remove the blotches: Elias found
them gone with "Car lamp shadow tiles" off, and in Sharp they were
scattered single texels. The car tile (`kCarShadowView`, a tight view onto
the car where only vehicles cast) was drawn with conservative raster, which
writes every touched texel with depth extrapolated off the triangle, nearer
the lamp than the body; the body, caster and receiver there, shadowed itself
in blocks. The car tile now draws without it (its texels are about 2 cm, so
thin parts survive); the other shadow passes keep it for poles and fences.
`scene_shadow_gpu` passes (29); Elias confirmed the body is clean at night.
