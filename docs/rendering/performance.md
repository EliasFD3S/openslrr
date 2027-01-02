# Rendering notes: performance

Uniform and texture-stage costs, prop LOD and culling, world-list
collection and batching, with in-game measurements.

## Instanced prop shadows (#713)

Repeated props used to run the colour vertex shader and the general
shadow fragment shader for depth draws. These instances never carry
the overlay depth flag or window apertures. The smaller pair transfers
only the three texture coordinate sets. It uses the original matrix
order and shares its cutout test with the general shadow shader.
The original instanced program remains available for car shadows and
as a fallback.

The Vulkan GPU test compares the two depth buffers with two transformed
placements. It checks ordinary and reversed depth, solid sections,
UV0, UV1, UV2, a missing texture and an alpha equal to the reference.
A six-run 1080p city comparison on the laptop RTX 4060 put shadow time
at 25.1% and 25.0% of the remaining GPU time with the original pair,
and 24.4% on both runs with the smaller pair. A separate program for
solids changed this ratio to 24.4% and 24.3% and was left out.

## Reflection visibility (#713)

An SCX model can be far from its placement pivot. The four-pixel cutoff
used to reject a nearby facade or retain a distant one based on that
pivot. It also ignored scaling in the instance transform.

Use the transformed box centre and the longest transformed edge. Batched
props already store a world centre in script space, so reverse its Z once.
Keep the 12 m exemption and use radial distance for all six 256-pixel
faces. For ordinary objects, compute the bounds and size cutoff once per
frame for all the faces sharing the same probe origin. Each worker still
tests its own frustum and draws its own overlays in order.

The LOD regression places a two-metre model 120 m from its pivot. The
probe sits on one copy and on the other copy's pivot. The first must
survive and the second must drop out. The shadow GPU suite also covers
a rotated and nonuniformly scaled instance, an emissive overlay and both
cutoff boundaries.

A frame that captures several faces also used to visit the city's
prop cells separately for every face. Prepare the requested frusta
together. One walk records a bit for each face that intersects a cell,
then tests each placement only against those faces. It evaluates LOD,
the night flag and the radial cutoff once. Merging the worker results
in their original order preserves every face at a cube seam. Main,
shadow and single-face views keep the existing single-frustum merge.

The LOD suite compares the ordered lists against independent collections
with one, three and six faces, including a frozen world and two objects
across a seam. Four 60-second daytime city drives on the same laptop
measured the CPU time spent collecting the batches. After the first
15 samples of 60 frames each, separate collections averaged 264 and
194 microseconds per frame. The two shared runs in between averaged
176 and 181. Counts and a checksum of placement order agreed in all
62 samples in each run.

## Prop instance uploads (#713)

The world, shadow and reflection passes used to copy each zone's
placements into a temporary vector per mesh and light before checking
which ones needed an ordinary draw. The world repeated that work even
when an indirect draw covered every section.

Each worker now counts the placements for each ordinary draw and copies
each participating zone directly to its final range in the transient
buffer. Light changes still start a new range for that mesh, including
when an intervening range goes entirely through texture arrays. A short
allocation keeps the same ordered prefix, and an incomplete sun pass
still invalidates its cached depth.

The GPU readback test alternates two lights across five zones and places
a visible instance just beyond the first 1,024 placements. It checks the
draw count and compares the mixed indirect and ordinary paths at 1x and
with MSAA. In the seed 3 daytime ValoCity replay on a laptop RTX 4060,
the sampled world submission for 852 zones took about 70 microseconds
after the change, down from about 150. This is one worker's CPU time.

The indirect path also used to grow a list of instances and a list
of commands for every material key, concatenate the commands, then
copy everything to bgfx. Count the surviving instances and runs first.
Give each key its own contiguous command range and fill both uploads
directly. Recompute the key's shader choice every frame. When the
ranges exceed the available command space the ordinary draws take over.

A four-run comparison used the same 60-second seed 3 city drive with
one CPU timing sample per 60 frames. After the first 15 samples, packing
the uploads and dispatching their copy averaged 168 and 135 microseconds
in the first and last runs, and 44 and 41 microseconds with direct writes
in between. Each sample had the same incoming and surviving placement
counts. The GPU regression also checks insufficient command space and
two frames that use different vertex programs for the same key.

## Drawing overlapping tree crowns (#713)

When the camera sits beside a tree, shading other crowns behind it
can cost more than the rest of the frame. In the main indirect pass,
consider meshes of at least 120 triangles with a foliage run. Move a
placement ahead of its neighbour only if its whole transformed box
ends within 200 m and more than eight metres nearer than that neighbour
starts. Use the reversed perspective projection limits described below.
Intersecting boxes and depth ties retain their order. The list keeps
every placement and has a budget of eight shifts per input instance.

On a laptop RTX 4060 the seed 42 Baiern at full throttle in ValoCity
hit a fence with overlapping trees in view. Four 1080p Vulkan runs
used 13:00, scattered clouds and 0.6 traffic. From 24 to 42 seconds the
median prop pass took 7.59 and 7.63 ms in the two original runs and
6.68 and 6.74 ms in the ordered runs between them. Throughput rose
from about 75 to 80 FPS. All 43 simulation checkpoints matched.
These figures describe this particular view.

## Distant prop visibility through the city (#713)

A turn towards the trees at 57 seconds in the seed 3 ValoCity drive
sent more than three million prop triangles through the main pass in
one frame. Most of the trees already used their coarsest model. A few
solid walls covered many of them.

The main indirect draw now tests repeated meshes against at most three
opaque triangles in views with at least 4,096 placements. At upload,
each mesh retains up to 16 large faces without cutouts. A malformed
index list disqualifies the mesh as a blocker. A mesh with 32 or more
placements can be a target but can never block another placement.
Only targets of at least 120 triangles go through the per-box test.

Use the submitted camera and viewport. Cull only if one front-facing
or two-sided triangle covers the entire transformed box, with two
pixels of margin and more than eight metres between its farthest
vertex and the nearest corner. Limit blockers to 200 m with a near
plane of at least 25 mm for reversed-depth precision. Keep the full
list for reflections, AO, shadows and ordinary draws. LOD choice and
simulation stay unchanged.

The GPU test draws 4,097 placements and compares their pixels with
the three visible survivors, including one in front of the wall and
one crossing an edge. The mesh test checks reflections, nonuniform
scale, invalid transforms and a D24 depth tie. Four 35-second 1080p
runs held the camera at 57.43 seconds with traffic off on a laptop
RTX 4060. Over the last 1,200 frames the full lists averaged 7.68
and 8.42 ms per frame. The filtered runs between them averaged 7.54
and 8.09 ms. These timings apply to that dense view.

## Mixed prop textures and fallback (#713)

A section with a usable base texture could lose its second texture when
the latter could not fit an array. Keep the whole section on the ordinary
path in that case. Other sections of the same mesh can still use arrays.

Check the material table dimensions against the device limit and the
16-bit texture size before creating it. If the map has no usable array
sections or allocation fails, release partial uploads and remember the
map IDs until they change or the cache resets. An empty mesh list stays
eligible for a retry because the loading screen can run before the
placements arrive.

The GPU regression supplies geometry late, adds a missing texture and
checks the cache before and after unloading. On devices that support a
4,097-pixel-wide texture it compares a mixed draw to ordinary draws at
1x and with MSAA. The second texture exceeds the 4,096-pixel array cap.

## Array material lookups (#713)

The prop shader previously read six RGBA32F texels per fragment,
including the mix map transform and tint on sections that used neither.
The first texel now carries the base layer for a single map with an
identity UV0 transform and no vertex mix. Its second component is
`2 + layer` in this case. Values 0 and 1 still select the full UV
path with the original shading mode. Other layers and UV sets share a
texel. Only a mix map reads the mix transform and only ColorMixTex
reads the tint. Traffic fades, the sun probe, the aperture pass and
emission overlays use separate draws and stay out of this shader.

The synthetic GPU test draws identical sections through the ordinary
and indirect paths. It checks the command count, removes the ordinary
GPU mesh for the second draw and compares every channel. The test
includes a transformed UV1 base and UV2 mix, tinted and vertex-coloured
walls, an ordinary texture and a cutout. The 320 by 64 readbacks matched
on the laptop at 1x and 2x and on software Vulkan at 1x and 4x.
In two passes per build on the 1080p Valo City route, warm GPU time
for the batched prop view fell from 0.991 and 0.994 ms to 0.926 and
0.918 ms. The busiest turn fell from 4.16 and 4.18 ms to 4.04 and
3.94 ms. All 61 simulation checkpoints matched.

## Single-texture prop draws (#713)

A sharp turn in ValoCity sent over three million triangles per frame
through the prop shader. Most belonged to distant trees with one base
texture. Carrying two unused UV sets, vertex colour and a projected
shadow coordinate through each triangle was expensive.

The renderer now selects the smaller vertex and fragment pair only
when every visible section of a draw uses UV0 without a mix map or
colour operation. UV transforms, material rows, placement colour, leaf
coverage, grid16 depth and the original indices are shared. Fitted
shadow fields need the projected coordinate and use the full pair.
A missing optional program also selects the full pair. No additional
draws or changes to LOD switching are required.

The GPU test compares a flipped leaf texture with the ordinary draw
and checks that mixed keys retain the full layout. In a frozen daytime
city frame on Vulkan, 16 of 20 indirect draws used the smaller pair.
The readback was byte-identical to using the full pair throughout.

Four 1080p Vulkan runs on a laptop RTX 4060 alternated full, smaller,
smaller and full layouts. On the daytime seed 3 replay with scattered
clouds and 0.6 traffic, the prop pass at seconds 57 and 58 averaged
3.86 ms with the full pair and 3.14 ms with both available. The 99th
percentile host frame interval after the first 900 frames was 11.53
and 11.65 ms with the full pair and 10.84 ms on both comparison runs.
The replay matched at all 61 simulation checkpoints in each run.

## Transparent areas of foliage (#713)

Foliage under MSAA has a continuous coverage ramp. The renderer shaded
even the parts of cards that covered no samples. Compute the footprint
and the coverage first, then discard exact zero before the lighting
loops. Keep all positive values, including the transition on leaf edges.
The fast street-lamp path reuses world derivatives from before the first
discard, on vehicles as well as scenery.

On the 1080p Valo City route the camera crosses a busy view of the city
in drive windows 57 and 58. The batched prop view there averaged
4.69 and 4.68 ms in two daylight runs before the change and 4.13 and
4.16 ms after it on an RTX 4060 Laptop GPU. At night one pair measured
4.25 and 3.58 ms. These are GPU times for that view, with identical
2x MSAA and the same prop detail setting.

## Stationary sun shadow records (#713)

When a snapped sun projection stopped moving, the renderer copied every
map placement matrix into a second caster list and looked up its buffers
once per placement. This happened even on frames where the immutable
batch lists were reused. A nearby walker could still require a redraw.

The existing near and selected far lists supply the placement snapshots.
On a collection refresh, compare geometry and ordered transforms before
reusing an atlas. On other frames the shared list identifies the same
placements. Check the mesh revision and each draw buffer once per
nonempty batch on every stationary frame. Loose and animated casters
still have individual records.

In two pairs of fixed-camera Valo City runs at 1080p with walkers and
zero traffic, the CPU sun pass fell from about 2 ms to 0.33–0.35 ms
per frame after the first 1,200 frames. GPU shadow time stayed near
4.2 ms and throughput near 92 fps on the RTX 4060 Laptop. The installation
test forces a new batch list with identical placements, then changes
a mesh revision while retaining the list.

## Reusing sun depth while driving (#713)

The four light projections snap to whole texels in a fixed basis. Moving
the camera used to change their depth origin on every frame and forced
the city to draw again. With all cascades enabled, a held sun, shadow
caching and Vulkan depth copies up to 2048-pixel tiles, the renderer
can retain each tile with its own matrix and the depth drawn through
that matrix. The live camera controls the receiver splits, distance
fade, floating origin and character visibility every frame.

For a radius R and tile width N, the projection extends to 1.1R and
one texel spans 2.2R/N. Limit camera travel from the retained centre
to the smaller of 0.04R and 0.10R minus six texels. Each tile has its
own limit. The stock radii of 64, 160, 400 and 1,000 m allow 2.56,
6.4, 16 and 40 m of travel respectively. A world-space displacement
bounds its projection along either light axis. Six texels allow for the
half-texel snap, one-texel normal offset, filter taps and tile border.
The light depth range already extends another 768 m in each direction.
The coarse cascade may omit a caster only if its shadow fits inside
85% of the finer radius **minus** the full travel allowance. This keeps
the moving blend band covered.

Short successive moves eventually cross a limit. Only the affected
tile needs fresh scenery and a complete depth copy when characters
are present. The other tiles can keep their clean depth. Collect the
casters around the current outer projection. Even when neighbouring
tiles move in opposite directions, the smaller light volume remains
inside the larger one.

Gaps, changes of world, radius, tile layout or origin and incomplete
submissions disqualify the retained set. The same ordered mesh,
placement and draw-setting checks as for a stopped camera run before
reuse. Changing the radius also invalidates the outer prop collection.

A single step beyond the near limit uses the direct path. With far
tile alternation enabled, both far tiles reserve at least 4 m for the
next frame. At stock scale the 400 m and 1,000 m tiles can skip casters
inside 120 m and 300 m with moving reuse, or 132 m and 336 m with
only alternation. A step over 4 m or a settings change forces both
tiles to redraw. Alternation starts only from a tile centred on the
preceding eye.

A sun step keeps the previous depth and matrices for the normal
crossfade. The camera can travel tens of metres during that fade.
Selecting both sets of splits from the current eye could sample an
empty part of a coarse tile in the previous atlas. The renderer freezes
the last displayed eye with that atlas, preserving its blend weights
even when the projections were centred elsewhere. See
[sun steps](shadows-ao.md#sun-steps-crossfade-and-cascade-radii-371).

A character record includes the first cascade in which the live eye
places it. Crossing a cutoff therefore changes the live depth even
with identical bones. Each tile restores its own previous silhouettes
before drawing the current poses.

The synthetic Vulkan overlay test compares depth with uncached draws
at the same projection, changes character cutoffs and crosses the travel
limit, a scale change and a frame gap. Two 20 m squares lie diagonally
from the eye. The last interior texel of the first square moves from
52.99 to 54.98 m across the 54.4 m blend threshold on a retained map.
On a 3 m step the second moves from 133.17 to 136.17 m across the
136 m threshold on the skipped 400 m tile. The test reads those exact
texels, checks the second with caching on and off, and checks a full
redraw after a 5 m jump. A 42 m walk in two-metre steps checks each
tile's update schedule, depth and projection centre. A one-tile
refresh also checks that no other tile submitted scenery draws.

## Stationary sun depth and moving characters (#713)

A changing bone palette forced all four sun cascades to redraw the whole
city. Once the camera, projections and scenery are stable, Vulkan can
keep clean scenery depth and draw only the current character poses.
The first changed pose allocates a separate single-sample D32F atlas for
1024 or 2048 pixel tiles (16 or 64 MiB). The atlas used for the previous
sun angle stays intact. At the usual time scale successive three-second
crossfades can overlap, leaving no spare atlas for scenery.

Views 155–158 precede view 0 in the normal and inset view orders. They
draw the clean depth when needed. A copy before the live cascade draws
restores the previous silhouettes, including when the last walker leaves.
An unchanged pose needs neither the copy nor the draws. A held sun step
over a parked camera refreshes the backdrop in the same redraw. This
avoids two extra full redraws after each step.

When the first character arrives after a frame without a backdrop,
the live atlas itself is clean if the last complete submission had no
characters and its projections and scenery match. Make that atlas the
backdrop and copy all four tiles into the new live target before drawing
the character. The previous sun angle keeps its own atlas.

An isolated change in the scenery used to force a full draw and another
one on the next pose. A held sun with continuous camera tracking now
refreshes an existing backdrop during that first draw. The preceding
frame must have had stable scenery. Consecutive changes at a fixed
projection return to direct rendering.

In a local 60-second daytime Valo City replay plus its settling frames,
the old schedule drew all four tiles again for 31 pose updates following
a scenery change at fixed projections. Five entries from an empty frame
also redrew the city. Neither case needed those extra scenery draws with
the new schedule. All 61 simulation checkpoints matched. The Vulkan
test checks both transitions, including first entry, a pose change and
exit, against uncached D32F readbacks on hardware and software Vulkan.

For each retained tile, restore the rectangle enclosing the previous
character silhouettes. The upload records a cube containing all rest
positions. Applying each bone to that cube bounds every normalized
nonnegative blend in `vs_skin`, including unweighted vertices left at
rest. Transform the bounds into a sphere around the character root.
Project that sphere through each actual snapped matrix and expand it
by four texels for rounding and conservative rasterization. Empty
rectangles need no copy. Invalid weights and unbounded transforms
use the full tile. The GPU fixture moves a caster into a single
quadrant, through the opposite quadrant and back to the centre.
It checks the bounds and compares the returned pose with a full draw.

A counter compared the projected rectangles with the enclosing
eye-centred squares for the same poses and redraw schedule in a
3,600-frame Valo City replay. Counting each copied D32F texel once,
2,544 layered frames requested 17,793 MiB of copies instead of 56,043
MiB. The 1,977 frames with no scenery refresh accounted for 3,263 and
37,780 MiB respectively. These totals measure requested copy area.
Driver bandwidth and frame rate also depend on other passes.

The cache compares the projection centres, matrices, origin, world, caster
settings, depth cell readiness and draw records. Character records
include the skin buffer, transform and the 48 bone matrices sent to
the GPU. Incomplete transient allocations invalidate both layers. Other
renderers and larger atlases retain direct rendering for moving characters.
Resolution changes, interior maps and shutdown release the extra depth.

The synthetic Vulkan test compares depth in all four tiles against
uncached draws after moving the root, a bone and the floor, hiding and
restoring the character, simulating a partial submission and changing
the sun direction during animation. It separately reads the clean floor
and the previous angle. Use total frame and GPU time to evaluate this
path. Per-view shadow timers exclude the copy before the first draw.

A stationary Valo City replay at 1080p with pedestrians, zero traffic,
2K tiles and the normal sun crossfade measured 91–92 fps with full
redraws, 133 fps with full copies and 139 fps with bounded copies.
These are warmed rates from simulation frames 1,201–4,500 on an RTX
4060 Laptop GPU. The 99th-percentile frame time with bounded copies
was 8.3–8.4 ms. The test isolates a stopped camera. It does not predict
the frame rate while driving.

## Sun shadow placement filtering (#713)

The static depth cells can cover all opaque groups of a prop. Previously
each cascade still culled and copied the placements, only for the draw
path to reject the batch. Mesh upload records whether the selected depth
ranges contain a cutout. Once the cells are resident, a covered solid
batch can stop before the placement loop. A mixed or cutout mesh keeps
the old culling, texture selection and alpha test. The fallback while
a cell is pending also keeps that work.

On the same 1080p daytime city route, drive seconds 16 through 60, summed
worker submission averaged 5.65 ms before early rejection and 3.15 ms
with it. The submitting thread waited 1.54 and 0.58 ms respectively.
These are concurrent times. Frame throughput changed from 123.8 to
125.1 FPS with the GPU still taking about 7.9 ms.

## Cloud density bounds (#713)

The sky can skip a noise octave when the remaining weights cannot lift
a cirrus sample above the sheet threshold or save a wisp from erosion.
For detail in [0, 1], the erosion term interpolates between one minus
the detail and the detail. The minimum lies at the larger remaining
endpoint below halfway up that interpolation and the smaller endpoint
above it. Fully covered samples survive any erosion. Ground and vehicle
shading stop sampling when optical depth exceeds the 33% transmission
floor. All paths keep the original noise, sample counts for unresolved
rays and weather settings.

On a 1080p Valo City replay in overcast weather, the final 1,200 frames
of the first minute averaged 107.2, 113.9, 113.5 and 107.2 FPS in
before, after, after, before order on an RTX 4060 Laptop GPU. The world
pass averaged 5.52, 5.06, 5.04 and 5.53 ms. Clearer views spend less
time in these branches. The same comparison in scattered weather was
within run-to-run variation.

## Reflection work per frame (#713)

A capture stops at the sixth face. The old budget of four submitted
four faces in one frame and the remaining two in the next. A budget of
three now splits that work evenly over the same two frames. Publication
still waits for a complete cube. All six faces keep their original
orientation, resolution and shared origin. The renderer debug slider
can still freeze the probe or request one through six faces per frame.

## Garage probes and fixture shadows (#713)

A garage probe used to shade the full sky before drawing the room over
most of it. On zero-to-one depth backends the shell, cutouts and opaque
scene geometry now fill reversed depth first. The sky tests for clear
depth before additive overlays. The capture excludes the vehicle subtree,
so the main view's early blend boundary does not apply. Homogeneous depth
keeps the original garage order. A sky with no directional resource
sets the diffuse colour for its fallback sun explicitly. The new probe
test exposed that the disc and clouds could inherit the preceding mesh's
diffuse colour when the order changed.

Each ceiling light computes its receiver gradient before any pixel can
reject that light. Receivers facing away, outside the cone or beyond range
skip shadow lookups and lighting. The sixteen-tap filter no longer issues
the four comparisons of the default filter before replacing the result.

Two runs per variant in opposite order used a fixed Baiern in the first
stock garage at 1920 × 1080 on an RTX 4060 Laptop GPU. A local harness
started the existing benchmark in the garage and left the throttle idle.
The table covers the last 2,400 of 3,600 frames in each run.

| Build | Frames/s | 99th percentile frame (ms) |
| --- | ---: | ---: |
| Before these two changes | 136.1–136.2 | 8.62 |
| Sky after room depth | 163.9–164.0 | 6.68–6.72 |
| Both changes | 170.9–173.4 | 6.36–6.41 |

Separate captures matched byte for byte on all six 256 × 256 probe
faces and full frames at three and six seconds. These measurements
isolate the two optimizations before the interior material changes.

## Near cloud shadows (#713)

Below the 650 m cloud base, two surfaces on one sun ray see the same
three samples at heights of 730, 890 and 1050 m. Project each receiver
along that ray onto the plane at zero elevation. A 256 by 256 R16F
texture stores the transmitted share of sunlight there, at one metre
per texel (128 KiB). Bilinear filtering approximates the original
calculation between samples.

View 192 follows the noise grid in both view orders. The centre moves
in whole metres with the camera projected onto the same plane. Only
the footprint snaps. Every eligible frame evaluates the live wind,
cover and scene light before the reflection and world draws. The field
uses stage 8 only outside the garage. Fog shafts and sky rays retain
their own sampling.

Keep the original three samples for a different sun, a normalized sun
height of 0.15 or less, surfaces inside or above the cloud layer, or
when the bilinear footprint leaves the map. Missing targets and short
transient allocations also take this path. The GPU world timer includes
the field draw.

The synthetic scene shadow test compares analytic and filtered mesh
and car images. It substitutes a white texture to detect a missing bind
and checks the fallback, overhead sun and moving clouds. The backend
switch `cloud_field_enabled_` disables the field for timing comparisons.

On both the RTX 4060 Laptop GPU and SwiftShader, the filtered mesh and
vehicle readbacks differed by at most one 8-bit level. The test moves
the wind and jumps the camera 512 m. Out-of-bounds, higher surfaces
and mismatched lights produced byte-identical results.

Two 1920 × 1080 Valo City drives per version used the same 60-second
scattered-weather path and 61 matching simulation samples. After the
first 15 seconds the GPU world pass dropped from 3.10–3.12 ms to
2.74–2.76 ms, including the new pass. Throughput rose from 142–143
to 149–150 frames/s. The 99th percentile frame fell from
10.52–10.68 ms to 9.89–10.00 ms. These compare the field with the
three per-pixel samples on the same renderer.

## Cloud noise shared by the sky and surfaces (#713)

The sky, reflection captures, light shafts and outdoor sun shadows repeatedly
evaluated the same eight lattice corner hashes for each octave of value
noise. The layer spans heights 650–1,130 m. In the first octave the vertical
coordinate ranges from 2.08 to 3.616, in the second from 5.616 to 9.7632.
The two octaves therefore touch nine integer planes in total.

View 191 runs before the scene and generates those planes in a 128 × 1,152
RGBA32F target (2.25 MiB). Each texel holds the four corners in XZ at one
integer height, computed with the same GPU hash as the procedural fallback.
Two point reads supply all eight corners. Interpolation order, ray steps,
wind, density, weather changes and the higher-frequency erosion stay live.
The atlas moves only after about 4.7 km of relative motion between the
camera and the cloud field. A ray beyond its bounds, an unavailable target
or a failed allocation uses the original calculation. Vehicle shaders use
stage 3, mesh and sky shaders stage 6.

The synthetic GPU test compares a high-quality sky with analytic and
cached noise, then moves the grid by 70 km and checks the fallback. The
Windows Vulkan readback was identical. See [clouds.sh](../../shaders/clouds.sh)
and [fs_cloud_grid.sc](../../shaders/fs_cloud_grid.sc).

## Culling the city ground by index range (#713)

Each of Valo City's two POLY shells covers a large area. A single
intersection with the camera or a 150 m reflection face could submit all
the shell's sections. Together the two shells contain 451,084 triangles.
The prop depth cells have no effect on these meshes.

For merged ground meshes of at least 4,096 triangles, `prepare_part`
builds [local bounds](../../src/render/ground_clusters.hpp) for groups of
64 triangles in each final material range. It builds separate bounds
for the colour and depth index buffers. Colour, blend and cutout order
stay intact. Only opaque triangles in a separate depth buffer are sorted
spatially, by interleaving the bits of the X and Z centroid coordinates.
The GPU still receives one index buffer of each kind. Only group offsets
and bounds survive the upload, and a mesh revision rebuilds them.

Each worker transforms its view planes to the mesh's local space. The sun
uses the world transform before shifting the draw origin and includes a
two-texel margin for conservative coverage. The camera, AO prepass and
each reflection face use their own matrices. Consecutive visible ranges
stay in one draw. To limit draw calls, the renderer bridges gaps shorter than 1,024
triangles in colour or 2,048 in depth.
Malformed or unmatched ranges use the full draw. If the dedicated depth
buffer cannot be created, the original colour buffer and adjacent depth
groups remain the fallback.

`scene_mesh_cache --synthetic` checks transforms, crossings, gaps, winding,
cutouts and fallback cases. With game data, `scene_shadow_gpu
--skip-light-timings` also renders the same fixed 1280 × 720 city view
with and without range culling, refreshing AO, sun shadows and the six
reflection faces. On the Windows Vulkan run, draw calls fell from 3,564
to 3,127 with zero differing bytes in the view and cubemap.

## Street and vehicle lamp selection per pixel (#713)

The fragment shader walked every local light, including lamps that could
only reach the other end of a street. The host now fits 128 intervals per
horizontal axis to the selected light spheres. Row 3 of `s_lightData`
holds the two sets of intervals. Each texel stores four exact 16-bit
masks as numbers in RGBA32F. The host packs after shadow selection and
before worker submission, so every view reads the same indices.

The shader intersects the X and Z masks and visits the remaining lights
in their original order. It still checks the exact 3D radius, facing,
cone, attenuation and both shadow maps. Short lists, out-of-range input
coordinates and the reference shader path use the full list. The camera
and cars can cross interval boundaries without changing the light set.

The GPU regression compares the illuminated road byte for byte against
the full unshadowed loop at 12 list sizes through 64 lamps. Other tests
cover shadows, headlights, camera motion and fading.

## Per-view light uniforms (#246)

- bgfx uniform semantics (checked in the vendored source,
  `build/_deps/bgfx-src/src/bgfx.cpp` `Encoder::submit` and
  `rendererUpdateUniforms`): `setUniform` calls between two submits form a
  range attached to the next draw only. The renderer replays each draw's range
  into a value cache that persists across draws, views and frames, in render
  order. Render order equals submit order only in a `ViewMode::Sequential`
  view; sorted views reorder draws, so a value set on one draw can be missing
  on a draw rendered before it.
- Hence `src/render/bgfx_lighting.cpp:bind_scene_shadow` uploads the
  view-invariant arrays (fixtures, lamps, lamp and car-tile shadow matrices and
  tiles, sun cascades, point faces) only when
  `LibBgfxBackend::light_arrays_current` is false: the draw's view (set by
  `draw_instance` and `draw_prop_batches`) is marked Sequential through
  `set_view_sequential`, and the view, frame (`frames_`) and light revision
  (bumped by the `update_*` light/shadow functions) match the last upload.
  Per-draw counts and flags (`u_lampParams`, `u_lampShadowParams`,
  `u_fixtureParams`, shadow params) and textures are still set per draw, so
  unlit draws (previews, lamp glass) read no lamp. Draws from other paths (sky,
  terrain parts, OSD) and views not marked Sequential upload every time.
