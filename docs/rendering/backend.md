# Rendering notes: backend and GPU resources

Mesh ownership and skinning, shader varyings, removed passes and
fallbacks, review findings and the debug menu.

## GPU mesh source ownership (#83)

`ScenePart` stores `SceneMeshData` (mesh info, groups, texture paths, scale and
vertex/index counts), a shared source and GPU handles. Uploads and skin uploads
read all vertex attributes directly from that source. Owned standalone meshes
move into one shared source; resident scene meshes reuse their existing source.
Material merging copies only its reordered index scratch, released after bgfx
has copied the upload bytes. Blended group ordering and source collision/picking
data are preserved. No renderer-owned vertex/index/skin payload remains resident.

Revision changes rebuild GPU buffers and metadata from the current source;
changed texture identities reload bindings. Replaced deformed sources retain
compatible texture bindings, as before. Skin buffers are recreated on demand.

The `scene_mesh_cache` D3D11 test covers shared-source ownership, material order,
blend exclusions, 16 position/normal/UV/skin/index revisions without GPU handle
growth, deformed-source texture transfer and full cleanup. Read-only City POLY,
Baiern chassis and area_205 assets account for 16,076,716 bytes of vertex/index/
skin arrays the old renderer would duplicate; this is a sample payload count,
not whole-process memory usage or an FPS gain. See
assets/validation/mesh-cache-ownership.txt.

## Unique world-position varying (#100)

shaders/varying.def.sc keeps the initialized v_worldPos on TEXCOORD4 and removes
the duplicate TEXCOORD6 declaration. The bundled shaderc inserts declarations
by name and retains the first entry, so TEXCOORD4 was already the effective
semantic. No producer/consumer shader or remaining semantic is reassigned.
The duplicate is removed from the open risk register above.

Validation: the Release target regenerated DXBC and GLSL shaders successfully.
SHA-256 comparison of all 26 generated shader headers before/after found no
changed bytes. A declaration scan found no repeated attribute/varying names.
This is a declaration cleanup with unchanged compiled shader output; a new
in-game visual difference is not expected. Evidence:
assets/validation/worldpos-varying/validation.txt.

