# Rendering notes: backend and GPU resources

Mesh ownership and skinning, shader varyings, removed passes and
fallbacks, review findings and the debug menu.

## Native desktop windows and shaders (#55)

The shader and mesh cache regressions must call `bgfx::frame` from the
submission thread that initialized bgfx. Both previously advanced frames on
the window thread. Debug Vulkan builds stopped with a thread assertion.
Their GPU checks now use the backend's synchronous submission queue, while
the host retains window creation and teardown. `desktop_smoke` checks a
triangle and two layered plates by reading back pixels across a resize.
The text test uses a generated striped glyph, verifies 20 batches for
1,000 glyphs and compares the frame before and after the text is hidden.

The timed drive queued screenshots after the main loop had already
posted its frame. The submission thread could pick up a request for
another frame or miss the last request on shutdown. On a four-second
Test Track drive with a two-second interval, only two images arrived.
The benchmark now requests each shot before the frame and `flush` moves
the requests into the same `FrameCollect` as the scene. The desktop test
captures red and blue plates in successive frames, closes the renderer
immediately and checks both files. Before this change Linux lost the
blue frame. Afterward the test passed five times each on Windows, X11
and Wayland. The Windows Test Track and Valo City drives saved all ten
requested images between them, including each drive's final sample.

bgfx drops duplicate readbacks for the same framebuffer in a frame.
Two paths for the same frame could therefore produce only one file,
and the benchmark reported success even when a file could not be
written. The callback now receives a unique key for the frame, encodes
the TGA once and records each destination's result after closing it.
The desktop test writes the red frame to two files and one invalid
path, then captures the blue frame. Both red files and the blue file
must contain the requested colours. With a directory named `t00.tga`
in a writable capture folder, a Windows drive now returns 13 instead
of 0 and reports the failed file.

