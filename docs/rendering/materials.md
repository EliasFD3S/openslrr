# Rendering notes: materials and meshes

Alpha, colour mixing, culling, emissive overlays and lamp glass.

## Dry pavement (#713)

The city stores buildings, grass, roads and kerbs together in its POLY
shell. Many unrelated polygons inherit the same default physics surface.
`SceneMeshData` classifies the stock asphalt and concrete texture stems
once per mesh. The shader fades the response on steep faces and on the
green verges painted into some road textures. This is a heuristic. A mod
that reuses a stock name can inherit that finish.

Outdoors with dynamic lighting, rough GGX highlights follow the sun,
headlights and street lamps. A shallow viewing angle catches more sky.
The original painted markings and texture colours remain the diffuse
base. The pass reuses the existing ambient, light and shadow samples.
Contact darkening and fog apply to the combined result. The same finish
appears in the car's reflection probe.

The mesh cache tests check the texture classification. `scene_shadow_gpu`
compares the lamp and skylight response to an unclassified surface,
checks that an unlit road stays dark and that green atlas strips keep
their original pixels.

## Exterior paint and glass (#713)

Lit exterior paint now reflects the sky and city through a dielectric
clear coat. The original paint, diffuse and detail maps supply the base
colour. The SCX reflection strength and complemented detail alpha control
the coverage. View-dependent Fresnel increases reflection at grazing
angles. Painted panels use [filtered reflection faces](#filtered-reflection-faces-746)
and five taps in direction space across cube edges. The taps are averaged
in approximate linear light to keep narrow highlights bright.
In a garage, intersect the reflected ray with the room bounds. Ignore
parallel axes and retain the original direction if the hit coincides
with the probe. The readback checks alternating black and white stripes
and a ray that starts on a wall and runs along it.

### Filtered reflection faces (#746)

The original five taps could miss a narrow glint between them. On a
device with compute and writable RGBA8 images, `cs_probe_filter.sc`
reduces a 256×256 face to 128², 64² and 32² in one dispatch. Each work
group reads an 8×8 block. It averages squared RGB and takes a square
root only for storage, like the paint shader. The intermediate texture
packs all three levels into 128×192 pixels. Together with the two cubes'
extra levels this costs about 1.09 MiB before allocation padding.

After each face draw the next view copies level zero and filters the
source. The following view copies the three rectangles to that face
before the next dispatch can reuse the intermediate texture. A reader
keeps the previous complete six-face probe and origin until publication.
Paint selects a fractional level from the lobe diameter in texels, capped
at three. Glass, chrome and uncoated surfaces explicitly read level zero.
Smaller levels are unused. Without compute the single-level sampler
clamps all taps to level zero. This is a box filter with directional
taps. A full microfacet convolution and linear scene pipeline remain
part of #287.

Release `scene_shadow_gpu` checked every filtered texel of a six-face
pattern. A black and white checker gave 180/255, and the face and
orientation channels matched exactly. A probe lit only on level two gave
an RGB sum of 153 on rough paint and zero on polished paint. The old
single-level stripe and room parallax cases also passed.

On the 1080p fixed Valo City comparison (validation-1, native Vulkan,
11 s, 13:00) average reflection GPU time went from 2.660 to 2.752 ms.
The garage at 20:00 went from 1.533 to 1.557 ms over 5 s. The night drive
changed GPU operating point (world time 18.10 to 8.22 ms), so its timing
is inconclusive. Both drives matched 12/12 scene fingerprints. Reflected
highlights changed as expected. A separate 7 s synchronization validation
run logged no messages.

### Glass and panel response

Enhanced cabin glass uses the same Fresnel angle on the front and back.
Light both sides of a two-sided pane with the normal facing the viewer.
Reversing the authored normal could previously suppress the highlight
from a lamp or the sun. The damage texture still follows the authored
normal. A regression checks both light sources on a reversed pane.
A clear sheet reflects at two interfaces. Its combined reflectance
approaches `2F / (1 + F)` for a single-interface reflectance `F`.
The secondary return is weighted by the square of the authored
transmission for its round trip through the tint. Probe and direct
highlights combine in approximate linear light. Reflections and
absorption along the refracted path reduce the transmitted light.
Two-sided glass splits the resulting transmission across both faces.
GPU readback checks both orientations, a grazing angle, an unlit black
background and the separate lamp lens path. A white cube over black
isolates the reflection and checks it against the two-interface value.

Some SCX4 cabin panes share an empty spheremap slot with a reflective
body section. Treating every empty slot as a lamp cover produced a
bright additive highlight on their tinted glass. With exterior lighting
and dynamic reflections enabled, a transparent `0x33` section with
positive reflection strength, all tint channels below 0.5 and that
shared slot uses the cabin response. The original tint survives body
paint in both instanced and single draws. Tests compare the pane with
a generated spheremap, a clear cover sharing a slot, a standalone tinted
cover and the original fallback with reflections off. A smoked lamp
sharing a slot with a reflective housing may be indistinguishable from
a cabin in a custom mesh.

On `0x15` paint, a fully opaque detail texel suppresses the broad sheen
as well as the narrow highlight and the scene reflection. The GPU test
switches the same detail texel from transparent to opaque under a bright
sun and a white probe.

Direct light uses a GGX highlight over the painted body. SCX shininess
sets its width, with more filtering where normals change quickly. The
sun contributes its actual colour and visibility. Street and vehicle
lamps use their existing attenuation, cones and shadow samples for
both diffuse and specular response. Their highlights can move across
a panel independently of the reflection probe. The scene uses authored
gamma-space values, so the coating squares the base and probe colours
before mixing, then converts the result back with a square root.

The GPU readback test places a panel and a lamp 137 m from the origin.
It compares a centred glint, an angled lamp, zero material specular
and a dark scene. Separate 1080p ValoCity captures checked moving light
on the Baiern at noon and at night. Preview materials and switched-on
lamp glass retain their existing lighting.

In a garage the ceiling lamps used to add broad white highlights over
the reflected room, including on fully masked paint. A ready room probe
and script fixtures now enable the coat on reflective opaque paint and
generated cabin panes. Preserve the pane tint when repainting the body.
The ambient-only point left by the script counts as a room light source
even with its direct intensity at zero.

The highlight uses the same GGX response as outside. Approximate a
ceiling fitting by a 32 cm diffuser, adding its squared angular radius
to the panel's roughness term. A narrower base lobe on room paint
retains the reflected wall and window detail. The existing room lights
were tuned for encoded colour. Square each incident value before
summing, with shadow visibility applied once. The point light and
sun through an aperture follow the same material mask.

The GPU fixture compares the two sides of a pane, repainting, an empty
lens slot and a light moved off axis. Black pigment and a dark probe
isolate the fixture glint. A fully opaque detail mask, zero specular
or a shadowed receiver must remove it. Separate 1080p captures exercise
the original Baiern and all nine lights in the first garage.

SCX4 traffic bodies can store the finish directly in a reflective
`Tex` or `ColorMixTex` section without a player paint slot. Adding
the full probe to the lit texture washed out light bodywork. Opaque
sections with a valid base texture and a positive reflection strength
now share the paint response. They sample the probe once and retain
the original texture alpha and instance tint. Transparent sections and
breakable opaque covers keep their existing paths.

The GPU test compares a bright texel across paint, texture and colour
mix surfaces under the same white probe. A second texel with zero
alpha exposes the underlying colour on an opaque panel and disappears
on the cutout. At 54 seconds in the seed 3 daytime ValoCity replay,
the van's bonnet seams and the wagon's wood grain remain visible.

## Emission and material passes (#713)

The reflection capture used only the opaque pass for every instance.
A night window or signal mask is additive, so the pass filter rejected it.
Each reflection face now holds its own list of visible masks from the
frozen scene and draws them over the finished opaque scene. Frame workers
never share this list. Masks still require their authored material and
resident texture and receive the atmospheric transmission once.

An additive mask replaces the surface lighting calculation with its
emission. The mesh shader exits after that operation. Only sunlit
surfaces evaluate procedural cloud shadows. Stock baked sunlight stays
disabled and the mesh lightmap sampler still supplies the emission mask.
The redundant white vehicle bake and its UV transform have been removed.
Live reflections also skip the stock spheremap lookup.

Vehicle sections check the pass and shattered lens state before allocating
instance data or resolving textures. Opaque housings and damaged solid
sections retain their material. The GPU test covers missing masks, lit
pixels, alpha, fog, previews and scene shadows. The installed car and
night prop tests check light ownership and the source emission data.

## Issue #129: foliage alpha-to-coverage erosion

Valo tree ICFGs use detailed `fa_tibi` renders at LOD 2; the prop selector
already chooses those over LOD 0–1 billboards. The leaf material `lomb`
uses SCX4 flags 0xa2000000 (alpha test and two-sided), reference 0x38,
and Lomb3/Lomb4 BC3 textures. Their authored mip chains are already
completed by the DDS loader; this change does not replace assets or LODs.

`shaders/fs_mesh.sc` previously discarded alpha below the cutoff and then
used a one-sided smoothstep from cutoff to cutoff + fwidth. This eroded
small leaves, increasingly with minification. MSAA alpha-to-coverage now
uses a linear pixel footprint centred on the authored cutoff, computes
derivatives before any clipping in that mode, and preserves zero coverage
for fully transparent texels. Non-MSAA cutout, shadow and reflection-face
thresholds are unchanged. `src/render/bgfx_lighting.cpp` enables this path
for authored two-sided SCX4 cutouts, in ordinary and batched draws, rather
than matching the `fa_tibi` filename. Other two-sided cutouts can benefit
as well; inspect fences along with trees when validating.

Validation: Release host and DXBC/GLSL mesh shaders compile.
`scripts/analyze_foliage_coverage.py` decodes stock BC3 alpha and estimates
quad derivatives on the texel grid; output is recorded in
`assets/validation/tree-foliage/coverage.csv`. For Lomb3 mip 0, hard-cutout
coverage is 14.4%, old estimated coverage 7.8%, centred coverage 13.5%;
at mip 5 those estimates are 20.3%, 2.2%, and 19.0%. These are CPU
diagnostics, not measured GPU output or in-game validation. Compare the
park trees near the first garage using MSAA 2x/4x/8x, then AA off/FXAA,
and check fences, tree shadows and reflections for regressions.
`SLRR_rev:src/formats/scx.ts` and `SLRR_rev:src/render/map-material-pool.ts` were
consulted; neither provides this bgfx alpha-to-coverage correction.


Issue #129 in-game follow-up: the user confirmed the foliage fix works on
16 November 2026 and supplied `assets/validation/tree-foliage/in-game-after.png`.
This confirms the reported Valo foliage appearance; separate validation of
every AA mode and other two-sided cutout assets has not been claimed.

## Foliage coverage on the worker world views (#711 follow-up)

Elias saw the map trees' leaves drawn as large opaque square cards in game
(4 December 2026). The trees are the #613 meshes; their assets were
unchanged.

Cause: the #129 coverage path is enabled only on views below 72 (the world
view and the previews). Since #359 (23 November) the opaque world is drawn
on the worker views 151-154 (`kWorldOpaqueView`) whenever parallel
submission runs, so every draw there lost alpha to coverage and fell back
to the hard discard. The #619 texture arrays then broke it outright: their
material rows ask for coverage whenever MSAA is on, which skips the
discard in `fs_mesh_body.sh`, while `draw_prop_arrays` set
`BGFX_STATE_BLEND_ALPHA_TO_COVERAGE` only below view 72. Leaf cards drawn
from the arrays had neither the discard nor coverage.