Track HUDs do not require a menu background: `src/resources/gameref.cpp:fullscreen_script_camera` suppresses the fallback veil while a world camera is active. See [scripting/runtime.md](../scripting/runtime.md#track-presentation-without-a-menu-plate).

Menu hotkey presses use a shared 250 ms cancel/menu gate and a separate select gate, without delaying release or driving: `src/platform/host_input.cpp:host_input_check_hotkeys`. Validation and scope are in [scripting/runtime.md](../scripting/runtime.md#menu-input-debounce).

UI rectangles handed to the OSD registry are excluded from 3D scene/preview collection, including cursor tooltip templates: `src/resources/scene_instances.cpp:collect_root`. See [scripting/runtime.md](../scripting/runtime.md#ui-rectangles-have-one-render-owner).

Catalog vehicle insets stay in the preview pass, preserving the page background and script camera pose; fullscreen showrooms retain main-world ownership. Cursor cameras are UI-only: `src/boot/mainloop.cpp:mainloop_sync_section_render`, `src/resources/gameref.cpp:fullscreen_script_camera`. See [scripting/runtime.md](../scripting/runtime.md#catalog-vehicle-preview-versus-fullscreen-showroom).

Tooltip layer 0 must not promote catalog page backgrounds above preview cameras. Background ordering uses owned nonmodal page plates rather than the lowest arbitrary widget/text layer: `src/ui/osd_registry.cpp:osd_page_background_layer`.

Trigger indicators are visual RenderRefs, while trigger volumes stay sensors; explicit physics and ground collision remain authoritative: `src/resources/scene_instances.cpp:scene_instances_prepare_physics`. Cue rendering and reconstructed motion defaults are documented in [scripting/runtime.md](../scripting/runtime.md#trigger-cues-and-physical-bodies-130).

## Inactive renderer passes cleanup (#105)

The offscreen scene target, fullscreen present quad, HiZ pyramid/readback and
legacy projected-car-shadow path had no production caller. They and their six
exclusive shader sources/build inputs are removed. Active cached map/garage
shadows, vehicle depth, reflection captures, OSD and previews retain their paths.
`scene_instances_set_size_filter` is an optional projected-size filter, not an
occlusion query; the backend preserves its 40m near exemption and two-pixel
cutoff, and disables it for insets, reflection and shadow collection.

`create_owned_program` links without implicit shader transfer and releases both
caller references regardless of the result. bgfx retains its own references for
a successful program. This covers missing stages, interface mismatch and program
creation failure without depending on bgfx's early-return ownership behavior.

`render_programs_gpu` reproduces the old D3D11 rejected-link leak (shader count
27 -> 29), explicitly cleans it, then checks 32 successful/rejected/missing-stage
cycles return to 27 and that backend close/reopen preserves the baseline. The
existing GPU OSD test still produces 20 draws for 1000 glyphs; map view tests pass.
The test uses unique shader metadata hashes to prevent bgfx deduplication from
hiding leaked references. See assets/validation/render-pass-cleanup.txt.

## Removed inactive renderer/video fallbacks (#113)

The supported Windows x64 build always uses libbgfx for game rendering.
The obsolete, non-compiling WGL branch has been removed from the renderer
factory. The implemented NullBackend remains in bgfx_backend.cpp for headless
probes/tests and the existing unwired D3D9 selection; only the unused three-line
null_backend.cpp stub was removed. This does not remove bgfx's own renderer
backends or add cross-platform support.

SLRR_HAS_LIBBGFX no longer gates the factory or PNG/PTX decoders, and CMake
no longer defines it. Font PNG and PTX/JPEG/PNG decoding always use the same
existing stb implementation, with no replacement decoder or asset changes.
The GPU regression runner no longer injects the obsolete define either.

The non-Win64 DirectShow soft-success branch was deleted: graph setup failure
now takes the existing error return after graph cleanup rather than inventing
a playing video without a decoder. The supported Win64 playback path already
used that error behavior. Other VLC/AVIFile/DirectShow selection and playback
lifetime code remain unchanged. No unsupported x86 build is claimed.

Validation/evidence: assets/validation/dead-fallbacks. This cleanup is checked
by building the supported host without the old define and exercising existing
renderer/video/font regressions. It does not establish non-Windows or x86
compatibility or reproduce the removed dormant branch as a supported runtime.

Issue #113 checks passed: Release x64 compile/link without the old renderer
macro; video_safety, ui_lifetime, splash_boot and osd_text_gpu. The D3D11 text
capture retains the #82 pixel hash and 20 text draws for 1,000 glyphs. Native
coverage remains current; knowledge references pass. These are supported-host
regressions, not execution of the removed x86/WGL branches.

## Rendering foundation review findings (#233)

Fixes from the `antomys` review of PR #202:

- Batched props (trees, fences, street furniture) occlude in the AO prepass, so
  they must also receive it. The prop path in
  `src/render/bgfx_lighting.cpp:bind_ambient_occlusion` callers now binds AO
  with `view_id == ao_world_view_`; before, `fs_mesh` read whatever
  `u_aoSampling` the previous draw left.
- `src/render/bgfx_lib_backend.cpp:update_local_light` is gated on
  `local_lights` only. Gating it on `dynamic_lighting` (Map sunlight) removed the
  garage fixtures and their point shadow with sunlight off, unlike `main`.
- `shaders/scene_shadow.sh:clampReceiverGradient` caps the outdoor cascade
  receiver-plane gradient. The old `receiverBias` capped it at 0.004; without a
  cap, quads straddling two surfaces can produce thin leaks or dark fringes.
  The limit is a 20-unit world slope times `extent/(extent+768)`, matching the
  ortho depth range in `src/render/shadow_cascades.hpp:shadow_projection`.
- `src/render/scene_mesh_data.hpp:same_material` compares `self_illuminated`,
  so emissive and non-emissive parts are not merged.
- Some docs held raw 0x96 bytes (Windows-1252 en dash), which is invalid UTF-8.
  Check with `grep -P '\x96'` before committing.

Validated in game by the user at `bbcb39c` (20 November 2026), after checking
the garage with Map sunlight off, prop AO and shadow edges near poles and kerbs.
No `--perf-log` measurement exists for these changes.

## Renderer debug menu (#243)

- Overrides and statistics: `src/render/render_debug.hpp:render_debug`
  (`RenderDebugOverrides`, defaults = normal renderer, never saved) and
  `src/render/render_debug.hpp:render_debug_stats`, filled each frame by
  `src/render/bgfx_lib_backend.cpp:publish_debug_stats` just before the overlay
  draws. That function also turns the bgfx profiler (`BGFX_DEBUG_PROFILER`) on
  only while the overlay is open; per-view GPU times need it.
- Menu: `src/render/debug_overlay.cpp:draw_render` with sections Timings
  (`draw_render_timings`, rolling 120 frames per view, views missing in a
  frame count as 0, sorted by GPU time; dump via `render_timing_dump`),
  Passes (`draw_render_passes`), Budgets (`draw_render_budgets`), Buffers
  (`draw_render_views`, `ImGui::Image` of the D32F atlases and the R8 AO
  buffer), Session and host, Options (saved). View names come from
  `src/render/render_debug.hpp:render_debug_view_name`; views 128–135 are the
  fixture or lamp tiles, 136 the car lamp tiles, 140–144 AO (prepass,
  geometry since #256, pass 1, two filters).
- Clipboard and log: bgfx's Dear ImGui build defines
  `IMGUI_DISABLE_WIN32_DEFAULT_CLIPBOARD_FUNCTIONS` (bgfx `imconfig.h`), so
  `ImGui::SetClipboardText` only filled an in-process buffer and Copy never
  reached Windows (user report on PR #244). `src/platform/host_clipboard.cpp:host_clipboard_set_text`
  writes CF_UNICODETEXT; `DebugOverlay::draw` installs it, with
  `host_clipboard_get_text`, as the ImGui platform clipboard after
  `imguiCreate`, and the Copy button calls it directly
  (`tests/test_host_clipboard.cpp` round-trips UTF-8 and restores the previous
  text). Log prints to stdout and appends to
  `perf/renderer_debug_YYYYMMDD_HHMMSS.txt` beside the executable
  (`src/render/debug_overlay.cpp:write_render_dump`); the menu shows the path.
- Snapshot header: resolution, VSync (there is no frame cap besides VSync),
  then `overrides:` with one line per debug override that differs from its
  default (`src/render/render_debug.hpp:render_debug_overrides_text`, plus the
  overlay's map/vehicle shadows, OSD, flare and reflection faces), or `none`.
  Saved Enhanced options are not listed.
- CPU zones added to `include/slrr/frame_profiler.hpp` (also new `--perf-log`
  CSV columns): `CollectBatches` (inside Collect), `SunShadows`, `CarDepth`,
  `LampShadows` (inside Shadows), `FixtureShadows`, `LampSelect`,
  `AmbientOcclusion`.
- Where each override acts: AO in `update_ambient_occlusion` (targets
  destroyed); cascades in the `update_static_shadow` cascade loop (an off
  cascade is cleared, i.e. lit); shadow caching in the sun, point, fixture,
  lamp and car-tile cache checks; character casters in the cascade and lamp
  tile caster loops; fixture shadows in `update_fixture_shadows`; lamp lighting
  in `update_scenery_lights`; lamp shadows and car tiles in
  `update_lamp_shadows`; reflections in `update_reflections`; clouds and fog at
  their uniforms; MSAA and anisotropy in the reset flags and `world_sampler`;
  map props, vehicles, characters and sky by removing their records right
  after collection in `sync_instances` (so draw, shadows and AO all lose them;
  `SceneInstance::ground_prop` marks single props). Budgets: lit lamps and
  distance (`scenery_lights_select` got a distance parameter), shadowed lamps
  (a lower budget now also releases the farthest held slots), car tiles,
  `local_shadow_resolution` / `scenery_shadow_resolution` and
  `src/render/shadow_cascades.hpp:cascade_radii` (radius scale), AO buffer
  scale, reflection faces (0 freezes the cube).
- Validation: `tests/test_scene_shadow_gpu.cpp` case `render_debug_overrides`
  checks the defaults, that cached lamp tiles are not resubmitted, that lamp
  shadows, car tiles, AO and lamp lighting toggles remove their views (0 ms)
  and restore them, and the budgets. First harness look (1280×720, 50 lamps,
  caching off, HBAO, one road and one car): world 0.13 ms, AO 0.10 ms
  (pass 1 0.07), six lamp tiles 0.014 ms, car tiles 0.005 ms. The harness
  scene is tiny; real costs need the menu in game.

## Mesh skinning and deformed texture handoff (#79, #99)

SCX v4 skin arrays remain empty when backfilling zero preceding vertices.
Previously their emptiness also prevented appending the first skinned vertex,
so the next vertex backfilled zeros for it. Append influences when the current
vertex is skinned OR earlier vertices established skin arrays. Unskinned-only
meshes still leave both arrays empty; mixed meshes retain parallel arrays.

The deformed-mesh cache now transfers texture handles and shared texture paths
under the same guarded condition: a previous mesh entry exists and its texture
list and SCX path match. Previously the missing braces moved shared paths
unconditionally, including dereferencing an end iterator when the previous
entry was missing. Incompatible meshes keep their own texture load path.
This is a correction to existing loader/cache logic, not a new mechanic or a
claim of parity with a separate engine.

### Verification

Release x64 build passes. Four generated SCX fixtures run through the real
loader: skinned-first, unskinned then skinned, unskinned-only, and skinned then
unskinned. Before (main 1de56f0): cases 0 and 3 fail; after: all four pass.
The fixture files are temporary and no game assets are modified.

```powershell
./scripts/run_save_io_tests.ps1 -Suite scx_skin
./scripts/run_save_io_tests.ps1 -Suite scx_skin -BaselineRef 1de56f0
python scripts/check_knowledge_refs.py
```

[Before](../../assets/validation/mesh-skin/before.txt) /
[after](../../assets/validation/mesh-skin/after.txt). Knowledge references: 219
checked, zero errors. The texture guard is checked by source review and full
renderer compilation, not by a GPU integration test. In-game validation and
screenshots remain pending: inspect articulated parts and replace/damage a
body panel, confirming texture stability and absence of stray vertices.

## HDR scene target and present pass (#598)

First step towards bloom and HDR, porting the design of LootDelivery/OpenSLR
(`openslrr/`, MIT: `scene_fb_`, `fs_present.sc`, UI outside the HDR target).
Its fork started from `d1c719d`, 510 commits behind, so the design was
re-implemented here rather than merged; that fork has no bloom.

- `src/render/bgfx_lib_backend.cpp:flush` decides once per frame, after the
  "keep the previous image" early return: with the debug override
  `hdr_scene_target` (Passes, "HDR scene target"; on by default) the views
  that drew into the window before the OSD go to `scene_fb_`: the world
  (`kWorldView`, the opaque worker views `kWorldOpaqueView`..+3 through
  `submit_world`), `kFmvLayer`, `kOsdUnder` and the previews `kPreview0`..63.
  Off restores the backbuffer for every one of them.
- `ensure_scene_target`: RGBA16F colour (sampled, multisampled like the saved
  MSAA level when the format supports it, resolved by bgfx) + D24S8 write-only
  depth; recreated on a size or MSAA change, destroyed when the override is
  off and in `close`.
- `present_scene`, view `kPresentView` (69, between the previews and
  `kOsdView` in both view orders): a fullscreen triangle with `vs_ao` +
  `shaders/fs_present.sc`, exposure (`render_debug().exposure`, 1) and an
  optional ACES (`tonemap`, off). It clears the window depth to 0 (reversed
  Z), which the world view used to leave there for the OSD.
- The window drops its MSAA while the target is on: only the copy and the 2D
  interface draw there. 8x MSAA at 2560x1440 costs about 350 MB for the
  target (colour + depth).
- Image: tonemap off and exposure 1 match the direct path except at some
  silhouette edges, where the direct path had isolated black pixels (values
  the 8-bit backbuffer clamped to 0) and the float target does not. Values
  above 1 now survive until the present pass, so a translucent layer over an
  overbright pixel blends from its real value instead of 1.
- Validation: Release build; `scene_shadow_gpu` (29) and
  `render_programs_gpu` pass (they do not go through `flush`); a Tsukuba
  noon bench capture with and without the target differs only at those edge
  pixels. Next steps: bloom on this target, then linear lighting and ACES.

## Bloom (#599)

On the HDR scene target (#598); none in the LootDelivery/OpenSLR fork, so
written here.

- `shaders/fs_bloom.sc`, three passes through `vs_ao`: 0 prefilter + first
  downsample (quadratic soft knee on the brightest channel, Karis-weighted
  2x2 groups so one overbright texel cannot flicker), 1 13-tap downsample
  (Jimenez, SIGGRAPH 2014), 2 3x3 tent upsample added onto the next larger
  level (`BGFX_STATE_BLEND_ADD`).
- `src/render/bgfx_lib_backend.cpp:update_bloom`, called by `present_scene`:
  a chain of up to `kBloomLevels` (7) RGBA16F levels, level i the scene size
  >> (i + 1), stopping near 8 texels; views `kBloomFirst` (160) onwards, 13
  at most, inserted after every scene view and before `kPresentView` in both
  view orders (`apply_base_view_order`, `draw_previews`). `fs_present.sc`
  adds level 0 times the intensity before exposure and tonemap.
- What blooms: before linear lighting the scenery reaches about 0.8. The
  default threshold is 1.3 (Elias's pick in game) with a knee of 0.1; the
  captures below used 1 (glow from 0.9). A knee of 0.5
  veiled the sunlit road (mean +7.9 levels on a Tsukuba noon capture, now
  +0.7). Lit lamp glass goes to `kLampEmissiveGain` (4) in the HDR target
  (`u_lightmap.x` in `fs_vehicle.sc`); the present pass still clamps it to 1
  without a tonemap, so only the bloom sees it, but a translucent lit lens
  now blends from a brighter value. The sun disc was already 4x.
- Options: host option 39 `bloom` (on) and 40 `bloom_intensity` (100 %),
  both also under debug Options (saved); debug Passes: Bloom, threshold,
  knee, strength (0.12 at 100 %), radius. The menu entry is in `OsdxOptions`
  (GRAPHICS, WORLD: BLOOM; command `CMD_BLOOM` 1601), with SHADOW RESOLUTION
  (host option 38, `CMD_SHADOW_RES` 1600) under LIGHTING AND SHADOWS: both
  call `OptionsDialog.setRendererOption` themselves, since OptionsDialog is
  no longer edited (Elias will remove it and rename OsdxOptions).
- Validation: Release build; `scene_shadow_gpu` (29) and
  `render_programs_gpu` pass; OsdxOptions recompiled after HEAD's sources
  rebuilt the shipped OsdxOptions and OptionsDialog byte for byte. Noon and 21:00 Tsukuba captures
  with and without bloom: no veil by day; the night view has no lit lamp, so
  night glow is not validated by capture. Not done: lens dirt. The garage
  previews draw into the scene target (views `kPreview0`..63), so they get
  the bloom and the tonemap too.
- Map emitters: night facades (`u_alphaTest.y` 2) and self-lit fixtures
  (now 1.25, still in the unlit class) multiply by `u_emissive.x` in
  `fs_mesh.sc`, set right before each of their draws in `draw_instance` and
  the instanced prop path; other draws never read it, so its stale value
  elsewhere is harmless. The gain is `render_debug().emissive_gain` (4, debug
  "Emissive gain (HDR)", shared with lit lamp glass) with the scene target,
  1 without. Without a tonemap a mid-tone sign colour above 1 clamps paler;
  the tonemap of step 3 is meant to bring it back.

## Tonemapping (#600)

ACES (`fs_present.sc`, ported in #598) looked badly calibrated in game: it
shifts contrast and colour of art authored for a clamped gamma display.

- `shaders/fs_present.sc:shoulder` is the default (`render_debug().tonemap`
  2; debug Passes "Tonemap": None / ACES / Shoulder, "Shoulder knee" 0.9):
  identity up to the knee, then the brightest channel rolls off as
  `knee + (1 - knee) * (1 - exp(-(peak - knee) / (1 - knee)))`, C1 at the
  knee, and the colour is scaled by mapped / peak, so an overbright red
  sign stays red instead of clipping pale. A value of 1 maps to 0.963.
- Tsukuba noon capture against no bloom and no tonemap: the only change is
  about 7 % of the pixels above the knee (sky, whites) a little darker
  (mean -1.2 levels), not visible side by side; 21:00 unchanged (no lit
  lamp in view).
- The under-world UI (`kOsdUnder`) is in the scene target too, so its
  whites above the knee are tonemapped the same way.
- Linear lighting is not done: texture x light products survive a linear
  round trip unchanged; only sums of lights (ambient + sun + lamps) and
  blending change, and the map and garage light colours were tuned in gamma,
  so a linear path would darken mid-tones until those are re-tuned.

### Grading and Assetto Corsa's values (#600)

Elias found ACES much too bright in game and liked the shoulder, and asked
for Assetto Corsa's values. Its stock filters (Steam install,
`system/cfg/ppfilters`): `default.ini` [TONEMAPPING] EXPOSURE 0.28, GAMMA 1.2,
FUNCTION -1 (Yebis default), [AUTO_EXPOSURE] on, TARGET 0.32 (0.2-0.5),
[GLARE] LUMINANCE 1.6, THRESHOLD 5, [VIGNETTING] STRENGTH 0.035;
`natural.ini` GAMMA 1.30, [COLOR] SATURATION 0.85, CONTRAST and BRIGHTNESS 1,
no vignette. Exposure, auto exposure and the glare threshold depend on
Assetto Corsa's physical light scale (a sun of tens of units) and do not
carry over to this gamma-space scene.

- `fs_present.sc` grades after the tonemap with `u_gradeParams`: contrast
  around 0.5, saturation around Rec. 709 luma, gamma (c^(1/gamma)), vignette
  1 - 4 * strength * |uv - 0.5|^2 (1 - 2 * strength in the corners).
  Debug Passes: Gamma, Saturation, Contrast, Vignette and the buttons
  Neutral (default), AC default (gamma 1.2, vignette 0.035) and AC natural
  (gamma 1.3, saturation 0.85).
- Applied to a Tsukuba noon capture offline (same math), both AC presets
  lift the mid-tones and read washed out: their gamma compensates an
  exposure of 0.28 on a physical HDR scene. Hence Neutral by default.

### GT7 tone mapping (#600)

Polyphony Digital published Gran Turismo 7's operator in the SIGGRAPH 2025
Physically Based Shading course ("Driving Toward Reality: Physically Based
Tone Mapping and Perceptual Fidelity in Gran Turismo 7", Yasutomi, Suzuki,
Uchimura; sample `gt7_tone_mapping.cpp`, MIT, Copyright 2025 Polyphony
Digital). `shaders/fs_present.sc:gt7ToneMap` ports its SDR path, by way of
the HLSL port github.com/aletschfirn/gt7tonemapper, checked against the C++.

- Debug "Tonemap" GT7 (mode 3). The sample's units: linear Rec.2020, 1.0 =
  100 cd/m2, SDR paper white 250 cd/m2. `gt7Present` decodes this scene's
  gamma colour with 2.2, scales it by 2.5 (`gt7_input_scale`: this scene's
  white is the paper white), converts Rec.709 to Rec.2020, applies the
  operator, converts back and encodes with 1/2.2, so the round trip below
  the curve is exact.
- Operator: the "GT" curve with a convergent shoulder (peak 2.5, alpha 0.25,
  mid point 0.538, linear section 0.444, toe 1.28) per channel; ICtCp
  (ITU-T T.302, PQ) for chroma: the tone-mapped intensity of the per-channel
  result with the original chroma, faded by 1 - smoothstep(0.98, 1.16, I /
  I_target); blend 0.6 towards that; clamp to the peak and scale by 1/2.5.
  The HLSL port kept the original intensity in that step; the C++ uses the
  tone-mapped one, as here. Debug sliders: blend ratio, fade start and end,
  input scale.
- Measured on the same math in Python: greys 0.1 -> 0.064, 0.2 -> 0.158,
  0.4 -> 0.392, 0.6 -> 0.600, 0.8 -> 0.789, 1.0 -> 0.921, 1.3 and above ->
  1 (a toe deepens the shadows, mid-tones kept); a red sign at 4x the gain
  goes white, ordinary paint and sky colours do not move. Tsukuba noon:
  mean -3.6 levels, from the darker shadows. Elias compared the two in game
  and chose GT7 as the default (`render_debug().tonemap` 3); the shoulder
  (mode 2) remains, and it keeps an overbright sign red.
- Not ported: HDR output (PQ, peak 250-10000 cd/m2), Jzazbz, exposure
  (the sample has none).

## Compact HDR format (#605)

- `LibBgfxBackend::hdr_format`: the scene target and the bloom chain use
  RG11B10F (4 bytes a texel instead of 8, no alpha, no sign) when
  `render_debug().hdr_compact_format` (on; debug Passes "Compact RG11B10F")
  and the GPU can render it, and multisample it when MSAA is on; RGBA16F
  otherwise. No pass blends with destination alpha, and the present pass
  writes an opaque window, so the target's alpha was never read.
- Memory: about half of the 350 MB the RGBA16F target took at 8x MSAA,
  2560x1440 (colour only; depth unchanged).
- GPU time: Valo City noon, 10 s bench drives, `--perf-log`, two runs of each
  on an RTX 4080: medians 5.57-5.80 ms for both formats, within the run to
  run noise. The saving is memory and bandwidth for smaller GPUs.
- Precision: a Tsukuba 21:00 capture in each format keeps the same number of
  distinct levels in the dark sky (155 and 156); no banding seen.

## Auto exposure (#605)

- `shaders/fs_exposure.sc`, all on the GPU (no readback; bgfx D3D11
  readTexture would stall): pass 0 writes log2 of the linear luminance
  (gamma 2.2 decoded) on a 64x64 R16F grid, 4x4 taps per texel; pass 1
  halves it down to 1x1; pass 2 adapts into one of two 1x1 textures (ping
  pong) with `mix(previous, current, 1 - exp(-dt * speed))`, jumping on the
  first frame.
- `LibBgfxBackend::update_auto_exposure`, called by `present_scene`, views
  `kExposureFirst` (173) to 180 after the bloom views and before
  `kPresentView` in both view orders. `fs_present.sc` multiplies the scene by
  clamp(target / average, min, max)^(1/2.2) after the manual exposure (the
  gain is linear, the scene gamma-encoded).
- Debug Passes "Auto exposure" (off by default) with target 0.093 (the
  Tsukuba noon geometric mean of linear luminance, log2 -3.42, so noon stays
  at 1), min 0.7 and max 1.8 (Assetto Corsa's stock 0.2-0.5 around its 0.28
  exposure) and speed 1 per second.
- Tsukuba bench captures with and without it: noon +2 % mean level; 21:00
  +41 % (at the 1.8 limit; the 21:00 average is log2 -8.19); the HUD is not
  affected.

## Image options in the menu (#609)

- The tonemap mode, auto exposure and the manual exposure moved from the
  debug overrides to saved host options: 41 `tonemap` (0 none, 1 ACES,
  2 shoulder, 3 GT7; default 3), 42 `auto_exposure` (off), 43 `exposure`
  (percent, 25-400, default 100). `present_scene` and `update_auto_exposure`
  read `host_enhanced_graphics()`. In the debug menu they sit under Options
  (saved), which writes the file on change; their tuning (GT7 sliders,
  shoulder knee, auto exposure target/limits/speed, grading) stays under
  Passes.
- `OsdxOptions` (VIDEO page, DISPLAY column, under VSYNC): TONEMAP,
  BRIGHTNESS, AUTO EXPOSURE and BLOOM INTENSITY (host option 40, which had
  no entry), commands 1602-1605, applied through
  `OptionsDialog.setRendererOption` like BLOOM and SHADOW RESOLUTION, and
  refreshed after a preset. OptionsDialog is not edited (it will be
  removed). The class was recompiled after HEAD's sources rebuilt the
  shipped OsdxOptions and OptionsDialog byte for byte.
- Every host option now has an OsdxOptions entry (ids 0-44).

## Sky quality option (#612)

- Host option 44 `sky_quality` (0 low, 1 high, default high), saved in
  `openslrr_options.json`. High: 48-step eroded clouds with two sun samples
  per step and fog light shafts. Low: 24 steps, base cloud shapes, one sun
  sample, no shafts (`u_cloudParams.y`, `u_fogSunDir.w`). Cirrus and cloud
  shadows are the same in both.
- OsdxOptions: SKY QUALITY (LOW/HIGH) under CLOUDS, command 1606, applied
  with `OptionsDialog.setRendererOption(44, v)`; debug menu Options (saved).
  The graphics presets (OptionsDialog) do not set it yet: OptionsDialog is
  not edited (it will be removed).