The optional [desktop game test](../platform/build-and-run.md#private-game-tests)
also blocks `t001.tga` on the night drive. The first image must still
arrive in full. This exercises shutdown after a successful readback and
a failed write in the same drive. Neither the source installation nor
its screenshot folder is used for output.

The old desktop path required Win32. Linux now supplies the X11 display
and XID or the Wayland display and surface from SDL3 to bgfx. Wayland
maps the window before presentation so the compositor configures it.
On macOS the host thread creates an SDL Metal view and passes its
`CAMetalLayer` to bgfx. SDL normally changes the drawable size on a window
pixel-size event, which can arrive while bgfx is drawing with the previous
depth and multisample targets. `DesktopWindow::open` disables that callback
before creating the view. After creation, bgfx owns the drawable size and
updates all three together on reset. Keep the view and layer alive until
renderer shutdown. Resets use framebuffer pixel sizes. Shader compilation selects
`spirv` for Vulkan and `metal` for Metal, including the offscreen passes.

The opt-in `desktop_smoke` test opens the real backend, resizes the window,
renders a triangle and draws two independently colored widgets. It checks
the pixels in readbacks before and after the resize. SDL tests cover focus,
text, physical keys, clicks, gesture cancellation, scrolling and quit.
The separate `engine_boot` test compiles generated script classes and, with
`SLRR_GPU_TESTS=ON`, checks that the game loop advances and exits by script.

## Uniform ownership per draw (#728)

With bgfx checks enabled the first OSD plate hit a duplicate `u_color`
write. The OSD now binds the plate's tint and alpha once. The lighting
pass chooses the sun or point light before writing direction and ambient.

Reflective SCX4 panes also had two writers for `u_alphaTest`. Both
`draw_instance` and `draw_props_instanced` bound the ordinary settings
before `bind_pane` replaced them. The pane now owns the settings for a
successful bind and the caller sets them only for the fallback (#746).
The Vulkan `scene_shadow_gpu` test draws a slanted pane with a red cube
map and checks the reflected colour and complementary LOD coverage on
the individual and instanced paths.

Valo City, the garage and the mesh cache test exposed five more cases.

- An empty depth pass could leave `u_apertureParams` on the encoder.
  Bind it with the shadow parameters of each submitted caster. The AO
  depth pass has no alpha uniform to reset.
- The array pass replaced a white 2D `s_meshMix` with the prop array.
  It now passes the final array, including the white array fallback, to
  the lighting pass. That fallback survives map changes and is released
  when the renderer closes.
- Night overlays replaced `s_lightmap` and its UVs after lighting had
  bound the defaults. Both individual and instanced draws now supply the
  emission mask to lighting. A missing mask skips the overlay before
  any draw state is written.
- The garage flare overwrote `u_interiorSunDir` and the other interior
  sun bindings. Lighting now takes the flare camera position and enables
  the aperture when it first binds the sun. The scene and car shadow
  receivers stay disabled for this draw. With the clock at 16:00, a
  focused Vulkan readback through a stock garage window showed the flare.
  The same test through the roof and the window frame returned black.
- A mesh without material groups set the identity UV transform twice.
  bgfx stopped on `u_meshBaseUv` when uniform caching was disabled.
  The garage shell had the opposite problem. Explicit groups could
  inherit another draw's transforms. Lighting now binds both UVs once
  for each mesh draw, using the group's scale and offset or the identity
  transform. This also covers the garage window mask. `scene_mesh_cache`
  checks the actual base and mix values of a garage draw and compares
  the uncached uniform counts of implicit and explicit identity groups.

The Vulkan readback test also covers text requests during font loading.
The shadow test switches from interior to exterior on bgfx's API thread.
It refreshes the same frame settings, lighting and environment data used
during collection. A synthetic green emission mask verifies the lightmap
binding in a pixel readback. Removing the mask hides the overlay and
switching back to an unmasked material restores the original pixels.

Closing during an intro can stop the game before `Init` runs. The splash
test checks that `GameLogic` is already loaded before reading its fields.
Otherwise its initializers could run with a destroyed RPK index. On
Windows an early close returned 0 from the game and 1 from the test.

On Windows x64 with `BX_CONFIG_DEBUG=ON`, a patched 2.2.1 MWM copy
reached a visible menu and completed three-second hardware Vulkan drives
at 13:00 and 23:00 without an assertion or a leaked bgfx handle. The
windowed test samples the installed intros, advances the splash at
60 Hz and checks the menu's active textured background and absence of
loading overlays. Run from the checkout with a writable game copy in
`game/`.

The 240-frame windowed check locks the host clock directly (#55).
Requesting a one-second drive just to set the clock made the host report
an incomplete benchmark when the test reached the menu. A timed drive
still has to finish, even when a window closes early. On Windows Vulkan
and Linux Wayland the bounded check reached the visible menu in 240
frames and exited successfully.

```powershell
cmake --build build --config Release --target splash_boot_test slrr_host
build\Release\splash_boot_test.exe
build\Release\splash_boot_test.exe --window
foreach ($hour in 13, 23) {
  build\Release\slrr_host.exe --game --window --root game --seed 42 --spawn-car cars/racers/Baiern.rpk:0x6 --bench-map ValoCity --bench-time $hour --bench-drive 3
}
```

## The camera used by batch workers (#55, #266, #676)

On the Valo City map the serial and pooled collectors produced different
placement lists for the same camera. The cell test used the caller's
projected-size filter. The placement jobs looked up the filter and bound
world on their own thread, so they could skip the cutoff or select LOD
from the host's next camera.

`scene_instances_collect_batches` now reads the filter, its context and
the active LOD view once before dispatch. The same inputs apply to every
run of cells, and the existing merge keeps placement order. The serial
comparison sets the same filter inside its own job.

The synthetic `prop_lod` test builds 96 cells with two placements each,
freezes the high-detail view, and switches the live camera to a distant
view. The frozen pass keeps one high-detail mesh per cell. The unfiltered
live pass draws both low-detail meshes. On Windows and Linux x64 with
20 logical processors the test reproduced the failure before the fix
and passed afterward.

The full `scene_shadow_gpu` test now captures the host's frame options,
environment and textures when exercising individual passes. On Windows
Vulkan, the six Valo City cases matched the serial transforms, colours
and order at 640×360, 1280×720 and 2560×1440. Switching the caches on
and off left the captured pixels identical.

The crowded variants load five pedestrian definitions from `humans.rpk`.
The test passed their backslash paths directly to a file stream and found
no pedestrians on Linux. It now uses `game_path`, as the runtime does, and
checks each file when opening it. The populated 2560×1440 scene with 80
walkers then passed on Windows Vulkan and Linux software Vulkan. Both
hosts matched their own serial placement lists and cache-off captures.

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

Desktop builds use libbgfx for game rendering.
The obsolete, non-compiling WGL branch has been removed from the renderer
factory. The implemented NullBackend remains in bgfx_backend.cpp for headless
probes/tests and the existing unwired D3D9 selection; only the unused three-line
null_backend.cpp stub was removed.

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
  `submit_world`) and `kFmvLayer`. Since #697 `kOsdUnder` and the previews
  `kPreview0`..63 draw on the window (see "Interface without post-process").
  Off restores the backbuffer for every one of them.
- `ensure_scene_target`: `hdr_format` colour (sampled, resolved by bgfx) +
  D24S8 write-only depth, both multisampled like the saved MSAA level when
  both formats support that count, neither otherwise (#724); recreated on a
  size or MSAA change, destroyed when the override is off and in `close`.
- `present_scene`, view `kPresentView` (69; since #697 after `kFmvLayer`
  and before `kOsdUnder` in the base order): a fullscreen triangle with `vs_ao` +
  `shaders/fs_present.sc`, exposure (`render_debug().exposure`, 1) and an
  optional ACES (`tonemap`, off). It clears the window depth to 0 (reversed
  Z), which the world view used to leave there for the OSD.
- The window dropped its MSAA while the target was on; since #697 it keeps
  it for the previews. 8x MSAA at 2560x1440 costs about 350 MB for the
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

## Diagonal coverage at 2x MSAA (#713)

Both samples can fall on the same side of a diagonal. The present
pass uses the resolved outdoor scene to find these steps before
adding bloom and tonemapping. Two neighbours across a corner must
have similar contrast and direction, the other two must be close to
the centre, and the far corner must agree. The correction blends up
to 13% of the mean across that corner. It fades out at high brightness
to retain small light sources.

This runs only with actual 2x MSAA on the outdoor scene target. Higher
sample counts, single sampling, garage views and movies bypass it.
The window UI and previews draw later. The GPU test supplies synthetic
resolved pixels and checks a diagonal, a one-pixel checker, a dim edge,
a bright lens, a UI panel and the bypass paths. On the 1080p city drive
the present view went from about 0.25 to 0.265 ms on the laptop 4060.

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
  previews got the bloom and the tonemap too until #697 moved them to the
  window.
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
- The under-world UI (`kOsdUnder`) was in the scene target too, so its
  whites above the knee were tonemapped the same way; #697 moved it to the
  window.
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
  and the GPU can render it with the scene's MSAA count; RGBA16F otherwise.
  Until #724 a 16-bit copy of the 32-bit caps word dropped the MSAA bits, so
  the scene target stayed RGBA16F whenever MSAA was on. No pass blends with destination alpha, and the present pass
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
  `kPresentView` in both view orders. Pass 0 does not read `s_exposurePrev`
  but binds the scene there, never its own target (#735). `fs_present.sc` multiplies the scene by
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

## Interface without post-process (#697)

Decision (Elias, 2026-12-04): the interface receives no post-process.
Since #598 the plates drawn under the world (`kOsdUnder`: catalog, dealer
and menu page backgrounds) and the 3D previews drawn over them went into the
HDR scene target, so bloom, exposure, the tonemap and the grade changed them.

- Base view order: the bloom and exposure views and `kPresentView` run right
  after `kFmvLayer`, so the post-processed world is on the window before
  `kOsdUnder`, the previews (`kPreview0`..63) and `kOsdView`.
- `flush` binds `kOsdUnder` and the previews to the window. The previews
  are drawn raw, as before #598: no bloom, exposure or tonemap, and
  `emissive_gain(view)` is 1 for views 7..63, so lit glass does not exceed 1
  there.
- A frame whose world is an inset among the previews
  (`preview_main_inset_`) draws everything on the window: the world inset
  gets no post-process either.
- The window keeps its MSAA (the reset flags no longer drop it with the
  scene target): the previews draw there. At 8x and 2560x1440 that is the
  window's multisampled colour and depth on top of the scene target.

### Movie frames (#746)

Both movie layers used to share the HDR target with the world. Exposure
and grading altered the decoded pixels. With a ready visible frame, the
renderer now uses the window path above, preserving the layer order for a
menu backdrop and a foreground movie. Exclusive playback clears the bars
to black. A hidden movie or a decoder still waiting for its first frame
does not switch the target. The game thread pumps the decoder and copies
the changed BGRA frame into the snapshot. Submission uploads that snapshot.

`scene_shadow_gpu` checked both directions against a synthetic BGRA swatch
at 4× exposure (RGB within one code value), plus the exclusive bars and
the return to the scene path when covered. The windowed UI replay opened
`prime.avi` with the built-in Cinepak decoder and showed changing frames
behind the Main Menu controls. The interface still follows the #697
decision. A preview or a car over a movie can look different from a
tonemapped car in the world.

## bgfx backend selection and the Vulkan spike (#186)

Superseded by #714 (below): Vulkan is now the only backend, and
`--renderer`, `SLRR_RENDERER` and the DXBC, DXIL and GLSL shader profiles
are gone. A spike, not a port: Direct3D 11 stayed the default and the only
backend validated in game. Results: #478; implementation specification: #479. The
numbers below come from one laptop
(i9-13905H, RTX 4060 Laptop GPU, Windows 11, 1600x900), not from the #358
machine.

What the build and the host do now:

- `CMakeLists.txt` compiles every shader for `s_5_0`, `s_6_0`, `430` and
  `spirv`; `src/render/bgfx_lib_backend.cpp` embeds DXBC for Direct3D 11,
  DXIL for Direct3D 12 and SPIR-V for Vulkan (bgfx's `BGFX_EMBEDDED_SHADER`
  maps Direct3D 12 to DXIL, not DXBC). All 14 shaders compile for the two new
  profiles with `WERROR` and no source change. The executable grows by
  0.49 MB (166 KB of DXIL, 324 KB of SPIR-V). Compiling the 14 shaders one
  after another takes 18.8 s for `s_5_0`, 1.8 s for `430`, 2.5 s for
  `s_6_0` and 2.1 s for `spirv`: the two new profiles add 22 %
  (`shader-build-time.txt`).
- `--renderer auto|d3d11|d3d12|vulkan` (`bgfx_request_renderer`) sets
  `bgfx::Init::type`; `auto` leaves the choice to bgfx, which takes
  Direct3D 11. `SLRR_RENDERER` does the same for the GPU test executables.
  When bgfx starts another backend than the one asked for, `open` fails: a
  run must not measure a backend it did not ask for.
- `SLRR_GPU_VENDOR=nvidia|amd|intel` sets `bgfx::Init::vendorId`. With no
  vendor, DXGI takes adapter 0 and bgfx's Vulkan backend takes the first
  discrete GPU, so on a machine with two GPUs the backends can differ. The
  `[bgfx] open` line prints the adapter (`10de:28e0` in every run here).
- `render_programs_gpu` and `scene_shadow_gpu` pick the embedded shader of
  the running backend instead of requiring Direct3D 11.
  `SLRR_GPU_KEEP_GOING=1` makes `scene_shadow_gpu` run every case and list
  the failing ones.
- `scripts/perf_baseline.ps1 -Renderers d3d11,d3d12,vulkan` adds the backends
  to the benchmark matrix; `-Shots` saves a capture every 10 s of each run.

GPU suites ([gpu-tests.txt](https://github.com/EliasFD3S/openslrr/blob/8027eaf4347c09daa1f05d43baf16e550b385839/assets/validation/vulkan-spike-186/gpu-tests.txt), spike branch):

| Suite | Direct3D 11 | Direct3D 12 | Vulkan |
| --- | --- | --- | --- |
| `render_programs_gpu` | pass | pass | pass |
| `osd_text_gpu` | pass | pass, capture identical | pass, capture identical |
| `scene_mesh_cache` | pass | pass | pass |
| `scene_shadow_gpu` | pass (28 cases) | pass (28 cases) | 27 of 28: `ambient_occlusion` fails |

- Vulkan AO: an open wall gets occlusion it does not get on Direct3D
  ("frontal near", GTAO: 75 pixels, 0 on Direct3D; "frontal far on floor",
  HBAO: 566 pixels, 0 on Direct3D, which fails `differ<=visible/50`).
  Reading the AO targets back (`ao-attribution.txt`): the linear depth and
  the normals of the AO geometry pass are identical on Vulkan and
  Direct3D 12 (0 of 4,800 texels), the capture without AO is identical, and
  the AO value differs after the AO passes, on one texel row next to a
  vertical depth step or the top border (255 on Direct3D, 232 to 245 on
  Vulkan). Direct3D 11 and Direct3D 12 are identical at every stage. The
  Intel Iris Xe gives the same Vulkan result as the RTX 4060, so it is not
  one driver, and shaderc's `-O 0` gives the same SPIR-V size and result.
  The difference is therefore in the SPIR-V build of the first AO pass
  (`shaders/ao_pass.sh`: `hbao`, `gtao`, `sampleDelta`) with identical
  inputs. The cause inside that pass is not found.
- `ambient_occlusion` run alone fails on Direct3D 11 and 12 too (GTAO contact
  pixels 0, other counts than in the full run): the case depends on state
  left by the cases before it.
- City captures against the Direct3D 11 reference of the same suite: the
  640x360 and 2560x1440 night frames differ in at most 12 pixels, by 1/255,
  on Direct3D 12 and on Vulkan. The 1280x720 crowd frames differ in 182
  pixels (day) and 28 (night, worker encoders) on Direct3D 12, and on Vulkan
  in 197,311 of 921,600 (mean 1.11/255, largest 73) and 120,870 (mean 0.32,
  largest 19). The suite printed `max 0` for all of them until this change:
  `compare` and the variable it fills were arguments of one `printf`.
- Direct3D 12 and Vulkan agree with each other and not with Direct3D 11 on
  the garage sunlight counts (566 lit pixels against 545, 1,316 against
  1,264). Not classified.
- The per-view uniform rule of #246 holds on the three backends
  (`per_view_light_uniforms`: `per-draw uploads=4 per-view uploads=1`,
  images identical), and the caches of #262 cut world submission on each (640x360 city
  frame, off then on: 7.76 to 4.49 ms on Direct3D 11, 5.44 to 3.81 on
  Direct3D 12, 4.42 to 2.23 on Vulkan). That gain is in the encoder, before
  any backend. Render-thread times of this harness are not comparable between
  backends on this laptop (45 to 107 ms on Direct3D 11 with a hidden window,
  3 to 14 ms on the others).

In game ([spike evidence](https://github.com/EliasFD3S/openslrr/tree/8027eaf4347c09daa1f05d43baf16e550b385839/assets/validation/vulkan-spike-186), first 45 s of the #358
replay, `--no-vsync`, MSAA 8x, AO method 1 High, shadows High, smoothing 2):

- The captures show the same scene on the three backends by day and by
  night. On the standing start, Direct3D 12 differs from Direct3D 11 by
  0.12/255 on average; Vulkan differs by 1.93/255 by day and 1.05/255 at
  night, along texture detail, foliage and geometry edges
  (`day-difference-d3d11-vulkan-x8.png`). Single-setting captures
  (`edge-classification.txt`): with anisotropic filtering off the
  difference falls from 1.94 to 0.55, with AO off to 1.69, with MSAA off it
  does not move, and with MSAA, anisotropic filtering, AO, reflections and
  clouds all off it is 0.006 (0.3 % of the pixels). Two runs of one backend
  differ by 0.11 on Direct3D 11 (clouds, reflection). So about 1.4 is
  anisotropic filtering, for which bgfx asks 16x on both backends, and about
  0.25 the AO difference above.
- Runtime checks on the three backends (`runtime-checks.txt`): the garage
  with the debug menu, the intro video and the main menu draw on Vulkan
  (`vulkan-garage-debug-menu.jpg`, `vulkan-intro-video.jpg`,
  `vulkan-main-menu.jpg`); a resize to 1100x700, a minimise and a restore
  during the replay leave every backend running, and the next captures have
  the new size (1084x661).
- Other builds and another game instance ran on the same machine during
  the measurements. A run counts as clean when no other `slrr_host` or compiler
  ran and the CPU was under 35 % before and after it: 16 of 30 runs. The
  laptop GPU's clock also moves by itself (210 to 2,505 MHz sampled between
  runs; a later 5 s check of the same scene ran at 31 to 39 ms of GPU time).
  Clean averages, ms:

| Run | Clean runs | Frame | Physics | Flush | Render thread | GPU | Draws |
| --- | --- | --- | --- | --- | --- | --- | --- |
| day Direct3D 11 | 3 | 19.62 | 9.62 | 8.67 | 6.80 | 8.92 | 4242 |
| day Direct3D 12 | 3 | 19.47 | 9.88 | 8.20 | 5.66 | 10.86 | 4240 |
| day Vulkan | 2 | 17.50 | 8.93 | 7.38 | 6.81 | 6.20 | 4239 |
| night Direct3D 11 | 3 | 18.73 | 10.43 | 6.98 | 6.01 | 8.28 | 3731 |
| night Direct3D 12 | 2 | 16.13 | 8.87 | 6.11 | 4.17 | 9.93 | 3737 |
| night Vulkan | 3 | 17.17 | 9.38 | 6.61 | 6.28 | 6.44 | 3736 |

- The same backend varies by up to 8.7 ms of frame time between clean runs
  (day Direct3D 12: 15.62 to 24.34 ms), more than the backends differ, so the
  frame column shows no difference. Every host time moves with the laptop's
  CPU state. Divided by `collect_ms` of the same run, which no backend
  touches, the render thread is 2.45 (day) and 2.27 (night) on Direct3D 11,
  2.73 and 2.54 on Vulkan (+12 %), 2.00 and 1.80 on Direct3D 12 (-18 %,
  -21 %); the runs of two backends do not overlap (day: 2.33 to 2.53, 2.72
  to 2.75, 1.89 to 2.12). Flush divided the same way is the same on the
  three (2.63 to 2.68 at night).
- The frame is bound by the host thread on each backend (physics wait about
  9 ms, flush 6 to 9 ms, GPU below the frame), so a faster or slower render
  thread does not change it here.
- GPU: the per-pass times add up to about the same on the three backends
  (quietest round, day: 6.16 ms on Direct3D 11, 5.75 on Direct3D 12, 6.10 on
  Vulkan; night: 6.84, 6.35, 6.02). The frame totals bgfx reports differ
  (day 7.08, 9.99, 6.44) only by the time outside any view (0.9, 4.2 and
  0.3 ms: MSAA resolve, present, or where each backend puts its frame
  queries), so they are not a like-for-like comparison and show no GPU gain.
- First frame of the drive: the host's `present` zone (its `bgfx::frame`
  call) takes 1 to 4 ms on Direct3D 11, 182 to 234 ms on Vulkan and 276 to
  621 ms on Direct3D 12, in every clean run. bgfx creates each pipeline on the render thread at its first
  draw and keeps nothing between runs unless the application supplies
  `bgfx::CallbackI::cacheRead`/`cacheWrite`, which the host does not
  (`renderer_vk.cpp:getPipeline`, `bgfx.cpp:CallbackStub`). After the
  two warm-up seconds the worst frame is similar (55 to 162 ms on
  Direct3D 11, 58 to 90 on Vulkan, 54 to 106 on Direct3D 12).

Read in the pinned bgfx (fe9bbdec6), not measured:

- Direct3D 12 and Vulkan copy a program's whole vertex and fragment uniform
  block to a mapped buffer for every draw whose program has a predefined
  uniform (`u_model`, `u_viewProj`; every vertex shader here has one),
  where Direct3D 11 calls `UpdateSubresource` per changed stage. The
  uniform skips of #246 and #262 save encoder work on every backend but not
  that copy; `u_skinBones[48]` is 3 KB per skinned draw.
- Vulkan keys descriptor sets and pipelines by a 32-bit hash without a
  collision check, and allows 65,536 descriptor sets per frame behind an
  assertion only.
- Without vsync Vulkan uses `VK_PRESENT_MODE_IMMEDIATE_KHR` and silently
  falls back to FIFO when the surface has none, which would cap a benchmark.
- With the bgfx profiler on (`--perf-log`, debug menu), Vulkan ends the
  render pass at every view; per-view GPU times include that.
- A lost device aborts on every backend (`BGFX_FATAL`), as today.
- Neither `homogeneousDepth` nor `originBottomLeft` is set on Direct3D 12
  or Vulkan (Vulkan flips the viewport), so the caps-driven projection and
  shadow matrices take the Direct3D 11 path unchanged.

Not done: the comparison against the #358 baseline needs its machine
(i7-13700KF, RTX 4080, 2560x1440) and a quiet session; the cause of the
Vulkan AO difference inside `fs_ao.sc`, the anisotropic filtering
difference and the garage sunlight counts are not explained; AMD GPUs,
borderless fullscreen, a video mode change from the options, career and
races were not exercised on Direct3D 12 or Vulkan, and the Intel GPU only
ran `render_programs_gpu` and the AO case;
`python scripts/check_knowledge_refs.py` was not run (no Python on the
machine).

### Port onto the current renderer and the #358-machine comparison (#479)

The spike's code (PR #477) was carried onto the renderer of #599-#612: the
HDR present, bloom and exposure shaders and the weather shaders (fog.sh,
clouds.sh, fog_shafts.sh) compile for DXIL and SPIR-V with no source change,
and Tsukuba renders the same on the three backends (sky, clouds, shadows,
HUD). Direct3D 11 stays the default.

Recorded Valo City drive (`perf_baseline.ps1 -Scenes day -Cpus all,e4
-Presets saved -Renderers auto,d3d12,vulkan -Weather scattered`), i7-13700KF,
RTX 4080, one session; about 2,600 draws per frame on every backend:

| Profile | Backend | fps | Frame ms | Render thread ms | GPU ms |
| --- | --- | --- | --- | --- | --- |
| all cores | Direct3D 11 | 195 | 5.29 | 2.51 | 4.75 |
| all cores | Direct3D 12 | 170 | 6.05 | 4.95 | 5.69 |
| all cores | Vulkan | 177 | 5.86 | 4.42 | 4.83 |
| 4 E-cores | Direct3D 11 | 126 | 8.20 | 3.72 | 5.31 |
| 4 E-cores | Direct3D 12 | 131 | 7.92 | 4.75 | 7.16 |
| 4 E-cores | Vulkan | 128 | 8.16 | 5.71 | 5.06 |

Vulkan and Direct3D 12 nearly double the render thread: bgfx copies the
whole uniform block of every draw on those backends (`fs_mesh` is 102 vec4)
and Vulkan rebuilds its descriptor sets every frame, while the #246/#262
uniform skipping only saves work on Direct3D 11. Decision (Elias,
2026-12-02): keep Direct3D 11 as the default, keep `--renderer` for later
comparisons, reduce the draw count first (it helps every backend), and slim
the uniform blocks before reconsidering Vulkan.

## Vulkan only (#714)

The following describes the Windows change. Since #55 the same Vulkan path
also runs on Linux. The macOS build selects Metal.

Direct3D 11 is gone: it cannot create resources or record commands on
several threads, which is where the renderer goes next. Vulkan is the only
backend; Direct3D 12 was measured again and lost (below).

What changed:

- `CMakeLists.txt` compiles every shader for `spirv` alone (was `s_5_0`,
  `s_6_0`, `430` and `spirv`) and defines `BGFX_CONFIG_RENDERER_VULKAN=1` on
  the bgfx target, which turns every other backend off in bgfx's `config.h`
  (the no-op backend stays). The executable shrinks from 12.0 to 9.5 MB.
- `src/render/bgfx_embedded_shaders.hpp` sets the embedded-shader profiles
  (SPIR-V only) for `bgfx_lib_backend.cpp`, `bgfx_prop_arrays.cpp` and the
  GPU tests.
- `open_device` asks for Vulkan. Without a Vulkan driver bgfx starts its
  no-op backend, which draws nothing, so the host shuts bgfx down, shows a
  message box asking for a current driver and stops.
- `--renderer`, `SLRR_RENDERER`, `bgfx_request_renderer` and
  `perf_baseline.ps1 -Renderers` are removed. `SLRR_GPU_VENDOR` stays.
- `render_programs_gpu` and `scene_shadow_gpu` embed the SPIR-V shaders only
  and require Vulkan.
- No `RendererType::Direct3D11` branch existed in the host: projection,
  shadow and AO code follow `bgfx::getCaps()` (`homogeneousDepth` and
  `originBottomLeft` are false on Vulkan, as on Direct3D 11) and stay as
  they were.
- `src/render/bgfx_callback.cpp` gives bgfx a pipeline cache on disk
  (`cacheReadSize`, `cacheRead`, `cacheWrite`), one file per pipeline hash in
  `%LOCALAPPDATA%\OpenSLRR\pipeline-cache` (`SLRR_PIPELINE_CACHE=<dir>` moves
  it, `0` turns it off). A file is written beside and renamed, so a crash
  leaves no torn blob; the driver checks the blob's header and ignores one
  from another driver or GPU. The callback keeps bgfx's default TGA writer,
  which `--bench-shots` uses. A Valo City drive leaves 52 files, 7.8 MB.
  The cache thread preloads the newest 64 MiB, handles writes and removes
  files unused for 30 days. Other entries can load on demand. See the
  [cache preload measurements](#vulkan-pipeline-cache-preload-713).

Measurements: i7-13700KF, RTX 4080 (`10de:2704`), 2560x1440, Valo City career
drive (`--bench-career save/carrer/e-1 --bench-map ValoCity --bench-time 13
--seed 3 --weather scattered`, the #358 `drive.path` replay, 30 s,
`--no-vsync`), one session, nothing else running. Averages of the per-second
rows after the first two; long frames are host frames over 250 ms after the
map starts. Direct3D 11 and 12 ran the build of `main` before this change.

| CPUs | Backend | fps | Frame ms | p95 ms | Render thread ms | GPU ms | Long frames ms |
| --- | --- | --- | --- | --- | --- | --- | --- |
| all | Direct3D 11 | 167.4 / 161.8 | 6.11 / 6.28 | 8.02 / 8.17 | 2.60 / 2.61 | 5.45 / 5.58 | 426, 273 / 405, 324 |
| all | Direct3D 12 | 133.8 | 7.57 | 8.71 | 4.69 | 6.86 | 401, 304, 859 |
| all | Vulkan | 149.7 / 148.3 | 6.82 / 6.89 | 8.19 / 8.26 | 6.16 / 6.23 | 6.08 / 6.12 | 388, 322, 320 / 386, 331, 326 |
| 4 E-cores | Direct3D 11 | 103.1 / 100.4 | 9.74 / 10.02 | 11.82 / 12.24 | 3.83 / 3.84 | 6.51 / 6.53 | 563, 658 / 534, 662 |
| 4 E-cores | Vulkan | 106.3 / 106.5 | 9.46 / 9.45 | 11.66 / 11.60 | 6.50 / 6.46 | 6.01 / 6.08 | 537, 643, 427 / 539, 649, 426 |
| 4 E-cores | Vulkan, warm pipeline cache | 105.3 | 9.55 | 11.83 | 6.41 | 6.05 | 573, 665, 424 |

- Vulkan over Direct3D 12: 0.7 ms less per frame on all cores, 0.8 ms less
  GPU time, and no 859 ms stall. Direct3D 12 has the lighter render thread
  (4.7 against 6.2 ms) but the frame is not bound by it here.
- Vulkan against Direct3D 11: 0.7 ms slower per frame on all cores, 0.3 to
  0.6 ms faster on 4 E-cores; the render thread is 2.4 times heavier (bgfx
  copies each draw's whole uniform block and rebuilds descriptor sets, see
  #479). Vulkan adds one long frame at the drive start (320 to 430 ms).
- The renderer stays single-threaded on Vulkan: bgfx records every view and
  creates every resource on its one render thread. Vulkan is chosen because
  it allows the next step, not because it is faster today.

City entry on 4 E-cores, render-thread time from bgfx's profiler scopes in a
probe build (not committed: `BGFX_CONFIG_PROFILER=1` and a callback summing
scopes per frame), ms:

| Frame | Direct3D 11 creation | Vulkan creation | Vulkan first-use pipelines |
| --- | --- | --- | --- |
| map start | 42 | 48 | 272 (20 pipelines) |
| drive start | 102 | 98 | 151 (8) |
| next frame | 143 | 368 | 96 (11) |

- Over the three frames Direct3D 11 spends 287 ms creating resources;
  Vulkan, cold, spends 514 ms creating them and 519 ms compiling pipelines.
- Of Vulkan's 368 ms, `vkAllocateMemory` takes 232 ms in 3,488 calls and
  host staging buffers 143 ms in 1,657: bgfx gives every buffer and texture
  its own allocation and its own staging buffer.
- With the pipeline cache warm the pipelines take 22 ms at the map start and
  nothing at the drive start. The host's long frames do not move (table
  above): at those frames the host thread is loading and the render thread
  waits for it. The cache removes stalls from the render thread at the first
  use of a state; it does not shorten the load.

Captures: the frame-locked drive with `--bench-shots` every 3 s, first
capture (later ones diverge with traffic), 1280x720. Direct3D 11 against
itself: 0.00/255. Vulkan against itself: 0.08/255 (a few pixels).
Direct3D 11 against Vulkan: 1.49/255 mean, 4.5 % of pixels over 8/255, along
foliage edges, texture detail and car reflections
([captures and difference x8](../../assets/validation/vulkan-only-714/)).
With dynamic reflections off it stays 1.49, so the reflection cube is not
the cause; #186 attributed about 1.4 of it to anisotropic filtering and
0.25 to the Vulkan AO pass. The pipeline cache changes nothing in the image
(0.00/255 against the run without it).

What a multithreaded renderer needs (a bgfx fork pinned in CMake; bgfx
`fe9bbdec6`, its `renderer_vk.cpp`):

1. Memory: sub-allocate buffers and textures from large blocks instead of
   one `vkAllocateMemory` each (`RendererContextVK::allocateMemory`), and
   upload through a staging ring instead of a host buffer per upload
   (`createHostBuffer`). That removes most of the 368 ms above, on one
   thread already. Done in #717 (see "bgfx fork (#717)" below).
2. Resource creation on workers: `rendererExecCommands(m_cmdPre)` runs
   every create on the render thread and records the copies into the frame's
   single command buffer. A fork creates the Vulkan objects on worker
   threads, each with its own command pool on a transfer queue, and hands
   the finished handles to the render thread behind a timeline semaphore.
   The handle tables and the `m_cmdPre` order stay on the render thread.
3. Pipelines on workers: `vkCreateGraphicsPipelines` is thread-safe; the
   pipelines of known states (the 39 above) can be built at load from the
   cache, in parallel, instead of at the first draw in `getPipeline`.
   Done in #737 on one thread of its own (see "Pipelines built at load
   (#737)" below).
4. Parallel recording: `RendererContextVK::submit` walks the sorted draws in
   one loop into one command buffer. A fork splits the views into groups and
   records each group into a secondary command buffer on a worker, each with
   its own descriptor pool and slice of the uniform scratch buffer, then
   executes them in view order from the primary buffer. The state cache
   (bound pipeline, descriptor sets, vertex streams) becomes per worker.
   Done in #719 for offscreen views (see "Parallel view recording (#719)"
   below).
5. Uniforms: per-draw copies of the whole uniform block (`fs_mesh` is 102
   vec4) dominate the render thread; smaller blocks or per-view blocks
   help every step above.

Validation: Release compile and link of `slrr_host` without warnings; the
frame-locked and realtime drives above, the captures and the cache fill and
hit. `render_programs_gpu` passes. `scene_shadow_gpu` fails `real_world_cache`
and `scene_environment` (`static_shadow_active_`) and then crashes in the
garage case, with `[jvm] load_class: classpath not ready` before each; `main`
does the same on Direct3D 11 and on Vulkan, so this change does not cause
it. Not validated in game by a player yet.

## Vulkan pipeline cache preload (#713)

The old preload took the same mutex as `cacheReadSize` while computing
digests for the entire folder. A renderer looking up even a resident
pipeline could block for the duration of that pass.

The worker now sorts files by last use and reads up to 64 MiB ahead.
It publishes each entry separately, without holding the mutex during
file reads or hashing. An early pipeline or one outside that budget can
still request its file. After a read the caller looks up the id again
so a concurrent replacement wins. A size of zero records a deferred
entry. The limit covers speculative reads only.

The I/O thread writes an immutable snapshot beside the destination,
with a process id in the temporary name. Only a successful rename of
the current snapshot releases its bytes. A newer replacement stays
queued. An unchanged write can retry after failure, and a missing
released file can be rebuilt. Reopening the cache starts with an empty
index. The format of the pipeline files stays the same.

In a local Windows test a helper polled the size of one resident entry
while the worker scanned 1,104 synthetic 192 KiB files. A queued marker
file signalled that the scan had finished. Across four runs per build
in alternating order the median time to the marker fell from 387 to
150 ms. The median of each run's longest sampled lookup fell from 160 ms
to under 2 microseconds. Windows timer granularity limited sampling to
9–16 lookups per run. This test isolates contention in a large cache
and does not predict a particular game's time to first frame.

A second test launched Valo City four times using separate copies of
the same warm 1,312-file cache. Each drive used 58 pipelines and all
four simulation traces matched. The preload fell from 245.7 MiB to
64.0 MiB. Pipeline creation during draws fell from 62–63 ms to
1–12 ms in total. First-frame times overlapped (895–999 ms before,
675–915 ms after), so the test does not establish an equal improvement
in total launch time.

The headless `pipeline_cache` test covers deferred reads, sizes followed
by release, expiry, same-id replacements, failed rename and retry,
a deleted file, reopening a different folder and disabling the cache.

## bgfx fork (#717)

bgfx now comes from OpenSLRR's fork,
[EliasFD3S/bgfx](https://github.com/EliasFD3S/bgfx) branch `openslrr`: the
upstream commit bgfx.cmake pins (`fe9bbdec6`) plus OpenSLRR's patches to
bgfx's `renderer_vk.cpp` and `renderer_vk.h`. It is the first step of the
multithreaded renderer planned above (#714).

Build:

- `CMakeLists.txt` declares bgfx with `FetchContent_Declare` before
  `add_subdirectory(third_party/bgfx.cmake)`; the first declaration of a
  name wins, so bgfx.cmake's own bgfx pin is ignored. bx and bimg keep
  bgfx.cmake's pins. `SLRR_BGFX_COMMIT` is the fork commit,
  `SLRR_BGFX_UPSTREAM` the upstream commit it branches from.
- A bgfx checkout supplied by `FETCHCONTENT_SOURCE_DIR_BGFX`, `BGFX_DIR` or an
  in-tree folder must be at `SLRR_BGFX_COMMIT`, or configuring stops with the
  fix. `-DSLRR_BGFX_ANY_COMMIT=ON` builds it anyway (A/B runs against
  upstream, as below).
- The shared `shaderc` key counts bgfx as `SLRR_BGFX_UPSTREAM` plus the
  checkout's changes since it outside bgfx's `src` `renderer_*` files. Renderer patches do
  not reach `shaderc`, so a fork commit that only patches renderer files keeps
  the previous key and needs no 13-minute `shaderc` build. The #733 commit
  also changes bgfx's `bgfx_p.h`, which `shaderc` compiles (bgfx's `shader.cpp`
  includes it), so it builds a new `shaderc` once.
- To change the fork: commit on `openslrr`, push it, update
  `SLRR_BGFX_COMMIT`. A worktree that points `FETCHCONTENT_SOURCE_DIR_BGFX`
  at a shared upstream `bgfx-src` must point it at a fork checkout instead.

Patch 1, device memory (`RendererContextVK::allocateMemory`):

- Device-local, non host-visible requests up to 16 MB are sub-allocated from
  64 MB blocks (`MemoryBlockPoolVK`), one list of blocks per memory type,
  first fit in a free list sorted by offset, neighbours merged on free.
  Offsets and sizes are rounded to `bufferImageGranularity`, so buffers and
  optimal images can share a block. A freed range returns to its block when
  the frame that freed it completes (`CommandQueueVK::consume`); an empty
  block is freed unless it is the only empty one of its memory type.
- Host-visible memory (staging, readback, uniform scratch) keeps one
  allocation each and bgfx's LRU cache: bgfx maps those, and a
  `VkDeviceMemory` can be mapped only once at a time. Requests over 16 MB and
  a failed block allocation take the old path (one `vkAllocateMemory`).
- Vulkan only guarantees 4,096 live allocations
  (`maxMemoryAllocationCount`); the drive start alone made 3,488.

Patch 2, uploads (`allocFromScratchStagingBuffer`):

- bgfx already stages uploads in a 32 MB scratch buffer per frame in
  flight; once it was full, every further upload created its own host
  buffer (`createHostBuffer`: buffer, allocation, map, copy, unmap). The fork
  continues in 32 MB overflow chunks (host-visible, coherent) per frame
  slot, flushed and rewound with the scratch buffer at the end of `submit`
  and reused by later frames; chunks a slot has not needed for 300 of its
  frames are freed. Only uploads over 16 MB still get their own buffer.

Measurements: same machine and drive as #714 (Valo City career,
`--bench-career save/carrer/e-1 --bench-map ValoCity --bench-time 13 --seed 3
--weather scattered`, `drive.path` replay, 30 s, `--no-vsync`,
`--bench-realtime`), warm pipeline cache, one session, upstream build first.
Upstream is the same tree built with `-DSLRR_BGFX_ANY_COMMIT=ON` against
bgfx `fe9bbdec6`. Long frames are host frames over 250 ms after the map
starts.

| CPUs | bgfx | fps | Frame ms | p95 ms | Render thread ms | GPU ms | Long frames ms |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 4 E-cores | upstream | 108.8 / 109.5 | 9.25 / 9.17 | 11.37 / 11.26 | 6.31 / 6.34 | 6.02 / 6.02 | 531, 671, 478 / 541, 674, 391 |
| 4 E-cores | fork | 105.9 / 108.2 | 9.49 / 9.29 | 11.66 / 11.48 | 6.48 / 6.34 | 6.04 / 6.03 | 541, 681 / 533, 675 |
| all | upstream | 150.4 | 6.79 | 8.12 | 6.22 | 6.06 | 424, 319, 290 |
| all | fork | 149.2 | 6.84 | 8.24 | 6.19 | 6.09 | 402, 305 |

- The third long frame Vulkan added at the drive start (391 to 478 ms on
  4 E-cores, 290 ms on all cores) is gone. The two left are host frames
  that load the city and the car; the render thread waits for them.
- The steady frame does not change beyond the noise (4 E-cores ±0.2 to
  0.3 ms between runs of one build): the fork changes creation and
  uploads, not drawing.

Render thread at the drive start, 4 E-cores, from bgfx's profiler scopes in a
probe build (not committed: `BGFX_CONFIG_PROFILER=1`, a callback summing
scopes per frame, the pipeline cache off), ms:

| Frame | Scope | Upstream | Fork |
| --- | --- | --- | --- |
| drive start | whole render frame | 304 | 255 |
| drive start | resource commands (`Exec commands pre`) | 106 | 33 |
| next frame | whole render frame | 474 | 174 |
| next frame | resource commands | 358 | 59 |
| next frame | `vkAllocateMemory` | 228 (3,488 calls) | below 0.5 |
| next frame | `createHostBuffer` | 142 (1,657 calls) | 0 |
| next frame | vertex / index / texture creation | 131 / 110 / 116 | 13 / 6 / 39 |

Over every frame the probe printed (those over 15 ms) upstream called
`vkAllocateMemory` 4,915 times for 397 ms, the fork 11 times for 4 ms. The
rest of the render frame is pipeline creation (the cache is off in the
probe) and drawing.

Captures: the frame-locked drive with `--bench-shots` every 3 s; fork against
upstream, t000 to t002: 0.00/255 mean, largest difference 1/255 (t000: 0).

Validation: Release build of `slrr_host`, no new warnings; the runs above;
`render_programs_gpu` passes. `scene_shadow_gpu` was not run (it fails and
crashes on `main` too, see #714). Not validated in game by a player yet.

Resource creation on worker threads (step 2 of the #714 plan) is not done:
after the two patches the drive-start frames spend 33 and 59 ms creating
resources, and the long frames left are the host's, so moving creation off
the render thread would not shorten them today. What it needs, read in
`renderer_vk.cpp`:

- A thread-safe `MemoryBlockPoolVK` and LRU cache (a lock, or a pool per
  worker), and a staging ring per worker: the scratch and overflow buffers
  are per frame slot and rewound by `submit`.
- Copies recorded on the worker's own command pool and submitted to a
  transfer queue (or the graphics queue), with queue-family ownership
  transfers or concurrent sharing, and a timeline semaphore the frame's
  `vkQueueSubmit` waits on before the first draw that uses the resource.
- Image layouts: `TextureVK` tracks `m_currentImageLayout` and sets it lazily
  in the frame's command buffer; a worker must publish the final layout.
- The front end frees a create's `Memory` after `rendererExecCommands`; a
  worker must copy it first or keep it until its upload is recorded.
- Handle tables (`m_textures`, `m_vertexBuffers`, ...) stay on the render
  thread; a worker fills a reserved slot and the render thread publishes it.

Parallel recording (step 4) did not need any of that: it is done in #719
below, with resources still created on the render thread.

## Parallel view recording (#719)

Step 4 of the #714 plan, in the bgfx fork (`renderer_vk.cpp`, commits on
`openslrr` after `42ef84c09`): worker threads record most draws into
secondary command buffers while the render thread records the rest.

How a frame is split (`RendererContextVK::recordPlan`, before the draw loop):

- A run is the views that share one render pass instance in the serial loop:
  consecutive views on one frame buffer with no compute, blit or occlusion
  query between them. A run is recorded in parallel when its frame buffer is
  offscreen and renderable, it has at least 48 draws and none of them issues
  an occlusion query. Window (swap chain) views, compute and blits stay on the
  render thread.
- A parallel run is cut into chunks of draws (a third of a worker's share of
  the frame's parallel draws, at least 64). Chunk *i* goes to worker
  *i* mod *W*. A frame with fewer than 256 draws, or fewer than 256 in
  parallel runs, is recorded serially. In the Valo City drive about 2,200 of
  2,400 draws go to 10 parallel runs (the scene, reflection and shadow
  targets, the HUD target), in 18 chunks.
- Uniforms: bgfx keeps one uniform storage that each draw updates in sort
  order. The plan replays those updates (and the per-view uniform cache) on a
  copy and saves a snapshot at each chunk's first draw; a worker starts from
  its snapshot. The copy holds only the uniforms live shaders read (8.6 KB
  here), laid out again when a shader is created or destroyed.

Each worker owns, per frame in flight, a command pool, descriptor pools and a
descriptor set cache, and a uniform scratch buffer (1 MB chunks). The
pipeline, render pass, sampler and image view caches, device memory
allocation and the deferred release list take a lock.

At a parallel run's first view the render thread waits for the run's chunks,
moves the textures they sample to the layouts their descriptors use (a worker
cannot change a texture's tracked layout), begins the render pass with
`VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS`, executes the chunks in
order, ends the pass, applies the run's uniform updates to the real storage
and skips to the run's end.

Workers: `BGFX_VK_RECORD_THREADS` sets their number (0 records serially, as
before; at most 8). By default there are none below 8 processors in the
process affinity, else the processors minus 4, at most 4.

Also fixed in every draw path (an upstream bgfx bug): a draw that kept the
previous draw's program and uniforms but changed its textures bound a
descriptor set written with an uninitialized uniform buffer and no dynamic
offsets (invalid Vulkan usage that worked because the stack slot still held
the previous draw's buffer). The last written constants are now bound again.

Measurements: the #717 drive (Valo City career, `drive.path` replay, 30 s,
`--no-vsync`, `--bench-realtime`, muted), one session. Before is the #717
fork; after is this fork with 2 workers on 4 E-cores and 4 on all cores
(forced on 4 E-cores, where the default is now none); serial is this fork with
`BGFX_VK_RECORD_THREADS=0`. Long frames are host frames over 250 ms after
the map starts.

| CPUs | Build | fps | Frame ms | p95 ms | Render thread ms | GPU ms | Long frames ms |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 4 E-cores | before | 107.0 | 9.39 | 11.56 | 6.57 | 5.98 | 544, 708 |
| 4 E-cores | after, 2 workers | 98.5 | 10.26 | 14.23 | 5.19 | 5.97 | 557, 676 |
| 4 E-cores | serial | 105.5 | 9.54 | 11.62 | 7.00 | 5.98 | 534, 678 |
| all | before | 153.8 | 6.66 | 8.00 | 5.92 | 6.02 | 384, 319 |
| all | after, 4 workers | 150.8 | 6.73 | 8.11 | 5.97 | 6.04 | 394, 345 |
| all | serial | 153.6 | 6.66 | 8.00 | 5.88 | 6.02 | 386, 321 |

- On 4 E-cores the render thread gets 1.4 ms (21 %) shorter, but the frame
  0.9 ms longer: the host, submission and physics threads already fill the
  four cores and the workers take time from them. Hence no workers by default
  below 8 processors.
- On all cores the frame is bound by the GPU (6 ms), and bgfx's render thread
  time includes its wait for the frame in flight, so it does not move; the
  frame is within the noise (±2 %). Parallel recording pays off once the
  render thread, not the GPU or the host, sets the frame: lower GPU settings,
  a faster GPU, or more draws.
- The serial path is 0.15 ms of frame slower on 4 E-cores than the #717 fork
  (the plan is skipped; the uncontended cache locks remain), within the
  run-to-run noise.

Captures: the frame-locked drive with `--bench-shots` every 3 s, parallel
against serial: t000 to t002 identical (largest difference 1/255), later
shots within 0.3/255 mean (the drive is not bit-exact after 6 s: two serial
runs differ as much).

Fixed after review (fork `ce72602c5`): `setBlendState` sized the pipeline's
colour attachments from the render thread's current frame buffer (`m_fbh`)
instead of the frame buffer the pipeline is created for. When a worker created
a pipeline while the render thread was on a depth-only shadow map, the
pipeline had no colour attachment state (the validation layer reports
`VUID-VkGraphicsPipelineCreateInfo-renderPass-07609`, 0 against 1) and stayed
cached under the run's render pass, so its draws wrote no colour: invisible car
bodies, flat brown walls and a brown sky. It shows when a pipeline is first
created inside a parallel run, as in the `--spawn-car` Valo City bench (seed
7, Baiern), and not in the comparison above, where the pipelines already
existed. After the fix that bench renders like serial recording.

The HUD sometimes misses its tyre panel for a whole run, or misses entirely
on one shot, when several game instances run at once; serial recording does
the same, so it is not this change (game state or window focus; not
investigated).

Validation: Release build of `slrr_host`, no warnings; the runs above;
`render_programs_gpu` passes. `scene_shadow_gpu` was not run (it fails and
crashes on `main` too, see #714). Played by Elias on the #730 build, which
includes the blend-state fix (see "DXGI presentation (#729)").

## Scene target MSAA sample count (#724)

- Symptom: with MSAA on (default `msaa=1`, 2x) a `BX_CONFIG_DEBUG` build
  asserted on the first scene frame in `bgfx::createFrameBuffer`, "Mismatch
  in texture sample count", from `ensure_scene_target`. Release builds skip
  that validation and got a frame buffer with mismatched attachments.
- Cause: the colour was created with `BGFX_TEXTURE_RT | msaa`. The
  `BGFX_TEXTURE_RT_MSAA_*` values share `BGFX_TEXTURE_RT`'s 3-bit field
  (`RT` = 1, `X2` = 2, `X4` = 3, `X8` = 4), so the OR asked 4x for setting 1
  and 16x for setting 3, while the depth (`BGFX_TEXTURE_RT_WRITE_ONLY | msaa`,
  bit 39 outside the field) asked 2x and 8x. bgfx records the count from that
  field (`TextureRef::init`) after lowering it per format
  (`clampTextureMsaa`). On the RTX 4060 / Vulkan the caps of RGBA16F,
  RG11B10F and D24S8 all list 2x, 4x and 8x and no 16x, so only setting 1
  mismatched (4x colour, 2x depth); setting 3 was lowered back to 8x and
  setting 2 matched by accident.
- Second gap: `submit_frame` checked only RGBA16F with the any-count mask,
  and `hdr_format` copied the 32-bit caps word into a `uint16_t`, which drops
  every `BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER_MSAA_*` bit; with MSAA on the
  compact RG11B10F target was therefore never chosen.
- Fix (`src/render/bgfx_lib_backend.cpp`): the colour takes `msaa` alone
  (`BGFX_TEXTURE_RT` only without MSAA). `rt_msaa_supported` tests the exact
  `..._MSAA_X2 << (level - 2)` bit for a format. `ensure_scene_target` keeps
  the requested count only when both the chosen colour format and D24S8
  support it, and otherwise creates both without MSAA (recomputing
  `hdr_format(0)`); `submit_frame` no longer checks a format itself.
  `hdr_format` uses the same test, so RG11B10F is now used with MSAA when the
  GPU supports it. The window MSAA (`BGFX_RESET_MSAA_*`, its own encoding and
  depth) is unchanged.
- Behaviour change: setting 1 is now a real 2x scene target (it was 4x
  colour) and the scene target is RG11B10F instead of RGBA16F with MSAA on,
  so GPU time and memory at the default settings should drop (not measured).
  The #605 compact format measurements were taken while this bug kept
  RGBA16F whenever MSAA was on.
- Validation: Release and `BX_CONFIG_DEBUG=ON` builds of `slrr_host`
  compile and link without new warnings. Runtime on the RTX 4060 Laptop,
  Vulkan, 800x600, on a copy of the 23f4578 launcher instance: the
  unmodified debug build asserts as reported with no options file
  (`msaa=1`). The fixed debug build passes scene target creation with no
  options file and with `msaa` 0, 1, 2 and 3, then stops in the first intro
  on the separate #725 assert (`draw_fmv` runs after `ensure_scene_target`
  in the same frame). A local debug build with the #725 fix added (not part
  of this change) plays both intros at every setting and stops at the
  splash screen on an unrelated `u_color` "already set for this draw call"
  assert. The fixed Release build reaches the main menu with `msaa` 0, 1
  and 3 and runs 60 s without a crash. Not checked: the Iris Xe, a GPU whose
  formats differ in their supported counts (the fallback path), image
  comparison, in-game driving.

## DXGI presentation (#729)

After #714 the Vulkan swap chain made the window behave like an OpenGL or
Vulkan window on Windows: the Xbox Game Bar overlay did not appear when
opened, and the window felt stuck. The NVIDIA control panel's "Vulkan/OpenGL
present method: Prefer layered on DXGI swapchain" fixed it, which pointed at
presentation; that setting exists only on NVIDIA and per user. The bgfx fork
(`renderer_vk.cpp`, `openslrr` commit `b6eb1d0ef`) now presents through DXGI
itself on every vendor:

- A Direct3D 11 device is created on the Vulkan device's adapter (matched by
  the `VkPhysicalDeviceIDProperties` LUID, `IDXGIFactory4::EnumAdapterByLuid`)
  with a flip-model swap chain (`FLIP_DISCARD`, 2 buffers, `ALLOW_TEARING`
  when supported, Alt+Enter left to SDL).
- The back buffers bgfx renders into are 3 D3D11 textures created with
  `SHARED | SHARED_NTHANDLE` and imported into Vulkan
  (`VK_KHR_external_memory_win32`, dedicated allocation).
- Two shared `ID3D11Fence`s are imported as Vulkan timeline semaphores
  (`VK_KHR_external_semaphore_win32`, D3D12 fence handles). Vulkan signals the
  render fence when a frame is done; the D3D11 context waits on it, copies
  the image into the swap chain's back buffer, signals the copy fence and
  presents. Vulkan waits on the copy fence before rendering into that image
  again. The images move to and from `VK_QUEUE_FAMILY_EXTERNAL` around each
  frame.
- `CommandQueueVK` passes timeline values (`VkTimelineSemaphoreSubmitInfo`)
  when a submit waits on or signals a timeline semaphore.

The renderer falls back to its Vulkan swap chain, as before, when an extension
or timeline semaphores are missing, the back buffer is HDR10 or has no DXGI
format, creating the D3D11 side fails, or `BGFX_VK_PRESENT=native` is set. The
log says `[bgfx] present: DXGI flip model, ...` when DXGI is used, and
`[bgfx] DXGI present unavailable` or `[bgfx] DXGI present failed (...)` when
the D3D11 side could not be created; a missing extension or
`BGFX_VK_PRESENT=native` falls back silently.
NVIDIA's low-latency mode (Reflex) needs the Vulkan swap chain, so it is off
on the DXGI path.

Cost: the extra copy on the D3D11 queue. Spawn-car Valo City drive, day, all
cores, saved settings, 30 s, `--no-vsync`, two runs each, alternating:

| Present | fps | Frame ms | p95 ms | Render thread ms | GPU ms |
| --- | --- | --- | --- | --- | --- |
| Vulkan swap chain | 154.96 / 154.15 | 6.55 / 6.56 | 8.14 / 8.03 | 5.53 / 5.60 | 5.89 / 6.02 |
| DXGI | 147.39 / 152.17 | 6.86 / 6.64 | 8.81 / 8.32 | 4.73 / 4.60 | 6.60 / 6.33 |

The frame is 0.1 to 0.3 ms longer (1 to 5 % fps, uncapped) and the GPU
reading 0.3 to 0.6 ms higher; the render thread is 0.9 ms shorter because it
no longer blocks in `vkQueuePresentKHR`. With vsync the difference is hidden.

Validation: Release build, no warnings; the drives above in both modes. In the
frame-locked spawn-car drive (seed 7, `--bench-shots` every 2 s) the first
shot matches the Vulkan swap chain's (0.13/255 mean difference) and the car
trace is identical throughout, but from the third shot the chase camera
points elsewhere in DXGI runs (twice out of two). The cause was not found;
window activation or mouse input reaching the window differently is the first
lead.

In game (Elias, 2026-12-05, the #730 branch before #724 and #725 were merged
into it, NVIDIA "Prefer layered on DXGI swapchain" back to its default): the
OSD flicker and the poorer smoke seen on the #718 build are gone, and damage
looks better; he reported no other problem. Resizing and fullscreen were not
reported on separately. The cause of the smoke difference was not isolated:
the build also had the #719 blend-state fix.

## Render thread descriptor sets and uniforms (#733)

The [#746 changes](#vulkan-upload-and-recording-workers-746) below
extend this cache to compute and narrow its invalidation rules.

Step 2 of the multithreaded Vulkan plan. The bgfx fork (`renderer_vk.cpp`,
`renderer_vk.h`, `bgfx_p.h`, `openslrr` commit `f6779f552`) cuts two per-draw
costs of the Vulkan render thread. Before it, an instrumented serial run
(Valo City spawn-car drive, about 2,300 draws, `--no-vsync`,
`BGFX_VK_RECORD_THREADS=0`) spent about 5 ms per frame in `submit`, 1.7 ms of
it writing descriptor sets and 1 ms copying uniform blocks.

Descriptor set cache:

- bgfx keyed draw descriptor sets by the draw's bind index, which is new for
  every draw, so it allocated and wrote one set per draw every frame.
- Sets now live across frames in a cache shared by the render thread and the
  recording workers (`cachedDescriptorSet`, one mutex for lookups and one
  for its own descriptor pools). The key is the bytes the set depends on:
  the program, the uniform scratch `VkBuffer`, the vertex and fragment block
  sizes, the read-only depth layout, then for each used stage its `Binding`
  and the layout its image is sampled in (`buildDescriptorKey`). Building
  the key makes the image layout transitions that writing the set made
  before, so a reused set finds its images in that layout.
- The cache is flushed at the start of the next frame (`descriptorCacheBeginFrame`,
  pools released after the frames in flight) when a set could point at
  something gone or changed: a texture (also on resize), program or compute
  buffer destroyed, the anisotropy or the colour palette changed, the image
  view LRU (1,024 views) evicting, or more than 32,768 sets cached.
- In the drive, 0 to 80 sets are created per frame instead of about 2,300;
  about 17,000 stay cached and about 540 image views are live, with no
  evictions.

Unchanged fragment uniform blocks:

- 77 % of the fragment uniform bytes a frame wrote (3.3 of 4.3 MB) were
  identical to the previous draw of the same program.
- `RendererContextI::updateUniform` now copies a value only when it differs
  and then bumps that uniform's version (`m_uniformVersion`, from a global
  `m_uniformSerial`). Each Vulkan shader keeps the handles its constant
  buffer reads (`ShaderVK::m_uniformHandles`).
- In the serial draw loop, a draw of the same program as the last fragment
  block written, with no fragment predefined uniforms and none of its
  fragment uniforms newer than that block, skips the fragment commit and
  writes only the vertex block; its fragment dynamic offset points at the
  previous block when both are in the same scratch chunk. It catches 75 % of
  the fragment bytes. The worker recording path still writes every block.

Instrumented serial run after both changes: `submit` 3.4 to 4.0 ms at 2,400
to 2,700 draws; uniform commit 0.75 → 0.37 ms, scratch writes 0.3 → 0.15 ms.
Key building and cache lookups still cost about 0.3 to 0.5 ms each.

Recorded Valo City drive (`scripts/perf_baseline.ps1`, day, saved settings,
`drive.path`, seed 3, default parallel recording), the fork's previous commit
then this one, back to back:

| Profile | Build | fps | Frame ms | p95 ms | Render thread ms | GPU ms |
| --- | --- | --- | --- | --- | --- | --- |
| all cores | before | 167.5 | 6.06 | 7.34 | 3.59 | 6.00 |
| all cores | #733 | 169.2 | 6.01 | 7.25 | 2.11 | 5.96 |
| e4 | before | 143.4 | 7.19 | 8.89 | 4.54 | 5.79 |
| e4 | #733 | 151.2 | 6.78 | 8.21 | 2.74 | 5.81 |

The render thread is about 40 % shorter. With all cores the frame is bound by
the GPU, so it barely moves; on the 4 E-cores it is 5.7 % shorter.

Validation:

- Renders match with and without the fragment skip (frame-locked drive, seed
  7, 13 captures; only the known camera drift differs). Serial and parallel
  recording also match the baseline.
- With the Khronos validation layer, a run reports the same VUIDs, in the
  same numbers, as the previous fork commit. Those errors were already
  there; #735 below fixes them:
  - descriptors of unbound samplers never written
    (`VUID-vkCmdDrawIndexed-None-08114`, for example `s_aoFieldSampler`);
  - `s_exposureInputTexture` sampled while still in the colour attachment
    layout (`VUID-vkCmdDraw-imageLayout-00344`);
  - pipeline barriers inside a render pass (`VUID-vkCmdPipelineBarrier-None-07889`).
- The cache's pools, released at each flush, were never destroyed
  (`CommandQueueVK::consume` had no descriptor pool case); #735 fixes that
  leak. The cache also keeps creating sets after the start, because the key
  holds the uniform scratch chunk's `VkBuffer`: it fills to its cap and is
  flushed every few seconds.
- Not yet validated in game by a player.

## Vulkan validation errors (#735)

The Khronos validation layer reported, in an 8 s spawn-car Valo City drive
(seed 7, Baiern), with the fork at `b6eb1d0ef` and `f6779f552` alike:

| VUID | Occurrences | Cause |
| --- | --- | --- |
| `vkCmdDrawIndexed-None-08114`, `vkCmdDraw-None-08114` | 5,101,744 and 77,880 | declared but unbound sampler bindings left unwritten |
| `vkCmdDraw-imageLayout-00344` | 6,528 | the first auto exposure pass sampled its own target |
| `vkCmdPipelineBarrier-None-07889` | 3,264 | same |
| `vkCmdDraw-None-09600` | 3,262 | same |
| `vkDestroyDevice-device-05137` | 2 | released descriptor pools never destroyed |

The counts are `grep -o` matches: each message names its VUID twice (its
header and the spec link), so a message counts 2.

Unwritten descriptors (fork `5b77e6726`, `getDescriptorSet`): bgfx wrote only
the stages a draw bound. A shader that declares a sampler the draw leaves
empty (`s_aperture` in the static shadow pass, `s_glassCrack`,
`s_aoField`/`s_aoDepth`, `s_sceneReflection` in `fs_vehicle`, `s_texColor`,
the shadow maps of a few lit draws) got a binding that was never written:
undefined behaviour, reading whatever a recycled set held. Most of these
reads sit behind uniforms the draw sets to skip them; where one is reached
it now reads zero instead of an arbitrary texture. The fork now enables `VK_EXT_robustness2`'s
`nullDescriptor` feature (its robust access features stay off) and writes a
null image view or buffer for such a binding, which reads zero as an unbound
D3D11 slot does; the sampler half gets the default sampler, since a sampler
descriptor cannot be null. Without the feature the binding stays unwritten
as before. The cached sets (#733) are keyed by program and bound stages, and
the null writes depend on the program only, so the cache key is unchanged.

Auto exposure (`update_auto_exposure`, engine): pass 0 rendered into
`exposure_tex_[0]` with that same texture bound as `s_exposurePrev`, which it
never reads. bgfx then transitioned it to `SHADER_READ_ONLY_OPTIMAL` with a
barrier inside the render pass (07889, no self-dependency), the render pass
ended it in `COLOR_ATTACHMENT_OPTIMAL`, and pass 1 sampled it while bgfx
believed it read-only (00344 for both of pass 1's samplers, 09600 at
submit). Pass 0 now binds the scene there. Only with auto exposure on, which
the needle-game options enable.

Leaked descriptor pools (fork `3b3b0b0a3`): `CommandQueueVK::consume` had no
case for `VK_OBJECT_TYPE_DESCRIPTOR_POOL`, so a pool passed to `release()`
hit the default assert (compiled out in Release) and was never destroyed.
The draw descriptor set cache (#733) releases its pools that way at every
flush, so they leaked for the whole run: 278 pools and 276,000 sets after a
25 s drive, a slow growth of driver memory.

After: the same 25 s drive reports no validation message at all.

Captures (`--bench-shots` every 2 s, saved settings): before against after,
the first shot differs by 0.31/255 mean (0.04 % of pixels over 8/255). That
drive is not reproducible here beyond the first shot, before or after: two
runs of the same build differ by up to 8.5/255 mean on the first shot (some
runs show it before the car interior and the reflection capture are ready:
opaque rear window, dark mirrors, in both builds) and the car takes
different paths from the second shot on, with auto exposure on or off.

Validation: Release build, no warnings; the validation drive above; the
capture runs. Not validated in game by a player yet.

## Pipeline cache in memory (#737)

Step 3 of the multithreaded Vulkan plan: no pipeline work on the render
thread during play. bgfx (the fork's `getPipelineFb`) still creates each
pipeline at its first draw, under `m_recCacheMutex`, which every recording
worker (#719) waits on. For each one it asked the host callback for the
blob's size and contents, created the pipeline from it, then handed the
blob back to be stored, even when it had just loaded it unchanged.

Measured with a temporary timer around that code (not committed), warm
cache, the Valo City replay (`drive.path`, seed 3, Baiern, 2560x1440, RTX
4080, `--no-vsync`): 51 pipelines in the first 3.4 s of the drive, in bursts
of about 20 in one frame.

| Per run, ms | Read | Create | Write | Total | Worst 50 ms burst | Worst pipeline |
| --- | --- | --- | --- | --- | --- | --- |
| Before (files read and rewritten on the render thread) | 29.2 | 15.7 | 55.7 | 103.1 | 38.3 | 9.7 |
| After, warm | 5.7 | 14.4 | 1.4 | 23.0 | 10.5 | 2.4 |
| After, warm again (second run on a new folder) | 2.7 | 14.3 | 0.7 | 18.4 | 8.8 | 1.5 |
| After, cold (empty folder) | 0.1 | 346.7 | 3.5 | 352.0 | 57.2 | 13.7 |

"Write" includes bgfx's `vkGetPipelineCacheData`; "merge" (under 2.5 ms per
run) is left out of the columns but in the total.

`src/render/bgfx_callback.cpp` now:

- starts a pipeline cache I/O thread in `open_pipeline_cache`, which reads
  every `<16 hex digits>.bin` of the folder into memory (the current folder:
  137 files, 38 MB);
- answers `cacheReadSize` and `cacheRead` from memory; before that thread has
  finished, `cacheReadSize` reads the one file asked for (the remaining read
  time above: pipelines built in the first frames);
- in `cacheWrite`, drops a blob equal to the one held, otherwise keeps it and
  queues it for the I/O thread, which writes beside and renames as before;
- `close_pipeline_cache`, after `bgfx::shutdown`, writes what is still
  queued and stops the thread.

Later in #737 (see "Pipelines built at load (#737)"), the I/O thread also
deletes, before reading the folder, every blob whose file was not written
or read for `BgfxCallback::kPipelineCacheMaxIdleDays` (30); a blob bgfx reads
has its file date refreshed. Once bgfx has read a blob and handed it back
unchanged, or once a new blob is on disk, its bytes are freed and only its
size and FNV-1a digest stay to recognise the next identical write; a later
read reloads the file. The log line `[bgfx] pipeline cache: N blobs, X MB
read, M unused for 30 days removed` reports the start. Checked with a
40-day-old dummy blob: removed at the next start; the Valo City drive's
folder then holds 52 blobs, 7.4 MB.

The cold run wrote all 51 files (no `.tmp` left); the next run read them all
and wrote none. The host's long frames at the city entry do not move (35 to
65 ms, the host loading, as #714 found). The creation left, 14 ms over a
warm drive and 347 ms cold, is the driver's; the second part of #737 builds
the pipelines a previous run used at load (next section).

Validation: Release build, no warnings; the four replay runs above. Not
validated in game by a player yet.

## Pipelines built at load (#737)

The second part of #737: the pipelines a previous run used are built before
their first draw, on a thread of their own, instead of on the render thread
at that draw. The change is in the bgfx fork (`renderer_vk.cpp`); OpenSLRR
bumps `SLRR_BGFX_COMMIT`. A renderer-only fork change keeps the `shaderc` key.

How it works:

- `getPipelineFb` is split into `pipelineHash` (the key it already used) and
  `createGraphicsPipeline`, which builds from a `PipelineCreateVK` (states,
  layouts, colour attachment count, sample count, render pass) instead of a
  frame buffer, so both paths build the same pipeline.
- Each pipeline created at a draw is recorded in a manifest: states, stencil,
  blend factor, sample mask, vertex and fragment shader hashes, vertex
  layouts, depth bias, colour attachment count and how its render pass was
  built (`getRenderPass` now keeps each pass's description). The manifest is
  stored through the same callback as the blobs, id `0x534c52524d414e49`
  ("SLRRMANI"), so it is `534c52524d414e49.bin` in the cache folder, written
  by the I/O thread within a second of each change: a run killed midway
  keeps what it built (checked: killed 40 s into a drive, 50 entries and 50
  blobs on disk, no `.tmp`). Its header holds the GPU vendor, device and
  driver version: a manifest from another GPU or driver is ignored. 592
  bytes per entry; the Valo City drive leaves 51 entries.
- On the next run the render thread loads it at the first frame and starts
  the `bgfx - vk pipelines` thread. In each frame after `createProgram` ran,
  it matches the waiting entries against the programs by shader hashes,
  recomputes the hash (an entry that gives another one, after a shader or
  layout change, is dropped), gets the render pass (created if needed) and
  queues the entry. The thread builds the pipeline from its blob and adds it
  under that hash in `m_pipelineStateCache`, under `m_recCacheMutex`; if the
  render thread drew it first, its copy is destroyed. Only the render thread
  merges into `m_pipelineCache` (not synchronised).
- Builders hold a shared lock on the programs while building; the render
  thread takes it alone to create or destroy a program or shader.
- An entry not used for 4 runs is dropped. `BGFX_VK_PRECREATE=0` turns
  pre-creation off (the manifest is then neither read nor written);
  `BGFX_VK_PRECREATE=1` to `3` sets the number of builder threads (1 by
  default: three took as long together on the RTX 4080, see below).
- At shutdown the log says `[bgfx] vulkan: N pipelines built at load (X ms on
  1 threads), L listed and M new ones created at their draw (Y ms)`: "listed"
  pipelines were in the manifest but drawn before the builder got to them.

A first version scanned every 15 frames: on this drive the programs appear
in frame 5 and 35 of the 51 pipelines were drawn before the next scan, so
only 15 were ready. Scanning in the frame programs are created fixed it.

Measured on the Valo City replay (seed 3, Baiern, 2560x1440, RTX 4080,
`--no-vsync`, 13 s, `--bench-map ValoCity`, no other game instance running),
one run each:

| Run | Built at load (builder time) | Created at the draw | Draw-time creation ms |
| --- | --- | --- | --- |
| Empty folder (first run, records the manifest) | 0 | 51 | 365.3 |
| Warm, pre-creation off (`BGFX_VK_PRECREATE=0`) | 0 | 51 | 20.4 |
| Warm, manifest | 49 (17.4 ms) | 2 | 2.2 |
| Manifest kept, blobs deleted | 46 (332 ms) | 5 | 18.2 |
| Warm, 3 builders | 49 (28.1 ms) | 2 | 2.5 |
| Blobs deleted, 3 builders | 48 (1,072 ms) | 3 | 22.9 |

The first two rows come from a timer around the creation at the draw
before the counters existed. With three builders each pipeline took about
three times as long, so the driver serialises the creation; the first draws
gained nothing and one builder stays the default.

The pipelines still created at the draw come from `--bench-map`: it creates
the programs in frame 5 and draws the world from the next frames, so the
builder races the first draws. In the game the programs exist from the menu,
seconds before the world is drawn.

The single-target AO passes used the AO shader that also writes the geometry
pass's second target, so their pipelines declared an output with no
attachment (validation warning `Undefined-Value-ShaderOutputNotConsumed`,
`bgfx_FragData1`). The shader body moved to `shaders/ao_pass.sh`;
`shaders/fs_ao.sc` (AO and filters, one output) and
`shaders/fs_ao_geometry.sc` (`AO_GEOMETRY`, two outputs) include it, and the
geometry view uses its own program (`ao_geometry_program_`).

Validation: Release build, no warnings. Validation layer
(`VK_LOADER_LAYERS_ENABLE=*validation`), empty folder then the same folder
again: no message in either run. The runs above, and the unclean-exit check.
In game (Elias, before the counters, the AO split and the blob pruning): the
second session built 40 pipelines at load in 13.3 ms and compiled none cold;
no rendering issue seen. Not validated in game since those changes.

## Vulkan upload and recording workers (#746)

The [OpenSLRR bgfx fork](https://github.com/EliasFD3S/bgfx/pull/1)
at `d10a709dcc5ba48e7d1213a558bd4ba16214ced9`
groups up to 256 consecutive static buffer and texture creates. Other
commands end the group. Below eight creates, or with uploads disabled,
creation stays serial. The render thread reserves table entries first.
The workers and the render thread claim ranges and use private command
pools and mapped staging chunks per in-flight slot. Allocation from the
shared block pool and LRU is locked. Texture mip views are copied directly
into staging when no conversion is needed.

Before releasing either the create payload or nested texture memory,
the render thread joins every range. The join also publishes final image
layouts. Secondary buffers execute in range order on the same graphics
primary before the transfer barrier. The existing slot fence protects the
staging and pool reset. This ordering needs no cross-queue semaphore.

The TestTrack round trip exposed a staging flush that ended at byte
3,277,800 of a reused 4,625,192-byte allocation. Align mapped chunks to
both the copy alignment and the non-coherent atom size, allocate within
the requested buffer size and skip empty flushes. This keeps the
[flush range](https://docs.vulkan.org/refpages/latest/refpages/source/VkMappedMemoryRange.html)
inside the mapping, including when the memory cache supplies a larger
allocation. The repeated round trip and 25 s Valo City drives on both CPU
masks produced no Khronos synchronization validation messages.

The render thread takes pending draw chunks while waiting. Ready flags
publish the completed buffers to the ordered executor. The default on
Windows is four helpers with eight or more eligible logical processors,
one with four to seven, and zero below four. An unknown CPU count uses one
upload helper and serial draws. `BGFX_VK_UPLOAD_THREADS` and
`BGFX_VK_RECORD_THREADS` override these independently. Set both to 0 for
the serial control. An optional C++ callback on the render thread, after
the API semaphore, lets the host sample its CPU. Rebuild the client and
library together.

Each in-flight slot owns 4 MiB in one stable dynamic uniform buffer.
Workers reserve aligned offsets atomically. Submit flushes before GPU use
and the older chunks handle overflow. Descriptor keys can now reuse the
same buffer across frames. The instance layout also keeps the bound
stride while declaring only attributes consumed by that shader.

Graphics and compute share immutable [descriptor sets](https://docs.vulkan.org/spec/latest/chapters/descriptorsets.html).
The key includes the uniform buffer only for programs with a uniform
block. Dynamic offsets stay on the bind command. Each referenced texture,
index buffer and vertex buffer contributes its handle and revision.
Indirect draw buffers use vertex buffer slots. The render thread advances
the revision on destruction, outside the workers' recording window.
Resizing a texture retires its old slot the same way. This prevents a
recycled index from finding an old view or buffer and preserves unrelated
sets. Cache hits still perform the required image transitions.

Old keys stay unreachable until the next global reset. Program teardown,
palette or sampler changes, image view eviction, revision wrap or more
than 32,768 entries trigger a reset at a frame boundary. Pool destruction
waits for in-flight users. The `scene_shadow_gpu` readbacks reuse each
handle in turn for the prop command and indirect buffers and for the
reflection source and storage image. They check the resulting pixels.

`BGFX_VK_FRAME_LOG` names a CSV file. `create_ms` is elapsed time.
Texture and buffer CPU times can overlap. `worker_uploads` excludes the
render thread's ranges. `help_ms` and `wait_ms` distinguish useful work
from blocking. `slot_ms` and `image_ms` measure CPU waits on command-slot
and back-buffer fences. `sync_ms` measures an explicit wait for submission
completion. `submit_ms`, `acquire_ms`, `dxgi_copy_ms` and `present_ms` time
the corresponding host calls. Copy includes queuing the D3D11 wait, copy
and signal. Counters cover the interval between two ends of recording.
The submit and presentation can belong to the preceding frame.
See [measurements](performance.md#city-entry-and-vulkan-recording-746)
for the control, validation and limits.

### Windows Vulkan assertions and readbacks (#746)

The MSVC x64 Debug build with bgfx checks enabled reached the title
movie from the actual splash, ran 360 UI frames and exited cleanly.
The Valo run reached 241 frames. Neither reproduced the `u_color`
assertion. The active OSD and baked point-light paths already write the
values once. The pane path now chooses one `u_alphaTest` write for its
material and LOD cut.

The hidden-window `scene_shadow_gpu` test timed out at 180 s with DXGI.
A 1200 s diagnostic run reached the previous-atlas assertion after 789 s,
past the test's five-second fade. The same executable passed twice in
1.98 / 2.07 s with native presentation, including HBAO and GTAO.

A Debug splash run also exited in the NVIDIA driver while releasing
the D3D11 device. The render thread was replacing its presenter in
`SwapChainVK::update`. A diagnostic build recorded the surface request
byte as `0xcd` with no window, DPI or swap-chain change. Native Vulkan
initialized the flag in `createSurface`. DXGI skips that function, so
it could tear down and rebuild the presenter on every frame.

Initialize both recreation flags and clear the surface request on
successful DXGI creation, including reuse of an existing slot. With
the fix, hidden Debug readbacks took 2.77 and 2.55 s on DXGI and 3.12 s
on native Vulkan. Both 480-frame splash runs reached MainMenu. Windows
CTest again uses the default presenter with the original 180 s timeout.
This fix is independent of the GPU waits on a loaded city drive.

`scenery_lights` cases 3 and 4 both need `game/objects.rpk` under the
working directory. With the parent of two installations as `game/`,
the index opens the packs under nested paths and the lookup fails.
The prepared MWM root passed all eleven cases, and the asset-free mode
passed nine. This reproduces one cause of the reported test 3 failure.
Both runs include the incoming shell and preview tests. Two visible
tiles sharing an image yield one resource path. Closing the viewport
clears the list. Live file and painter overrides remain draw-time inputs.

### Index width after worker draws (#746)

On an RTX 4060 Laptop, a secondary command buffer ending with 16-bit
particle indices could leave a later 32-bit GPS mesh blank. The reverse
transition failed too. The [Vulkan command buffer rules](https://docs.vulkan.org/spec/latest/chapters/cmdbuffers.html)
require the primary to re-establish its state. The fork already cleared
its binding cache and issued the requested bind. Rebinding the same type
again did not help. Binding the opposite width on the same buffer at
offset zero, then the requested width, restored both directions. The extra
bind runs only on NVIDIA and only at the first indexed draw after secondary
draw commands. No draw uses the intermediate type.

In `scene_shadow_gpu`, `mixed_index_widths` places 256 offscreen draws
between two single draws on a different target. With four recording
workers that middle pass produced four chunks. Before the fix the final
quad covered 0/256 pixels in both directions, compared with 256/256
serially. With both targets read back after the fix, 512/512 pixels
were green in each direction. The [crash replay](../ui/notes.md#gps-after-an-impact-746)
exercises the same transition in play.