Fix: `foliage_coverage_view` (`bgfx_lib_backend.hpp`) names the views that
draw foliage with coverage: below 72 and the worker opaque views. The three
`draw_prop_batches`/`draw_instance` checks and `draw_prop_arrays` use it,
so the array materials and the draw state agree, and the worker views get
the #129 coverage back.

Validation: Valo City bench drive (MSAA 4x, the same frame captured with
the texture arrays on, off, and with coverage forced off): the leaf cards
are opaque only with the arrays and coverage; with the fix the arrays draw
cut leaves (`assets/validation/tree-foliage/worker-views-before.jpg`,
`worker-views-after.jpg`). In game: not yet validated.

## Two-sided cards under the sun (Track Wizard foliage)

Track Wizard addons (Côte d'Arbroz) build grass, bushes and trees from
crossed SCX4 cards in a 1-bit DXT1 atlas, flags 0x22000000 (alpha test and
two-sided), reference 128, no lightmap. Each card has one normal per quad,
bent about 45 degrees up toward the card's authored front. With the dynamic
sun, `fs_mesh` used `max(dot(n, sun), 0)`: a card whose front faced away from
a low sun got almost no direct light while the crossing card stayed lit, so
every clump showed dark, angular half-planes. The legacy fixed light already
used `abs(n.l)`; an `abs` alone does not help here because n.l is near zero,
not negative.

Authored two-sided SCX4 surfaces (flag 0x02000000 on map placements, single
and batched) now add 4 to `u_alphaTest.z`. When the sun is on the other side
of the card than the normal, `fs_mesh` mirrors the normal through the card's
geometric plane (screen-space derivatives of the world position) for the sun
term only. Single-sided surfaces, lightmapped maps, local lights, lamps and
fixtures are unchanged; sun shadows between crossing cards remain.

Validation: in game on a copy of `game/` with the addon (bench drive, 13:00,
MSAA on), the dark half-planes are lit; clumps in tree shadow stay dark.
A/B runs showed the darkness persisted without AO and without sun cascades,
and an unlit texture-only frame was uniform, which ruled out the atlas, AO
and shadows. Valo City and other two-sided cutouts were not rechecked.
Captures: `assets/validation/two-sided-foliage/`.

## Issues #132 / #116: vehicle material backface culling

`src/render/bgfx_lighting.cpp` previously drew all vehicle sections without
culling, unlike the map SCX4 path. SCX4 material flag 0x02000000 explicitly
requests two-sided drawing; an unset flag should cull clockwise faces in
the renderer's reflected-Z vertex convention. The stock Enula trunk and
MC chassis materials do not request two-sided drawing. Their raw indices
and unit normals are consistent, but a top-view CPU depth diagnostic finds
frontmost downward faces in these meshes (1,069/52,397 covered pixels for
the trunk, 2,699/48,180 for the chassis at the diagnostic's 256-square grid).
This supports the backface explanation for the dark body-panel patches.
It does not by itself prove the exact cause of the under-car spike in #116.

Vehicle drawing now honours that material flag in the main view, previews
and reflection captures. SCX3 retains its existing behaviour. Glass that
now draws once uses the authored opacity/reflection once; the previous
half-reflection and two-face opacity compensation remain only for explicit
two-sided materials. The shared u_dynamicReflection.y component carries
this flag to `shaders/fs_vehicle.sc`; x retains its reflection mode.
No triangles are deleted, no game files edited and no deformation filtered.
Shadows retain their intentional two-sided caster handling.

Validation: Release host and DXBC/GLSL vehicle shaders compile.
`scripts/analyze_vehicle_backfaces.py` is a reproducible CPU geometry
diagnostic limited to rigid SCX4 position/normal/UV layouts; results and
original issue captures are in `assets/validation/vehicle-polygons/`. It is
not an in-game rendering test. SLRR_rev vehicle-material.ts/scx.ts were
consulted; the local CarBuilder scxWrite.ts documents the same 0x02000000
Backface-cull-off bit. User validation is required separately for the MC
roof/cabin, Enula trunk, and the #116 under-car spike, plus glass opacity
and reflections. Do not claim #116 confirmed from the trunk diagnostic.

## Opaque canvas (#746)

The ROC canopy stayed grey after #330 restored its coverage. The renderer
only mixed plain type 3 on map placements. A script render can also use
the colour operation, and specular type 7 uses the same diffuse base.
On opaque type 7, interpolate from the diffuse colour to the sampled RGB
with texture alpha. Keep grey details in this mix. The type 3 storefront
atlas still has its seam correction. Authored blend and cutout flags take
precedence. Individual, batched and texture-array draws share the mode.
The GPU test covers a black texel with alpha 64 over white. The opaque
script and placed mesh both returned a summed RGB of 402 against the
lit white reference of 534.

## Authored map alpha versus colour mixing (#50)

The opaque bridge and construction openings are not missing texture alpha:
their SCX4 ColorMixTex sections (type 3) carry explicit alpha-test flags. The
previous material_mix shortcut treated every type-3 surface as opaque paint,
turning texture alpha into a solid colour weight and bypassing discard in both
ordinary and instanced rendering and the static shadow pass. The dealer's
korlat panels instead use type 0 with explicit blending; the old glass test
required material_type bit 0x04, so their texture alpha was ignored too.

include/slrr/scx_mesh.hpp:scx_surface separates colour function from coverage.
SCX4 0x40000000 selects blending; otherwise 0x20000000 selects alpha testing.
ColorMixTex paint mixing applies only when neither flag is present. SCX3's
existing flags 1 (cutout), 0x101 (blend) and 0x100 (paint without alpha opacity)
keep their previous coverage classification. This policy is shared by map
materials in draw_instance, draw_prop_batches, update_static_shadow and prop
batch eligibility. Vehicle-specific shaders retain their own material path.
Blended props stay out of opaque batches and static shadow casting, as with
existing glass. This does not add transparent-depth sorting or blended shadows.

Verified assets: roadtest26_egyedi has five type-3 tested sections at reference
56 for the bridge grids/cables; area_200_egyedi and area_19_egyedi each have two
such sections (references 25 and 56 respectively). The dealer marketkulso
korlat is type 0 with flags 0xc0000000. No asset files or map names are used
as rendering exceptions. SLRR_rev's scxDiffuseUsesAlpha was consulted for its
SCX3 alphaOpacity distinction; the correction is based on the local materials
and the renderer's own flags, not copied code.

Validation: map_alpha passes three tests covering the real bridge, both worksite
meshes and dealer rail, plus opaque paint and legacy classification controls.
night_props still passes (including sign emission). Release builds and native
coverage --check pass. These tests check asset/material contracts, not GPU
pixels. Visual in-game validation is pending: inspect the bridge grids from
both sides, the worksite grids/cables and dealer rails; also check ordinary
facades, foliage and the resulting cutout shadows. Evidence is recorded under
assets/validation/map-alpha. No native was added or changed.

### Storefront colour/opacity follow-up

The maintainer validated the bridge, worksite and dealer fix in game, then
reported solid white city storefront panes. Real storefront glass meshes use
COLOR_DIFFUSE opacity around 0.247 or 0.498. The 06x5_shop_uveg and
12x6_uveges_uveg type-0x32/0x33 variants deliberately omit a diffuse texture;
other storefront Tex families have textures but black diffuse RGB. The generic
map draw previously used white fallback RGB and forced tint alpha to one.

scx_modulate_blend now carries authored opacity into the existing straight-alpha
mesh output for blended SCX4 surfaces and applies diffuse RGB when the texture
slot is deliberately absent. Textured families retain sampled RGB, so their
black diffuse colour does not black out the window. Absent diffuse maps use
straight-alpha blending; decoded premultiplied images also scale RGB by material
opacity. Opaque surfaces, legacy
SCX3, emissive overlays and the vehicle material path are unchanged by that fix.

map_alpha now passes four tests, including five actual storefront glass meshes:
two without diffuse textures and three textured variants. The test checks tint,
material opacity and opaque/legacy controls. The original bridge/worksite/dealer
tests remain passing. The original storefront screenshot is stored as
storefront-before.png under the same validation directory.

### Reflections in untextured storefront panes (#713)

Some blended SCX4 panes specify an environment slot but ship no image
for it. In the outdoor world pass, individual and instanced scenery
can sample the same complete cubemap used by the car. The slot strength
scales the angle-dependent reflection. The rear interface contributes
less as the tint gets denser. Preserve the original straight-alpha tint
under the reflection and fog the combined surface once. Multiplying the
tint by the night ambient a second time obscured the shop display.

The probe follows the car. Fade the reflection between 20 and 60 m
from the camera to limit misplaced reflections on distant buildings.
The ordinary material path handles textures, overlays, other passes,
unavailable captures and disabled dynamic lighting or reflections.
This adds no capture views or geometry.

A Windows Release drive past a Valo City shop at 22:00 showed the
display through the glass from the front and at an angle. The eight-second
replay matched the original nine simulation checkpoints.

## Emissive overlays sit flush (#281)

- Symptom (user, 21 November 2026): lamp glass floated about 2 mm off its
  body: car head- and taillights, traffic lights.
- Cause in code: `shaders/vs_mesh.sc` and `shaders/vs_mesh_inst.sc` pushed
  every emissive overlay 2 mm along its normal (`1f886b5` for night facade
  masks, `8f2775d` for the instanced copy). The flag is
  `SceneInstance::emissive_overlay` (`u_alphaTest.y` = 2, or the instance
  colour's w = 2): night-only props, night facade meshes and the traffic
  signal glass (`src/resources/scene_instances.cpp:signal_geometry`). The
  push moved the glass visibly and showed glass authored just behind its
  bezel.
- Fix: no geometry offset; clip z is scaled by 1 + 1e-4, which with
  reverse Z brings the overlay 1e-4 × its distance nearer in depth only
  (0.5 mm at 5 m, 5 mm at 50 m); x and y are unchanged, so nothing moves on
  screen. 1e-5 lost depth ties on 250 of 4,200 pixels of a slanted wall in the
  harness. Overlays keep `BGFX_STATE_DEPTH_TEST_GEQUAL` and additive blend
  without depth writes.
- Car lamp glass is not an emissive overlay: the `_CITY`/`_BRAKE` meshes
  (`light_flags`) are drawn by the vehicle program, which has no offset. In
  the stock data they are authored in front of the lamp body: Baiern
  `L_taillights_CITY` exactly 1.000 cm along the lens normal for all 12
  vertices, `L_taillights_BRAKE` 0.94–1.0 cm, `L_headlights_CITY` 0.4–1.0 cm
  (measured with `load_scx_geometry`, distance to the body triangles). That
  gap is the asset's, not the renderer's; #284 snaps that glass onto the lens
  at load (see "Lamp glass snapped onto the lens (#284)").
- Test: `scene_shadow_gpu` case `emissive_overlay_flush`: a 4 × 4 m wall seen
  at a slant, glass as an 8 × 8 grid with the other diagonal; level glass
  shows on all 4,200 interior pixels, 1.5 mm in front too, 1.5 mm behind on
  none. With the old 2 mm push the glass 1.5 mm behind showed on every pixel.

### Vulkan raster precision on SwiftShader (#55)

The same 160 × 120 wall test on Windows x64 and Linux ARM64 produced
3,958 lit pixels out of 4,199 at the surface and 27 through the wall.
SwiftShader reports four subpixel bits. Rounding vertex locations to
a 1/16-pixel grid changes the depth interpolated across differently
tessellated sloping surfaces. Increasing the overlay bias makes the
leak through the wall worse.

For SwiftShader (Vulkan adapter `1ae0:c0de`), the mesh, instanced and
texture-array vertex shaders use `shaders/subpixel_depth.sh`. It projects
the vertex tangent plane to clip space and evaluates depth at the rounded
position before applying the existing overlay bias. The correction only
affects depth. It is bounded to 0.035% of clip z for grazing normals and
skipped for degenerate planes. Other adapters keep the original shaders.

The original test now lights all 4,199 interior pixels at the surface
and in front, with zero showing through from behind. A separate
SwiftShader sweep over 12 sizes from 160 × 120 to 1280 × 960 showed the
same result on all 1,047,892 interior samples. Verify this with
`scene_shadow_gpu --synthetic` and compare the `EMISSIVE OVERLAY` line.

## Lamp glass snapped onto the lens (#284)

- The stock lamp-glass meshes (`light_flags` renders such as `_CITY`,
  `_BRAKE`) are authored in front of their lamp body: Baiern 3.85–10.6 mm over
  the lens (`L_taillights_CITY` 10 mm on every vertex). Lit, the glass floated
  off the car.
- `src/resources/part_runtime.cpp:snap_lamp_glass`, at the end of
  `render_part`: each glass vertex moves onto the nearest lens triangle of
  the same part's other renders, 0.5 mm (`kGlassSnapGap`) in front of it. A
  lens triangle faces within 60° of the glass normal (`kGlassLensAlignment`;
  housing walls are not lenses), lies within 3 cm (`kGlassSnapReach`) and
  holds the vertex in its plane projection. Vertices with no lens under them
  take the mean move, then two more passes settle those the mean brought over
  a lens. The copy is the render node's `deformed_geometry`; game files and
  the shared mesh cache are untouched.
- `restore_deformation` no longer clears lamp nodes: Java `setTear(1)` during
  assembly ran it and dropped the snap. The deformation pass already skipped
  lamp nodes, so lamp glass still does not follow body dents.
- The vehicle path draws lamp glass with `BGFX_STATE_DEPTH_TEST_GEQUAL`, so
  the 0.5 mm gap never loses a depth tie with the lens.
- Test (`tests/test_car_lights.cpp`, stock Baiern): 14 glass meshes, 78
  vertices over a lens, all exactly 0.50 mm in front after loading, none
  behind, at most 10.1 mm moved; before the change 3.85–10.6 mm.
