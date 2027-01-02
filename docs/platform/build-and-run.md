# Building and running in detail

The [README](../../README.md#quick-start) covers downloads, a safe game
copy, the build commands and launch options. See also the
[build notes](build.md) and [build-speed details](../../AGENTS.md#build-speed-and-its-edge-cases).

## Preparing a game folder

Run `python3 scripts/prepare_game.py SOURCE DESTINATION` in the checkout. The
helper reads the matching `patch/` directory. For the installed copy, use
`python3 prepare_game.py SOURCE DESTINATION --patch PATH_TO_PATCH`. On Windows,
use `py -3`. The command needs enough free space for the new copy. To check a
tree first, add `--check`. The check validates the system class marker and
file layout. It cannot verify the game edition or the contents of every asset.

The helper builds a temporary tree beside the destination, then renames
it into place. If another process creates the destination during the copy,
setup stops and leaves that path alone. POSIX builds claim the destination
with `mkdir` because a plain rename can replace an empty directory. After
a failed copy or rename, correct the cause and retry with a free destination.
The helper copies save data as separate writable files. It merges
directory spellings, applies the patch including top-level RPK files, and
omits superseded classes and Java sources from their previous script folders.
A moved source must travel with its compiled class if one exists. A source
in another folder would recreate a duplicate class on the next compilation.
Conflicting scripts, ambiguous filenames and links inside either tree produce
diagnostics before copying. Use a fresh game copy for each patch revision.

The host checks the working directory first, then the directory of the
launcher if you ran a symlink by path. SDL supplies the executable directory
for the final search, including when you start `slrr_host` through `PATH`.
An explicit `--root` or `SLRR_GAME_ROOT` overrides discovery. A bad override stops startup so the engine
cannot accidentally write to another installation.

The Windows host and script compiler request a
[UTF-8 process code page](https://learn.microsoft.com/en-us/windows/apps/design/globalizing/use-utf8-code-page)
for paths on Windows 10 version 1903 and later. On older Windows builds,
use a game folder name representable in the system code page. The setup
helper escapes characters when reporting a path to a legacy console.
The synthetic startup test uses a directory with spaces and non-ASCII
characters for compilation, setup, launch and save reload.

## Branch helper

`scripts/build-run-branch.ps1 -Branch <name> -GameRoot <path>` builds and
launches a branch of `EliasFD3S/openslrr` on Windows. It builds in `build`
on x64 or `build-arm64` on ARM64. The helper modifies
its game folder in place. For a separate copy with sorted game classes use
the setup procedure above.

The execution-policy override applies only to that PowerShell process and must
be permitted by your organization. The helper prints the fetched branch commit
before building and the exact executable path/commit before launch; check those
messages to confirm which revision is running. Replace `main` with the desired branch and
the path with your SLRR 2.2.1 MWM installation. The helper fetches the latest branch tip on every run and checks it out in a separate checkout under
`%LOCALAPPDATA%\OpenSLRR-branch-builds`, builds Release, applies the payload
folders and top-level RPK files from `patch/` to `GameRoot`, verifies copied file hashes,
and launches the game. This installs the branch's compiled game scripts, UI
and assets. Top-level documentation stays in the checkout. The helper backs up
existing files before deployment under `<Workspace>/patch-backups/<unique-id>/`,
with a manifest recording the commit and newly added files. Backups must remain
outside `GameRoot` so old classes cannot shadow the new ones. A failed deployment
stops launch; it may leave a partially applied patch (use the backup to restore).
Files absent from the new patch are not removed automatically, so use a fresh
copy of the stock game when switching branches to avoid leftover branch files.
The patch uses the sorted `sl/Scripts` folders (#763): a stock install keeps
every class in `sl/Scripts/game`, so first move each stock class into its
folder ([scripting/notes.md](../scripting/notes.md#slscripts-folders-763));
otherwise the patched copies duplicate the stock ones and the game stops with
an error naming both files.
Do not run multiple helpers against the same game folder concurrently. Pass
`-Workspace 'D:\OpenSLRR-builds'` to change the checkout location.
`-ToolsCacheDir` enables the shared shader tool cache. Existing CMake cache
settings persist between runs. The helper uses the bgfx.cmake pin and build/launch
commands documented here; branches with different requirements may need a manual
build. Only build trusted branches and use a trusted workspace: CMake and the
resulting game execute code. The game can change saves and options in `GameRoot`;
use separate copies if running branches concurrently or to protect existing saves.

## Toolchain and video codecs

The engine decodes the original Cinepak AVI movies and mixes their PCM
audio with SDL3_mixer on all desktop targets. The optional VLC and system
codec paths are Windows-specific. A LibVLC 3 installation for H.264/AAC mod
videos must have the same CPU architecture as the engine.

## Dependencies

On Linux install Boost.Context 1.70+ from the distribution or configure
with `-DSLRR_FETCH_BOOST=ON`. On macOS and with Linux standard libraries
that lack floating-point `std::from_chars` or `std::to_chars`, the default build compiles the
pinned Boost.Context and Boost.Charconv sources. `-DSLRR_FETCH_BOOST=OFF` uses an
installed Boost 1.85+ with both static libraries. Match the deployment
target when building these libraries. The source archive can be supplied
offline with `-DFETCHCONTENT_SOURCE_DIR_BOOST=...`.

CMake downloads the pinned bgfx.cmake wrapper on clean checkouts. An optional
bgfx.cmake checkout under `third_party/` takes priority. The override for a local
wrapper is `-DFETCHCONTENT_SOURCE_DIR_BGFX_CMAKE=...`.

CMake downloads the hash-pinned SDL 3.4.20 and SDL3_mixer 3.2.4 sources and builds them statically (peripherals, audio output, WAV and MP3 decoding); no SDL DLL is needed. Offline builds can supply `-DFETCHCONTENT_SOURCE_DIR_SDL3=<SDL source directory>` and `-DFETCHCONTENT_SOURCE_DIR_SDL3_MIXER=<SDL_mixer source directory>`.

Dependency locations follow the paths selected by the pinned `bgfx.cmake`:
its in-tree `bgfx`/`bimg`/`bx` checkouts, explicit `BGFX_DIR`/`BIMG_DIR`/`BX_DIR`,
or FetchContent. A custom `FETCHCONTENT_BASE_DIR` is supported; the host uses
the same sources for ImGui, shader includes and bimg headers as the libraries.
For pre-existing source checkouts, pass absolute paths with
`-DFETCHCONTENT_SOURCE_DIR_BGFX=...`, `-DFETCHCONTENT_SOURCE_DIR_BIMG=...` and
`-DFETCHCONTENT_SOURCE_DIR_BX=...`. Keep their revisions aligned with the pinned
wrapper. `FETCHCONTENT_FULLY_DISCONNECTED=ON` requires sources already present;
it does not download a missing dependency.

bgfx is not bgfx.cmake's pin but OpenSLRR's fork (#717):
`https://github.com/EliasFD3S/bgfx.git`, branch `openslrr`, which is
bgfx.cmake's upstream commit plus the Vulkan renderer patches
([backend.md](../rendering/backend.md) "bgfx fork"). `CMakeLists.txt` pins it
by commit (`SLRR_BGFX_COMMIT`) and declares it before bgfx.cmake, so FetchContent
fetches the fork; bx and bimg keep bgfx.cmake's pins. A bgfx checkout given by
`FETCHCONTENT_SOURCE_DIR_BGFX`, `BGFX_DIR` or an in-tree `bgfx` folder must be
at that commit, or configuring stops: an upstream checkout would build without
the patches. `-DSLRR_BGFX_ANY_COMMIT=ON` builds another checkout anyway, with a
warning, for A/B runs against upstream bgfx. To move the pin, commit on the
fork's `openslrr` branch, push it, and update `SLRR_BGFX_COMMIT`.

### Faster builds

- Every target compiles its files in parallel (`/MP`). Set `-DSLRR_COMPILE_JOBS=<n>` to cap the `cl.exe` processes per project; the default uses all logical processors. `slrr_host` also precompiles the standard headers most sources include.
- The shader compiler `shaderc` (with glslang, SPIRV-Tools and Tint) is most of bgfx's build time and is the same for every checkout. To build it once and reuse it from any number of checkouts or worktrees, set `-DSLRR_TOOLS_CACHE_DIR=<dir>` or the environment variable of that name. The first build fills `<dir>/shaderc-<key>` under a lock while other builds wait; the key covers the files of the selected bgfx.cmake wrapper, the revisions and uncommitted changes of bgfx, bimg and bx, and the compiler, so a changed pin, edit or toolchain builds a new copy. bgfx counts as its upstream commit (`SLRR_BGFX_UPSTREAM`) plus every change since it outside bgfx's `src` `renderer_*` files, so a fork commit that only patches renderers reuses the cached `shaderc`. Leave it unset to build `shaderc` inside the build directory. See [AGENTS.md](../../AGENTS.md#build-speed-and-its-edge-cases) for edge cases.

## Regression tests

The [workflow](../../.github/workflows/ci.yml) builds the host, compiler,
Physics Lab and CTest suite for Windows, Linux and macOS on x64 and
ARM64. The universal macOS build runs tests on an Intel runner and checks
that each installed executable contains both Apple Silicon and Intel code.
CI signs both slices ad hoc and verifies the signatures. The Mac-only
`metal_view` test resizes a hidden Cocoa window and verifies that its
drawable keeps the original size until the renderer takes over. It needs
no Metal device and skips if Cocoa is unavailable. On Windows the
workflow checks the build tools, installs a synthetic patch and runs the
graphics tests when the runner includes a matching SwiftShader Vulkan
driver and loader. The loader is placed beside the test binaries
because bx excludes PATH from its Windows DLL search. CI checks the staged
package for accidental inclusion of the test driver. Tests set
`SLRR_NO_DIALOGS=1` to route driver and classpath errors to the log without
waiting for a Windows message box.
CI uses synthetic fixtures and a dummy audio device. Linux CI also runs
the Vulkan tests and a windowed game boot under Xvfb and headless Weston
with Mesa. Both Linux CPU architectures build in an Ubuntu 22.04 container
so the packages run on distributions that still provide glibc 2.35.
The engine artifacts contain no retail data or patch payload.

The installed engine check prints two checksums in CI. To compare builds
of the same revision, run `cmake -DREPORT_FORMATS=ON -P check_engine.cmake`
in each extracted package. One checksum covers the synthetic class names
and bytecode, the other covers the save loaded by a second process. These
checksums exclude temporary paths and file timestamps.

### Private game tests

To run the 25 game integration programs on any desktop, configure with
`BUILD_TESTING=ON` and Python 3.9+ available. Install Pillow and fontTools
in that interpreter for the outline font tests. Set `SLRR_STOCK_GAME_ROOT`
to an absolute path to **unpatched SLRR 2.2.1 MWM**. Use the folder
containing `system/Scripts`. In PowerShell, for example, run

```powershell
$env:SLRR_STOCK_GAME_ROOT = (Resolve-Path .\game\game).Path
cmake --build build --config Release --target check_game_data --parallel 3
```

On Linux or macOS use `export SLRR_STOCK_GAME_ROOT=/path/to/stock/game`
and the same build command. The target creates stock and patched copies
and font fixtures in a temporary folder under the build directory. The
copies use the setup tool's file inventory and preserve folder spelling
without copying read-only permissions or desktop metadata. The font
baker reuses the existing frontend and fonts directories regardless of
case and refuses to replace a font with a differently cased name.
The target runs the programs serially, reports skipped checks for missing add-ons
and removes the copies on exit. It needs no display. The separate
`game_test_programs` build target only compiles the extra programs.
Neither CTest nor CI runs private game tests automatically.

For a focused headless comparison, set the same `SLRR_STOCK_GAME_ROOT`
and run

```sh
cmake --build build --config Release --target check_game_drive --parallel 3
```

The target drives the same Baiern twice in Valo City, with seed 42 and
the 1,000 Hz solver. It checks that one process uses the physics thread and
the other runs inline, that an impact occurs and that the scene fingerprints
match at all 11 samples from zero to ten seconds. No display or font tools
are needed. This compares two runs of one build. Small platform differences
after an impact can cross a fingerprint's rounding boundary.

The same target then launches the menu demo for two seconds. It sets
aside the save folder in the disposable copy so the game starts with
default traffic and pedestrian settings. The demo must handle the observer
and camera commands, move the scene and populate the streets around the
two AI cars.

To test the installed game in a window, configure with `-DSLRR_GPU_TESTS=ON`
and keep the same `SLRR_STOCK_GAME_ROOT`. A separate target needs a display
and Python 3.9 or newer. It skips font baking and uses dummy audio.

```sh
cmake --build build --config Release --target check_game_desktop --parallel 3
```

This target opens the splash and menu, checks the installed meshes and
drives a Baiern in Valo City by day and by night. It checks that both
daytime frames and the first night frame are complete and contain more
than a single colour. The night drive deliberately blocks
the final output path and expects the host to name the failed image and
exit with code 13. The game copy and captures are temporary. On a software
Vulkan driver the drives can take several minutes each. The drive and
desktop checks allow up to 30 minutes per process.

When invoked directly without arguments, the programs with a
`--synthetic` mode run their full suite. Most expect a writable `game/`
under the working directory. The font and port-flow suites default to
`data/game/` and some comparisons need a second, unpatched tree.
For example, CTest checks lamp
selection and fading, prop detail thresholds and material opacity without
a game install. The full `scenery_lights`, `prop_lod` and `map_alpha` suites
also examine the original resource packs and meshes.

For the `outline_font` integration test, [bake the fonts](#outline-fonts)
and run `python tests/test_bake_slrr_fonts.py --write-otf build/font-fixtures/test.otf`
from the checkout. Set `SLRR_GAME_ROOT` to the baked copy if it lives outside
`data/game`. The [windowed splash check](../rendering/backend.md#uniform-ownership-per-draw-728)
uses a writable `game/` and samples two frames per installed intro.

```sh
cmake -S . -B build -DBUILD_TESTING=ON -DSLRR_GPU_TESTS=ON
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
```

Set `SLRR_GPU_TESTS=OFF` for a machine without a display or graphics
driver. For an isolated Linux display install `xvfb xauth mesa-vulkan-drivers`
and run `SDL_VIDEO_DRIVER=x11 xvfb-run -a ctest --test-dir build --output-on-failure`.
On a running Wayland desktop use `SDL_VIDEO_DRIVER=wayland`. The GPU tests
check shader creation, mesh caching, actual pixel readback before and after a
resize, input, and the windowed game loop. On disposable Linux displays set
`SLRR_TEST_DISPLAY_MODES=1` to check desktop-sized and windowed resolutions.
If a window manager declines fullscreen or is absent, the game requests the
same resolution in a window. Use `ctest --test-dir build -L desktop`
to repeat these on a second display server. A synthetic SCX and PNG exercise
font loading, text drawing, and the return to a clean frame after hiding it.
`scene_shadow_gpu --synthetic` checks light and shadow results on generated
geometry, including headlights, street lamps, shadows on vertical surfaces,
distance cascades and ambient occlusion. The longer timing and retail
scene checks remain available by running that program without the flag
from a directory containing a prepared `game/`. For software Vulkan,
`scene_shadow_gpu --skip-light-timings` omits the dedicated lighting
benchmarks. It keeps the pixel comparisons, garage and desert scenes,
and all six city runs including the cache and worker comparisons.

In both configurations `engine_boot` compiles a minimal classpath, runs the
GC probe and starts a section with a thread that yields twice and requests
a clean shutdown. The first process saves an integer, a float and a string
through the script file API. Another process opens the same file with different
capitalization and slashes and checks its contents. With Python available, the
test also applies a generated patch, recompiles the copy and reloads the save.
It checks the one-frame limit with a suspended thread, a nested wait and
startup failures. A missing Init class exits with code 4 before the main loop.

CI repeats the test with the installed executables. From a writable engine
folder run `cmake -P check_engine.cmake` to check the installed package, or
`cmake -DWINDOW=ON -P check_engine.cmake` to include a window. The script
creates a disposable game folder under the working directory. Add
`--log-level=VERBOSE` before `-P` for the programs' output.

For smoke testing an installed game on a machine without a display, run
`./slrr_host --game --headless-frames 8 --root game` on a separate writable
copy. This skips intros and opens the null renderer. It still runs scripts
and may change saves or options. Use an external timeout for unattended
tests since a frame limit cannot interrupt arbitrary script code. Omit
`--window` and `--no-wait` in this mode.

Add `--auto-new` to test the garage with script defaults and the default
portrait. A positional player name overrides the default name. The windowed
`--no-wait` shortcut does the same and stops after three frames. Both skip
the name and character dialogs. Neither requests a save when starting, but
leaving the garage can trigger the usual autosave. Use a disposable copy.

Audio regressions (muted, through the real SDL audio device):

```powershell
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --config Release --target audio_recovery video_safety_test --parallel
ctest --test-dir build -C Release --output-on-failure -R "audio_recovery|video_safety"
# Optional: also start all four playlists from a private game copy.
.\build\Release\audio_recovery.exe --root data\game
# Cinepak PCM, clock fallback, looping and video cancellation regressions.
powershell -File scripts/run_save_io_tests.ps1 -Suite video_safety
```

## Benchmarks and performance

To measure frame time on a repeatable Valo City drive (the same street, frame by frame, for every build):

```powershell
.\build\Release\slrr_host.exe --game --window --root data\game --no-vsync `
  --spawn-car cars/racers/Baiern.rpk:0x6 --bench-map ValoCity --bench-drive 40 --bench-time 13 `
  --perf-log city.csv
```

`--bench-map NAME` enters the first map whose class name or selector name contains NAME, without case, through `MapRegistry.enter`, without the map's own options (#765, docs/world/maps.md).
During a timed drive the host holds the brake through the map introduction.
Allow time for it in the headless frame limit. For example, Test Track
spends about 14 simulated seconds in the introduction.

`--weather clear|few|scattered|broken|overcast|mist|fog` (#612) starts with that weather (default scattered); see docs/rendering/lighting.md.

The renderer uses Vulkan with SPIR-V on Windows and Linux, and Metal on
macOS. On Vulkan, `SLRR_GPU_VENDOR=nvidia|amd|intel` selects the adapter.
Set `SLRR_PIPELINE_CACHE=0` to disable pipeline caching or supply an explicit
cache directory. The defaults are listed in the [engine contract](../core/ENGINE_CONTRACT.md#12-enhanced-rendering).

On Windows the game presents its Vulkan frames through a DXGI flip-model swap chain (#729), so the Xbox Game Bar and other overlays work as with a Direct3D game; the log says `[bgfx] present: DXGI flip model`. `BGFX_VK_PRESENT=native` uses the Vulkan swap chain instead, for an A/B or if a driver misbehaves (docs/rendering/backend.md). `BGFX_VK_RECORD_THREADS=<n>` sets the Vulkan recording workers (0 records serially, #719). `BGFX_VK_PRECREATE=0` stops building at load the pipelines the previous run used, `BGFX_VK_PRECREATE=1` to `3` sets the number of threads that build them (#737).

`--bench-traffic 0..1` sets the city traffic density for a benchmark; `scripts/perf_baseline.ps1 -Traffic 1` passes it (the stock save has 0: no traffic). Streamed traffic follows its lanes outside the solver and meets other cars as kinematic contact bodies; the slider spans 0 to 100 streamed cars, plus 6 to 12 physical racers and 2 to 4 physical police whatever the density (#620, docs/world/traffic-races.md). `SLRR_TRAFFIC_FULL_PHYSICS=1` keeps every traffic car in the solver, as before #620.

`SLRR_PHYSICS_THREADS=<n>` sets the threads that step the cars of a solver step, the physics thread included: 1 steps them serially, for an A/B or to rule the team out. By default a quarter of the logical processors the process may run on (its affinity, #691), at most four, and 1 below four processors (#627, docs/core/KNOWLEDGE_BASE.md §5.10).

`SLRR_GC_THREADS=<n>` sets the threads that mark during a garbage collection, the waiting host thread included: 1 keeps the whole collection on the host thread, for an A/B. By default the worker pool's thread count, at most eight (#740, docs/scripting/vm-gc.md). `SLRR_GC_STATS=1` adds per-phase and per-root-source lines to the `[gc]` log.

That straight run leaves the road after about 12 s. For measurements, replay a
recorded drive. Play normally with `--record-path drive.path`, then
replace `--bench-drive 40` in the example with `--replay-path drive.path`.
The drive lasts the recording unless you specify a duration separately.
Use different files for recording and replay. The host returns exit code
13 if it cannot read a usable recording, apply a replay pose, write the
recording or finish a timed drive, including when the window closes early.

`scripts/perf_baseline.ps1 -SourceRoot game -Out
DIR -ReplayPath assets\validation\perf-baseline\drive.path` replays the
reference drive by day and night, on all cores, four P-cores and four
E-cores, with the saved settings and a low preset, and writes a summary.
Use `-Cpus all` on machines without that core layout. The script creates
any missing graphics overrides in the preset's private copy. It stops on
a timeout, a nonzero exit or a missing `[bench] drive done` line. Check
the run's `.err.txt` and `.out.txt` files for the cause.
The summary uses only complete 60-frame drive rows. It calculates FPS by
dividing total frames by elapsed wall time, using each row's frame count
and `frame_avg_ms` before rounding the summary. It checks that
seconds start at 1 with no gaps and that a straight drive has one row per
requested second. For older executables without phase labels it warns and
uses the final sequence starting at second 1. Those builds can omit the
last window, so compare only the seconds present in both runs.

`--seed N` fixes the initial script random sequence, restarts it on
`Math.randomize()` and seeds traffic placement (racers and police patrols).
Script threads share a sequence, so the order of calls matters. The same
seed does not guarantee identical physics across processors.

For career-only performance issues, use `--bench-career save/carrer/NAME`
with `--bench-map ValoCity`. The original career loader can write working
files and options, so measure on a copied game and save tree. A career
without an active car can open the garage. Adding `--bench-map` to that
request exits with code 12 before entering the map.

With both `--bench-map` and `--bench-drive`, the host acknowledges a
waiting, single-button `WarningDialog` during map entry. This lets a new
career pass its first-visit hint in a timed run. Other dialogs still need
input. Normal play and a map opened without a timed drive keep the hint.

To exercise the scripted demo from the menu, run
`./slrr_host --game --window --root game --auto-cmd demo --bench-drive 3 --seed 42`.
For a bounded run without a display, replace `--window` with
`--headless-frames 1200`. A completed measurement prints `[bench] drive done`.
An unknown map or a headless run that ends before the requested drive
finishes returns exit code 13.

The benchmark defaults to a fixed 1/60 s simulation step. With
`--bench-realtime`, the host keeps wall-clock frame deltas, including
stalls and catch-up. Its two-second warm-up and drive duration are
wall-clock durations. `--bench-traffic 0..1` sets the city traffic density for
the run (the perf roots have none); with 1, about 100 cars share the physics
thread.

Opening the debug overlay starts frame timing automatically. Its **Overview**
tab gives FPS, frame percentiles, the main thread split and the spike log;
**CPU**, **Physics**, **Traffic** and **Scripts** break every phase down, and
**Copy/Save full report** gives all of it as text (docs/platform/debug-menu.md,
#632). `--debug-report FILE` writes that report's stats when the game loop
ends, for example after a bench. The Renderer tab's session section
shows CPU scripts, traffic, physics (with vehicle, pedestrian and collision
subtimes), collection, shadows, reflections, presentation wait and GC. Physics
and flush totals include their subtimes; do not sum every displayed row.
Physics steps on its own thread while the frame is drawn: the physics total is
the host's share (preparing the batch, waiting for it, publishing it), and the
vehicle time is the physics thread's batch, not part of that total. Add
`--physics-inline` to step physics on the host thread instead, for debugging or
comparison; from the same starting state the fixed-step drive gives the same
car states either way. Values
are from the last completed measurement window, alongside bgfx's delayed render
and GPU counters. A large GPU reading alone does not identify the whole frame's
bottleneck.

The Renderer tab is organised in sections. **Timings** lists the GPU time of
every bgfx view (sun cascades, lamp and car lamp shadow tiles, AO passes,
reflection faces, world, OSD), sorted by cost, with a 120-frame average,
minimum and maximum, the CPU time of renderer phases (collection, prop
batches, lamp selection, sun/vehicle/lamp shadows, fixture shadows, AO,
reflections, submission), draws, primitives, instances, batches, texture and
render-target memory; **Freeze**, **Copy to clipboard** and **Log** take a
snapshot. **Log** also appends it to `perf/renderer_debug_YYYYMMDD_HHMMSS.txt`
next to `slrr_host.exe` (for example `build/Release/perf/`); the menu shows
the path. **Passes** and **Budgets and quality** are debug overrides that are
not saved: AO, each sun cascade, shadow caching, vehicle and character
casters, garage fixture shadows, street lamp lighting and shadows, car lamp
tiles, reflections, sky, clouds, fog, MSAA, anisotropic filtering, map props,
vehicles, characters and the OSD; lamp count and distance, shadowed lamps, car
lamp tiles, shadow tile sizes, cascade radius scale, AO resolution,
reflection faces per frame, map prop LOD bias, forcing the highest prop LOD,
and the far size cull (4 px by default). **Buffers** shows the lamp/fixture shadow atlas,
the sun cascade atlas and the AO buffer. **Options (saved)** holds the saved
Enhanced graphics options as before.

`--perf-log` prints one `[perf]` line per complete measurement window and
writes a CSV row. The final `phase` column distinguishes ordinary play,
map entry and settling (`session`) from the measured drive (`drive`).
At drive time zero the profiler drops any partial session window, resets
the second counter and starts timing immediately. Completed session rows
stay in the file. For a fixed-step drive, second 1 covers frames 1 through
60, second 2 covers 61 through 120, and so on. Session and
`--bench-realtime` windows close on the first frame boundary after at
least one wall-clock second. A partial window at exit produces no row.

For a windowed drive, `--bench-shots DIR` creates the directory and
captures the first frame of the drive, then every ten seconds (`t00.tga`,
`t10.tga`, …). With `--bench-shot-every S` set to another interval, the
filenames use the shot number. For example, a four-second drive with
`--bench-shot-every 2` writes `t000.tga`, `t001.tga` and `t002.tga`,
including the final frame. A directory creation, readback or file write
failure returns exit code 13. The host checks pending images after the
renderer closes and reports the first missing file.

Crash bench (#570): `--bench-crash head|offset|tbone|rear` puts a second car on the map once the drive starts and launches the cars into each other at `--crash-kph` (50): head-on 40 m apart (offset: 0.9 m aside, or `--crash-aside m`), or the player into the other one parked across its path (tbone; `--crash-aside m` moves it along its length, so the hit lands that far from its middle) or ahead facing the same way (rear), 30 m ahead. `--crash-car pack:id` picks the other car (else the `--spawn-car` model). `--bench-crash wall` (#574) launches the player alone into Flat Test's container wall from `--crash-at x,z` (default 25 m before its east end). Nobody drives; `[crash]` lines give both cars' speed, wheels on the ground and installed parts every 0.1 s. Use it on Flat Test (`--bench-map Flat`). The run writes `save/game/options` on exit like a normal session.
The CSV's `interpolation_ms` field measures render-pose publication inside Physics, not downstream pose readers or scene-cache work. Do not add it to the inclusive Physics total.
During a drive, `[bench]` reports speed, rpm and gear every 0.1 simulated
seconds. The solver reads zero speed for a replayed car because the
recording sets its pose directly. Compare the `[fingerprint]` lines
instead. Every simulated second they report the number of top-level cars,
including hidden traffic, the hidden count, impacts since the start and
a hash of the car poses rounded to centimetres and 0.01 radians (#772).

By default a benchmark or `--auto-cmd demo` uses a frame clock
(`include/slrr/host_clock.hpp`). It advances 1/60 s per frame from the
first script, including frames during loading and script waits. Script
sleeps, GameType timers, `System.currentTime`, loading plates and traffic
occlusion use this clock. Script threads yield after a fixed number of
interpreter checkpoints. The host visits cars in creation order and ignores
keyboard, mouse and gamepad input. Alt+F4 still closes the window.
`--bench-realtime` disables the frame lock. Its telemetry uses the first
observation in each tenth of a second and its fingerprints use the first
in each second. The timestamp labels the start of the interval. A long
frame can skip an interval entirely. The log leaves that gap empty.

Use the same build, game data, settings and `--seed` to check repeatability.
Across builds, check the fingerprints even with the same seed. In the
[Windows and Linux comparisons](../world/notes.md#recorded-drives-55)
the reference recording matched for its full length and the AI race
began to differ at six seconds.

The `[bench] drive start` line gives the starting clock. On a map without
ground props the drive starts once the car has rested on all its wheels
for five seconds. This applies to add-on drag strips such as Drag_Track,
which left the game data in #765.

**World** sets the game clock and the weather. Select a visible vehicle or a preview in **Vehicle**, or use **Freeze
telemetry** to hold a sample. **Tuning** changes tyre parameters and
simulation speed live. **Renderer** has visual toggles. **Section** shows
VM statistics and lets you opt into editing numeric fields of the active
script object. **OSD** and **Input** show interface and controller state.
Debug tuning and render settings last for the current session.

Use **Game Options** for transmission, distance units, GPS mode, damage difficulty and driver assists. **Advanced Game Options** adjusts cockpit motion from steering, speed and acceleration. **Sound Options** controls the three audio volumes. The game restores these values from `save/game/options` at startup.

In the garage, **right-click and drag**, the **arrow keys**, and the **scroll wheel** control the camera. From the garage, enter the **Test Track** to drive with your keyboard or SDL3 peripherals. Connect wheels, separate pedals and shifters before opening the control options, then bind each device's axes/buttons there. Reopen the options after adding a new device. The primary gamepad retains the existing default driving controls and saved `XInput Gamepad` profile name; it is now polled through SDL3. **Escape** skips the intros.

You can also set the game path with `$env:SLRR_GAME_ROOT`. The `--root` option takes priority. Without either, the host looks for `data/game`, then `game`, `../game` and `../../game`, first from the working directory and then from the executable's folder. Started with no arguments (a double-click on `slrr_host.exe` or a plain shortcut), it runs as `--game --window`. Run `slrr_host.exe --help` for all options.

Every Java VM collection prints a `[gc]` line with its pause split into roots and trace (both marking passes), finalizer discovery, finalizer calls and sweep milliseconds. Set `$env:SLRR_GC_STATS = "1"` to add `[gc-stats]` lines (finalizer time per class, the most freed classes and strings) and `[gc-roots]` lines (time per root provider). Set `$env:SLRR_THREAD_STATS = "1"` to log every script thread slice over 2 ms with the thread's name and priority. See [scripting/vm-gc.md](../scripting/vm-gc.md).

Set `$env:SLRR_CRASH_DUMP` to a file path to write a minidump there when the game faults (#689): heap corruption and stack overruns as soon as they are raised, other exceptions only when nothing handles them. It works without a debugger, which matters for races that stop showing under cdb. Open the dump with `cdb -z <file>`; link the build with `/MAP` (`-DCMAKE_EXE_LINKER_FLAGS_RELEASE="/INCREMENTAL:NO /MAP"`) to turn its `slrr_host+0x...` offsets into function names.

Cars out in the world drive through a gusty wind: by default a 4 m/s breeze, as a weather report measures it at 10 m height, blowing towards 60° from +Z towards +X. `--wind M/S[,HEADING]` changes it, and `--wind 0` gives calm air, for example to compare bench runs.

## Outline fonts


The text renderer prefers `frontend/fonts/<stem>.ttf`, then `.otf`, in the game
root. Bake the nine stock text fonts from your own installation once (Python
3.10+; these packages are conversion tools, not engine/build dependencies):

```powershell
py -m pip install Pillow fonttools
py scripts/bake_slrr_fonts.py --root data/game
```

The converter traces the white glyph fill at quarter-pixel coverage resolution,
strips baked black effects, and preserves the SCX byte mapping, advances and bearings. It produces real TrueType
outlines, not embedded bitmap strikes. It does not recreate the original design
curves: contours are traced from the available pixels. Generated fonts remain in
your game copy; original game assets are not distributed in this repository.
Missing/invalid outline fonts fall back to the stock SCX/atlas path, so existing
installs and mods still work. Symbol-pointer icons and vehicle-instrument atlases
keep their authored bitmap resources. Restart after replacing a font.

TTF (TrueType outlines) and OTF (CFF outlines) share one SDF text shader with
independent outline and drop-shadow colours/options. Stock SL/SLII fonts default to
a black outline and shadow; other fonts default to plain fill. Engine callers
can override a line with `slrr_text_set_effects`: outline width 0–2 pixels, shadow
X/Y offsets −3–3 pixels, and ARGB effect colours (alpha zero disables an effect).
These are engine-side text options, not new Java natives or saved game settings.
Legacy bitmap fonts keep their authored effects. Text remains byte-indexed,
without Unicode shaping or kerning. Replacement fonts are trusted local assets;
the bundled stb font parser is not a sandbox for untrusted font files.

Font regressions, after baking and building:

```powershell
py tests/test_bake_slrr_fonts.py
py tests/test_bake_slrr_fonts.py --write-otf build/font-fixtures/test.otf
powershell -File scripts/run_save_io_tests.ps1 -Suite outline_font
powershell -File scripts/run_save_io_tests.ps1 -Suite osd_text_batch
```