- #262 extends the rule to the single-value light uniforms and to texture
  stages; see "Per-view uniform values, kept texture stages and residency
  skip (#262)" below.
- Measured (`scene_shadow_gpu` case `per_view_light_uniforms`, 2,000 lit draws
  in one view): main-thread submission 1.45 → 1.08 ms, bgfx render thread
  unchanged (≈3.7 ms). The D3D11 renderer re-uploads the program's whole
  fragment constant buffer whenever any uniform of a draw changed, and every
  draw still sets per-draw material uniforms; the fragment cbuffer of
  `fs_mesh` is about 600 vec4 (64-lamp arrays, 24 lamp-shadow and 24
  car-tile matrices, fixtures, cascades). Cutting render-thread and GPU upload
  cost needs a smaller cbuffer, e.g. lamp and shadow arrays in a texture.

## Map prop LOD and far size cull (#252)

- Stock data (read-only scan of the game root, `tests/test_prop_lod.cpp`):
  `lod first last` follows a `render` line and marks the levels it draws at,
  `lods N s0 s1` is one object-wide line with ascending size ratios
  (thresholds for levels 1..N). In practice N = 2 and every chain is a pair:
  the high mesh `lod 2 2` and a `_lod` mesh `lod 0 1` (e.g. `lamp_base`
  0x118 / 0x13, tree `fa03a` 0xd8 / 0x5d5 `lod_fa3.scx`). Two threshold sets
  exist: `0.01 0.025` (trees, lamp posts, some buildings) and
  `0.001 0.0025` (most building fronts). 32 object types in the stock packs
  have chains. The ratio's definition is not documented; it is implemented as
  placement bounding radius / distance (not confirmed against the original
  engine): a fa03a tree switches to its low mesh at about 150 m going out and
  back at 122 m.
- Code: `src/resources/part_config.cpp:parse_part_config` reads `lods` into
  `PartConfig::lod_sizes`. `scene_instances_add_ground_props` keeps the whole
  chain for types with `lods` (others keep only the highest LOD, as before),
  tags each prop with its level range and one `PlacementLod` per placement
  (shell-local centre, radius covering all its LOD renders, thresholds, level).
  `src/resources/scene_instances.cpp:prop_lod_visible` picks the level with
  `src/resources/scene_instances.cpp:scene_prop_lod_level` (10 % hysteresis)
  in both collection paths. The renderer sets `ScenePropLodView` in
  `sync_instances`: only the main view's collection stores levels; AO, sun
  cascades, reflections and lamp tiles reuse them. Low meshes are resident
  with the map (`resources`), a small memory cost.
- Far size cull: `screen_size_visible` drops props beyond 40 m whose
  projected box is under `render_debug().far_cull_px` (default 4, was 2).
- Debug overrides: `lod_bias` (distance multiplier), `force_highest_lod`
  (pre-#252 behaviour) and `far_cull_px`, all in the snapshot header.
- Valo City (whole city, no frustum): 16,602 placements with a chain; prop
  triangles 3.37 M with the highest LOD → 1.94 M with LOD (−42 %) from the
  first shell origin. With a 2560×1440 projection model the far cull gives
  1.69 M triangles / 26,728 records at 2 px and 1.47 M / 23,152 at 4 px (of
  31,075). Draw calls are not reduced by LOD itself (a low mesh replaces the
  high one); the size cull removes records.

## Map detail transitions (#746)

The main view uses the former hysteresis band for a continuous transition.
At radius / distance equal to a CFG threshold, half of the pixels belong to
each detail level. The high mesh takes the samples below the cut and the
low mesh takes the remainder. A shared range (stock `lod 0 1`) stays whole
at internal thresholds. Adjacent bands cannot overlap. The placement
publishes the projected size and the hysteretic level in the same epoch.
Shadow and reflection requests still use one level. Camera depth takes
the dominant member. The original radius convention remains unconfirmed.
SLRR_rev v221's [lod-distance.ts](https://github.com/nedobylskiy/SLRR_rev/blob/b4d2b4e3995e369d6eda57fe95e9f7a46d1cea54/src/render/lod-distance.ts) derives steps for generated
meshes, whereas these placements carry authored thresholds and ranges.

The 1/256 cut travels in the fractional part of the material selector for
single draws and the overlay flag for instanced and texture array draws.
The existing 80-byte GPU instance stride and the material selectors stay
intact. `prop_lod` covers motion in both directions, non-updating views
and the force-highest option. `scene_shadow_gpu` compares pixel masks
across the three draw paths with and without MSAA, including cutouts and
reflective panes. The fixed 11 s day replay matched the previous 12 scene
fingerprints. Day and 23:00 Valo City captures showed intact facades and
foliage. The night capture at 10 s also showed the oncoming taxi's lights.

The visibility filter used to treat a solid face as an occluder even
while its placement was fading. The other detail level can have a
different outline, leaving a visible gap. Only placements with a zero
cut now contribute occluding faces. The GPU test keeps all 4,097
placements when a wall fades in or out. A solid
wall reduces the same list to three. All three images match the
corresponding unfiltered draws.

## Light data texture (#254)

- The fixture, street lamp, lamp-tile and car-tile arrays moved out of the
  fragment constants into a 256 × 23 RGBA32F texture (`s_lightData`, stage 11)
  read with `texelFetch` (`shaders/scene_shadow.sh:lightData`,
  `shaders/scene_shadow.sh:lightMatrix`; layout documented there). Matrices
  are stored by column and rebuilt with `mtxFromCols`, which reproduces the
  uniform `mat4` exactly. Rows 4 to 6 hold the vehicle contact data and
  masks (#713). Rows 7 to 22 reserve space for one projected beam per
  admitted car lamp. Only rows in use are uploaded. A pair of lamps
  sharing the same optics adds a single 4 KiB row. The shadow and
  particle lamp indices are unchanged.
- `src/render/bgfx_lighting.cpp:upload_light_data` builds the contents where
  the #246 per-view arrays were uploaded (first lit draw of a Sequential view
  and frame, every draw in other views) and calls `updateTexture2D` only when
  they changed. A bgfx texture update applies to the whole frame, which is
  valid because light data changes only in the `update_*` functions, before
  any draw. Per-draw counts and flags stay uniforms.
- Fragment uniforms (from the embedded D3D11 shaders' uniform tables):
  `fs_mesh` 595 → 79 vec4, `fs_vehicle` 593 → 77 vec4. Harness, 2,000 lit
  draws in one view: bgfx render thread 6.5–7.1 ms → 4.7–5.0 ms (about −30 %),
  main-thread submission unchanged at about 1.1 ms with the per-view path.
  Images are byte-identical to the uniform version (cross-build capture of the
  lamp/car-tile scene, and every scene_shadow_gpu pixel count unchanged).
- Investigations noted while measuring (not fixed):
  - (Resolved by #256, see "GPU time per pass" below for the current AO
    cost.) The AO pass used to read the full-resolution D32F prepass twice
    per sample and rebuild the 9-tap normal in every pass. Since #256 the
    geometry pass stores the AO-resolution linear depth and the normal once,
    and `sampleDelta` reads that linear depth (one fetch per sample) except in
    the reference mode.
  - Prop LOD (#252) keeps both meshes of a chain as props, so the collection
    loops visit about twice as many props for the 16,602 chained placements.
    Each runs the frustum test before the LOD test, and `prop_lod_visible`
    recomputes the transformed centre and distance for both of a placement's
    props. That matches the +0.3 ms of collection seen in game. Testing the
    LOD before the frustum test, caching the level per placement and frame, or
    keeping per-LOD lists would remove it.

## LOD selection cost in collection (#257)

- `src/resources/scene_instances.cpp:prop_lod_visible` now computes a
  placement's level once per updating LOD view: `scene_instances_set_lod_view`
  bumps `g_lod_epoch` when `update` is set, `PlacementLod::epoch` records the
  epoch of the stored level, and the second chain member and the other
  collection path reuse it. The batch path tests the LOD before the frustum
  sphere, so the non-selected chain member costs one lookup. Levels are now
  also refreshed for placements in visible cells outside the view frustum,
  which keeps off-screen casters consistent.
- Harness (`tests/test_prop_lod.cpp`, Valo City, street-level 60° frustum,
  no size filter, 60 frames): collection 0.56–0.58 ms with the highest LOD
  only; with LOD 0.60–0.63 ms before this change and 0.59–0.61 ms after
  (noisy, ±0.2 ms on a loaded machine). LOD selection itself costs about
  0.03–0.05 ms here, so the +0.3 ms of collection seen in game at #252 is
  mostly not LOD selection; it is within frame-to-frame noise of that zone.

## Measured in game after the renderer performance stack (#246–#257)

Elias, 2560×1440, night city, his settings (MSAA 8x, GTAO High, 3 m AO
radius, shadow quality High, Very soft smoothing), debug snapshot:

| | Before the stack | After the stack |
| --- | --- | --- |
| GPU | 13.34 ms | 7.63 ms |
| bgfx render thread | 12.11 ms | 5.62 ms |
| World view | 9.31 ms | 5.40 ms |
| AO pass 1 | 2.60 ms | 0.62 ms |

The frame is still about 11.2 ms with present wait 0.03 ms: the main thread
is now the bottleneck (scene collection + residency 3.87 ms, of which
instanced prop batches 1.56 ms; world submission 2.91 ms; OSD + debug 0.62;
reflections 0.5; AO 0.25; shadows 0.2). The renderer snapshot does not list
the script, traffic, physics and GC zones, which make up most of the
remaining ~2.8 ms (they are in the menu's "Session and host" section).

## Static prop world cache and persistent batches (#260)

- `src/resources/scene_instances.cpp:shell_placements` stores each prop's
  script-space world centre and render-space instance matrix (S·shell·pose·S)
  and each cell's world bounds. Both collection paths use the same immutable
  arrays. A stationary shell shares them across frames (#746).
- `scene_instances_collect_batches` keeps a persistent layout: at load each
  map gets one slot per batchable mesh (`GroundPropMap::batch_ids`,
  `batch_geometry`, `GroundPropBatch::slot`); the output vector holds one
  entry per slot and shell, keeps its instance vectors' capacity from frame
  to frame and is only rebuilt when the shells or slots change. The
  per-frame `batch_of` hash map is gone. Entries can be empty; every consumer
  already skips empty batches (the debug stats now count non-empty ones).
- The world list copy in `scene_instances_collect` was kept: in the harness
  taking the frame list instead of copying it saved nothing measurable, and
  it would force reflection and shadow collections to rebuild the list later
  in the frame.
- The renderer snapshot (`src/render/debug_overlay.cpp:render_timing_dump`)
  now lists Scripts, Traffic, Physics (vehicles, pedestrians, collision), GC
  and the render flush, plus "other main thread" (frame minus scripts,
  traffic, physics, flush and GC), so the main-thread budget adds up.
- Harness (`tests/test_prop_lod.cpp`, Valo City, street frustum, 60 frames,
  frame cache on, batch vector kept across frames as in the renderer):
  main-view collection 0.60–0.70 ms → 0.17–0.24 ms; identical output
  (same records and transform checksums with and without LOD).

## Updating resident meshes (#713)

Changes to a preview or passing vehicle can invalidate the exact list
comparison below. Previously, each miss built a hash table of all meshes
to keep, checked each source twice and looked up every entry again during
release. Mark the resident entries during the first lookup instead. Only
new and revised meshes enter the upload list, once each in first-use order.
The sweep clears the marks and frees the unmarked meshes.

A shadow-only use can keep an existing buffer but cannot request an
upload. Track that distinction even when a visible mesh replaces a shadow
at the same position in the list. Only deformed geometry needs its owner
in the comparison for carrying textures across replacements. The mesh
cache regression exercises one source shared by two maps, repeated
revisions, a shadow outliving the placements and the final release.

## Per-view uniform values, kept texture stages and residency skip (#262)

- Same bgfx rule as #246, extended to every single-value light uniform:
  `LibBgfxBackend::set_uniform` (`src/render/bgfx_lighting.cpp`) skips a
  value equal to the one already set in the same Sequential view and frame
  (sun, fog, sky and cloud wind, shadow filter/params/origin/ranges/eye and
  matrix, interior sun, point and local light, car depth, AO, fixture/lamp
  counts, lightmap and mesh UV transforms). The view comes from
  `LibBgfxBackend::BindingScope`, opened by `draw_instance` and
  `draw_prop_batches`; a new view or frame (`frames_`) starts a new
  generation. Every set of these handles in the renderer goes through
  `set_uniform`: outside a Sequential scope it forgets that handle, so sky,
  terrain parts, sun flare, AO passes and shadow passes that set the same
  uniforms stay correct. Matrices pass 16 floats; a new handle routed through
  `set_uniform` must pass its real size.
- Two bgfx cases where a set value never reaches the draw the cache expects
  (`build/_deps/bgfx-src/src/bgfx.cpp` `EncoderImpl::submit`, `bgfx_p.h`
  `discard`): a dropped submit (no indices, or more than
  `BGFX_CONFIG_MAX_DRAW_CALLS`) discards its pending uniforms, and values set
  after the last submit of a scope attach to whatever submit comes next.
  `submit_bound` forgets everything after a submit without indices, and the
  scope destructor forgets everything when values are still pending (this
  also covers the #246 arrays). The draw-call limit is not detected: past it
  the frame is already missing draws.
- Texture stages (`set_texture`, `submit_bound`): in this bgfx (fe9bbdec6)
  `setTexture` compares the binding (`setBind`) and writes a sampler uniform,
  and the encoder hashes the binding set at a submit when it changed;
  `BGFX_DISCARD_BINDINGS` resets the bindings after every submit. Inside a
  Sequential scope, submits now use `BGFX_DISCARD_ALL & ~BGFX_DISCARD_BINDINGS`
  and only stages whose sampler, texture or flags changed are set again. A
  draw that leaves a kept stage unset (vehicle stage 4 without a live
  reflection cube, mesh and vehicle samplers on the same stage) is submitted
  with the full discard, so no draw samples a texture it did not ask for. The
  scope ends with `bgfx::discard(BGFX_DISCARD_BINDINGS)`, so sky, terrain,
  blended, OSD and shadow draws outside it start with no bindings, as before.
  Every `setTexture` and `submit` inside the two scoped functions must use
  the wrappers, or the kept state no longer matches the encoder.
- Instanced map props: `kPropInstanceChunk` (`src/render/bgfx_lib_backend.hpp`)
  raised from 128 to 1024 placements per submit. Instance data comes from the
  per-frame transient vertex buffer (6 MB default, 80 bytes per placement)
  whatever the chunk; `getAvailInstanceDataBuffer` still clamps a chunk when
  the buffer runs low. Draw order inside a batch changes (each group now
  covers all placements at once); the city capture is byte-identical.
- `sync_instances` (`src/render/bgfx_lib_backend.cpp`) lists the meshes it
  keeps (shadow meshes, lamp casters, resident props, instances, previews)
  with revision, deformation owner and shadow-only flag. When that list and
  `instance_meshes_.size()` match the previous frame, `cache_scene_mesh` and
  the sweep would change nothing. The renderer skips marking, prefetch and
  release (`residency_skips_`). Skin uploads still run.
  `clear_scene` resets the stored list.
- Harness (`tests/test_scene_shadow_gpu.cpp` `city_submission`, Valo City at
  22 h, street view, 640×360, world view 5 Sequential, two runs): caches off
  then on in the same process, captures byte-identical to each other and to
  the pre-#262 build. sync_instances 0.38–0.39 → 0.32 ms, world submission
  0.84–0.87 → 0.68–0.69 ms, bgfx render thread 1.28–1.34 → 0.92–0.94 ms.
  Per frame: uniform sets 39,590 → 186, texture sets 15,063 → 1,995, draws
  1,368 → 1,367. The pre-#262 build measured 0.39–0.46 / 0.79–0.99 /
  1.34–1.62 ms in the same harness.
- In game after #260 and #262 (Elias, 2560×1440, night city, about the same
  spot and time as the #246–#257 snapshot, 6,090 draws, 625 batches / 8,946
  placements): frame 11.2 → 10.2 ms, GPU 7.63 → 7.36 ms, bgfx render thread
  5.62 → 4.70 ms, world view GPU 5.40 → 5.25 ms, scene collection +
  residency 3.87 → 3.24 ms, world submission 2.91 → 2.68 ms. The main thread
  is still the limit (render flush 7.9 ms of a 10.1 ms frame; scripts 0.37,
  physics 0.98, other 0.88). Open question: the "instanced prop batches"
  zone (main-view `scene_instances_collect_batches` only) stayed at 1.55 ms
  although the #260 harness measured 0.6–0.7 → 0.17–0.24 ms for it, so the
  in-game cost lies in something the harness does not reproduce (scene,
  LOD/size filter, frame cache state).

## Instanced night overlays and blended props, world list zones (#264)

- Profiler: `perf::Zone::WorldList` wraps the frame's world list build in
  `src/resources/scene_instances.cpp:world_instances` (the first collection of
  the frame builds it, which is the main view's
  `scene_instances_collect_batches`, so it is nested in "instanced prop
  batches"), and `perf::Zone::WorldCopy` wraps the copy of that list in
  `scene_instances_collect`, summed over every collection of the frame. The
  snapshot and the menu's view table now show draws per view:
  `LibBgfxBackend::submit_counted` (`src/render/bgfx_lib_backend.hpp`) counts
  every renderer submit into `view_draws_`, reset at the start of the frame
  and published with the debug stats.
- Night overlays: night-only props (`GroundProp::night_only`, the authored
  night facades) get a persistent slot per mesh (`GroundPropMap::night_ids`,
  `night_geometry`, `GroundProp::night_slot`). When `scene_instances_collect`
  receives a `night_batches` vector (only `sync_instances` passes
  `night_batches_`), visible night props go there instead of one
  `SceneInstance` each; other callers still get SceneInstances with
  `emissive_overlay`, which every shadow, AO and reflection pass already
  skips. `draw_dynamic_world` draws them in pass 1 through
  `LibBgfxBackend::draw_props_instanced` (`src/render/bgfx_lighting.cpp`).
- Props with a blended section (`LibBgfxBackend::blended_prop_instance`: a map
  placement whose SCX3/4 mesh has a blended group, no ground polygons) keep
  their SceneInstance, because shadows, AO and reflections use it. Only the
  world view draws them instanced: `draw_dynamic_world` groups them per mesh
  and lighting in first-appearance order and draws each group in both passes
  through `draw_props_instanced` instead of `draw_instance`.
- `draw_props_instanced` is draw_instance's group lambda for a map placement
  (cull_backfaces, no preview, sky, skin or texture replacement, opacity 1)
  with `inst_program_`. Each group gets its own instance data, because the
  tint draw_instance computes from the placement colour (diffuse, ColorMixTex,
  blend modulation, emission colour) is computed per placement in the same
  order and sent in the instance colour, with `u_color.rgb` = 1 and the alpha
  (which never depends on the placement) in `u_color.a`. fs_mesh multiplies
  `tint * placement`, so the product is the same float.
- `shaders/vs_mesh_inst.sc` applies vs_mesh's overlay depth bias (a 2 mm
  normal offset before #281) when the instance colour's w is 2 (1 otherwise, including the shadow programs).
  Pitfall: the first version read `u_alphaTest.y` in this vertex shader, like
  vs_mesh does; the bgfx render thread then took ~45 ms per frame in the
  harness, and the main thread got slower too (bisected: same code without
  that shader change ran at normal speed). Keep that uniform out of
  vs_mesh_inst.
- Order: pass 1 is now the instance loop (world list, signal glow), then the
  night overlays, then the blended props; groups are drawn group-major over
  their placements. Overlays add light (SRC_ALPHA, ONE), which an 8-bit
  target accumulates in any order; the captures below show no change.
- Harness (`tests/test_scene_shadow_gpu.cpp` `city_submission`, now run at
  640×360 and at 2560×1440; the size also drives the far-size filter, so
  2560 keeps the props the game keeps; Valo City 22 h, world view only,
  caches on). Both captures are byte-identical to the pre-#264 build
  (`build/city_frame_reference_<w>x<h>.bin`, written by the earlier build).
  At 2560×1440: world-view draws 2,555 → 1,843, scene instances 789 → 116
  (673 overlay placements in 65 meshes, 114 blended placements),
  sync_instances 0.50–0.67 → 0.36–0.41 ms, world submission
  1.55–1.64 → 0.97–1.06 ms, bgfx render thread 1.87–2.12 → 1.29 ms (two
  runs each).

## Parallel prop batch collection and collection sub-zones (#266)

- `scene_instances_collect_batches` runs its placement loop on the job pool
  ([knowledge base §5.10](../core/KNOWLEDGE_BASE.md#510-threads-and-the-worker-pool) "Per-frame work on the pool"). A first version chose the LOD in a
  separate pass (jobs list the LOD placements, the host thread chooses) and
  was slower than serial in the harness (0.36 ms warm against 0.28 ms): two
  pool dispatches and a serial pass over every LOD placement. The shipped
  version is one dispatch with the LOD chosen in place through
  `std::atomic_ref`.
- Equivalence: `city_submission` compares the pooled loop with the same
  loop run inside a job (where a batch runs serially) on the same frame
  state: identical batches and placement order. The 640x360 and 2560x1440
  captures match the pre-#266 build on 24 threads and with the test process
  pinned to one and to two cores. Windows has no ThreadSanitizer here (MSVC
  only, no g++/clang); the review covers what the jobs read and write.
- New profiler zones in sync_instances: `CollectInstances` (the main view's
  `scene_instances_collect`), `CollectSkins` (walker palettes, every
  collection), `CollectPreviews` (script viewport previews) and `Residency`
  (`src/render/bgfx_lib_backend.cpp:sync_instances`), shown under "Scene
  collection + residency" in the snapshot.
- Harness (`city_submission`, 2560x1440, world view, 24 pool threads; "cold"
  overwrites 96 MB before every frame): batches zone 0.28-0.32 ms warm,
  0.50 ms cold before; 0.17-0.23 ms warm, 0.26-0.31 ms cold after.
  sync_instances cold 0.72-0.73 -> 0.46-0.54 ms. Main-view
  `scene_instances_collect` (still serial) takes 0.11-0.15 ms warm and
  0.16-0.21 ms cold.
- Known harness flake, present before #266 (seen on the #264 build with
  no source change): about one run in three, the 2560x1440 capture differs
  from another run's in 17 scattered pixels of the lamp-lit road by 1 in one
  channel, between two runs in the same process too (warm against cold).
  The cause is not found; it is not thread related (it happens with the
  serial #264 code). `city_submission` prints the warm/cold comparison and
  requires only caches on/off and pooled/serial equality.

## Walker palettes, camera list and world list costs (#268)

- Walker palettes were already built once per frame and shared by every
  collection (`g_frame_characters`); the cost is the pose rebuild. New ones
  now run on the job pool (8 or more, with 4 or more pool threads), see
  [knowledge base §5.10](../core/KNOWLEDGE_BASE.md#510-threads-and-the-worker-pool).
  Walkers outside a view's frustum still get no palette; walkers that are
  merely far keep theirs, because the renderer skips a walker without one and
  dropping them would change the image.
- `src/resources/gameref.cpp:gameref_active_cameras` read every GameRef of
  the scene, and `fullscreen_script_camera`, `sync_instances` and
  `draw_previews` call it each frame. It now reads `g_camera_refs`, the keys
  given kind Camera (`gameref_upsert`, `gameref_bind_scene_camera`), dropping
  the ones that are gone. Ties in `cam_pri` are now broken by `cam_seq`
  (activation order) instead of the node table's hash order. Harness: a full
  scan of 6,000 extra nodes takes 34.5 us warm; the registry ~0.
- `src/resources/character.cpp:character_posed` checks for skin weights
  before the character lookup, which used to insert a `Character` entry for
  every render node of the world list.
- The world list (`collect_root`) costs about 1 us per node, spread over the
  transform chain, paint and texture matching, and moving the large
  `SceneInstance` into the list. The mesh side of the texture matching is now
  cached per mesh and revision (`mesh_texture_keys`), and the list is
  reserved once. No per-node revision exists (`g_scene_revision` is global
  and texture and paint fields change without it), so caching whole nodes or
  whole previews across frames would need change tracking first. Memoising
  parent matrices would change the float association of `chain_matrix`, so
  the captures would no longer match.
- Harness: `city_submission` has a third case, `crowd` (2560x1440): 80
  walkers of the Valo City types (humans 0x57-0x5B, 60 ahead of the camera),
  a car-like subtree of 30 cars.rpk renders whose nodes carry a paint id
  (approximation: the paint id matches no texture, so the matching loops run
  but nothing is repainted), and the same subtree in an inset preview drawn
  by `draw_previews`. The walker clock ends at the same value in every run,
  because a step computed at a different absolute time rounds differently.
  Before -> after: walker palettes 0.30-0.32 -> 0.15-0.17 ms, previews
  0.05-0.06 -> 0.04 ms, world list 0.12-0.13 ms (unchanged within noise),
  sync_instances 0.95-1.0 -> 0.92-0.97 ms. The crowd frame's bgfx render
  thread is 9-11 ms before and after (not investigated: 80 skinned walkers
  and 30 overlapping car meshes at 2560x1440).
- The 2560x1440 flake noted for #266 also hit the caches on/off comparison;
  `city_submission` now accepts up to 64 differing bytes at most 1 apart and
  fails on anything larger.

## Baseline on a recorded drive (#358)

The straight `--bench-drive` run used for earlier numbers leaves the road
after about 12 s and sits against a fence for the rest of the run (and, with
a manual-transmission save, never left neutral; the benchmark now forces the
automatic gearbox). The baseline therefore replays a 135 s drive Elias
recorded in Valo City (`--record-path` / `--replay-path`, KNOWLEDGE_BASE §3),
through downtown with pedestrians, residential streets, the expressway and
the underpass. Files and machine: `assets/validation/perf-baseline/`.

`scripts/perf_baseline.ps1` runs it at 13:00 and 22:00, with the process
restricted to every logical processor (`all`), four P-cores with
Hyper-Threading (`p4`, logical CPUs 0-7) or four E-cores (`e4`, 16-19), and
with Elias's settings (2560x1440, MSAA 8x, GTAO High, shadows High / Very
soft, reflections and clouds on) or a `low` preset (1920x1080, no MSAA, no
AO, low shadows, no dynamic reflections or volumetric clouds). Averages over
the drive, ms (i7-13700KF, RTX 4080, DDR5 at 4000 MT/s):

| Run | Frame | p95 | Flush | Shadows | Collect | Prop batches | World | Physics | Render thread | GPU | Draws |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| day all saved | 6.33 | 7.01 | 5.06 | 2.56 | 1.00 | 0.50 | 0.81 | 0.59 | 2.47 | 4.19 | 2998 |
| day p4 saved | 6.79 | 7.65 | 5.28 | 2.63 | 1.15 | 0.61 | 0.82 | 0.64 | 2.54 | 4.48 | 2994 |
| day e4 saved | 10.32 | 11.13 | 8.75 | 4.50 | 2.09 | 1.07 | 1.23 | 0.67 | 3.84 | 4.85 | 3013 |
| night all saved | 3.57 | 4.15 | 2.57 | 0.08 | 0.89 | 0.44 | 0.83 | 0.46 | 1.82 | 3.29 | 2215 |
| night e4 saved | 5.53 | 6.35 | 4.18 | 0.14 | 1.88 | 0.96 | 1.28 | 0.57 | 2.88 | 4.35 | 2233 |
| day all low | 6.12 | 6.73 | 4.81 | 2.54 | 1.03 | 0.51 | 0.78 | 0.61 | 1.89 | 2.36 | 2402 |
| day e4 low | 9.89 | 10.62 | 8.29 | 4.33 | 2.09 | 1.09 | 1.21 | 0.69 | 2.97 | 3.78 | 2414 |
| night all low | 3.06 | 3.61 | 2.15 | 0.08 | 0.87 | 0.42 | 0.80 | 0.41 | 1.30 | 1.68 | 1620 |

The full table, with `p4` night runs, is `replay-expo-off/summary.txt`.

Findings:

- The frame is CPU-bound in every run (present wait at most 0.15 ms, GPU
  below the frame time).
- By day, shadow submission on the host is the largest single cost, almost
  all of it the sun cascades (`sun_shadows_ms` 2.54 of 2.56): 2.5 ms of a
  6.3 ms frame on all cores, 4.5 ms of 10.3 ms on four E-cores.
  At night it is gone and the frame is almost twice as fast. The sun cascades
  are not on worker encoders (#270 only moved the AO prepass, car tiles and
  reflection faces), so they are the first target of #359.
- The `low` preset barely changes the CPU frame (6.33 → 6.12 ms by day): low
  shadow quality still collects and submits every cascade. It only lowers GPU
  time (4.19 → 2.36 ms). A weaker machine has no setting that cuts the host
  cost of sun shadows.
- The 1.55 ms "instanced prop batches" zone of the #260/#262 snapshot does
  not reproduce on this drive: 0.44–0.51 ms on all cores, about 1 ms on four
  E-cores. It predates the parallel batch collection of #266.
- The heaviest stretch is downtown by day: about 9 ms per second on all
  cores, 15 ms on four E-cores, with 4,300–5,800 draws. No frame went above
  33 ms in any run.

## Sun cascades on worker encoders (#359, first increment)

- `LibBgfxBackend::update_static_shadow_inner` queues one job per sun cascade
  through `queue_or_run`, like the car lamp tiles (#270). The host keeps the
  outer-frustum collection (`scene_instances_collect`,
  `scene_instances_collect_batches`), `cache_scene_mesh`, the cache stamps
  and every `bgfx::setView*` call. Each job tests each caster against its
  cascade frustum, filters the prop batches and submits on its own encoder.
  The collected casters live in a `shared_ptr` the jobs share; they read the
  mesh cache only after the host has filled it, pass the shadow-local flag to
  `draw_prop_batches` explicitly, and use a copied shadow origin and cascade
  radius. A cascade turned off in the debug menu is touched on the host and
  queues nothing.
- Harness (`scene_shadow_gpu`, new `city_submission` day + workers case,
  crowd street at noon, 1280x720, 24 threads): threaded and one-thread images
  are byte-identical over 40 frames; host shadow time 6.23 → 3.23 ms, worker
  submission 3.93 ms, host wait 0.31 ms.
- Replay of the #358 drive by day (`assets/validation/perf-baseline/issue359-cascades/`):

| Run | Frame before → after | Host shadows | Worker submission |
| --- | --- | --- | --- |
| all, saved | 6.33 → 5.27 ms (−17 %) | 2.56 → 1.09 ms | 0.40 → 2.33 ms |
| p4, saved | 6.79 → 5.68 ms (−16 %) | 2.63 → 1.18 ms | 0.37 → 2.06 ms |
| e4, saved | 10.32 → 8.56 ms (−17 %) | 4.50 → 2.05 ms | 0.55 → 3.31 ms |
| all, low | 6.12 → 4.99 ms (−18 %) | 2.54 → 1.07 ms | 0 → 1.85 ms |
| e4, low | 9.89 → 8.16 ms (−17 %) | 4.33 → 1.95 ms | 0 → 2.73 ms |

  GPU time and draws are unchanged. World submission rises by 0.05–0.15 ms,
  the cost of sharing bgfx's submit state with the cascade encoders.
- Still on the host: about 1.1 ms (2 ms on four E-cores) of cascade
  preparation, mostly the outer-frustum collection, plus the world view and
  the serial part of collection (the rest of #359).

## Sun caster collection and the parallel batch merge (#359, second increment)

- New profiler zone `sun_collect` (`perf::Zone::SunCollect`, inside
  `sun_shadows`): the outer-frustum collection of the sun cascades. After the
  first increment it was 0.94 of the 1.02 ms left in `sun_shadows` (1.87 of
  2.01 ms on four E-cores), and three quarters of it was
  `scene_instances_collect_batches` over the outer frustum.
- Probing every `scene_instances_collect_batches` call of a frame (temporary
  zones, removed): serial setup 0.39 ms, parallel placement loop 0.36 ms,
  serial merge 0.51 ms (0.73 / 1.06 / 0.88 ms on four E-cores). The merge
  copied each placement's matrix and colour into its batch one by one.
- `src/resources/scene_instances.cpp:scene_instances_collect_batches` now
  numbers every hit within its batch in run order (one counter per slot),
  sizes each batch once, and copies the instances on the pool. Each batch
  lists its placements in exactly the serial order, so the output is
  unchanged: the `scene_shadow_gpu` reference-capture differences are the
  same as on `main` and threaded against one-thread stays byte-identical.
- Replay of the #358 drive by day (`assets/validation/perf-baseline/issue359-batch-merge/`),
  frame time #358 → first increment → this change:

| Run | Frame | p95 | `sun_collect` |
| --- | --- | --- | --- |
| all, saved | 6.33 → 5.27 → 4.96 ms | 6.13 → 5.67 ms | 0.94 → 0.70 ms |
| p4, saved | 6.79 → 5.68 → 5.44 ms | 6.69 → 6.41 ms | → 0.80 ms |
| e4, saved | 10.32 → 8.56 → 8.13 ms | 9.65 → 8.99 ms | 1.87 → 1.40 ms |
| all, low | 6.12 → 4.99 → 4.84 ms | 5.75 → 5.69 ms | → 0.72 ms |
| e4, low | 9.89 → 8.16 → 7.22 ms | 9.04 → 7.95 ms | → 1.20 ms |

  The main view's `collect_batches` is unchanged within noise (0.52 →
  0.57 ms): it merges far fewer placements than the outer frustum.

## Opaque world on worker encoders (#359, third increment)

- Run-to-run noise of the #358 replay, same build twice in a row: ±0.03 ms
  on all cores, ±0.2–0.3 ms on four E-cores. Between sessions the same build
  drifted by about 6 % (#366's day all-cores 4.96 ms read 5.25 ms later), so
  every comparison below is before/after in the same session.
- `scene_instances_collect_batches` merges on the pool only from 8,192
  placements (`kParallelMergeMin`). Logged in game: the main view merges
  about 3,000, reflection faces about 200, the outer sun frustum about
  21,000. The always-parallel merge of #366 had made the main view slower
  (`collect_batches` 0.44 → 0.53 ms at night, all cores); with the threshold
  it is back to 0.45 ms and `sun_collect` keeps 0.72 ms.
- `LibBgfxBackend::submit_world` cuts the opaque world into four consecutive
  views drawn before `kWorldView` (KNOWLEDGE_BASE §5.10): sky and prop
  batches, then pass 0 over three runs of `instances_`, each a worker job.
  The host keeps the blended part. One opaque view was not enough: the host
  finished its small blended part and waited for the single worker
  (harness host wait 1.0–1.6 ms). AO is decided per view
  (`view_id == ao_world_view_`), so the opaque views got none until
  `ao_receiver_view` included them; the harness caught it (129,738 bytes
  differ, max 17).
- With four opaque jobs a day frame queues more jobs than bgfx's default
  eight encoders. Jobs without an encoder ran serially on the host after the
  world, and day frames got slower (all cores 4.91 → 5.30 ms). bgfx now
  starts with 16 encoders.
- Tried and dropped: the host claiming queued jobs once its own world work
  is done. Host wait fell (e4 day 1.44 → 0.66 ms) but frame time did not
  change; the jobs' total work is the critical path.
- Harness (`scene_shadow_gpu`, night and day workers cases): threaded and
  one-thread images byte-identical; reference-capture differences unchanged.
- Replay of the #358 drive, same session
  (`assets/validation/perf-baseline/issue359-world-split/`, before = threshold
  only, after = this increment):

| Run | Frame | p95 | Host wait |
| --- | --- | --- | --- |
| day, all | 4.91 → 4.79 ms | 5.56 → 5.38 ms | 0.22 → 0.88 ms |
| day, e4 | 7.97 → 7.82 ms | 8.69 → 8.40 ms | 0.38 → 1.44 ms |
| night, all | 3.72 → 3.60 ms | 4.43 → 4.23 ms | 0 → 0.48 ms |
| night, e4 | 5.44 → 5.00 ms | 6.15 → 5.64 ms | 0 → 0.68 ms |

  The gains are small: the four opaque jobs together take longer than the
  host did alone (worker submission 2.28 → 3.16 ms by day), the cost of
  bgfx's shared submit state that #270 already measured.

## Far sun cascades on alternate frames (#361, first increment)

- Per-view draws on the #358 replay (600-frame averages, dense start of
  the drive → open road): opaque prop batches (view 151) 1,100 → 230;
  opaque instances (152–154) 580 → 270; sun cascades (0, 2–4) 1,500 → 500,
  800 of them in the 1,000 m cascade alone; AO prepass (140) 610 → 210;
  lamp tiles (136, night) 630 → 330; reflections (72) about 200.
- Tried and dropped: merging map sections on the fields `fs_mesh` reads
  (ignoring specular, shininess, reflection and lightmap slots in
  `same_material`) removed 0.5 % of prop-batch draws; the remaining sections
  differ by texture. About 40 % of prop batches hold one placement.
- Also measured for #360 and set aside: routing `u_color` and `u_alphaTest`
  through the uniform cache. bgfx re-uploads the whole vertex and fragment
  constant buffers for any draw that sets a uniform, and 69 % of world draws
  change none, but the replay showed no change (render thread 2.54 ms by
  day before and after): the world view is about 290 of 3,000 draws.
- `update_static_shadow_inner` now redraws cascades 2 and 3 on alternate
  frames while the camera moves (shadows-ao.md). Harness
  (`scene_shadow_gpu`): the still-camera captures are byte-identical to
  main; a new case checks the alternation, the invalidation after a gap and
  the option. In game (day replay, 2560x1440), the start frame, where two
  runs without alternation differ by 55 pixels, differs by 486,000 pixels
  with it: 98.5 % by at most 2/255, 1,001 by more than 16/255, scattered
  over distant foliage. Later frames differ between runs anyway (traffic).
- Day replay, same session
  (`assets/validation/perf-baseline/issue361-cascade-alternation/`):

| Run | Draws | Frame | p95 | Worker submission | Render thread |
| --- | --- | --- | --- | --- | --- |
| day, all | 3,002 → 2,515 | 4.60 → 4.29 ms | 5.16 → 4.86 ms | 3.12 → 2.45 ms | 2.46 → 2.09 ms |
| day, e4 | 3,012 → 2,523 | 7.89 → 7.10 ms | 8.79 → 7.83 ms | 4.48 → 3.42 ms | 4.02 → 3.38 ms |

  The p4 runs were unstable in this session for the unchanged build (5.46,
  6.51 and 7.47 ms on three runs), so they are not reported; their worker
  submission and render thread fell like the others (2.74 → 2.24 ms,
  2.74 → 2.15 ms). Night has no sun cascades and is unaffected.

## CPU occlusion culling of map props (#361, parked)

Prototyped and parked (not merged): correct, but it
costs more CPU than it saves. Read this before retrying occlusion culling.

- Potential, measured by testing the main view's prop placements against
  the AO prepass depth (day replay): in the dense start of the drive about
  75 % of prop-batch submits and 88 % of placements are fully hidden; the
  large instances (ground sections) almost never are.
- GPU depth readback is not usable as is: bgfx's D3D11 `readTexture` copies
  and maps the staging texture at once (`renderer_d3d11.cpp`), so the render
  thread waits for the GPU frame. An asynchronous readback would need a
  bgfx patch, works only with AO on (the low preset has no depth prepass)
  and lags 2–3 frames.
- The prototype rasterised large opaque polygons (4 m² and more, walls only,
  triangle pairs merged into quads) into a 256 x 144 view-depth buffer on
  the job pool, with inner coverage and the farthest depth per texel, then
  removed hidden placements from the opaque world and the AO prepass only
  (lamp tiles keep them: a hidden prop still casts).
- Lessons for a retry:
  - Most Valo City buildings are batched map props, not instances: the
    instances in view are mostly traffic car parts and walkers. Occluders
    must include the prop placements.
  - Many SCX4 sections carry the alpha-test flag on fully opaque textures;
    without reading the texture's smallest alpha (DXT1 3-colour blocks,
    DXT3/5 alpha) almost nothing occludes.
  - The two Valo City ground meshes hold 450,000 triangles, about 26,000
    polygons after the filter.
- Correctness: the harness city captures and the in-game start frame (about
  50 % of placements culled) were byte-identical with culling on and off.
- Cost against saving (same session,
  `assets/validation/perf-baseline/issue361-occlusion/`): culling took 0.8 to
  1.1 ms a frame (mesh cache lookup 0.1–0.25, raster 0.4–0.7, tests
  0.1–0.25) and saved about 0.2 ms of render thread and 0.2–0.3 ms of worker
  submission. A draw goes only when a whole batch is hidden, so draws fell
  about 10 %:

| Run | Frame | Draws |
| --- | --- | --- |
| day, all | 5.86 → 6.37 ms | 2,515 → 2,271 |
| day, e4 | 8.25 → 9.21 ms | 2,524 → 2,285 |
| night, all, low | 3.73 → 4.62 ms | 1,623 → 1,443 |
| night, e4, low | 5.27 → 6.32 ms | 1,622 → 1,449 |

- Spatial clusters for the ground meshes changed nothing. A 128-texel
  buffer, three jobs and occluders within 200 m cut the cost to about
  0.47 ms but also the saving (2,350 draws). Paying off would need a cost
  near 0.1–0.2 ms: a SIMD rasteriser and precomputed simplified occluders.

## GPU time per pass (#362)

- `--perf-log` now writes `gpu_<pass>_ms` columns: map shadows, car depth,
  interior sun, world (views 5 and 151–154), AO prepass, AO, reflections,
  lamp tiles, headlight tiles, previews, OSD and other. The bgfx profiler
  supplies per-view GPU times; it is on while the debug menu is open or
  `--perf-log` is active (`LibBgfxBackend::flush`; it used to switch only
  while the menu was drawn). `render_debug.hpp:render_gpu_pass` maps a view to
  its pass and `render_debug_view_name` now names the opaque world views.
- Profiler cost (same session): render thread 2.08 → 2.11 ms by day, frame
  4.37 → 4.33 ms; within the noise.
- GPU times swing between two levels (about 3.8 and 5.8 ms for the same
  build) when another 3D application runs. Measure with nothing else
  rendering.
- Day replay, 2560x1440, saved settings (MSAA 8x, AO method 1 High, shadow
  quality High, smoothing 2), RTX 4080, all cores
  (`assets/validation/perf-baseline/issue362-gpu-passes/`):

| Pass | Day | Night |
| --- | --- | --- |
| World | 1.80 ms | 2.17 ms |
| Map shadows (sun cascades) | 0.76 ms | — |
| AO prepass | 0.20 ms | 0.17 ms |
| AO (geometry, AO, two filters) | 0.67 ms | 0.63 ms |
| Reflections | 0.12 ms | 0.12 ms |
| Lamp tiles | — | 0.14 ms |
| Total GPU | 3.89 ms | 3.30 ms |

- The GPU is below the CPU frame on this machine (day 3.9 ms against a
  4.7 ms frame), so it does not limit the frame. Against #358's baseline
  (another session) the day GPU frame fell from 4.19 to 3.6–3.9 ms, mostly
  from the far-cascade alternation (#361).
- Single-setting variants by day (GPU total, world / AO with its prepass /
  shadows):
  saved 3.81 (1.79 / 0.91 / 0.79), MSAA 4x 3.69 (1.75 / 0.91 / 0.77),
  AO off 2.77 (1.64 / 0 / 0.84), smoothing 0 3.71 (1.70 / 0.87 / 0.83),
  reflections off 3.66 (1.76 / 0.92 / 0.81).
- Findings:
  - MSAA 8x costs about the same as 4x at 1440p on the RTX 4080
    (0.04 ms of world time); keep 8x as the saved default here.
  - AO is the largest optional pass: 0.87–1.0 ms with the prepass, a quarter
    of the GPU frame. Its screen-space passes (0.67 ms) are the candidate for
    a GPU optimisation, as the open note above says (pass 1 reads the
    full-resolution D32F prepass).
  - The Very soft kernel costs about 0.1 ms; reflections 0.12 ms. Neither is
    an outlier.
  - Weaker GPUs are not measured: the same columns and variants should be
    run there before changing any default.

## AO pass cost (#362)

- Per AO view by day (replay, saved settings with AO on: HBAO High, 3 m,
  2560x1440 so the AO targets are 1280x720, RTX 4080, idle GPU otherwise):
  depth prepass (140) 0.20 ms, geometry (141) 0.02 ms, AO (142) 0.57 ms,
  filters (143, 144) 0.06 and 0.02 ms. The AO pass is the cost.
- Diagnostics on that pass (one build each, same session):

| Change (not kept) | AO pass |
| --- | --- |
| none (HBAO High: 10 directions × 6 steps) | 0.574 ms |
| `sampleDelta` without `aoFullCentre` (per-sample math) | 0.616 ms |
| 3 steps instead of 6 | 0.533 ms |
| 5 directions instead of 10 | 0.461 ms |
| return after reading depth and normal | 0.010 ms |
| far samples from 1/2, 1/4, 1/8 linear-depth mips (Scalable AO rule) | 0.716 ms |
| the same, level chosen per step, not per jittered texel | 0.683 ms |

- Reading: the cost is the sampling loop, but it does not scale with the
  number of samples (half the samples saves 7–20 %), with the per-sample
  arithmetic, or with cache misses on far samples: depth mips made it slower,
  even with a level that neighbouring texels share. No change that keeps
  High's image made the pass cheaper, so nothing was kept. The real lever is
  the sample count, which the Medium (6 × 4) and Low (4 × 3) qualities already
  offer as user choices.
- What is left to try, with a GPU profiler (Nsight) to see occupancy and
  stalls first: register pressure of the unrolled loops, interleaved
  (deinterleaved, HBAO+-style) sampling, which changes the sample positions
  and so the image slightly, and a compute version of the pass.

## Sun map props reused across frames (#359, fourth increment)

- On 4 E-cores by day, `sun_collect` (the sun's outer-frustum collection)
  was 1.2 ms of the main thread: about 0.4 ms for the instances and 0.65 to
  1.3 ms for 15,000 to 21,000 map-prop placements in batches.
- `LibBgfxBackend::sun_prop_batches` collects those batches over the outer
  box widened by 40 m and reuses them while the camera stays within 20 m of
  where they were collected, the held sun direction (#371), the world and the
  shadow origin are unchanged, for at most 60 frames (prop LOD follows the
  main camera). Map props do not move, and every cascade still culls them
  against its own frustum, so the draws are those of a fresh collection. The
  instances (dynamic objects included) are still collected every frame.
  Renderer debug option: "Reuse the sun's map props across frames".
- Harness (`scene_shadow_gpu`, references regenerated from `main`): city
  captures byte-identical, threaded and one-thread images identical.
- Day replay, same session
  (`assets/validation/perf-baseline/issue359-sun-cache/`); draws unchanged
  (2,242 by day, all cores):

| Run | Frame | p95 | `sun_collect` | Shadows (host) |
| --- | --- | --- | --- | --- |
| day, all, saved | 4.67 → 3.96 ms | 5.39 → 4.83 ms | 0.71 → 0.27 ms | 0.82 → 0.37 ms |
| day, e4, saved | 7.47 → 6.30 ms | 8.86 → 7.20 ms | 1.24 → 0.40 ms | 1.42 → 0.56 ms |
| day, all, low | 4.21 → 3.79 ms | 4.80 → 4.55 ms | — | 0.77 → 0.37 ms |
| day, e4, low | 6.94 → 5.91 ms | 7.83 → 7.08 ms | — | 1.36 → 0.54 ms |

  Worker submission rose by 0.05 to 0.16 ms: each cascade culls the slightly
  larger cached set. A first measurement with another game running on the
  GPU read all-core frames as slower; it was discarded.

## Weather sky, cloud shadows and fog shafts (#612)

Recorded Valo City drive, day, all cores, saved options (RTX 4080,
i7-13700KF), `scripts/perf_baseline.ps1 -Scenes day -Cpus all -Presets saved
-ReplayPath assetsalidation\perf-baseline\drive.path` with the new
`-Weather` option; the reference is the last #609 build (b9eefe33). Same
session, back to back. ms are means over the drive.

| Run | GPU total | GPU world | Frame (CPU) | Frame p95 |
| --- | --- | --- | --- | --- |
| Before #612 | 4.36 | 1.97 | 5.12 | 5.84 |
| Scattered (default) | 4.67 | 2.30 | 5.25 | 6.07 |
| Broken | 4.82 | 2.55 | 5.27 | 6.01 |
| Fog | 5.00 | 2.91 | 5.37 | 6.23 |
| Clear (first session) | 4.00 | 1.44 | 5.46 | 6.20 |

- The frame stays CPU-bound on this machine; the weather adds GPU time:
  +0.3 ms scattered, +0.45 ms broken, +0.65 ms fog (light shafts), almost
  all in the world pass (sky raymarch, cloud shadows on every receiver,
  shafts). Clear skips the raymarch and costs less than before #612. On a
  GPU four to six times slower this would be 1.5-4 ms.
- A hash without sine in the cloud noise, two sun samples per cloud step
  instead of three and three cloud-shadow samples instead of four changed
  the totals by about 0.1 ms, within noise: ALU in the noise is not the
  bottleneck. Remaining levers, not done: the sky and clouds in a reduced
  resolution target, fewer shaft taps, a cloud/shaft quality option.

Sky quality option (host option 44, docs/rendering/backend.md), same drive,
one session (GPU timings drifted about 10 % from the session above; compare
only within this table). `perf_baseline.ps1 -Presets saved,skylow`; the
script's option variants now edit `openslrr_options.json` (they still wrote
the retired key=value file).

| Weather | High: GPU / world | Low: GPU / world | Saved |
| --- | --- | --- | --- |
| Scattered | 5.18 / 2.58 | 4.84 / 2.26 | 0.34 ms |
| Fog | 5.16 / 3.00 | 4.70 / 2.08 | 0.46 ms (world 0.92) |

Low brings the fog world pass back to about its pre-#612 cost.

## Draws by kind and pass, prop batches merged per mesh (#613)

Direct3D 12 and Vulkan do not lower the submission cost (#479), so the draw
count has to come down. Every submit now records a kind and a pass:
`count_draw` (via `submit_counted` and the direct submits) adds to an atomic
counter per kind x pass; the kind is a thread-local set by the drawing loops
(`set_draw_kind`: batched props, props, pedestrians from `gpu_skin`, cars
from `vehicle_material`/`occupant`, other), the pass comes from the view id.
Views outside the scene passes (OSD, previews) count as Other. The perf log
gains `draws_<kind>` and `draws_<pass>` columns; the debug menu shows the
matrix under "Draws by kind and pass".

Recorded Valo City drive, day, all cores, scattered weather (per frame):

| Kind | Draws | | Pass | Draws |
| --- | --- | --- | --- | --- |
| Batched props | 1,513 | | World | 1,016 |
| Other (city meshes, sky, OSD) | 732 | | Sun cascades | 743 |
| Cars | 192 | | AO prepass | 359 |
| Pedestrians | 139 | | Reflections | 219 |
| Single props | 9 | | Other views | 248 |

- The two city meshes are already merged per material at upload
  (`merge_scene_materials`: city 624 sections to 99, city2 748 to 69;
  13-25 depth sections). Pedestrians are about 5 % of the draws.
- The prop batches are the bulk: 852 batches for only 230 distinct meshes and
  2,426 placements, because the collection splits a mesh's placements across
  world list zones (#264, #266), and each batch costs one draw per section
  (3,026 sections in all) in every pass.
- `draw_prop_batches` now merges the batches of one mesh under the same light
  into one before drawing (thread-local scratch, workers draw lists at once).

Same session, merge off then on (all cores / 4 E-cores):

| | Frame ms | Render thread ms | Draws | Batched draws |
| --- | --- | --- | --- | --- |
| Before, all | 5.45 | 2.40 | 2,589 | 1,500 |
| After, all | 5.31 | 2.23 | 2,368 | 1,279 |
| Before, e4 | 8.45 | 3.64 | 2,605 | 1,515 |
| After, e4 | 8.36 | 3.46 | 2,378 | 1,289 |

About 220 draws fewer: the zones of one mesh are less often visible together
than the batch count suggested. The depth-only passes (sun cascades and AO,
1,100 draws) are the next target: they need no textures for opaque sections,
so the static props could be merged into a few depth meshes.

Depth index buffers (#613, second step): `upload_part` builds a second index
buffer (`ScenePart::depth_ibh`, `depth_draw_groups` in scene_mesh_data.hpp)
when it saves draws: every opaque section of a mesh in one run, the alpha
cutouts one run per texture, channel, reference and flags. `shadow_groups`
index it (`shadow_ibh()`); the nine depth loops (sun cascades, prop batches in
depth, AO prepass, lamp and car tiles, interior sun) use it. Same session,
off then on: draws 2,368 to 2,310, cascade draws 637 to 594, frame 5.16 to
5.11 ms (all cores) and 8.21 to 8.17 ms (4 E-cores); scene_shadow_gpu 29/29.
The adjacent-run merge of `shadow_draw_groups` already left most meshes at
one or two depth sections: the depth passes now cost about one draw per
visible distinct mesh. Going lower means merging different meshes (static
depth meshes per world cell).

Static depth cells (#613, third step). The depth passes still cost about one
draw per visible distinct mesh, so the map props' opaque sections are merged
across meshes for depth:

- `ensure_depth_cells` (bgfx_shadows.cpp, on the API thread each frame
  before the depth jobs, rebuilt when the world or its
  [ground shells](#moving-ground-shells-746) change)
  collects the fixed map batches (`scene_instances_collect_depth_batches`),
  keeps each mesh's opaque, non-blended sections, compacts their vertices and
  writes every placement in world space, positions only (`depth_layout_`, 12
  bytes), into cells keyed by the placement's x/z. The original 128 m
  grid had 356 cells, 504 meshes and 53.8 MB in this Valo City run.
  Since #703 the cells are filled on the job pool
  and handed to bgfx 8 MB per frame (`create_depth_cells`); the passes use
  them once all exist.
- `vs_depth.sc`/`fs_depth.sc` (`depth_program_`): position only, the model
  transform kept apart from the view-projection like vs_shadow.
- The sun cascades and the AO prepass draw the cells that intersect their
  world-space frustum (`draw_depth_cells`, offset by the shadow origin in the
  cascades), then `draw_prop_batches(..., skip_cell_opaque)` draws only the
  alpha-cutout sections of the meshes the cells hold (`depth_cell_meshes_`).
  Lamp and car tiles are unchanged.
- Debug menu Passes: "Static depth cells (cascades, AO prepass)" turns them
  off (`render_debug().depth_cells`).

Recorded Valo City drive, day, scattered, same session, cells off then on:

| | Frame ms | p95 ms | Render thread ms | GPU ms | Draws | Cascade draws |
| --- | --- | --- | --- | --- | --- | --- |
| Off, all cores | 5.53 | 6.27 | 2.35 | 4.69 | 2,310 | 594 |
| On, all cores | 5.30 | 6.01 | 1.95 | 4.70 | 1,857 | 263 |
| Off, 4 E-cores | 8.53 | 9.47 | 3.50 | 5.46 | 2,320 | 598 |
| On, 4 E-cores | 7.80 | 8.61 | 2.84 | 5.07 | 1,865 | 268 |

The 4 E-core frame is 9 % faster; the GPU time does not change. The t00
captures of both runs match except for under 0.5 % of the pixels (foliage
cutouts and the car's rear, at most 73/255), which differ between any two
runs. scene_shadow_gpu 29/29, render_programs_gpu pass.

#613 so far (draws per day frame): 2,589 to 1,857, -28 %.

## Generated map trees and their sun shadows (#613 follow-up)

The stock trees (fa03a, fa06a_03/_04, fa12a_03/_04 and their LODs lod_fa3,
lod_fa6, lod_fa12) are replaced by generated oaks and ashes:

- `tools/tree_gen/gen.mjs` (Node, EZ-Tree 1.1.0 and three 0.187.0, MIT,
  `npm install` in that folder; `node_modules` is git-ignored) builds each
  mesh from an EZ-Tree preset, scales it to the stock height and writes JSON.
  Near meshes: 1,740 to 4,320 triangles, about 70 % leaf cards; far LODs:
  300 to 380 triangles, crossed leaf cards. Leaf normals point out of the
  crown's box ("rounded normals").
- `scripts/build_trees.py <json folder> <patch root>` writes the SCX v4
  meshes (centimetres, Z mirrored like the stock ones; leaves cutout and
  two-sided with alpha reference 128) and the DDS textures Lomb3, Lomb4,
  tree04tru and fa_lod (DXT5, alpha mips that keep the cutout coverage).
- The outputs Elias validated in game are shipped in `patch/objects/meshes`
  and `patch/maps/textures` (patch/README.md, "Generated map trees").

Denser crowns cost the sun cascades: the cascade GPU time rose from 0.72 to
0.97 ms on the recorded drive, nearly all of it in the two coarse cascades
(turning the props off per cascade: 0.04, 0.09, 0.16 and 0.33 ms). Two
general changes bring it back down; they apply to every map prop:

- **Far LOD in the coarse cascades.** `scene_instances_shadow_proxy` maps the
  near mesh of a LOD chain (one render at its nearest level, one at its
  farthest, the same far mesh for every placement) to its far mesh and the
  relative render pose. `sun_prop_batches` builds a second batch list with
  those swaps (`sun_far_batch_cache_`); cascades 2 and 3 (0.4 m and 1 m
  texels) draw it. Debug menu Passes: "Far LOD meshes in the coarse
  cascades" (`render_debug().cascade_far_lod`).
- **Casters a finer cascade covers.** Receivers pick their cascade by eye
  distance and blend into the next one from 85 % of the radius. A caster
  whose shadow (its box swept along the sun until it has dropped its own
  height plus 2 m) stays within 85 % of the finer radius is skipped
  (`shadow_inside_finer_cascade`). A low sun stretches the sweep and keeps
  the caster. Debug menu Passes: "Skip casters a finer cascade covers"
  (`render_debug().cascade_caster_skip`).

Recorded Valo City drive, day, scattered, all cores, both changes off then
on, two interleaved pairs:

| | Cascade GPU ms | GPU ms | Frame ms |
| --- | --- | --- | --- |
| Off | 0.99 / 0.99 | 5.41 / 5.61 | 5.69 / 5.74 |
| On | 0.58 / 0.58 | 5.56 / 5.27 | 5.72 / 5.43 |

The cascade time drops by 0.41 ms in both pairs. The total GPU and frame
times vary by about 0.3 ms from run to run (the world pass alone moved by
0.34 ms between runs), more than the gain, so they do not show it on their
own. The far-LOD swap brings almost all of the gain; the caster skip alone
saved 0.07 ms. Not yet validated by a tester in game.

## Map props from texture arrays and multi-draw indirect (#619)

The batched props still cost one instanced submit per mesh section in the
colour pass: about 450 of a Valo City day frame's 1,720 draws. A bake per
cell would not help. Valo City's props use 252 textures (all 64-1024 px,
DXT1/3/5), so a cell would still need one draw per texture it holds.
Instead, the engine groups the textures and the meshes once per world (per
set of maps since #744):

- **Texture arrays** (`ensure_prop_arrays`, `src/render/bgfx_prop_arrays.cpp`).
  Every texture the batched meshes use is read again on the job pool and
  copied as a layer of an array per format, size and mip chain. The DXT
  blocks are copied as they are, not re-encoded. Arrays get at least two
  layers, since bgfx makes a single layer a plain 2D texture. Valo City:
  23 arrays, 30 MB with the buffers below, built in about 40 ms.
- **One shared vertex/index buffer**. Each section's vertices are copied,
  carrying the row of their material in a small RGBA32F table
  (`s_propMaterials`, [five texels per section material](#array-material-lookups-713)
  for shading, layers and UV sets, base and mix transforms and tint).
  A mesh's sections are sorted into
  one run per key: base array, mix array, and state (two-sided, foliage
  coverage). Valo City: 535 meshes (every LOD level), 22 keys,
  161 materials.
- **Per frame** (`prepare_prop_arrays`, host thread, before the passes).
  The world's prop batches become one instance list per mesh (same 80-byte
  matrix and colour as before) and one command per mesh run, grouped by
  key. A compute pass (`cs_prop_indirect.sc`, view `kPropComputeView` 190,
  ordered before every other view) copies the commands into the indirect
  buffer. bgfx lets only the GPU write an indirect buffer; the commands go
  through a uint32 index buffer because this bgfx gives compute shaders a
  float view of vertex buffers.
- **Drawing** (`draw_prop_arrays`, called from `draw_prop_batches` for
  `prop_batches_`). One indirect submit per key draws every visible mesh of
  it. On D3D11, bgfx turns it into one NVAPI/AGS multi-draw where the
  driver offers it, a loop of indirect draws otherwise. `fs_mesh_arr.sc`
  is `fs_mesh_body.sh` (the former `fs_mesh.sc`) with `PROP_ARRAY`: the
  material comes from the table row (`v_material`, from `vs_mesh_arr.sc`)
  and the maps from the arrays.
- **What stays on the per-mesh path**. Sections with an unsupported or
  oversized texture, batches under another light than
  the first, and every other pass: shadows and AO use the depth cells,
  reflections their own lists. Debug menu Passes: "Map props from texture
  arrays (indirect)" (`render_debug().prop_arrays`).

Missing and paint-stub base textures now use the shared two-layer white
array (#746). Missing mix maps disable the secondary UV operation. Both
paths share format and placeholder detection. A reset reloads the files.
An oversized or failed array upload still goes to the ordinary mesh path
so a usable texture is never dropped. For the same 535 Valo City models,
2,079 array sections and eight ordinary sections became 2,087 array
sections, 23 arrays, 25 draw keys and 32.9 MB (was 32.6 MB).

`scene_shadow_gpu` compares readbacks with absent and placeholder textures,
with and without MSAA, and checks a late file across map reload. Both
11 s fixed Valo City repeats matched all 12 pre-change scene fingerprints
and four full captures each. Later captures varied. One repeat reached a
53/255 channel difference at 5 s, the other stayed within 7/255.

Recorded Valo City drive, day, scattered, arrays off then on (all cores
once, 4 E-cores in two interleaved pairs):

| | Draws | Render thread ms | GPU ms | World GPU ms | Frame ms |
| --- | --- | --- | --- | --- | --- |
| Off, all cores | 1,718 | 1.84 | 4.43 | 2.28 | 5.22 |
| On, all cores | 1,269 | 1.40 | 4.28 | 2.09 | 5.27 |
| Off, 4 E-cores | 1,766 / 1,726 | 2.82 / 2.63 | 4.97 / 4.72 | 2.43 / 2.29 | 8.23 / 7.66 |
| On, 4 E-cores | 1,281 / 1,273 | 2.03 / 1.97 | 4.71 / 4.55 | 2.18 / 2.11 | 7.98 / 7.37 |

The render thread drops by a quarter and the world pass by about 0.2 ms
of GPU. The 4 E-core frame is 3-4 % faster; the all-core frame does not
move, since it is bound elsewhere. The cascade timer reads 0.08-0.17 ms
more with the arrays on. It probably takes the compute dispatch that runs
just before cascade 0; the total GPU time still drops.

The t00/t30/t60/t100 captures match the per-mesh path except for the
pedestrians, which stand elsewhere in each run. Vulkan and D3D12 build
the same arrays and render the props alike. scene_shadow_gpu,
render_programs_gpu and scene_mesh_cache pass. Not yet validated by a
tester in game.

## Instanced identical car parts (#625)

With streamed traffic (#620) cars became the largest draw kind: every part
of a car is its own `SceneInstance`, drawn section by section in the colour
pass, the car depth map (view 1, counted under the Other pass), the AO
prepass and the car lamp tiles. The car depth map also drew every visible
car of the frame, although it only covers 28 m around the followed car.

- **Batches** (`build_car_batches`, `src/render/bgfx_car_batches.cpp`, on
  the host after the main collection). The mesh cache hands every car of a
  model the same `ScxGeometry` pointers; a deformed part gets its own copy.
  Parts that share a mesh, a paint slot and texture, texture replacements,
  back-face culling and a light form a batch when there are two or more of
  them. Lamps, occupants, skinned meshes, cracked glass and see-through
  parts stay alone. A batch is drawn at its leader (its first member in
  `instances_`); the loops skip the other members (`car_batch_at`).
- **Colour pass**. `draw_instance` with a batch submits once per section
  with `vehicle_inst_program_` (`vs_vehicle_inst.sc` + `fs_vehicle.sc`). The
  80-byte instance data carries the model matrix, the paint colour (rgb,
  negative for no paint) and the hidden share of a fading car (w).
  `fs_vehicle` applies the paint as `draw_instance` does (multiply the
  diffuse for a textured, unpainted section, replace it for an untextured
  one; `u_dynamicReflection.z` says which) and dithers on
  `max(u_vehicleFade.x, v_tint.w)`. `vs_vehicle` writes a neutral `v_tint`,
  so a single part keeps the uniforms.
- **Depth passes**. The car depth map, the AO prepass and the car lamp tiles
  draw a batch with `inst_shadow_program_` (`vs_mesh_inst` + the static
  shadow fragment shader), same groups and alpha rules. The car depth map
  now culls parts against its own box (`shadow_bounds_visible`).
- Debug menu Passes: "Car draw reduction (instanced parts, camera
  culling)" (`render_debug().car_instancing`) turns batching and the camera
  culling below off; the menu shows the batches, the parts they draw and
  the parts culled. Draws keep the Cars kind.

Same session, instancing off then on. Recorded Valo City drive, day,
default weather, maximum traffic, all cores (`perf_baseline.ps1 -Traffic 1`):

| | FPS | Frame ms | p95 ms | Flush ms | Render thread ms | GPU ms | Draws | Car draws |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Off | 91.2 | 11.48 | 14.32 | 5.52 | 3.12 | 7.27 | 3,111 | 1,322 |
| On | 105.4 | 9.70 | 11.40 | 4.68 | 1.61 | 4.97 | 1,403 | 249 |

Career save e-1 on Valo City (`--bench-career save/carrer/e-1 --bench-map
ValoCity --bench-drive 40 --bench-traffic 1`, on a copy of the game):

| | FPS | Frame ms | Flush ms | Render thread ms | GPU ms | Physics ms | Draws | Car draws |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Off | 37.5 | 26.77 | 9.25 | 6.74 | 10.43 | 12.63 | 8,415 | 4,360 |
| On | 38.0 | 26.45 | 9.21 | 3.09 | 9.46 | 12.43 | 2,775 | 893 |

Car draws drop by about 80 % and the bgfx render thread by half. The
career frame does not move: this fixed-step bench is bound by vehicle
physics (12.5 ms), which the job-pool islands work addresses. The GPU time
drop on the drive mostly comes from the car depth map no longer drawing
every visible car.

The drive's t10 captures match for the traffic cars (paint, decals, taxis);
pedestrians and the player car's live reflection differ between any two
runs. The t00 captures differ by the camera's settling, so they do not
compare pixel by pixel. render_programs_gpu and scene_shadow_gpu pass. Not
yet validated by a tester in game.

Not done: merging a car's static parts per material into one mesh. After
instancing, the remaining car draws are mostly the unique cars (player,
racers) and the parts of a model seen once; a per-car merge would need a
rebuild on tuning, damage and opening flaps for a few hundred draws at
most. The lamp shadow slots, fixture lights, point shadows and the interior
sun still draw car parts one by one.

### Career flush (#625)

At about 40 fps in career (save e-1, Valo City, 100 traffic cars, racers
and police, `--bench-realtime`), the frame splits into vehicle physics
(7 to 9 ms, moving to the job pool separately), traffic (2.5 ms) and the
render flush (9 to 11 ms). Adding a 3 ms spin inside the flush made the
frame 3.3 ms longer: the flush is fully on the critical path, nothing
overlaps it.

- **World list** (`collect_root`, `src/resources/scene_instances.cpp`). The
  OSD rectangle test (two script field lookups) ran twice per node and
  is now decided once per call. The texture key and path of paint and
  texture replacement sources are cached per resource id for the call:
  every part of a traffic car names the same few. World list 2.3 to
  1.4 ms.
- **Camera culling of car parts** (`build_car_batches`). The collection
  keeps every render node of the world, so every car of the city reached
  the colour pass and the AO prepass, behind the camera too. Car parts
  whose box (plus 0.5 m for a dent or a loose panel, since a deformed part
  keeps its source mesh's box) lies outside the camera frustum are skipped
  there (`car_culled`, `CarBatch::visible`); the shadow, reflection and
  lamp passes keep their own culling.
- The identical-use shortcut did not fire in career. Tracing the actual
  revisions in #746 found repeated CPU poses of springs, dampers, drivers
  and pedestrians. See [incremental residency](#incremental-residency-746).

Same session, interleaved runs, 30 s each, camera culling off (temporary
switch, removed) then on:

| | FPS | Frame ms | Flush ms | Worker submit ms | Render thread ms | GPU ms | Draws |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Off | 49.5 | 20.27 | 8.63 | 6.13 | 2.98 | 10.03 | 2,755 |
| On | 49.7 | 20.18 | 8.47 | 5.46 | 2.49 | 8.76 | 2,321 |

Culling removes about 450 draws, 0.7 ms of worker submits, 0.5 ms of
render thread and 1.3 ms of GPU; the frame moves within noise, as the
host's critical path is the collection (3.2 ms) and the rest of the flush.
With the world list change, career runs at 49 to 50 fps against 39 to 48
before (runs vary between sessions). Screen-edge and damaged cars were not
checked by a tester in game.

## Render main thread cost (#638)

Cause:

- **In game** (2560x1440, 20 active cars, 100 streamed cars), the main
  thread was the limit:
  - render flush took 9.0 ms per frame, against 6.5 ms of GPU;
  - about 3.2 ms of main-thread time fell outside every profiler zone.
- **World list build:** `collect_root` ran `chain_matrix` for each of its
  ~2300 render nodes. That call walks the node's parents and rebuilds each
  ancestor's matrix (Euler angles, bone links). It also walked up to eight
  ancestors again for the fade.
- **Debug menu:** with it open, the menu listed the cars of every scene
  instance on every frame (`part_render_owner` for each car part) for the
  Vehicle tab. That cost 0.26 ms per frame in the bench, whether or not the
  tab was shown.

Fix:

- `collect_posed` replaces `render_nodes_in_world` in `collect_root`. It
  visits the same nodes and builds each one's drawn matrix and fade from
  its parent's, in one pass from the root down. The Z reflection is then
  applied as `chain_matrix` did.
- The debug menu lists the vehicles only while its Vehicle tab is drawn.
- **Painted texture release:** `painter_tick` checked every painted texture
  on every frame to release the unused ones. A texture that no part shows
  cost a scan of every part record and every ref: 0.6 ms per frame in game,
  under `Painter, cursor, camera orbit`.
  - It now looks every 30 frames, so a texture is freed about 90 frames
    after its last use instead of 3.
  - The cheap check (the save's sdat blobs) runs first.
- New timers:
  - `CPU/Main thread/Frame blocks/...` cover the main loop's blocks outside
    the profiler zones: window pump, section adopt, input, camera orbit,
    section UI, mechanic inventory, collision events, ambience and
    triggers, camera/audio/pointers.
  - `.../OSD + debug submission/Debug menu` gave the menu's own cost (draw,
    stats publish, vehicle list), so a report taken with the menu open can
    be read without it. #676 step 1g split it into `Render flush/Debug menu
    build`, `.../Debug menu render` and `.../Debug menu stats`.

Validation:

- **Matrices and fades:** a check build compared `collect_posed` with
  `chain_matrix` and the fade walk for every world node through a
  real-time career bench. That is 19.1 million comparisons, with no
  difference above 1e-4 (relative) and no failed chain.
- **Real-time career bench:**
  - world list build 0.67 to 0.60 ms;
  - render flush 4.7 to 4.2 ms;
  - with the menu open, the menu 0.59 to 0.32 ms.
- **Frame-locked career bench:** the 1355 `[bench]` lines are identical to
  main.
- **In game (2560x1440, VSync on, 19 active cars, 12 racers, 100 streamed),
  with the debug menu open:**
  - the frame went from 19.6 ms (50 FPS) to 16.7 ms, held at 60 FPS by
    VSync;
  - OSD and debug submission 2.1 to 0.98 ms, the menu itself 0.30 ms;
  - world list build 1.4 to 1.15 ms;
  - unmeasured main-thread time 3.2 to 1.25 ms;
  - the GPU took 7.7 ms.
- **In game, with the painter change:**
  - `Painter, cursor, camera orbit` went from 0.6 to 0.016 ms (worst
    0.44 ms on its 30th frame);
  - unmeasured main-thread time went from 1.25 to 0.63 ms;
  - 58.7 FPS, median frame 16.7 ms, with the debug menu open.
- **Remaining costs in that report:**
  - render flush 8.6 ms, of which:
    - scene collection 2.8 ms;
    - sun cascades 1.5 ms (caster collection 0.56 ms);
    - wait for render workers 1.24 ms;
  - the `Painter, cursor, camera orbit` block, 0.6 ms;
  - the window pump, 0.26 ms;
  - ambience and triggers, 0.29 ms.

Not fixed:

- Every 30th frame still pays the full painted-texture check (0.6 ms in
  game, 0.27 ms in the bench).
- The world list is still rebuilt on every frame. The remaining
  per-node work (geometry, shadow info, texture keys) is about 0.25 us per
  node.
- The career bench spawns no racers, so it does not reproduce the in-game
  load of 20 active cars.

## Render worker wait (#640)

Cause:

- In game, the main thread waited 1.25 ms per frame in `run_worker_submits`
  for the render workers.
- New timers split the window in the real-time career bench:
  - the host's own share (blended world, garage scene) took only 0.07 ms;
  - the first job started after 0.055 ms;
  - the longest of the ten jobs took about 0.75 ms;
  - the host waited 0.86 ms.

Fix:

- The game interface (`draw_osd`, views 7 and 70) is submitted inside the
  worker window, in the world's `host_after`. It is no longer submitted
  after the flares, skid marks and particles.
  - Its views, buffers and textures belong to the host. Worker jobs read
    only the texture snapshot taken at the window's start.
  - A frame without the window (menus, FMV) submits it at its old place.
  - `submit_game_osd` runs it once per frame.
- `resolve_texture` reads the snapshot only on worker threads. On the host
  thread during the window, it uses the texture cache, which no worker
  touches.
- New timers:
  - `CPU/Threads/Render workers/Job N`;
  - `Render flush/Worker window/{Host work, Until first job starts}`;
  - `Render flush/Game OSD`;
  - `Render flush/Flares, skid marks, particles`;
  - `Render flush/Viewport preview draws`.

Validation:

- **Real-time career bench:**
  - wait for render workers 0.86 to 0.14-0.26 ms;
  - render flush 4.1 to 3.6 ms;
  - 111 to 121-123 FPS.
- **Frame-locked career bench:** the 1355 `[bench]` lines are identical to
  main.
- **`--bench-shots` capture:** the interface (top bar, GPS, gauges, car
  status) draws as before.
- **In game** (2560x1440, VSync on, 18 active cars, 100 streamed, debug menu
  open):
  - wait for render workers 1.25 to 0.37 ms, with the game OSD (0.89 ms)
    inside the window;
  - render flush 8.9 to 8.4 ms;
  - the interface draws normally.
  - The session had crashes (crush cages up to 5.5 ms), so its frame times
    (median 17.4 ms) do not compare with the earlier report.

Not fixed:

- The flares, skid marks and particles (0.31 ms in the bench) still run after
  the window. They share world state (fog, lighting) that would need an
  audit before they could overlap.
- The longest worker job (about 0.75 ms) is not split.

## World list cache (#642)

Cause:

- `world_instances` rebuilt every `SceneInstance` of the world on every
  frame (about 1,050 drawn nodes in the career bench): mesh lookup, shadow
  flags, texture keys, paint slot, texture replacements.
- Almost none of these inputs change from one frame to the next; only the
  matrix, the fade and the lighting do.

Fix (`src/resources/scene_instances.cpp`, `update_world_list`):

- The world list is kept between frames, with one `WorldEntry` per render
  node. The entry records the inputs its instance was built from: key,
  kind, source mesh and its revision, type id, deformed type, colour,
  paint, light flags, vehicle material, occupant, glass, sky, alias and
  texture replacements.
- While the node sequence and the drawn nodes are unchanged, an entry whose
  inputs are unchanged gets only this frame's matrix, fade and lighting, in
  place. A changed entry is rebuilt in place.
- Otherwise the list is relinked: each node whose inputs are unchanged moves
  its instance into the new list, found by node pointer; only the others are
  built. A lamp turning on or a car part appearing no longer rebuilds the
  whole list.
- `WorldRefresh` says how an entry follows its node:
  - `Place` (most nodes): matrix, fade and lighting;
  - `Pose`: a CPU-posed character (drivers) also asks `character_posed` for
    its current pose;
  - `Rebuild`: rebuilt every frame (a line mesh edited in place, a skin
    palette, a flags-640 cue, which also follows a change of render owner).
  - A deferred GPU-skinned walker keeps its bind mesh, so it is `Place`.
- `g_mesh_generation` counts the changes that can swap the mesh of an id
  already cached (a cache clear, `scene_instances_override_mesh`). A kept
  entry skips the two mesh cache lookups while it is unchanged.
- The build code is shared with `collect_root` (`build_instance`), which
  other roots (previews, inventory) still use for a fresh list.
- New stats: `Render/World list/{Entries built, Entries kept, Relinks}`.

Validation:

- **Check build (frame-locked career bench):**
  - a temporary build compared the kept list with a full `collect_root`
    every frame, field by field: 12.46 million instances, 0 differences;
  - the 1355 `[bench]` lines are identical to main.
- **Real-time career bench:**
  - about 47 entries built per second against 100,000 kept, about 10
    relinks per second;
  - world list build 0.71-0.77 to 0.49-0.60 ms;
  - scene collection and residency 1.34-1.45 to 1.02-1.24 ms.
- **In game:** not yet validated.

Not fixed:

- The node walk (`collect_posed`) still costs about 0.29 ms in the bench:
  per node, a `gameref_get` and a `character_linked_bone` lookup and the
  interpolated render matrix.
- The skip decisions (OSD rectangle fields, lit lamps) cost about 0.14 ms;
  they are read again every frame.
- `Pose` entries still pose their character each frame (about 60 drivers
  in the bench).

## Per-frame scans of every ref (#646)

Cause:

- `CPU/Main thread/Physics sync/Collision prepare` cost about 1.3 ms per
  frame in career. Sub-timers on the bench showed that the render node walk
  and the matrices took about 0.15 ms. `gameref_process_collision_requests`
  took the rest, about 0.55 ms: it visited every entry of `g_refs`, about
  10000 refs in career, to find the few queued collision activations.
- `gameref_poll_timers` (frame start, counted under `CPU/Main
  thread/Scripts`) visited every ref the same way, for the few that hold a
  timer: about 0.68 ms on the bench.
- The cost is the visit itself: each `GameRefState` is large, so each
  entry is a cache miss.

Fix:

- `gameref.cpp` keeps the keys of the refs given a timer
  (`gameref_add_timer`) and of the refs with a queued collision activation
  (`gameref_request_active_collision`). The poll and the promotion visit
  only those.
- A stale key (ref removed, timers cleared, collision already active) is
  dropped at its next visit. `gameref_clear` empties both.
- Timers due on the same frame fire in the order of the timer set rather
  than of `g_refs`. Both orders follow pointer hashes and were never
  defined.

Validation:

- Frame-locked career bench (seed 3, recorded drive): identical to main
  (1355 lines).
- Real-time bench, two runs against two runs before: collision prepare
  0.17 ms (was 0.62 and 0.74), scripts 0.30 ms (was 0.91 and 1.03).
- In game, career at 2560x1440 with VSync (18 active cars, 12 racers,
  100 streamed cars): collision prepare 0.34 ms (was 1.28), scripts
  0.36 ms (was 1.69), physics sync 4.1 ms (was 5.1); 63.3 FPS, 15.7 ms
  per frame (was 60.7 FPS, 16.2 ms).
- The same report includes #645's four reflection faces per frame:
  reflections 1.9 ms on the main thread (was 0.64 with one face), so the
  render flush rose from 7.8 to 9.2 ms.

## One reflection collection per frame (#650)

Cause:

- Since #644 the renderer captures four reflection faces per frame by
  default. `CPU/Main thread/Render flush/Reflections` rose to about 1.9 ms
  in career (0.64 ms with one face).
- Each face ran its own `scene_instances_collect`. That copies the whole
  world list (about 1100 instances on the bench) and filters the map props
  for the face's frustum. On the bench, with three faces per frame, the
  collections took 0.34 ms of the 0.60 ms, the prop batches 0.14 ms and
  the texture snapshots 0.02 ms.

Fix:

- `update_reflections` makes one collection per frame for all its faces.
  They share one origin, so the collection covers a box of `far_plane`
  (150 m) around it.
- Each face's job drops the instances outside its own frustum with
  `reflection_face_visible` (`src/render/reflection_capture.hpp`). The test
  uses a sphere that encloses the scaled mesh box. World list instances
  were not culled per face before, so a face draws no more than it did.
- The texture snapshot and the sky test also run once per frame.
- The prop batches are still collected per face, for their own frustum.

Validation:

- Real-time career bench, two runs: reflections 0.40 and 0.39 ms
  (0.60 ms before), world list copies 0.09 ms (0.13 ms).
- In game, career at 2560x1440 with VSync and four faces per frame:
  reflections 0.90 ms (was 1.93), render flush 8.1 ms (was 9.2), 69.8 FPS
  and 13.9 ms per frame (was 63.3 FPS, 15.7 ms). The faces' GPU time is
  unchanged (views 72 to 78: 0.27, 0.35, 0.11 and 0.04 ms, against 0.29,
  0.30, 0.12 and 0.04 ms).

## World list lamp toggles (#664)

In career (2560x1440, about 2400 entries), `World list build` cost 1.17 ms
per frame, with 38 relinks per second.

Cause: a relink followed any change in the drawn nodes, and the lamp mesh of
every traffic car's brake light is drawn only while its pedal is pressed
(`part_lamp_lit`). Each brake rebuilt the whole list by node, and built the
lamp's instance again.

Fix (`src/resources/scene_instances.cpp`, `update_world_list`):

- The list relinks only when the node sequence changes. In place, a node that
  stops being drawn removes its instance by moving the last one into its slot
  (`g_world_owner` gives the entry of each instance); a node that starts being
  drawn appends its instance.
- The list's order then no longer follows the node order. The consumers do
  not depend on it: the frame's collections filter it, and the ground shells
  never switch.
- New stats: `Render/World list/{Collect posed, Drawn scan, In place,
  Relink}`.

Validation:

- **Frame-locked career bench**: the 1355 `[bench]` lines are identical.
- **Real-time career bench** (about 1170 entries): relinks in the last second
  5 to 0. The list costs 0.55 ms: the tree walk 0.26, the drawn scan 0.14 and
  the in-place pass 0.15 ms.
- **In game** (career, about 2550 entries): relinks 38.5 to 5.9 per second;
  `World list build` 1.17 to 1.08 ms. The tree walk costs 0.50 ms, the drawn
  scan 0.31 ms, the in-place pass 0.22 ms and the relinks 0.05 ms.

Not fixed:

- The tree walk and the drawn scan visit every node each frame on the host
  thread: a hash lookup per node for its bone link and its children, and two
  script field lookups for the OSD rectangle test.
- The frame's collections still copy the whole list (`World list copies`,
  0.25 ms in game).

## World list walk and drawn scan (#666)

After #664, in career (about 2550 nodes), the world list still cost 1.08 ms
per frame: the tree walk 0.50 ms and the drawn scan 0.31 ms.

Cause (cycle counts in the career bench): cache misses, not arithmetic.

- The drawn scan's OSD rectangle test (`osd_rectangle`) read two fields of
  every node's script object: the object and its field map are cold.
- The walk looked every node up in the character bone links
  (`character_linked_bone`), a map that holds a few dozen children.

Fix:

- `GameRefState::osd_rect` marks the nodes whose script object a Rectangle
  constructor gave the `_rect` field (`natives_renderref.cpp`; `setMatrix`
  sets it again for a projected rectangle). `osd_rectangle` reads the fields
  only for those. Only that constructor writes `_rect`.
- `character_linked_bone` first tests a 4096-bit set of the linked children's
  hashes (`g_link_bits` in `src/resources/character.cpp`), cleared with the
  links; the map uses a multiplicative pointer hash.
- `car()` in `part_runtime.cpp` bounds its walk instead of filling a set: a
  heap allocation per call. `part_lamp_lit` names the game clock's class and
  field with static strings.

Validation:

- **Frame-locked career bench**: the 1355 `[bench]` lines are identical.
- **Real-time career bench** (about 1170 drawn nodes): drawn scan 0.30 to
  0.02 ms, tree walk 0.26 to 0.21 ms, `World list build` 0.55 to 0.37 ms.
- **In game** (career, about 2650 entries): drawn scan 0.31 to 0.08 ms,
  `World list build` 1.08 to 0.89 ms. The tree walk stays at 0.49 ms.

Not fixed:

- The walk still resolves each child through the GameRef map (a cache miss
  per node).
- A node whose GameRef state is created again for a Rectangle's script object
  without its constructor or `setMatrix` would lose `osd_rect`; no such path
  is known.

## Sun shadow caster collection (#669)

In career, `CPU/Main thread/Render flush/Shadows/Sun cascades/Caster
collection` cost 0.57-0.65 ms per frame in game, with worst frames at 1.6-1.9
ms.

Cause (phase stats `Render/Sun casters/...`, real-time career bench):

- `Instances`, the outer-frustum `scene_instances_collect`, was almost all of
  the average: 0.34-0.60 ms. It copied the whole world list (about 1,200
  instances, with their texture replacement vectors; vehicles, walkers and
  lamps included, which no sun cascade draws) and then walked every placement
  of every visible map cell, batched ones included, to find the few unbatched
  props.
- The worst frames are the 60-frame rebuild of the cached map-prop batches
  (`sun_prop_batches`, #359): batch collection about 1.1 ms and a serial
  far-LOD swap (#613) about 0.7 ms under load.

Fix:

- `scene_instances_collect_casters` (`src/resources/scene_instances.cpp`)
  copies only the world instances a static depth pass can draw (geometry, not
  sky, vehicle, occupant, skinned, lamp or emissive) and skips emissive
  props and the signal glow; the ground props still hang from the unfiltered
  world list. The sun cascades and the lamp tiles' static scenery use it.
  Their own filters are the same, so the casters (and the caster-cache stamps)
  are those of before, in the same order: about 160 instances per frame
  instead of 1,200.
- Each map cell keeps the ascending indices of its unbatched props
  (`GroundPropCell::unbatched`) and each map the cells that have any
  (`GroundPropMap::unbatched_cells`, in `cells` order, filled once the cells
  are complete). Every `scene_instances_collect` (main view, reflections,
  shadows) walks those instead of every placement; the output is unchanged.
- `sun_prop_batches` gives each near batch its far-LOD slot and range on the
  host thread, then places the instances on the job pool in the serial order.

Validation:

- **Frame-locked career bench**: the 1355 `[bench]` lines are identical.
- **Real-time career bench**, back to back with the same build without the
  fix (the machine was shared with other builds, so FPS varied): `Caster
  collection` 0.37 / 0.63 ms to 0.15 / 0.14 ms; `Instances` 0.34 / 0.60 ms to
  0.15 / 0.12 ms. The rebuild frames' far-LOD swap went from 0.72 to 0.37 ms.
- No capture: the set and order of draws is unchanged by construction.

Not fixed:

- The 60-frame rebuild of the sun's map-prop batches still costs about
  1 ms in one frame (collection over the widened outer box, already on the
  job pool).

## Frame environment snapshot (#676, step 1a)

Step 1 of the render thread split separates `flush()` into a host collection
phase and a submission phase that reads only a frame snapshot. This first
part covers the environment.

- `LibBgfxBackend::capture_frame_env` (`src/render/bgfx_lib_backend.cpp`)
  runs once at the start of `flush()`, after the frame cache guard, and once
  at init. It stores the world sun (`scene_instances_light`), the scripted
  sun (`scene_sun`), the clock (`scene_sun_time`) and the world sun with the
  day cycle applied, the sun state, the weather and the cloud offset in
  `env_`.
- `draw_sky`, `refresh_distance_fog`, the particle and cloud uniform binds
  (`src/render/bgfx_lighting.cpp`), the night overlays, the garage part
  light and the shadow code (`src/render/bgfx_shadows.cpp`; the interior sun
  takes `scene_sun_apply_day_cycle_at(interior_sun_, env_.sun_time)`) read
  `env_`. Several of these ran on worker encoders and read the live state;
  `weather_cloud_offset` could even reset the offset from a worker before
  the first weather tick.

Validation:

- **Frame-locked career bench**: the 1355 `[bench]` lines are identical.
- **Captures** (30 s, the same bench against the build without the change):
  sky, lighting and shadows match; the differences are the HUD text and a
  sub-pixel camera and pedestrian shift that the capture bench does not hold
  still.

Not fixed:

- The other live reads of the submission phase (particles, skid marks,
  flame jets, car lights, FMV frame, OSD, previews, shadow and reflection
  collection) are the next parts of step 1.

## Frame draw snapshot (#676, step 1b)

The second part of step 1 snapshots the simulation output that the draws
read.

- `LibBgfxBackend::capture_frame_draws` (`src/render/bgfx_lib_backend.cpp`)
  runs right after the environment capture. It copies the particles, the
  particle clouds and skid styles (both only appended to, so copied when
  they grow), the skid mark vertices (when `skid_marks_revision` moves), the
  exhaust jets and their atlas, and the car lights, into `draws_`.
  `capture_frame_movie` copies the movie frame, its serial, size and
  letterbox after `video_fmv_pump`.
- The particle, smoke shadow, AO prepass, skid mark, jet, nitro flare,
  car lamp and movie draws read `draws_`. `frame_car_lights()` keeps the
  harness's `car_lights_override_` first.
- `part_car_lights` was called twice a frame (lamp lights and nitro flares)
  and walked all 2,000 to 4,000 part records each time. It is now called
  once, walks a cached list of the records with lamps or a backfire flash
  (`light_list` in `src/resources/part_runtime.cpp`, rebuilt with the car
  list, on `collect_lamps` and when a flash starts), and asks which lamps are
  lit before looking up the render matrix.
- `part_flame_jets` returns at once while no jet lives
  (`g_flame_jet_bound`, recounted on each walk).
- The snapshot has its own stat, `CPU/Main thread/Render flush/Frame
  snapshot`.

Validation:

- **Frame-locked career bench** (first 30 s, 301 lines): identical.
- **Real-time career bench** (30 s, day): the snapshot costs 0.10 ms a
  frame, of which 0.09 ms is `part_car_lights`. Before the list and the lit
  check, that one call was 0.18 to 0.26 ms and it ran twice. The jets went
  from 0.11 ms to 0.
- **Captures**: day captures match the build without the change apart from
  traffic and pedestrians, which the capture bench does not hold still; at
  night the headlights and brake lamps light.

Not fixed:

- `part_lamp_lit` still looks up the chassis record and, for a headlight,
  the script clock for each lamp.
- The shadow and reflection collection, the OSD and the previews still read
  live state from the submission side (the next parts of step 1).

## Frame scene reads (#676, step 1c)

The third part of step 1 takes the scene graph reads out of the light and
shadow passes.

- `scenery_lights_place` (`src/resources/script_lights.cpp`) places every
  scene-lighting street lamp by its parent's drawn matrix once, in registry
  order. New `scenery_lights_select` and `scenery_lights_near` overloads read
  that list; the old ones (callback form, used by the tests) place and then
  call them. A night frame walked every lamp parent's matrix twice before
  (light selection, then the lamp shadow candidates); now once.
- `LibBgfxBackend::collect_frame_scene` (`src/render/bgfx_lib_backend.cpp`)
  runs after `sync_instances`, before `update_local_light`, and fills
  `scene_`: the placed lamps (outside garages, at night, local lights,
  street lamps and lamp lighting on), the chassis of each vehicle instance
  (only while a headlight is lit and headlight shadows can draw), and the
  followed car, the controlled car and their drawn matrices. The lamp and
  headlight focus are still set at the same point of the frame.
- `update_scenery_lights`, `update_lamp_shadows` and
  `update_headlight_shadows` read `scene_`. `update_local_light` (car,
  street and garage script lights) issues no bgfx call: it is collection
  and keeps its own reads.
- The passes' world queries (`scene_instances_collect_casters`,
  `scene_instances_collect_batches`, `scene_instances_collect`,
  `scene_instances_outdoor`, `scene_instances_shadow_proxy`) read the world
  list built once per frame under the frame cache and the ground prop maps.
  They stay in the passes; step 2 must keep that list stable for the
  submission thread (double-buffered in `scene_instances`) instead of
  copying the casters of every pass.
- Stat: `CPU/Main thread/Render flush/Frame scene`.

Validation:

- **Frame-locked career bench** (first 30 s): identical.
- **Night captures** (22:00, against step 1b): the first shot differs in 111
  pixels; the street lamps light the car park and cast. Later shots differ
  where traffic does.
- **Real-time night bench** (30 s): `Frame scene` 0.36 to 0.40 ms, of which
  lamp placement 0.04 ms and the chassis lookup 0.35 ms. The chassis lookup
  ran in `update_headlight_shadows` before, at the same cost.

Not fixed:

- The chassis lookup (`part_render_owner` and `part_chassis` for every
  vehicle instance, 0.35 ms on a night frame) is unchanged; it could be
  carried on `SceneInstance` by the world list instead.
- The debug window's vehicle list still calls `part_render_owner`.
- The OSD and the previews (the next parts of step 1).

## OSD snapshot (#676, step 1d)

The fourth part of step 1 copies the interface the frame draws.

- `LibBgfxBackend::capture_frame_osd` (`src/render/bgfx_lib_backend.cpp`)
  runs before `submit_game_osd` is defined, with the same condition that
  decided whether `draw_osd` runs. When the interface draws, it calls
  `osd_sync_button_pictures` (which writes script fields, so it must stay
  on the host), then copies the widgets and text lines into `osd_frame_`.
  For each widget it records what `draw_osd` used to ask the registry or
  the scripts: its owner is modal, its focus plate is visible, its highlight
  is the disabled one. It also records the hover (index and whether it is a
  slider), the page background layer, the highlight paths, the loading
  picture and dialog, the vehicle HUD (`part_vehicle_hud`), the right
  button, whether a full-screen script camera exists, and the game clock for
  the tooltip delay.
- `draw_osd`, `draw_osd_texts`, `draw_tooltip` and `draw_vehicle_hud`
  (`src/render/bgfx_osd.cpp`) read `osd_frame_` and the movie flags of
  `draws_`. Fonts and textures still come from their caches.
- Stat: `CPU/Main thread/Render flush/OSD snapshot`.

Validation:

- **Frame-locked career bench** (first 30 s): identical.
- **Capture** (day, against step 1b): the HUD region is identical.
- **Real-time bench** (30 s, day, 205 widgets and 49 lines): the snapshot
  costs 0.28 ms a frame. The copies are 0.016 ms; `part_vehicle_hud`
  (0.14 ms) and `osd_sync_button_pictures` (0.11 ms) ran in `draw_osd`
  before, so `Game OSD` dropped by the same amount.

Not fixed:

- `part_vehicle_hud` (0.14 ms) and `osd_sync_button_pictures` (0.11 ms) are
  worth a look of their own.
- The tooltip may still load its font from the submission side.
- Menus, dialogs and tooltips are not in the bench; they need the in-game
  check.
- The previews (step 1e).

## Preview snapshot (#676, step 1e)

- `sync_instances` (`src/render/bgfx_lib_backend.cpp`) records whether each
  slot camera has a drawn transform (`Preview::placed`) when it collects the
  previews, and the full-screen camera's viewport inset and priority
  (`preview_main_inset_`, `preview_main_pri_`).
- `draw_previews` reads those and the movie flags of `draws_` instead of
  `scene_instance_transform`, `fullscreen_script_camera`, `gameref_get` and
  `video_fmv_is_playing`. The transform only decided whether a slot draws;
  the view comes from the camera state copied into `Preview`.

Validation:

- **Frame-locked career bench** (first 30 s): identical.
- The bench has no preview slot; the garage parts bar, the catalog and the
  inset cameras need the in-game check.

## Collection and submission split (#676, step 1f)

The last part of step 1 makes `flush()` two phases.

- `LibBgfxBackend::collect_frame` (`src/render/bgfx_lib_backend.cpp`) reads
  the game and returns false when the frame is not presented. It covers:
  - the snapshots (environment, draws, movie);
  - the window size and swap chain flags;
  - the camera and the distance fog;
  - `sync_instances`;
  - the decision to show the frame;
  - the OSD copy;
  - `collect_frame_scene` and `update_local_light`.
  It makes no bgfx call apart from `bgfx::getCaps`. What the submission
  needs from it is in `FrameCollect`: the video options, the loading and
  covered flags, the reset flags, the camera, the world viewport, the view
  and projection, the movie backdrop and the debug flag.
- `LibBgfxBackend::submit_frame` starts with the GPU work that used to be
  interleaved with the collection: `bgfx::reset` (a size change stays
  pending in `reset_pending_` across frames that stop after the
  collection), `ensure_depth_cells`, `ensure_prop_arrays` and
  `update_residency`. Then come the passes, the world, the OSD, the
  previews, the debug menu and `bgfx::frame`.
- `update_residency` is the second half of the old `sync_instances`. It
  and `cache_scene_mesh` take the deformed state from `SceneInstance::deformed`,
  which `scene_instances` sets when it builds an instance (the node's
  `deformed_geometry` is the drawn mesh). They no longer call `gameref_get`.
- The OSD copy, `collect_frame_scene` and `update_local_light` now run
  before the first view is set up instead of between the passes. They make
  no bgfx call, so the frame is unchanged.

Validation:

- **Frame-locked career bench** (first 30 s): identical.
- **Captures** (against step 1d): the HUD region differs in one pixel, the
  day shot in distant trees and traffic, the night shot in 46 pixels.
- **Real-time bench** (30 s, day): 92.2 FPS against 93.4 with step 1d. A
  first run at 83.6 FPS was slower in every stat, physics thread included,
  so the machine was loaded.

Not fixed:

- The debug menu (ImGui, the Vehicle tab's `part_render_owner`) and the
  host input handling still run in the submission.
- `scene_instances_collect*` in the shadow and reflection passes read the
  per-frame world list: step 2 must double-buffer it in `scene_instances`.
- The tooltip may load its font from the submission side.

## Debug menu, input and tooltip font in the collection (#676, step 1g)

The last game reads of the submission move to the collection.

- `DebugOverlay::draw` (`src/render/debug_overlay.cpp`) is split in two:
  - `build` runs at the end of `collect_frame`. It begins the ImGui frame
    (`imguiBeginFrame`, whose only bgfx call is `bgfx::getCaps`) and makes
    the widgets, which read and edit the game. The Vehicle tab's car list
    (`part_render_owner`, `part_debug_chassis`) and the registered lamp
    count are read there too.
  - `render` runs in `submit_frame`. It creates ImGui's bgfx resources the
    first time the menu shows (that frame draws no menu) and then calls
    `imguiEndFrame`, which is `ImGui::Render` plus the draw lists to bgfx.
- The menu no longer calls `bgfx::getStats`. After `bgfx::frame` the
  submission runs `publish_debug_stats` (renderer counters, now with the
  reflection status line) and `render_frame_stats_capture`
  (`src/render/render_debug.hpp`), a copy of bgfx's stats with their view
  list. The next build reads both, so the menu shows the previous frame.
- The host input block (the pointer the menu captures, `osd_set_hover_at`)
  and `debug_was_visible_` run after the build, in the collection.
- The window reveal check (`video_fmv_frame_ready`, the garage and OSD
  flags) is decided in the collection: `FrameCollect::reveal`.
- The tooltip no longer loads its font while drawing. `draw_tooltip` sets
  `tip_font_wanted_` once and `capture_frame_osd` loads `slii11` at the next
  collection; the first tooltip shows one frame later.
- Timers: `CPU/Main thread/Render flush/Debug menu build` (with `Vehicle
  list`), `.../OSD + debug submission/Debug menu render` and `.../Debug menu
  stats`.

Validation:

- **Frame-locked career bench** (first 30 s): identical.
- **Capture with `--debug-overlay`**: the menu draws, with the GPU time,
  render thread time and draw count from the published stats.

Not fixed:

- `scene_instances_collect*` in the shadow and reflection passes read the
  per-frame world list: step 2 must double-buffer it in `scene_instances`.
- Step 2 must hand these between threads: the published stats
  (`render_debug_stats`, `render_frame_stats`), `DebugOverlay`'s
  `initialized_`/`built_` and ImGui's draw data (valid until the next
  `NewFrame`), and the menu's render options and `render_debug()` overrides
  that the passes read live.

## Frozen world frame (#676, step 2a)

Step 2 runs the submission on its own thread, one frame behind the
collection. The world queries of the passes (`scene_instances_collect`,
`_collect_casters`, `_collect_batches` in the shadow, reflection and prop
array code) read the game on every call. This step makes them read only what
the collection built.

- `src/resources/scene_instances.cpp` keeps a `WorldFrame` next to the world
  list: one `WorldShell` per world instance that carries ground props, with
  its script matrix (`scene_instances_script_matrix`), its lighting and its
  traffic signal glow (`signal_geometry`, which reads `race_signal_revision`),
  plus the night flag (`scene_sun_is_night`). `build_world_frame` also brings
  each map's world cache to its shell (`refresh_world_cache`).
- `world_frame` builds it once per frame scope, from the world list, the
  first time a query needs it. A world list rebuild, `scene_instances_frame_cache`
  and `scene_instances_set_resources` invalidate it. Outside a frame scope a
  query builds a fresh one, as before.
- `collect_scene` and `scene_instances_collect_batches` loop over the frame's
  shells instead of the world list, and test `night_only` against the frame's
  flag.
- `scene_instances_freeze_world` (end of `collect_frame`) builds the world
  list and the shells in the collection even when no collection query ran.
- `update_static_shadow_inner` (`src/render/bgfx_shadows.cpp`) tests
  `outdoor_lighting_`, set by the collection, instead of calling
  `scene_instances_outdoor`, which walks the world's children. `eye` is set
  only with a world camera, so the test is unchanged.

Validation:

- **Frame-locked career bench** (first 30 s): identical.
- **Night captures** (22:00): they differ from the step 1 captures in
  traffic, pedestrians and the light their headlights cast. Two runs of the
  same build differ as much (657,016 pixels on the last shot), so this is
  real-time variance.

Not fixed (step 2b and 2c):

- The world list (`g_world_list`), the frame's shells and the ground prop
  maps are still shared: collection N+1 rebuilds them while submission N
  would read them. They need double buffering or immutable per-frame copies.
- Shared state the queries still touch:
  - `prop.hidden`, written by `show_dormant`;
  - the LOD level and epoch, which are atomic;
  - the mesh cache (`geometry`), which loads on a miss;
  - the static scratch vectors in `collect_batches` and `collect_scene`.

## World snapshot and shared scene caches (#676, step 2b, part 1)

With the submission one frame behind, collection N+1 and the game rebuild
the world list while submission N queries it. Here `scene_instances` stops
sharing mutable state with the submission's world queries.

- `scene_instances_freeze_world` (`src/resources/scene_instances.cpp`) now
  returns a `SceneWorldSnapshot`. It holds copies of the world list, the
  frame's `WorldFrame` (ground prop shells, night flag) and the prop LOD view
  (`update` off), plus the world root. `FrameCollect::world` carries it.
- `submit_frame` binds it with `scene_instances_bind_world` for its thread
  (`thread_local t_bound_world`):
  - `world_instances`, `world_frame` and `prop_lod_visible` read the bound
    copy;
  - `scene_instances_world()` returns its root;
  - the collection's own queries still read the live world.
- `g_size_filter` and the scratch vectors of `scene_instances_collect_batches`
  (`cells`, `hit_runs`, `slot_fill`) are per thread. The scratch vectors are
  aliased by a local reference before the job loop, so the job threads use
  the caller's copy.
- `g_mesh_mutex` (a `shared_mutex`) guards `g_meshes`, `g_overrides` and
  `g_shadow_proxies`. `geometry` loads a missing mesh outside the lock.
- `show_dormant` writes `GroundProp::hidden` through `std::atomic_ref`, and
  the queries read it the same way (`prop_hidden`).
- `scene_instances_set_resources` and `scene_instances_add_ground_props` call
  the hook from `scene_instances_set_submission_join` first. A snapshot's
  shells point into the ground prop maps. The hook is unset until the
  submission thread exists.
- New stat: `CPU/Main thread/Render flush/World snapshot` (about 0.11-0.13 ms
  per frame in the career bench).

Validation:

- **Frame-locked career bench** (first 30 s): identical.
- **Real-time bench:** not measured. The machine was loaded during the runs:
  input handling was 10 times slower and the physics solver 3.5 times slower
  than in the step 1f run, unrelated to rendering.

Not fixed (step 2b, part 2):

- A moving shell overwrote the placements used by an older submission.
  [The shell placement change](#moving-ground-shells-746) fixes that.
- The rest of this list became part 2 below, after the step 2 design changed
  to variant B.

## Submission reads nothing the game thread writes (#676, step 2b, part 2)

Step 2 runs submission N beside the game update of frame N+1 (variant B,
chosen on 2026-12-04), not beside collection N+1. Collection N+1 waits for
submission N, so the two phases never overlap. The members they share
(`instances_`, the batches, `env_`, `draws_`, `scene_`, `osd_frame_`, the
lights, the fog terms, `scenery_lamps_`, `frames_`, the feedback members)
need no second copy. The display latency is still one frame. The estimate
from the in-game report (ValoCity, 2560x1440) is the same main-thread time as
full double buffering: the game update (about 4.9 ms) is longer than the
submission (about 3.9 ms). Full double buffering can be added later if the
submission becomes the longer one.

What remained was everything the game thread changes while the submission
runs:

- **Options.** `frame_graphics()` and `frame_debug()` return the
  collection's copies of `host_enhanced_graphics()` and `render_debug()`. The
  collection copies them at its start and again after the debug menu build,
  and in `open`. Every backend read (worker jobs included) uses them, and so
  do the shadow resolution helpers, which take them as parameters.
- **Garage and overlay flags.** `set_garage_viewport` and `set_osd_overlay`
  record requests (`garage_request_`, `osd_overlay_request_`), which
  `osd_draw_enabled` reads. The collection copies them into `garage_` and
  `osd_overlay_` at its start.
- **Texture ids.** `capture_frame_textures` resolves, after the world
  snapshot, the texture paths the flares draw: the world sun's flare, the
  nitrous lights' flares and the skydome's daylight flare.
  `scene_instances_texture` reads live script objects, so the submission
  only looks up `draws_.textures`. The GPS picture of the vehicle HUD is
  resolved in `capture_frame_osd`.
- **Fonts.** `capture_frame_osd` keeps the loaded fonts of its texts and of
  the tooltip (`slrr_font_share`, a `shared_ptr`) together with the tooltip
  font key and the pointer position. The text draws read `frame_font` and
  measure with `slrr_font_measure_px(const SlrrFont&, ...)`. The collection
  lists the GPU font textures whose font is gone; the submission destroys
  them.
- **Paint textures.** A recursive mutex in `paint_texture.cpp` guards the
  registry's changes and the renderer's reads. `paint_texture_handle` reads
  the revision and copies the shown pixels with `paint_texture_copy_shown`.
  The released-texture check moved from the `flush` prelude to the start of
  the submission, and so did `++frames_`.
- **Street lamp count.** `scene_.scenery_registered` replaces
  `scenery_lights_count()` in `update_lamp_shadows`.
- **Screenshots.** `request_screenshot` queues the path, and the submission
  requests it before its `bgfx::frame`.
- **Window.** The submission only sets `reveal_ready_`. The next collection
  shows the window on the game thread, which owns it, so the submission
  thread never waits on the window's messages.
- **Debug menu.** `DebugOverlay::build` ends with `ImGui::Render`. The
  submission's `imguiEndFrame` finds the frame rendered and only hands the
  draw lists to bgfx. Only the game thread touches ImGui's frame state (input
  events come from the window procedure).

Validation:

- **Frame-locked career bench** (first 30 s): identical (0 of 301 lines).
- **Night bench with `--bench-shots`:** the queued screenshots are written.
  The HUD, GPS map and texts draw.

Not fixed (step 2c):

- The submission thread itself (owning bgfx, `open`/`close`, encoder 0)
  and the join hook `scene_instances_set_submission_join`. Its wait must
  pump window messages: `bgfx::reset` can wait on the window thread.
- Pool workers do not inherit `scene_instances_bind_world`. Their
  `prop_lod_visible` reads the live LOD view, which only the collection
  writes, so this is safe under variant B only. The world list is read on
  the calling thread.
- `clear_scene` (boot) and the legacy SCX garage parts (`add_scx_geometry`)
  still make bgfx calls from the game thread; they run only before the main
  loop.
- `rpk_resolve_resource` (the HUD's car pictures) and `load_texture_file`
  read the resource index and the disk; the index changes only through
  `scene_instances_set_resources`, which joins the submission.

## Submission thread (#676, step 2c)

The renderer's submission runs on its own thread, `slrr submission`
(`LibBgfxBackend::submission_loop`), which owns bgfx. Frame N's submission
runs beside the game update of frame N+1 (variant B): `flush` waits for
submission N, collects frame N+1 and posts its submission. The display is
one frame later; there is no option to submit on the game thread.

- **bgfx's API thread.** `open` creates the window on the game thread, then
  starts the submission thread and runs `open_device` there (`bgfx::init`,
  the GPU resources). `close` runs `close_device` (releases,
  `bgfx::shutdown`) there, stops the thread and destroys the window.
  `begin()` returns encoder 0 only on that thread.
- **Waits.** `wait_submission` and `post_submission` run the task inline
  without a thread or on the submission thread itself. Otherwise the game
  thread waits with `MsgWaitForMultipleObjects(QS_SENDMESSAGE)` and handles
  sent messages: the bgfx render thread can wait on a message sent to the
  window (DXGI) while the submission waits in `bgfx::frame`. A submission
  exception is rethrown by the next wait.
- **Calls outside `flush`.** `set_scx_mesh`, `clear_scene` and
  `add_scx_geometry` wait for the submission before changing what it reads.
  The `scene_instances_set_submission_join` hook joins it before resources or
  map props are freed.
- **Job pool.** `JobSystem::run` no longer serializes callers: each call
  pushes its batch, drains it, waits for it and removes it. Workers take the
  oldest batch with jobs left, so the physics steps and the submission's
  jobs share the workers. Only a call from inside a job, or with one job or
  no workers, runs serially.
- **Profiler.** The frame zones are atomic (`fetch_add`, `exchange`) and a
  mutex guards the render sample. New zones: `Submission`
  (`CPU/Submission thread`) and `SubmissionWait`
  (`CPU/Main thread/Render flush/Wait for submission`). The submission's
  stats moved under `CPU/Submission thread/` (shadows, reflections, world
  submission, OSD and debug submission, present wait, garage fixture
  shadows, ambient occlusion, GPU residency, worker window, game OSD,
  flares, viewport preview draws). The collection is
  `Render flush/Scene collection`. The Performance tab reports the frame as
  submission bound when the main thread waits more than 1 ms for it.
- **Debug menu.** `FrameCollect::debug_active` freezes the menu's state for
  the submission (F12 toggles it in the window procedure). The overlay's
  `initialized_` is atomic.

### Reflection filter crash

With `--debug-overlay`, about one run in five crashed. The `/MAP` build and
`cdb` with `_NO_DEBUG_HEAP=1` (the debug heap hid the use after free) showed
a pool worker in an `update_reflections` face job:
`reflection_capture_visible` called `part_render_owner`, which reads
`gameref_get`, while the game thread's `tick_pedestrians` called
`gameref_upsert` and rehashed the map. The filter now reads
`SceneInstance::vehicle_subtree`. The original host-side ancestor walk
cost about 0.07 ms in `Render flush/World snapshot/Vehicle subtrees`.
The pose traversal now supplies this flag (#746).
`scene_instances_vehicle_subtree` keeps the live walk for tests.

Validation (compilation and benches only; in-game check pending):

- **Frame-locked career bench** (first 30 s): identical (0 of 301 lines,
  1921 frames).
- **Focus stress** (`alttab.ps1`, minimize, Alt+Tab and focus, 11 cycles):
  the window keeps responding.
- **Night bench with `--bench-shots`:** the images are correct.
- **`--debug-overlay`:** 10 runs of 10 without a crash after the fix.
- **Career bench, ValoCity, mean over windows from 8 s on (two runs
  each):**

  | | main | step 2c |
  |---|---|---|
  | Frame | 10.59 / 10.48 ms | 7.71 / 7.68 ms |
  | Frame p95 | 13.6 / 13.2 ms | 10.66 / 10.47 ms |
  | Render flush (main thread) | 5.77 / 5.66 ms | 2.74 / 2.78 ms |
  | Scene collection | 2.08 ms | 2.1 ms |
  | Physics on the host | 3.27 ms | 3.44 ms |
  | GPU | 6.3 ms | 5.5 ms |
  | Submission thread | — | 3.16 / 3.21 ms |
  | Wait for submission | — | 0.02 ms |

  The frame time drops by about 27%.

Not fixed (step 2d and later):

- Step 2d: measure in real play (driving, garage, menus, night).
- Pool workers do not inherit `scene_instances_bind_world`; safe under
  variant B only.
- `draw_fmv` calls `video_fmv_pump` on the submission thread (movie path);
  not checked in game.
- The `Osd` zone now times only the submission side.
- Main-thread costs left: the chassis lookup at night (about 0.35 ms),
  `part_vehicle_hud`, `osd_sync_button_pictures`, `part_lamp_lit`, loader
  slices, GC finalizers, occlusion and physics spikes, GPU view 151 and
  ambient occlusion, window pump spikes.

## Measurement in play (#676, step 2d)

Career bench (`--bench-career save/carrer/e-1`, ValoCity, recorded drive,
first 30 s, frame-locked, no VSync), the merge before step 2c (`ee62dfd7`)
against step 2c (`a9b63da5`), run back to back. Mean ms per frame over the
windows from 8 s on; a window holding the police stop (below) is left out.
`e4` restricts the process to four efficiency cores.

| Scene | Build | Frame | p95 | Render flush | Collection | Physics | Traffic | Submission thread | Wait for submission |
|---|---|---|---|---|---|---|---|---|---|
| Day, all cores | before 2c | 10.25 | 13.51 | 5.54 | 1.99 | 3.20 | 0.90 | — | — |
| Day, all cores | 2c | 7.26 / 7.93 | 9.94 / 10.65 | 2.71 / 2.77 | 2.07 / 2.11 | 3.04 / 3.58 | 0.89 / 0.92 | 3.16 / 3.27 | 0.01 / 0.03 |
| Night, all cores | before 2c | 10.25 | 13.50 | 5.77 | 2.01 | 3.05 | 0.85 | — | — |
| Night, all cores | 2c | 7.56 / 7.47 | 10.29 / 9.96 | 3.03 / 3.04 | 2.05 / 2.06 | 3.07 / 2.93 | 0.84 / 0.90 | 2.97 / 2.99 | 0.01 |
| Day, e4 | before 2c | 17.47 | 22.14 | 10.10 | 3.76 | 5.07 | 1.30 | — | — |
| Day, e4 | 2c | 16.15 / 15.39 | 20.78 / 19.06 | 6.79 / 6.15 | 4.39 / 4.23 | 6.00 / 6.28 | 1.91 / 1.76 | 6.46 / 6.02 | 0.56 / 0.42 |
| Night, e4 | before 2c | 17.33 | 21.65 | 10.45 | 3.89 | 4.61 | 1.34 | — | — |
| Night, e4 | 2c | 15.82 / 15.17 | 20.13 / 19.11 | 7.39 / 7.09 | 4.52 / 4.38 | 5.88 / 5.56 | 1.43 / 1.43 | 6.12 / 5.85 | 0.66 |

- **All cores:** the frame drops by 23 to 29 %. The main thread no longer
  waits for the submission (0.01 to 0.03 ms).
- **Four efficiency cores:** the frame drops by only 8 to 12 %. The
  submission thread shares the four cores with the main thread, the physics
  thread and the pool: the collection (+0.5 ms), physics on the host
  (+0.5 to +1 ms) and traffic (+0.5 ms day) get slower, and the main thread
  still waits about 0.5 ms for the submission.
- **In play (Elias, 2560 x 1440, VSync at 144 Hz, ValoCity by day):** 144
  FPS, frame 6.95 ms, GPU 4.7 ms. The submission thread spends 3.3 of its
  5.3 ms in present (VSync), and the main thread waits 2.8 ms for it: the
  frame is VSync bound with CPU headroom.

Long frames:

- **Police stop.** In some runs a window holds a 0.6 to 1.7 s frame, mostly
  in `scripts_ms`. The police stop the bench car (speed 0 at about 14 s) and
  the fine cutscene (`Police_fine.dds`) waits in `Object.wait` on the main
  thread, which runs nested frames through the script pump. This is the
  game's modal dialog, not a stall, and it happens before and after 2c.
- **Entering the city.** The first frame after the loading screen takes 0.4
  s (all cores) to 0.7 s (e4): the first traffic tick (`Setup and rejoins`,
  `Visibility and caps`, 350 to 650 ms) and, on the submission thread, the
  first GPU uploads (`GPU residency`, about 90 ms). The first second of
  driving then has a 140 to 250 ms frame in `Present wait` on e4.

Diagnostics added:

- A frame of 250 ms or more prints a `[long frame]` line with its ten
  costliest Time stats (`dbg::kLongFrameMs`). The old timer passed the
  previous frame's simulation interval to this frame's counters. A nested
  script pump could shorten that interval again. Since #713 the spike
  log measures between consecutive outer frame ends. A modal wait now
  includes its nested frames. See the [debug menu](../platform/debug-menu.md#limits).
- `CPU/Main thread/Scripts/{Threads, Async messages, Callbacks, Timers}`
  split the script zone.

Not fixed:

- On four efficiency cores, the submission thread competes with the main
  thread for the cores (frame -8 to -12 % only).
- The first frame in the city (0.4 to 0.7 s): the first traffic tick and
  the first GPU uploads.
- The `Present wait` spike in the first second of driving on e4.
- Not measured here: the garage and the menus (the bench drives in the
  city).

## Walker palettes on the submission thread (#689)

With free-running physics on four efficiency cores (`--bench-realtime`),
about one run in three ended with heap corruption (0xC0000374). The
frame-locked bench and runs under cdb never showed it. A minidump written
by the new `SLRR_CRASH_DUMP` handler had the host thread freeing
`g_frame_characters` in `scene_instances_frame_cache(false)`, the
destructor of `flush`'s `FrameCache` scope. The submission thread, posted
just before, ran `update_reflections`, whose `scene_instances_collect(&box)`
kept the default `complete_character_palettes = true` and built walker
palettes into that same map.

Fix:

- `scene_instances_freeze_world` copies the frame's finished palettes into
  `SceneWorldSnapshot::characters`; it runs after the main view's
  collection, so they are all there.
- A collection on a thread bound to a snapshot (the submission) copies the
  palettes from it and builds none. Since #746 a walker outside the main
  frustum can get a [secondary pose](shadows-ao.md#interior-and-off-camera-casters-746)
  on the game thread before the snapshot is published.

Validation (4 efficiency cores, realtime career bench, 30 s):

- Before: 3 crashes in 11 runs. After: 0 in 12 runs, plus the frame-locked
  bench identical (0 of 301 lines, 1921 frames).
- The world snapshot still costs about 0.3 ms on e4. The walker palettes
  stat (which also counted the reflection faces' builds) drops from about
  0.9 to 0.35 ms, the submission thread from 6.0 to 5.25 ms, and the main
  thread's wait for it from 0.3 to 0.1 ms.

Not fixed:

- Walkers the main view does not see are no longer built for the
  reflection faces, so they are missing from the reflections. Before 2c the
  faces built them on the host thread.

## Thread teams on the process affinity (#691)

The step team sized its helpers on `std::thread::hardware_concurrency`, which
counts the machine's processors and ignores the process affinity. A process
held to four cores (`start /affinity`, the e4 and p4 bench profiles) still
ran three spinning helpers, sized for 24 processors, beside the worker pool,
the submission thread, bgfx's render thread and the game threads.

Fix: `jobs_logical_processors()` exposes the count the worker pool already
used (the machine's processors limited by the affinity), and
`step_team_default_helpers` sizes on it: none below four processors, else a
quarter minus the caller, from one to three. On the full machine (24 logical
processors) nothing changes: three helpers.

Validation, realtime career bench (`--bench-realtime`, day, 30 s, mean frame
ms from 8 s on, two runs each):

| Profile | Before (3 helpers) | After | Solver |
|---|---|---|---|
| e4 (4 efficiency cores) | 14.17 / 14.54 | 13.36 / 13.06 (1 helper) | 500 Hz |
| p4 (4 performance cores, 8 logical) | 10.07 / 10.41 | 8.83 / 8.75 (1 helper) | 1000 Hz |

The frame-locked bench on all cores is identical (0 of 301 lines, 1921
frames).

Tried and not adopted:

- No helper on e4: 13.18 / 12.59 ms, but one run fell to 250 Hz. One helper
  keeps the solver at 500 Hz.
- One pool worker fewer: e4 13.27 / 13.37 ms (no gain), p4 8.35 / 8.48 ms
  (about 4 %, within noise of two runs).

Not fixed:

- Not measured on a real four-core machine, where the team goes from no
  helper (the old `24 / 4` rule gave none at four processors) to one.
- The pool still starts one worker per processor minus one, beside the
  dedicated threads; on four processors they compete.

## City entry frame (#699)

Entering Valo City in the career bench, the first driving frame took
0.4-0.5 s warm and up to 1.5 s with a cold disk cache. Its first traffic tick
paid three one-time costs on the game thread:

- **Part masses.** Streamed traffic parks a dozen car models. A mesh body's
  first `part_mass_properties` loads its collision SCX and integrates it
  (1.2 s cold, about 30 ms warm). `subtree_mass_properties` then computed
  the missing masses of a tree together on the worker pool; the cache stays
  on the calling thread. #707 moved them to their own threads (see "Traffic
  first masses (#707)").
- **Road graph, 163 ms.** `race_ground_roads` built the graph lazily, and
  123 ms of it was `scene_instances_ground_map` parsing the city's two maps
  again to find the traffic lights. The ground native now notes each map's
  lights and exterior maps as it parses them
  (`src/resources/race_runtime.cpp:race_note_ground_map`) and builds the
  graph at the end of `spawn_ground_shell`, behind the loading screen.
- **Floor index, 134 ms.** The camera's first collision sweep runs
  `scene_instances_prepare_physics` for the new world (the physics sync would
  otherwise run it in the same frame). Its four large meshes were indexed in
  parallel runs, then merged and freed serially: 78 ms of merge and about
  30 ms of frees on the two largest meshes (48,777 and 67,484 cells).
  `index_floor` now merges by key shard on the pool, each shard walking the
  runs in order (every cell keeps the triangle order of a serial pass), and
  frees the runs on the pool. 134 ms became about 90 ms.

Validation, realtime career bench (`--bench-realtime`, warm, first long
frame, report threshold lowered to 100 ms in a local build):

| Profile | `main` | #699 |
|---|---|---|
| All cores | 513 / 404 ms | 198 / 171 ms |
| e4 (4 efficiency cores) | 709 ms | 387 ms |

The frame-locked bench on all cores is identical (0 of 301 lines, 1921
frames).

Not fixed:

- The floor index still costs about 90 ms of the entry frame: 13-16 ms of
  parallel runs, the shard merge, and about 23 ms of serial inserts into the
  mesh's single cell map. Indexing the maps' collision in local space at
  load, and reusing it when the ground's matrix matches, would remove it.
  Done in #701 (below).
- Two frames of 140-250 ms (420 ms on e4) follow the entry frame with no CPU
  stat, on `main` as well; probably first draws and uploads.
- The cold case (disk cache empty) was not measured again after the road
  graph and merge changes.

## Shell collision indexed at load (#701)

After #699, about 90 ms of the entry frame was still `index_floor` on the
two ground shells' collision meshes (the maps' `collision` geometry, 197k and
252k triangles: 33 and 53 ms). `scene_instances_prepare_physics` baked them
into world space and indexed them when the city world was first prepared,
although both shells sit at the identity. The maps' merged prop collision was
already indexed at load and cost 2-3 ms there.

Fix: `scene_instances_override_collision` bakes and indexes the shell's
collision once, in the shell's own space, when the ground native registers
it (behind the loading screen). `g_floor_meshes` now holds a shared mesh: a
node at the identity matrix shares that load-time bake, and any other matrix
rebuilds as before. The result is the same mesh (`bake_static_mesh` with the
identity matrix).

Validation, realtime career bench (warm, first long frame, report threshold
lowered to 100 ms in a local build):

| Profile | #699 | #701 |
|---|---|---|
| All cores | 198 / 171 ms | 130 / 106 ms |
| e4 (4 efficiency cores) | 387 ms | 164 ms |

The load gains 85-120 ms on all cores (124 ms for the larger mesh on e4).
The frame-locked bench is identical (0 of 301 lines, 1921 frames).

Not fixed:

- A shell that is moved or rotated still rebuilds and indexes its collision
  in the frame (no stock map does).
- Left in the entry frame: the first traffic tick (54-57 ms) and
  `Pedestrians/Results` (37-43 ms).
- The two frames without a CPU stat after the entry (#699) are unchanged.

## City entry submission (#703)

After #701, the first Valo City frame took about 105 ms on the game thread.
Two frames of 150-250 ms followed (410 ms on four efficiency cores) with no
CPU stat: the game thread was waiting for the first city submission
(`submission_wait` 206 ms in the perf log). Temporary timers in
`submit_frame` split it:

- `ensure_depth_cells`: about 150 ms. It baked the static depth cells (390
  cells, 5.85 M vertices, 16.7 M indices, 130.6 MB) serially, then copied
  them into bgfx (`bgfx::copy`, 37 ms).
- `ensure_prop_arrays`: 46-62 ms.
- The next submission's `bgfx::frame()`: 134 ms, the render thread creating
  those buffers. Without the depth cells it was 60 ms.

Fixes:

- `ensure_depth_cells` keys the cells in the serial order (so they keep
  their order), then fills them on the job pool: 4 ms serial and 12 ms of
  filling. The content is unchanged (390 cells, 501 meshes, 130.6 MB).
- `create_depth_cells` hands the cells to bgfx 8 MB per frame, from their
  own memory (`bgfx::makeRef`, freed by bgfx), so 130 MB is neither copied
  nor created in one frame. `depth_cells_ready()` stays false until every
  cell exists, and the passes draw the props' batches until then, as with
  the cells turned off.
- `city.walk` was parsed in the first pedestrian tick in the city
  (`Pedestrians/Results`, 26-43 ms). The ground native now reads it while a
  map loads (`part_preload_city_walk`), once per process.

Validation, realtime career bench (warm, frames of 100 ms or more, report
threshold lowered to 100 ms in a local build):

| Profile | #701 (`main`) | #703 |
|---|---|---|
| All cores | 102, 223, 150 ms | 134 ms / 123 ms (one frame) |
| e4 (4 efficiency cores) | 151, 164, 409 ms | 143, 155, 218, 135 ms |

The frame-locked bench is identical (0 of 301 lines, 1921 frames).

Not fixed:

- The first submission still runs `ensure_prop_arrays` (60-95 ms) and the
  new meshes' residency (40-75 ms); the render thread creates them in the
  next `bgfx::frame` (90-120 ms).
- On four efficiency cores, the first traffic tick still spends about 80 ms
  in `Physics/Park chassis/Mass centre`.
- For the first 16 frames or so the depth passes draw the props' batches
  (more draws), not the cells. Not checked in game.
- The cells stay 130 MB: 16-bit indices (the 18 cells over 65,535 vertices
  split in two) would save 33 MB of upload and GPU memory.

## City entry uploads (#705)

After #703, the first Valo City submission still took about 120 ms and the
game thread waited for it (one frame of 105-135 ms on all cores). Temporary
timers split it:

- `ensure_prop_arrays`, 54-60 ms: the per-mesh loop (`prepare_scene_mesh`,
  vertices, each section's remap) took 25-28 ms serially. Assembling the
  texture arrays took 15-24 ms: 33 MB grown one image at a time into a
  buffer, then copied again by `bgfx::copy`.
- `update_residency`, 32 ms for 755 new meshes: their textures were decoded
  on the pool (10 ms), then `upload_part` prepared and copied each mesh
  serially (22 ms).

Fixes:

- `upload_part` is split. `prepare_part` builds its CPU half (draw groups,
  vertices, indices, depth indices), which `update_residency` runs on the
  job pool for a frame's new meshes (`prepared_parts_`). `upload_part` then
  only creates the buffers, from the prepared vectors without a copy
  (`owned_bgfx_memory`, a `bgfx::makeRef` that frees the vector).
- `ensure_prop_arrays` builds each mesh's sections, materials and vertex
  remaps on the job pool. The material and key ids are then given in mesh
  and section order and the buffers appended, as the serial pass did. The
  texture arrays and the shared buffers are sized once and handed to bgfx
  without a copy. 54 ms became 20 ms.
- A hash of the shared vertices, indices, materials, keys and runs is the
  same as on `main` (checked in a local build, not committed).

Validation, realtime career bench (warm, report threshold lowered to 100 ms
in a local build, `main` and #705 alternated):

| Profile | #703 (`main`) | #705 |
|---|---|---|
| All cores, frames of 100 ms or more | 111.6, 107.8, 109.0 ms (one per run) | none in three runs |
| e4 (4 efficiency cores) | 142, 128, 251, 117 ms | 141, 150, 178, 105 ms |

The frame-locked bench is identical (0 of 301 lines, 1921 frames).

Not fixed:

- The render thread still creates the city's new meshes and textures in the
  next `bgfx::frame` (about 60 ms, with or without the prop arrays).
- On four efficiency cores, the first traffic tick still spends about 80 ms
  on part masses.
- The submission thread's job batches share the pool with the game thread's,
  so their speed-up depends on what the game frame runs at the same time.

## Traffic first masses (#707)

After #705, the first traffic tick entering Valo City still spent 31-33 ms
on four efficiency cores in `Physics/Park chassis/Mass centre` (17 ms on all
cores). A temporary probe split it: about 30 mesh bodies a car, each loading
a collision SCX of a few dozen vertices (0.1-0.5 ms of file reading, the
integration 0.01-0.04 ms), 3-10 ms a car. The per-car batch on the job pool
barely helped there: the pool serves older batches first, so the workers
drained the submission thread's batches and the game thread read most files
alone.

Fix (`src/resources/part_runtime.cpp:MassThreads`): a configuration with a
mesh body queues its mass when it is loaded, which a script does while it
builds the car, before parking it. Two mass threads read the files
meanwhile. Parking first takes the jobs no thread started yet, then waits
for the running ones; the cache, the `[scx]` log lines (captured per job)
and every result stay on the game thread. `prefetch_part_masses` is gone.

Validation, realtime career bench (warm, report threshold lowered to 60 ms
in a local build, `main` and #707 alternated), the first traffic tick's
frame:

| Profile | `main` | #707 |
|---|---|---|
| e4, `Mass centre` | 30.7, 32.6 ms | 4.1, 4.3 ms |
| e4, `Traffic/Tick` | 120.1, 116.1 ms | 79.4, 88.7 ms |
| e4, frame | 152.0, 170.6 ms | 149.3, 131.4 ms |
| All cores, `Mass centre` / `Traffic/Tick` | 17.3 / 61.8 ms | 2.1 / 47.4 ms |

The frame-locked bench is identical (0 of 301 lines, 1921 frames).

Not fixed:

- The first traffic tick on four efficiency cores still takes 80-90 ms:
  its setup and rejoins (28-40 ms), parking's wheels (6-20 ms, noisy) and
  preparing the new cars' physics batch (21-30 ms).
- The masses of a car whose script parks a part right after creating it
  are still waited for (the remaining ~4 ms).

## City ground collision at load (#709)

After #707, the first traffic tick's largest phase on four efficiency cores
was `Traffic/Tick/Setup and rejoins`, 27-30 ms. Temporary timers put it in
`update_view`: the world camera's wall sweep found the static collision
unprepared and ran `scene_instances_prepare_physics`, whose only rebuilds
were the city maps' merged prop collision (102,368 and 161,328 triangles),
copied and indexed again by `transform_static_mesh`.

`scene_instances_add_ground_props` already merges and indexes that
collision at load, in shell space, once per map behind the physics and
submission joins. As for the shell itself in #701, a ground shell at the
identity now uses those meshes as they are
(`src/resources/scene_instances.cpp:GroundCollisionWorld` holds pointers;
transformed copies only for another matrix, and a stamp rebuilds them if
the map's collision ever changes).

Validation, realtime career bench (warm, report threshold lowered to 60 ms
in a local build, `main` and #709 alternated), the first traffic tick's
frame:

| Profile | `main` | #709 |
|---|---|---|
| e4, `Setup and rejoins` | 26.7, 29.6 ms | 2.7, 2.7 ms |
| e4, `Traffic/Tick` | 78.9, 79.8 ms | 53.2, 54.1 ms |
| e4, frame | 120.9, 121.0 ms | 110.9, 101.0 ms |
| All cores, `Setup and rejoins` / `Traffic/Tick` / frame | 11.5 / 46.2 / 75.4 ms | 1.8 / 34.9 / 69.5 ms |

The frame-locked bench is identical (0 of 301 lines, 1921 frames).

Not fixed:

- The first traffic tick on four efficiency cores still takes about 53 ms
  (lane cars and parking, spawns, police, script events), and the physics
  batch preparing the new cars about 20-30 ms more in the same frame.

## City entry behind the loading screen (#744)

After #737, the first Valo City frame in career still took 62-66 ms on all
cores. Temporary timers in `update_residency` split the submission thread's
53 ms of `GPU residency` in that frame: buffers and textures created serially
23-24 ms, texture files decoded on the job pool 16-18 ms, vertices, indices
and draw groups built on the job pool 12 ms. 650 meshes were new, 587 of them
models of the city maps. `ensure_prop_arrays` built the prop texture arrays
in the same submission (16-17 ms, 32.9 MB), and the render thread then
created all of it over its next two frames (60 and 87-90 ms).

The section builds the city while the loading screen is up
(`spawn_ground_shell` adds each map's props), but it selects its world only
once the screen is gone: the first frame after the screen still has the
garage's world selected. A frame under the screen (`covered`) collects nothing, so
nothing could become resident before the first city frame.

Fix:

- `spawn_ground_shell` notes each spawned map
  (`src/resources/scene_instances.cpp:scene_instances_note_ground_shell`).
  Every frame, the game thread lists the noted maps' models and ids
  (`warm_props_`, `warm_maps_` in `src/render/bgfx_lib_backend.cpp`).
- Under the screen, the submission makes those models resident
  (`LibBgfxBackend::warm_residency`: the same texture decode, parallel prepare
  and creation as `update_residency`, through `prepare_new_meshes`) and
  builds the prop arrays for those maps. Nothing is released there.
- `update_residency` keeps the listed models until the main view has
  collected their world (`scene_instances_forget_shown_maps`: a shell of each
  map is a child of the selected world), so the frame after the screen, still on
  the garage's world, does not release them. A map whose world is never shown is let go
  300 frames after the screen.
- The prop arrays are keyed by the sorted ids of the maps
  (`ensure_prop_arrays(maps)`, `scene_instances_world_map_ids`,
  `scene_instances_map_batch_meshes`), not by the world pointer, so the
  arrays warmed under the screen are the ones the city uses. Meshes are
  ordered by map id instead of shell order; the arrays hold the same meshes.
- `CPU/Submission thread/GPU residency/{Texture decode, Mesh prepare, Create,
  Release}` and `Render/Residency/{New meshes, Behind the loading screen}`
  stay in the debug menu.

Measuring the entry: the loading screen's frames run nested in the script
pump (#676), so their stats are added to the first main-loop frame after the
screen, and the `[long frame]` line of that frame mixed both. A temporary
probe printed instead the interval between two collected frames.

Validation, realtime career bench (warm, the same build with and without the
warm-up through a temporary switch, alternated): the two longest intervals
in the first 1.5 s after the screen, one pair per run, and the loading screen
from `start map` to the first city frame:

| Profile | Without (as `main`) | #744 |
|---|---|---|
| All cores, longest intervals | 79.0 / 50.4, 79.3 / 51.6, 75.3 / 53.4 ms | 52.0 / 28.0, 44.9 / 35.4, 45.1 / 37.3 ms |
| e4 (4 efficiency cores), longest intervals | 158.4 / 65.9, 151.3 / 63.8 ms | 80.6 / 45.8, 80.6 / 45.1 ms |
| All cores, loading screen | 0.371 s | 0.420 s |
| e4, loading screen | 0.626, 0.608 s | 0.702, 0.692 s |

The warm-up takes 20-22 ms on all cores and 37 ms on four efficiency cores,
plus the prop arrays' 17-20 ms, under the screen; the render thread creates
them in a loading frame (303 textures, 1,180 buffers). At the entry,
`update_residency` creates 63 new meshes (cars and pedestrians) and no map
model.

Screenshots of the entry (`--bench-shots`, one a second) with and without
the warm-up differ only in the pedestrians and isolated pixels: 0.14 % of the
first shot's pixels by more than 15 levels (0.02 % between two runs without
it), 0.28-0.29 % of the next three (0.25-0.26 %).

Not run: the frame-locked bench (rendering resources only, no simulation
change). Not checked in game.

Not fixed:

- The entry still has frames of 45-52 ms on all cores and about 80 ms on four
  efficiency cores, not split yet. Their known parts: the first traffic tick
  and the new cars' physics batch (item 2 of
  [performance-roadmap.md](../planning/performance-roadmap.md)), the scene
  collection (14 ms), the depth cells built from the world's placements
  (`ensure_depth_cells`, time-sliced since #703), and the render thread
  creating the cars' and pedestrians' textures.
- Travelling from one city straight to another: the frames that still show
  the previous city draw its props without the arrays (the per-batch path),
  since the arrays are the new city's. Not checked in game.
- `[long frame]` and the spike log still add the loading screen's nested
  frames to the first frame after it.

## City entry and Vulkan recording (#746)

### Reproduction

Windows x64 Release on an i9-13905H and RTX 4060 Laptop, 1920×1080,
no vsync, 13 h. The requested `save/carrer/e-1` was absent. The supplied
career had no PlayerCar, so these comparisons used a disposable copy of
its main file and a stock ROC_MC_1 car in an isolated, patched MWM tree.
No saved files or settings in the source installation were changed.

```text
--game --window --no-vsync --bench-career save/carrer/validation-1
--bench-map ValoCity --bench-time 13 --bench-realtime --bench-drive 25
--replay-path assets/validation/perf-baseline/drive.path --seed 3
```

Run unrestricted and with process affinity `0xF0000` (four E-cores,
called E4 here). Set `SLRR_FRAME_TRACE` and `BGFX_VK_FRAME_LOG` to
separate CSV paths. The [host trace](../platform/debug-menu.md#limits)
counts nested presentations. Vulkan frame numbers include startup and
are independent. For the following fork comparisons the steady sample
starts 2.2 s after the first sustained run above 950 draw items. Times
include GPU back pressure. Use fixed time for image comparisons.

The [Windows launcher](../../assets/validation/perf-baseline/README.md#realtime-career-comparison-746)
accepts `-Career`, `-Realtime` and `-TraceFrames`. An explicit
`-DriveSeconds` can shorten a replay. The fixed drive still requires
60 frames per window. Realtime throughput and mean frame costs weight
each complete window by its frame count.

### Worker and descriptor measurements

The isolated fork control had the same counters. It predates the upload,
recording and uniform changes. These figures precede moving more city
resources behind the loading screen. See the [queue and memory contract](backend.md#vulkan-upload-and-recording-workers-746).

| Metric | All before | All after | E4 before | E4 after |
|---|---:|---:|---:|---:|
| Creation ms, render frame 10 | 21.15 | 13.78 | 31.93 | 23.54 |
| Creation ms, render frame 14 | 24.77 | 18.75 | 38.26 | 36.01 |
| Recording wait ms, mean | 0.191 | 0.004 | 0 (serial) | 0.014 |
| Recording wait ms, p95 | 0.613 | 0.004 | 0 | 0.039 |
| Descriptor writes per frame, mean | 17.98 | 2.14 | 7.36 | 2.31 |
| Descriptor writes per frame, p95 | 80 | 1 | 14 | 1 |
| Peak cached sets | 16,366 | 1,400 | 7,018 | 1,571 |

At that stage one transient compute set was written each frame. Graphics
cache growth at p95 was zero. Texture turnover still flushed the cache. In two E4
comparisons with 0, 1 and 2 recording helpers, mean intervals were
14.46 / 9.71 / 14.82 ms and 15.32 / 12.23 / 16.31 ms. One helper is the
four-core default. The affinity mask cannot validate a physical quad core.

With both worker counts forced to zero and with defaults, all 22 car
fingerprints in a 21 s fixed replay matched, ending at `a53121e06948b547`.
The first capture matched byte for byte. At 10 and 20 s, 292 and 441 of
8,294,400 channels differed by up to 4/255. Two parallel runs also differed
by up to 4/255. Two 25 s realtime runs with Khronos synchronization
validation enabled (all, E4) produced no warnings or errors.

### Reusing compute descriptors

Adding the reflection filter raised the steady count to five sets per
frame. Four more 25 s realtime drives compared `b901ecbf` (bgfx
`9d8dcb6c`) with the [shared cache](backend.md#vulkan-upload-and-recording-workers-746).
The order was all before, all after, E4 after, E4 before. Same route,
same 2.2 s warm-up as above. Count a reset when the number of cached
sets falls. The two drops in each control occurred at frames 314 and 428.

| Steady frames | Mean sets written | p95 | p99 | Peak cached | Resets | Mean recording wait (ms) |
|---|---:|---:|---:|---:|---:|---:|
| All before (1,818) | 6.46 | 5 | 28 | 1,264 | 2 | 0.008 |
| All after (1,761) | 0.60 | 0 | 4 | 2,193 | 0 | 0.008 |
| E4 before (1,680) | 6.73 | 5 | 39 | 1,394 | 2 | 0.004 |
| E4 after (1,793) | 0.56 | 0 | 3 | 2,144 | 0 | 0.017 |

New bindings still cost up to 266 sets in a single frame. Retaining
unrelated sets and old revisions uses more memory. At 2,193 entries
and a maximum 640 bytes per key, the key payload fits in 1.34 MiB.
The three revision arrays use 48 KiB. These bounds exclude container
overhead, reserved capacity and driver allocations.

With Khronos synchronization validation enabled, both realtime drives
and both Valo City → TestTrack → Valo City round trips completed without
warnings or errors. For the fixed 25 s `drive.path` replay, compare
one frame per second including both endpoints. Each of the four runs
(all and E4, serial and default workers) matched its control byte for
byte in all 26 screenshots and matched all 26 vehicle fingerprints.

### Processor sampling

Logical processors 0–11 reported efficiency class 1 and 12–19 class 0.
In 1,535 drive intervals the host hit an E-core in 107, submission in
278 of 1,411 sampled intervals, rendering in 78 of 1,534 and physics in
279 of 1,535. The kinematic replay did not exercise the solver team.
The opt-in `SLRR_PERFORMANCE_CORES=1` selects CPU sets on the critical
threads only on a hybrid, single-group Windows installation. It leaves
user selections, process affinity and thread affinity alone. Both enabled
runs had zero E-core samples. The constrained E4 control stayed on E-cores.

| Run in order | Mean ms | p95 | p99 | Max |
|---|---:|---:|---:|---:|
| Enabled | 15.51 | 39.55 | 41.38 | 42.67 |
| Off | 16.62 | 39.74 | 41.62 | 44.25 |
| Off | 15.46 | 39.36 | 41.19 | 43.13 |
| Enabled | 14.89 | 39.15 | 41.65 | 43.63 |

Tail improvements were inconsistent. In two consecutive drives the GPU
reported about 22 W at 99% utilization in the slow stretch and about 40 W
later. GPU time fell from about 39 to 7 ms as both the scene and power
state changed. The processor preference remains off by default.

### Entry intervals

The loading plate now includes POLY ground and facade meshes from the
spawned maps. The old city keeps its own array handles while the new city
warms. The first world selection promotes the matching set. An abandoned
warm-up drops the unused set. The GPU regression checks both transitions
with and without MSAA.

The [direct map replay](../../assets/validation/perf-baseline/README.md#direct-map-changes)
exercised Valo City → TestTrack → Valo City without entering the garage.
An instrumented run retained all 166 active materials while warming the
14 TestTrack materials, then retained those 14 during the return. Every
visible selection used the matching set. The 2,087 / 28 / 2,087 prop
sections all used arrays. A separate round trip used DeadIslandTrack,
which has no array set. Seven fingerprints matched between all cores
and E4 on the TestTrack route under Vulkan synchronization validation.
Smoke varied between full-throttle captures. This checks two different
array sets and an empty one. A second populated city was unavailable.

For a separate image control, [`travel.keys`](../../assets/validation/perf-baseline/travel.keys)
pauses in each map with F2 before the tyres spin up. At 0.25 s intervals
all 25 captures and seven fingerprints matched across the two CPU masks
and against the `9d8dcb6c` renderer. These runs test map changes and
resource reuse with a held camera. They do not measure frame times.

Depth-cell construction now transforms and uploads the same slice of whole
cells per frame (8 MiB, or one oversize cell). A shared build pins source
geometry until completion or invalidation. The original per-cell index
selection used 16 bits in 389 of 390 Valo cells, saving 26,967,456 bytes.
The original 61,293,600 bytes included a single wide cell. See the
[placement split](#moving-ground-shells-746) for the new layout.

Before these host changes the first two uncovered pump intervals took
71.1 / 95.6 ms on all cores, 89.0 / 168 ms on E4. Mesh preparation alone
took 36.4 / 56.0 ms on the first interval. The next included depth build,
controller activation and a dialog doing repeated display-size queries.
See [script costs](../scripting/notes.md#city-entry-script-work-746).

Afterwards, one pair of 25 s runs gave these host samples in milliseconds.
The submission stages overlap the host. Each row represents a separate
presentation, so the columns cannot be added to obtain wall time.

| CPU and interval | Wall | Collect | Depth | Decode | Prepare | Create | Release | Wait for submission |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| All 7 | 25.19 | 4.62 | 0 | 8.07 | 0.25 | 4.70 | 0.05 | 4.41 |
| All 8 | 32.22 | 1.08 | 4.26 | 0.57 | 0.31 | 0.69 | 0.05 | 0.00 |
| E4 7 | 43.91 | 5.64 | 0 | 20.55 | 0.35 | 5.46 | 0.05 | 16.95 |
| E4 8 | 42.46 | 1.72 | 12.46 | 1.08 | 0.37 | 0.81 | 0.03 | 0.00 |

Moving work earlier changed what was created on the render thread. Creation
in frames 10 / 14 was 25.24 / 2.85 ms on all cores, 71.92 / 8.38 ms on E4.
Interval 8 reached 38.1 and 42.8 ms on two short all-core repeats. Later
intervals also exceeded 33 ms waiting for presentation during the slow GPU
stretch. The 33 ms target therefore remains open.

The loading pass also collects actor meshes from the incoming shells'
parents, even while the old camera remains selected. It skips hidden
trees, lights, overlays, drivers and deformed copies. Actor uploads keep
their section order and textures. The first world frame reuses the
buffers, and a cancelled transition releases unused sources on the next
residency sweep. This only helps actors already created under the plate.

Twelve alternating three-second realtime entries on the same substitute
career, native presentation, three runs per mode and affinity. Medians in
ms, after the method lookup change. Interval 7 is the first city draw.
The asynchronous counters can straddle host intervals.

| CPU | Interval 7 | Decode | Prepare | Create | Interval 8 | Largest of 7 and 8 across runs |
|---|---:|---:|---:|---:|---:|---:|
| All | 26.36 → 20.76 | 8.42 → 0.82 | 0.17 → 0.13 | 4.95 → 0.84 | 34.12 → 33.16 | 38.83 → 34.13 |
| E4 | 54.08 → 41.19 | 20.80 → 3.47 | 0.48 → 0.46 | 5.11 → 1.19 | 59.48 → 58.22 | 84.23 → 68.82 |

The median time through interval 8 on all cores was 840 → 843 ms.
The change moves work under the plate. It does not guarantee a shorter
load or remove controller setup and the new traffic physics batch.

### Preview tiles on a fresh copy (#746)

One more source of first-use I/O is outside the world. The GPS preview
installs a different texture on each copy of a tile. Under the loading
screen, the game thread now collects the unique resource paths of active
preview roots. Workers decode missing images and submission uploads them
to the same OSD cache as a normal draw. A failed read can be retried.
File overrides and mutable paint still follow the live draw path.

The same three-second realtime career entry on a fresh directory per run
(one sample per cell, default presentation, no OS cache flush) loaded
all 63 small-map images before the end of interval 5 instead of during
interval 7. The cost moves into the loading screen.

| CPU | Loading interval 5 (ms) | First uncovered interval 7 (ms) | Preview draws in 7 (ms) |
|---|---:|---:|---:|
| All | 60.1 → 120.1 | 386.14 → 89.93 | 372.64 → 1.03 |
| E4 | 91.1 → 194.6 | 383.9 → 104.35 | 367.23 → 3.33 |

`scene_mesh_cache` covers reuse and retry of a late file. A fixed Valo
replay with `map.keys` showed both the GPS inset and the full-screen
map with the live car inset, then restored the original view.

### Pedestrian assets at entry (#746)

With the preview cost out of the way, pedestrian setup in the same
fresh-directory sample cost 60.63 ms on all cores and 64.55 ms on E4.
The walk-area timer included loading the models, and the spawn timer
included the skeletons and clips. The game thread now reads the type
descriptions under the loading screen, adds their render ids to the
parallel mesh preload and warms the shared animation caches. The first
tick still reads the current types, calculates the walkable area and
chooses and places walkers. No animation is started by the preload.

With both changes on fresh copies, intervals 7 / 8 took 30.26 / 32.06 ms
on all cores and 40.98 / 47.31 ms on E4. Physics sync in 7 fell from
63.58 to 4.44 ms and from 69.42 to 6.22 ms respectively. Host interval
11 still took 172.91 ms on all cores. The nearby Vulkan frame 18 spent
163.21 ms waiting for a command slot and 0.06 ms in Present.

Three more four-second realtime runs per affinity on the existing tree
with native Vulkan presentation gave medians of 17.84 / 29.61 ms on all
cores and 25.40 / 45.50 ms on E4. The peaks over intervals 7–22 were
43.07 and 159.33 ms. The 33 ms target remains open. Nine one-second
fingerprints matched the fixed map replay before this change. No channel
in those nine captures differed by more than 2/255.

`scene_mesh_cache` exercises zero density, a type change while loading,
a missing clip and removal without creating any render nodes.

### Presentation samples

After integrating the draw poses, one 25 s all-core run had a 120.77 ms
median present wait in the drive (first 60 and last two host intervals
excluded). A frame near t=20 s recorded a 119.20 ms render wait with
7.28 ms of GPU time. Four 19 s repeats, in DXGI / native Vulkan / native
Vulkan / DXGI order, did not reproduce it. Frame median / p95 in the same
interval selection was 34.87 / 41.36, 28.29 / 39.68, 27.29 / 40.38 and
33.72 / 41.20 ms. This sample cannot isolate the original stall or support
changing the presentation default. The fixed-step replay remained stable.

### Separating GPU waits and presentation

Four additional 25 s drives instrumented the individual calls on the
render thread. The table uses the Vulkan CSV from the first exposed city
frame (14 in each run, 761 items) through the end. Each fence column is
the p95 CPU wait in ms. `Present` times the call into DXGI or Vulkan.

| Presentation and CPU | Interval median / p95 / max | Command slot | Back buffer | Present p95 |
|---|---:|---:|---:|---:|
| DXGI all | 7.35 / 40.12 / 45.35 | 37.11 | 0.01 | 0.16 |
| Native all | 7.03 / 39.17 / 43.37 | 0.00 | 36.84 | 0.49 |
| Native E4 | 7.48 / 38.91 / 184.15 | 0.00 | 34.83 | 0.66 |
| DXGI E4 | 8.12 / 40.97 / 84.26 | 33.70 | 0.01 | 0.32 |

The original 140–250 ms spike occurred on native Vulkan E4. Host
interval 11 took 154.91 ms including 141.13 ms waiting on submission.
Vulkan frame 17 took 184.15 ms including 150.31 ms waiting for the back
buffer, 0.12 ms acquiring it and 0.38 ms in presentation. In the 84.26 ms
DXGI E4 interval the slot fence took 70.14 ms, the D3D11 copy calls 2.46 ms
and Present 0.07 ms. The host's `present` counter can include both forms
of back pressure. The fence records where the CPU waited. It does not
identify which earlier GPU commands or scheduling delay held the frame.

In those all-core runs, host intervals 7 / 8 took 20.53 / 30.83 ms (DXGI)
and 18.67 / 27.13 ms (native). Their E4 counterparts were 30.51 / 54.23
and 48.20 / 61.30 ms. The 33 ms target still fails later on both paths.

Using the launcher on a freshly copied game exposed a second source of
variation. All-core interval 7 took 385.36 ms. The preview draw (367.57 ms)
opened 63 separate replacement DDSs for the navigator. Pedestrian area
construction and spawning also took 90.15 ms on the game thread. Reusing
the same copy brought interval 7 to 24.62 ms and interval 8 to 33.30 ms.
The corresponding warm E4 times were 46.41 and 48.79 ms.

The fresh run also had a 234.51 ms command-slot fence wait. Temporary
per-view GPU counters showed 244.77 ms in GPU frame 15, including 131.74,
52.56, 17.60 and 7.09 ms in opaque views 151–154. A repeat on E4 had
29.50 ms GPU time on that frame. On six short repeats with the same
replay the much larger delay was absent. Neither the worker queue nor
the time inside DXGI Present alone accounts for this variation.

### Entry after the static depth changes

Four 25 s realtime runs on the same warmed game tree, with the new
[depth layout](#moving-ground-shells-746) and the DXGI fix. All times
are milliseconds. Entry covers host intervals 7–22. The drive sample
starts at interval 67 and omits the final two intervals.

| Presenter and CPU | 7 | 8 | Peak at entry | Wait for submission at that peak | Drive median / p95 / max | Over 33 ms |
|---|---:|---:|---:|---:|---:|---:|
| DXGI all | 13.94 | 25.73 | 43.52 | 40.22 | 7.54 / 39.95 / 44.61 | 326/1,886 |
| Native E4 | 27.98 | 48.66 | 101.41 | 81.53 | 7.21 / 38.55 / 76.42 | 296/2,038 |
| DXGI E4 | 25.77 | 50.14 | 83.62 | 74.10 | 7.56 / 39.89 / 44.03 | 323/1,675 |
| Native all | 18.13 | 30.86 | 41.55 | 37.31 | 7.19 / 39.16 / 52.55 | 320/1,637 |

All four drives built the city buffers once. Excluding the first 74 and
last two Vulkan frames, recording waits averaged 0.002–0.012 ms.
The p95 was zero new sets in each run. The p95 fence wait was 34–37 ms
on the DXGI command slot or the native back buffer. Present took under
0.8 ms at p95 in each run. Later waits still break the 33 ms goal.

For context, `nvidia-smi` sampled graphics clocks, utilization and power
every 100 ms. Match the nearest sample to the midpoint of each interval
using the creation time of the host trace as the end of interval 1.
Across the four runs, intervals over 33 ms had median waits of 32.7–35.1
ms for submission, a reported graphics clock of 1,890 MHz and 22–23 W
board power. Shorter intervals had medians of 2.6–4.5 ms, 1,860–1,950 MHz
and about 40 W. The sampling period spans several frames. This correlation
cannot identify the cause of an individual stall.

### Animated casters at city entry (#746)

The substitute career opened on a night view from near
(−273, 12, 1033). After the map notice the replay placed the camera near
(−77, 15, −559) and set daylight. That move of about 1.6 km needs a fresh
sun map. Even with the new projections held steady, 20 CPU poses changed
their vertex buffers and one animated marker changed its transform. These
[casters now draw over the retained scenery](shadows-ao.md#cpu-poses-and-animated-cues-746).

Eight 25 s realtime drives compared `c7a2d5c5` with this change. Same
game copy, settings and time windows as the preceding table. The order
was DXGI all, native E4, DXGI E4, native all. The control ran first
in each DXGI pair and second in each native pair. Each cell shows
before → after. Times are in ms.

| Presenter and CPU | Entry peak | Drive median | Drive p95 | Drive max | Drive intervals over 33 ms |
|---|---:|---:|---:|---:|---:|
| DXGI all | 43.50 → 22.21 | 7.70 → 5.64 | 40.72 → 27.27 | 43.84 → 44.19 | 339/1,481 → 18/2,121 |
| Native E4 | 39.13 → 103.03 | 7.43 → 5.11 | 38.99 → 25.34 | 90.91 → 84.19 | 321/1,711 → 29/2,544 |
| DXGI E4 | 59.18 → 46.89 | 7.39 → 5.27 | 39.88 → 26.22 | 45.76 → 44.24 | 330/1,579 → 23/2,826 |
| Native all | 42.13 → 42.00 | 7.22 → 5.11 | 38.98 → 25.77 | 51.78 → 42.98 | 318/1,695 → 25/2,471 |

Over the first six one-second drive windows, the frame-weighted mean
fell from 464–470 to 38–46 cascade draws. GPU time attributed to those
draws fell from 14.85–15.02 to 0.59–0.70 ms. The per-view timer excludes
the restore copy. Mean frame time including the copy fell from 38.44–40.05
to 24.87–26.38 ms. In the steady Vulkan sample, recording waits averaged
0.002–0.019 ms and descriptor writes stayed at zero at p95.

The drive p95 fell on both presenters and CPU masks. The slowest
intervals did not consistently improve. In the 103.03 ms E4 entry the
host waited 93.78 ms for submission. Vulkan frame 18 waited 87.38 ms
for its back buffer and spent 0.40 ms in Present. These are single pairs
on a laptop with variable GPU power. The four-E-core affinity mask cannot
reproduce a physical four-core PC.

The unusually fast 22.21 ms DXGI entry did not repeat. In eight more
four-second all-core runs, the peaks over intervals 7–22 were 43.41,
41.85, 41.30 and 41.37 ms on DXGI and 38.95, 39.73, 40.72 and 40.29 ms
on native Vulkan. Seven peaked at interval 13 or 14 with 33.90–40.82 ms
waiting for submission. The other peaked at interval 8 with no such
wait. The 33 ms entry target remains open.

A second measurement isolates the bounds check on the new live layer.
In an eight-second fixed replay, 599 layered frames requested 14,211 MiB
of depth copies before excluding casters entirely outside a tile.
The same replay then requested 6,497 MiB. This counts the rectangles
passed to the copy command. It does not measure driver bandwidth.
All nine images and vehicle fingerprints matched.

At `85297ace`, 25 s fixed drives on all cores and E4 with default and
serial workers matched `c7a2d5c5` byte for byte on all 26 images and
all 26 vehicle fingerprints in each run. Vulkan synchronization
validation logged no messages.

### First daylight after a gap (#746)

Vulkan frames 17 and 18 both drew the city into all four sun tiles.
The first had no previous daylight frame, so it drew scenery and
moving casters together. The next pose needed the scenery again.
The first draw now creates a [clean layer](shadows-ao.md#cpu-poses-and-animated-cues-746)
when live casters are present. It still discards all stale depth.

Sixteen four-second all-core entries on the same career compared
`85297ace` with this change, four runs per build and presenter.
Each build ran first in two pairs per presenter. Vulkan frame 17
went from 1,515 to 1,519 items and frame 18 from 1,504 to 739 in
every pair. The table gives median host intervals in ms and counts
all intervals over 33 ms in the four entry windows (7–22).

| Presenter | Interval 13 | Interval 14 | Sum of 13 and 14 | Over 33 ms |
|---|---:|---:|---:|---:|
| DXGI | 41.33 → 43.19 | 41.97 → 27.06 | 83.31 → 69.96 | 10 → 4 |
| Native | 41.30 → 40.91 | 40.71 → 25.68 | 81.98 → 66.61 | 9 → 4 |

The median sum uses the pair of intervals from each run. The change
removed the second stall. Interval 13 still peaked at 40.30–45.15 ms
across the eight runs, including 35.82–41.65 ms waiting for submission.
The 33 ms target remains open. Two instrumented runs with 32 MiB depth
uploads finished the static cells before the first daylight draw but
still took over 41 ms on GPU frame 17. The upload budget stays at 8 MiB.

Eight more 25 s drives compared both shadow changes together against
`c7a2d5c5`, in the same order and time windows as the
[moving caster runs](#animated-casters-at-city-entry-746). Times in ms.

| Presenter and CPU | Entry peak | Drive median | Drive p95 | Drive max | Drive intervals over 33 ms |
|---|---:|---:|---:|---:|---:|
| DXGI all | 44.81 → 43.60 | 7.44 → 5.75 | 39.90 → 27.19 | 44.66 → 43.33 | 320/1,985 → 22/2,003 |
| Native E4 | 47.07 → 50.95 | 7.35 → 5.11 | 39.14 → 25.67 | 85.55 → 61.78 | 299/1,574 → 30/2,548 |
| DXGI E4 | 41.32 → 99.10 | 7.69 → 5.52 | 39.78 → 26.58 | 57.15 → 247.92 | 328/1,673 → 20/2,432 |
| Native all | 39.84 → 43.65 | 7.13 → 5.13 | 38.96 → 25.74 | 42.29 → 43.78 | 311/1,735 → 23/2,456 |

The drive p95 improved in each pair. Recording waits averaged
0.002–0.018 ms and new descriptor writes remained zero at p95.
The DXGI E4 maximum rose sharply. At interval 734 the host waited
243.64 ms for submission. Vulkan frame 741 spent 244.77 ms waiting
for its command slot and 0.06 ms in Present. The 99.10 ms entry peak
on the same run also coincided with a command-slot wait (91.32 ms).

Four 25 s DXGI E4 repeats in after, before, before, after order gave
drive p95 values of 26.41, 39.87, 40.74 and 26.95 ms. Their maxima
were 351.60, 43.87, 119.55 and 99.18 ms. Vulkan frame 680 in the
first repeat spent 341.81 ms waiting for its command slot. The two
largest stalls in this sample were on the updated build.

A separate instrumented build logged per-frame GPU times during four
E4 drives (DXGI, native, native, DXGI) with the same clock sampling as
above. In the first native run, host interval 12 took 214.18 ms.
Vulkan frame 18 waited 211.76 ms for its back buffer. GPU frame 16
took 207.86 ms, including 165.25 ms in the four opaque views, before
the daylight shadow draws on frame 17. The nearest sample showed
315 MHz graphics and 810 MHz memory, with 1,890 and 8,000 MHz before
and after the dip. This shows a slow GPU frame at entry. Clock samples
were unavailable for the earlier 248 and 352 ms stalls during driving,
so their cause remains open.

In the second native run, host interval 504 lasted 436.10 ms during
the drive. Vulkan frame 510 waited 433.73 ms for the back buffer.
GPU frames 508 and 509 took only 22.18 and 21.40 ms. Reported GPU
utilisation fell from 98% to 3% and graphics clocks fell from 1,890
to 765 MHz during the wait. GPU frames 510–512 then took 50.07,
109.95 and 139.16 ms. The counters do not establish what delayed
completion. In the two instrumented DXGI runs the longest drive
intervals were 42.09 and 42.50 ms.

### Stationary city view (#746)

To separate the change in GPU time from the route, hold the first
matrix of `drive.path` at both 0 and 70 s in a separate replay file.
Use the same career and hour, `--bench-realtime --bench-drive 42` and
`--bench-traffic 0`. The game writes the traffic setting on exit, so use
a disposable copy. All 17 cars kept the same fingerprint. Pedestrians,
lighting and the simulation continued to advance.

The two windows below cover drive seconds 3–9 and 22–28 inclusive.
GPU times are means weighted by frame count. Both windows averaged
358 world draws and about 3,610 instances in batches. The
[sampling check](../world/notes.md#realtime-samples-746) covers both runs.

| Presenter and CPU | GPU early | GPU late | Frames early | Frames late |
|---|---:|---:|---:|---:|
| Native, all cores | 25.21 ms | 7.70 ms | 278 | 888 |
| DXGI, four E-cores | 26.26 ms | 8.10 ms | 269 | 845 |

In separate sensor windows 8–14 and 30–36 s from launcher start, median
GPU power went from 21.6 to 39.1 W and 22.3 to 39.9 W respectively.
Reported graphics clocks went from 1,890 MHz to 1,785 and 1,800 MHz.
The large timing change can occur at a fixed position. These readings
do not explain the power change or the earlier fence stalls.

## Incremental residency (#746)

Compare the ordered use list, including the deformation owner and whether
each use only pins an existing shadow buffer. With identical membership
and ownership, refresh the sources whose revision changed, once per
source even when a second placement or preview uses it. A retention pin
alone never uploads. Any membership change still runs the full mark,
prepare and release pass. A CPU pose from `character_posed` only updates
positions and normals, so it can reuse the colour and shadow index buffers.
Changing material ranges, indices or textures still takes the general path.

Windows Release, 25 s frame-locked Valo replay on the substitute career
above. 1,505 trace intervals per run after dropping the first 120 and
last three. All 26 population and pose fingerprints matched across runs.
Times are for CPU submission residency only, in ms. Counts include startup.

| Affinity | Median before / after | p95 before / after | Max before / after | Revision-only / full sweeps after |
| --- | --- | --- | --- | --- |
| All | 0.443 / 0.218 | 0.978 / 0.601 | 1.859 / 5.502 | 1168 / 403 |
| Four E | 0.547 / 0.292 | 1.118 / 0.641 | 1.742 / 3.130 | 1148 / 390 |

The isolated maxima got worse. The counters measure skipped work. Frame time also depends on other passes. `scene_mesh_cache` exercises changed
topology, a CPU pose, duplicate uses, shadow retention and final release.
Both that test and `scene_shadow_gpu` passed on Vulkan.

## Garage, dealer and menu replay (#746)

Use an isolated game copy. Accepted garage commands can autosave, including
to the player name in the career, independently of the directory passed
to `--bench-career`. The UI bench runs at 60 simulated frames per second
after two seconds of settling. Pass `--game --window --root <copy> --seed 3
--no-vsync --bench-time 13 --bench-ui 6 --bench-shots <out> --bench-shot-every 1
--perf-log <csv>` and one row below. Each event is `--bench-osd FRAME
SECTION COMMAND`. The section must match and events must be in frame order.
For the dealer use a new career. This save's dealer inventory was empty.

| Scene | Start and commands |
| --- | --- |
| Garage, paint strip | `--bench-career save/carrer/validation-1 --bench-osd 60 java.game.Garage 118` |
| Mechanic strip | Same start, command 117 |
| Main menu | Same start, command 101 |
| ROC | Same start, command 128. Also run at hour 20 |
| New dealer | `--auto-new --bench-osd 60 java.game.Garage 112` |
| Used dealer | Same as new, command 122 |
| Catalog, engine, radiators | `--bench-career save/carrer/validation-1 --bench-osd 30 java.game.Garage 113 --bench-osd 90 java.game.Catalog 2 --bench-osd 150 java.game.Catalog 950` |

An OSD command dispatches through the section handler. Loading frames
and modal waits run inside the event. They count in the profile and do
not advance the replay frame. Single-button warning notices are acknowledged
as at timed map entry. The bench leaves choices unanswered and fails after
900 nested pump frames on one tick. The run also fails for a wrong section,
an event outside the run or a realtime drive combined with UI replay.
Those three negative cases returned 13 in headless checks. The paint
command completed in both headless and windowed runs.

1920×1080 Release, final 60-frame sample of each 3–6 s capture before
further lighting changes. Times in ms per frame. The submission includes
presentation waits. Two fresh dealer runs measured 5.48 and 18.78 ms GPU,
so use these as individual scene samples.

| Scene | Scripts | Collect | CPU OSD | GPU previews | GPU OSD |
| --- | ---: | ---: | ---: | ---: | ---: |
| Garage | .087 | .033 | .070 | .000 | .445 |
| Paint | .082 | .052 | .070 | .230 | .447 |
| New dealer | .051 | .294 | .029 | .000 | .173 |
| Catalog | .092 | .054 | .087 | .457 | 1.191 |
| Main menu | .059 | .008 | .032 | .000 | 1.323 |
| ROC 13:00 | .084 | .040 | .048 | .000 | .424 |
| ROC 20:00 | .079 | .039 | .051 | .000 | .423 |

The paint strip showed all five cans above the plate and the radiator
page all eight models and labels. The mechanic strip in this career
had no parts. The fresh dealer showed the cars and their names. These
checks exercise the stock menu commands and rendering, without testing
physical mouse input.

The catalog can reproduce the occasional high presentation wait without a
city or traffic. Four runs with the same three commands and no captures,
native Vulkan / DXGI / DXGI / native Vulkan, had median waits of 3.77,
89.49, 4.07 and 3.58 ms (host intervals after the first 60, excluding the
last two). In eight further runs with a temporary window-state trace, every
sample after reveal was visible, unminimized and in the background. From
host interval 161 through the third from last, medians were 3.15–4.06 ms,
maxima 4.40–9.46 ms. This does not isolate the stall or establish that
switching presentation paths fixes it.

## Reflection draw lists (#746)

The six 256 px faces and the main camera share prop geometry, materials
and texture arrays. Each has its own compacted instance list, indirect
commands and frame stamp. The probe renders single-sampled cutouts even
when the main view uses MSAA. Unsupported sections still use the ordinary
batch path. The face far plane is 300 m. The minimum projected span rises
from four pixels at 150 m to eight at 300 m, using radial distance on both
sides of a cube edge. Vehicle membership is frozen across the full list.

The GPU test covers separate streams, cutouts, MSAA, skipped faces,
scaled and off-centre meshes, and the far cutoff. In the fixed 11 s
Valo City night replay (validation-1, seed 3, native Vulkan), mean
reflection draws per sample were 326 at 150 m, 579 at 300 m, 256 after
sharing the arrays and 255 in both runs with the size filter. Mean CPU
reflection time went from 0.385 ms at 300 m to 0.437 and 0.433 ms.
All 12 scene fingerprints matched. At ten seconds two repeats of the
same build differed by up to 26/255, with 1,972 channels differing by
more than 16. The first frames matched byte for byte. A separate 11 s
night run with Vulkan synchronization validation reported no messages.

## Moving ground shells (#746)

The old cache wrote a map's active transform into each shared placement.
Moving a shell 40 m between collection and submission moved the previous
frame's props too. Each `WorldShell` now retains its placement arrays.
The game thread builds a new set on a transform change or when a loose
prop settles in a new location. The previous set stays alive until its
last reader is done. This also separates two shells of one map in a frame.

The 96-cell `prop_lod` regression failed before the change. It now finds
the old filtered placements at x=24 and the live placements at 48 and 64.
Two copies of the map in the same frame retain 192 placements apiece.
Release `scene_shadow_gpu` and installed `map_props` passed, with optional
Tsukuba absent. The fixed night replay kept all 12 fingerprints. The
largest channel differences were 1/255 at entry and 6/255 at ten seconds.

The sun and AO passes had another copy of the old positions. The depth
builder checked the world handle alone. Moving the shell 40 m within that
world left the leftmost caster at x=-0.60. Each submission now compares
its ordered shell transforms and map generations with the last bake.
Moving, replacing or removing a shell discards any partial upload,
cached sun batches, reusable cascade tiles and AO history. The ordinary
batches cover every opaque section until all replacement buffers are
ready. They also cover the scene if a buffer allocation fails.

A mesh with even one movable placement stays in the ordinary batches.
The depth and AO passes skip baked groups by mesh, so this choice applies
across all active shells. Waking or settling a batched prop changes the
sun batch revision without discarding the static buffers. Rebuilding
everything on every wake caused three extra city bakes in the first six
seconds of the fixed replay. A later bake also captured different LODs.

The `scene_shadow_gpu` regression moves the shell during a 9.8 MiB bake.
It finds x=39.40 on the next submission, x=-0.60 on the frozen original
and no cells on removal. Of 21 placements it stores 20 with 16-bit
indices. The one 65,538-vertex mesh still uses 32 bits. The installed
`vehicle_contacts_runtime` test puts a 50 kg city prop on the flat pad
and wakes it with an AI car. It checks that the placement disappears
from the ordinary batches and only their revision changes.

Smaller depth cells made the index buffers narrower at a high draw cost.
Six fixed six-second Valo drives used grids of 128, 64, 96, 96, 64 and
128 m in that order. The 128 m grid took about 582 cascade draws per
frame. The 64 and 96 m grids took 1,362 and 800. GPU timings varied
enough that neither smaller grid showed a consistent improvement.
The builder now splits a cell before the next placement would take
its vertex count past 65,535. A single larger placement still uses
32-bit indices.

Keeping movable meshes out of the cells raised the draw count on the
128 m grid. Eight more fixed drives used 128, 192, 256, 160, 160, 256,
192 and 128 m cells. Each run built one set of buffers. All seven
one-second captures and all vehicle fingerprints in each drive matched
the 128 m control exactly.

| Grid (m) | Static depth cells | Cascade draws per frame |
|---:|---:|---:|
| 128 | 390 | 675 |
| 160 | 264 | 565 |
| 192 | 205 | 511 |
| 256 | 135 | 458 |

Six High GTAO repeats (128, 256, 192, 192, 256, 128 m) likewise matched
the High control byte for byte. AO prepass draws fell from 265 to 209.
The 256 m grid reduces submissions at the cost of coarser culling.
The two 128 m runs averaged 37.7 and 38.2 ms per frame, the 256 m runs
40.7 and 40.5 ms and the 192 m runs 17.4 and 17.8 ms. World GPU time
also varied from 6.1 to 15.0 ms. These measurements support a draw
count reduction, with no clear conclusion on frame time.

All four sizes stored 2,593,769 positions and 13,076,190 indices in
57,277,608 bytes (54.6 MiB). All indices were 16-bit. The new grid uses
135 cells. The six-second replay kept all seven fingerprints from
before the moving-prop fix. Up to 24 pixels per capture changed, with a
maximum channel difference of 12/255.

## HUD and button updates (#746)

The host repeatedly walked the mounted parts, solved their closed CFG
frames and projected their mesh bounds to lay out the damage gauge.
The watched chassis now keeps that layout by tree revision. Scripted
mount changes, render retargeting and body support invalidation discard
it. A cache hit reads live wear and tear from each installed part.
The button registry likewise revisits `button.rect.ins` on widget,
binding, icon or rectangle changes. A clean frame skips the scan.
Both changes stay on the game thread before the OSD snapshot is copied.

Release, 1920×1080, native Vulkan, seed 3, 23:00. These are the **last
debug report interval** in ms/frame, one run before and after per cell.
The 25 s realtime drive uses validation-1 and the recorded city path.
That path holds the engine off, so the 5 s fixed comparison uses a
powered stock Baiern in Valo City and stops before its first impact.

| Drive | CPU | Button pictures | Vehicle HUD | Whole OSD snapshot |
|---|---|---|---|---|
| 25 s | all | 0.101 → <0.001 | 0.078 → 0.007 | 0.205 → 0.034 |
| 25 s | e4 | 0.134 → <0.001 | 0.111 → 0.008 | 0.286 → 0.048 |
| 5 s | all | 0.110 → <0.001 | 0.168 → 0.015 | 0.307 → 0.043 |
| 5 s | e4 | 0.129 → <0.001 | 0.165 → 0.020 | 0.333 → 0.063 |

All six fixed fingerprints matched. Release tests checked wear, removal,
the replacement rectangle and a later icon edit after widget compaction.
The installed catalog matched the earlier captures byte for byte at
seconds 1–4. The five cans remained visible in the paint strip. The
garage images differed in the 3D scene after the lighting changes.

## Ownership during scene traversal (#746)

Two passes walked back up the same tree. Reflection collection needed
to exclude anything under a vehicle, and the light tiles needed to
exclude their own chassis. The host now carries both values down with
the matrix and fade, including when refreshing an existing world entry.
When the render parent differs from the installed parent, the installed
tree decides chassis ownership. Detached parts keep their vehicle flag
and lose their chassis. Neither pass needs to query live parts.

Same powered 5 s night comparison as above, after the HUD change. The
last interval in ms/frame includes the extra work in `Collect posed`.

| Affinity | Collect posed | World snapshot | Car shadow owners | Sum of these timers |
|---|---:|---:|---:|---:|
| All | 0.235 → 0.314 | 0.178 → 0.053 | 0.044 → removed | 0.457 → 0.367 |
| e4 | 0.266 → 0.284 | 0.221 → 0.064 | 0.055 → removed | 0.542 → 0.348 |

All six fixed fingerprints matched. The start capture differed by at
most 1/255 per channel. The unpowered 25 s drive has no headlight owner
pass. Its last world snapshot fell from 0.046 to 0.023 ms on all cores
and 0.053 to 0.015 ms on e4. These are local costs. Overall collection
varied with the visible set and did not improve consistently.

### Pedestrian draws (#746)

The opaque world, reflection, sun cascade and AO depth passes group
walkers after their own visibility tests. Four 48-matrix poses use
12 KiB. Each instance supplies a model matrix and palette offset.
The cascade uses the same relative origin as a single draw. Materials,
lighting, fade and texture replacements must match. Blended sections
keep their original order. A single actor or a failed instance buffer
allocation uses the individual path. The debug menu's `Instance
pedestrians` switch disables grouping for comparisons.

In `scene_shadow_gpu`, five poses on the last bone rendered the same
320 coloured pixels in two draws as in five. A changed light split the
group. The four shadow tile readbacks also matched with secondary poses.
Stock and synthetic Vulkan passes succeeded. Median pedestrian draws
in the 11 one-second samples of the fixed Valo drive at 1080p were
68 → 41 by day, 50 → 32 by night and 83 → 47 by day with High GTAO.
These are draw counts. The GPU timings varied with clock speed.

Each pair matched all 12 fingerprints. At t=0 the largest difference
was 33/255 on a pedestrian edge (two channels above 16). At t=10 the
day, night and GTAO maxima were 7, 20 and 6. The instanced shader
applies the view projection after the world transform. Single draws
use a combined matrix. An 11 s GTAO drive with Vulkan synchronization
validation produced no warnings or errors.

### Car draw comparison (#746)

`SLRR_CAR_INSTANCING=0` starts with the existing car draw reduction
switch off, including the associated camera culling. Repeat the same
fixed drive with the variable unset for the normal path. These comparisons
use native Vulkan, 1920×1080, seed 3 and [frame-based shadow timing](shadows-ao.md#shadow-timing-in-fixed-replays-746).

| Scene | Seconds | Matched hashes | Captures per run | Median car draws off → on | Most pixels differing by over 16/255 |
|---|---:|---:|---:|---:|---:|
| Valo City, validation-1 replay, 06:30 | 16 | 17 | 65 | 557 → 74 | 18 |
| TestTrack, Baiern, 13:00, full throttle | 14 | 15 | 57 | 304 → 196 | 147 |
| Valo City, Baiern replay, 23:00, indicators.keys | 8 | 9 | 9 | 487 → 248 | 79 |

The comparison takes the largest absolute RGB channel difference per
pixel. Quarter-second city frames included moving traffic at the edge
and cars appearing ahead. A longer instrumented run counted 789 frames
with visible fading traffic in a batch, including complete one-second
ramps starting around 11.5 and 13.3 s. The path is kinematic and can
overlap a taxi. The physical drive hit at about 9.2 s. Both versions
showed the deformed car, detached wheel and GPS. Smoke varied. The night
pair sampled the lighting every second. These scenes do not cover every
vehicle and damage state.

With `SLRR_GC_STATS=1` the 45 s city run took 1.00 ms in finalizers
at the first collection (25 finalizers, 23 lookups). Four subsequent
collections used 0.10–0.12 ms each, with 0–21 lookups. This did not
justify moving script finalizers off the game thread.
