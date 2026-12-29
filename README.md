<div align="center">

<img src="assets/branding/open-slrr.png" alt="Open SLRR" width="600">

**Rebuild the engine. Return to the garage.**

A C++20 reimplementation of the *Street Legal Racing: Redline* engine that runs the original game's scripts, cars and resources.

[![Stars](https://img.shields.io/github/stars/EliasFD3S/openslrr?style=flat-square&color=yellow)](https://github.com/EliasFD3S/openslrr/stargazers)
[![Forks](https://img.shields.io/github/forks/EliasFD3S/openslrr?style=flat-square&color=blue)](https://github.com/EliasFD3S/openslrr/network/members)
[![License](https://img.shields.io/github/license/EliasFD3S/openslrr?style=flat-square)](LICENSE)
<br>
![Status](https://img.shields.io/badge/status-in_development-8b5cf6?style=flat-square)
![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20macOS-0078d4?style=flat-square)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599c?style=flat-square)
![Reference](https://img.shields.io/badge/reference-SLRR_2.2.1_MWM-c0c0c0?style=flat-square)

[**Documentation**](https://eliasfd3s.github.io/openslrr/) · [Features](#features) · [Progress](#progress) · [Quick start](#quick-start) · [Build](#build) · [Run](#run) · [Credits](#sources-and-credits)

</div>


This fork targets Windows x64, Linux and macOS. It is an engine in development.
Use a separate, writable copy of SLRR 2.2.1 MWM with the matching OpenSLRR
patch. The original game data is distributed separately. Engine tests use
synthetic fixtures and do not establish full gameplay compatibility.

---

## Features

- **Runs the stock game** — menus, career dialogs, catalog, showrooms and track selection come straight from your SLRR scripts
- **Drive on the Test Track** — assemble a car in the garage, then drive with keyboard or SDL3 wheels, pedals and shifters, with chase and cockpit cameras, instruments and GPS
- **Full script VM** — TUFA classes, cooperative fibers, garbage collection and an embedded `compileAll` compiler
- **Modern renderer** — bgfx/Vulkan with shadow maps, environment reflections, skydomes and sun flares; offscreen views are recorded on several threads and, on Windows, frames are presented through DXGI so the Xbox Game Bar and other overlays work
- **Open audio stack** — effects, music playlists and stock Cinepak FMV mixed with SDL3_mixer; no proprietary SDK needed
- **Built-in diagnostics** — ImGui debug overlay (**Ctrl+F12**), repeatable benchmark drives and per-frame performance logs

> [!IMPORTANT]
> Original game data is **required and not included**. The reference version is **SLRR 2.2.1 MWM**; other versions and mods are not guaranteed to work.
> This is an independent project, unaffiliated with the original game's developers or publishers.

The city, traffic and the full career loop are still in development.

---

## Progress

Milestones describe existing functionality, not a percentage of the game completed.

**Development videos:** [Video 1](https://www.youtube.com/watch?v=g7GCU0DrdKI) · [Video 2](https://www.youtube.com/watch?v=4pkLV2srGMs)

### Status by area

| Area | Current state |
| --- | --- |
| Scripts | ✅ TUFA classes and TREE programs, inheritance, Java and native calls; embedded C++ compileAll supports multiple classes per source container. See [scripting/compiler.md](docs/scripting/compiler.md) |
| Script scheduling | ✅ Cooperative Windows fiber stacks; real run/sleep/wait, isAlive, stop, suspend/resume, and frame budgets. GameType callback lists and notification routing. See [scripting/runtime.md](docs/scripting/runtime.md) |
| VM memory | ✅ Mark/sweep garbage collection, pin/unpin and finalizers; conservative native roots. See [scripting/vm-gc.md](docs/scripting/vm-gc.md) |
| Resources | ✅ RPK packs, SCX models, DDS mipmaps, PTX textures and CFG configurations. Packs, meshes, map objects and textures load on every CPU core |
| Rendering | ✅ bgfx/Vulkan (OpenSLRR's bgfx fork: pooled GPU memory, offscreen views recorded on worker threads, DXGI presentation on Windows), skydomes, sun flares, environment reflections, car shadow maps and multilayer track materials. See [rendering/backend.md](docs/rendering/backend.md) |
| Interface | ✅ Menus, career dialogs, catalog, car showroom, track selection, and paint inventory |
| Cars | ✅ Assembly from scripts and CFG files; reference Baiern with 76 parts. Showroom camera orbit, vehicle information, powertrain layout, gear ratios and dyno calculations |
| Workshop | ✅ Point at a part to read its name, hide the body or the engine, open panels with interpolated motion and adjust tunable parts. Remove or fit attached assemblies, and drag inventory parts onto Repair/Sell. Detached suspension parts regain their rest pose in the inventory |
| Physics | ⏳ Fixed-step chassis, suspension and tyre contacts, differential lock, impact deformation and panel detachment. Handling and damage still need comparison with the original |
| Audio and video | ✅ Effects, loops, stock Cinepak FMV audio and four streamed music playlists mixed with SDL3_mixer. Repeated effects and menu sounds have separate overlap limits |
| Options | ✅ Game, Advanced Game and audio settings use `save/game/options`, writing JSON while still reading legacy SDAT saves. The patched OptionsDialog has a pedestrian density slider from 0.5 to 1.5 (an old saved value below 0.5 returns to 1.5), video presets and an advanced video page (#377). Traffic density is saved while its simulation is pending |
| Driving | ⏳ Test Track driving with engine SFX tables, keyboard and SDL3 peripherals, stock and CFG-defined instruments, and GPS. Acceleration has been compared with stock Nonus and Einvagen telemetry, with differences remaining |
| World and career | ⏳ City, traffic and complete career flow; vehicle purchase/save/load still need end-to-end validation |

The [roadmap](docs/scripting/natives.md#roadmap) tracks the next steps for driving, collision and damage, navigation, garage actions and platform support.

### Native bindings

![Native bindings by family: with a body, no-op, or missing](assets/progress/native-coverage.svg)

<!-- native-coverage:start (generated by scripts/render_native_coverage.py) -->
**370 with a body · 3 explicit no-ops · 3 missing**, out of **376 stock natives** (26 November 2026).
The bars show **numbers of functions**, not percentages. A body can still be partial or return a fixed value; these counts do not establish full behavior or validation in game. The separately counted no-op functions are explicitly registered as `native_noop`.

| Family | With a body | No-op | Missing |
| --- | ---: | ---: | ---: |
| World | 54 | 0 | 0 |
| Language | 68 | 3 | 0 |
| Sound & scripts | 18 | 0 | 0 |
| Resources | 57 | 0 | 0 |
| Rendering | 36 | 0 | 0 |
| Files & input | 37 | 0 | 0 |
| Parts | 97 | 0 | 0 |
| Leftovers | 3 | 0 | 3 |
| **Total** | **370** | **3** | **3** |
<!-- native-coverage:end -->

<details>
<summary>What the families cover and how the counts are generated</summary>

World covers GroundRef, particles, animation and PhysicsRef; language covers `java.lang`. Resources covers GameRef, ResourceRef, RenderRef and SfxRef; rendering covers GfxEngine, Text, Camera and Viewport. Files & input includes File, FindFile, Input, Controller and MouseCursor; parts includes Part, Chassis, WheelRef, DynoData and SfxTable. Sound & scripts covers Sound, Vehicle, Painter, Navigator and GameLogic. Leftovers groups the three networking compatibility calls and the unused Welder API; it does not establish their historical origin.

The chart, the counts above and [native-coverage.json](assets/progress/native-coverage.json) are generated from the source tree: `scripts/render_native_coverage.py` matches the pinned stock table in [stock-natives.json](assets/progress/stock-natives.json) against the class, method and full descriptors (including return types) passed to `register_method` under `src/`. Only the omitted-void alias is accepted; mismatched returns and slash-form descriptors fail the audit.

After binding, removing or moving natives, run `python scripts/render_native_coverage.py` (standard library only) and commit the regenerated files; `--check` reports stale outputs or descriptor errors and `--list missing` prints the remaining signatures. See the [native audit and roadmap](docs/scripting/natives.md) for the explicit no-ops, known mocks and behavioral gaps.

</details>

<details>
<summary>Recent changes</summary>

- Added GPS tile textures and markers, sun flares, DDS mipmaps and the Test Track's separate diffuse and decal UV channels. The Invictus Racing 500 logo appears on the circuit.
- Corrected the stock instrument panel's proportions and translucent background.
- Connected gameplay options to gearbox mode, steering help, ABS, launch ASR, units, damage and cockpit movement. The stock menu selectors and sliders save their values automatically.
- Implemented cooperative script threads and scoped GC roots for suspended stacks. Java message loops, the mechanic refresher and showroom camera can now run directly.
- Added GameType notification replacement/removal, event aliases/custom handlers/one-shot delivery, and control/drive/animate registrations.
- Added an engine-owned Config instance, audio sliders, and debounced option saving, with a final save on normal shutdown.
- Effects, streamed music and stock Cinepak FMV are mixed by SDL3_mixer (#385, replacing FMOD), preserving separate volumes, bounded effects and playlist recovery. No proprietary audio SDK is needed to build. Optional VLC/Windows video-codec fallbacks keep their library-owned audio.
- Fixed `Input.createHotkey` being misrouted to Osd, slider track hit-testing, and tuning events carrying the actual slider to the part. Modal dialogs block clicks into the car behind them.
- Fixed reference casts used by tuning scripts, so mixture-ratio and similar assignments update the part instance.

Headless diagnostics cover all four music sets (muted), audio-volume save/reload and fuel-rail slider interaction through hit-testing and a modal wait. The latest tuning changes still need confirmation in normal gameplay. See [scripting/natives.md](docs/scripting/natives.md#rendering-sound-and-cursor-native-utilities) for implementation details and limits.

</details>

---

## Quick start

With the [requirements](#requirements) installed, build and launch any branch in one step from PowerShell:

```powershell
git clone https://github.com/EliasFD3S/openslrr.git
cd openslrr
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-run-branch.ps1 -Branch main -GameRoot 'D:\Games\SLRR'
```

Replace `main` with the branch you want and the path with your SLRR 2.2.1 MWM installation. The helper fetches the branch tip into a separate checkout under `%LOCALAPPDATA%\OpenSLRR-branch-builds`, builds Release, deploys the branch's `patch/` payload into `GameRoot` (backing up replaced files) and launches the game.

> [!WARNING]
> The helper writes into `GameRoot` and does not remove files from older patches. Use a fresh copy of the stock game, keep your saves backed up, and only build trusted branches. See [Building and running in detail](docs/platform/build-and-run.md#branch-helper) for every option and caveat.

---

## Build

### Requirements

| Requirement | Notes |
|-------------|-------|
| **Windows x64** | Non-MSVC toolchains (including MinGW), x86 and ARM64 are rejected |
| **Visual Studio 2022** | *Desktop development with C++* workload and the Windows SDK |
| **CMake 3.21+** and **Git** | Available in your terminal |
| **Vulkan 1.1 GPU driver** | Current NVIDIA, AMD and Intel drivers ship it; the renderer has no other backend |
| **SLRR 2.2.1 MWM** | An installation containing `system/Scripts/lang/System.class` |
| **Internet connection** | While preparing and first configuring dependencies |
| **VLC 3.x x64** *(optional)* | Only for non-Cinepak videos such as H.264/AAC MP4 |

### 1. Get the project

```powershell
git clone https://github.com/EliasFD3S/openslrr.git
cd openslrr

git clone https://github.com/bkaradzic/bgfx.cmake.git third_party/bgfx.cmake
git -C third_party/bgfx.cmake checkout 5ea74ee66662daef4089695846d6322da0dde94e
```

### 2. Configure and build

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target slrr_host --parallel
```

The executable is generated at `build/Release/slrr_host.exe`. The first build includes bgfx and its shader tools, so it may take a while. bgfx itself comes from OpenSLRR's fork ([EliasFD3S/bgfx](https://github.com/EliasFD3S/bgfx), branch `openslrr`), pinned by commit in `CMakeLists.txt` and fetched by CMake. SDL3 and SDL3_mixer are downloaded (hash-pinned) and linked statically — no DLLs needed.

#### Faster builds

- Every target compiles in parallel (`/MP`). Cap the `cl.exe` processes per project with `-DSLRR_COMPILE_JOBS=<n>`.
- Set `-DSLRR_TOOLS_CACHE_DIR=<dir>` (or the environment variable of that name) to build the `shaderc` shader compiler once and share it across checkouts and worktrees. See [AGENTS.md](AGENTS.md#build-speed-and-its-edge-cases) for edge cases.

Offline builds, custom dependency locations, VLC setup and the regression test suites are covered in [Building and running in detail](docs/platform/build-and-run.md).

---

## Run

```powershell
# Intros, then menus
.\build\Release\slrr_host.exe --game --root data\game --window

# Spawn the Baiern assembled from its scripts and configurations
.\build\Release\slrr_host.exe --game --spawn-car cars/racers/Baiern.rpk:0x6 --root data\game --window
```

The game path can also come from `$env:SLRR_GAME_ROOT`; `--root` takes priority. Without either, the host looks for `data/game`, then `game`, `../game` and `../../game`, first from the working directory and then from the executable's folder. Started with no arguments (a double-click on `slrr_host.exe` or a plain shortcut), it runs as `--game --window`. Run `slrr_host.exe --help` for all options.

### Controls

| Input | Action |
|-------|--------|
| **Ctrl+F12** | Toggle the ImGui debug panel |
| **Escape** | Skip the intros |
| **Right-drag**, **arrow keys**, **scroll wheel** | Garage camera |
| Keyboard / SDL3 peripherals | Drive on the Test Track — connect wheels, pedals and shifters before opening the control options, then bind them there |

Game, advanced game and sound settings are saved to `save/game/options` and restored at startup.

If the window or an overlay misbehaves with your driver, `$env:BGFX_VK_PRESENT = "native"` presents through the Vulkan swap chain instead of DXGI, and `$env:BGFX_VK_RECORD_THREADS = "0"` records every view on bgfx's render thread. The log prints `[bgfx] present: DXGI flip model` when DXGI is used, and nothing about presentation otherwise.

For benchmark drives, performance logging, the debug overlay, wind settings and outline fonts, see [Building and running in detail](docs/platform/build-and-run.md#benchmarks-and-performance).

---

## Project structure

```
.
├── src/
│   ├── jvm/          # Script VM: TUFA classes, fibers, GC
│   ├── natives/      # Native functions connecting scripts to the engine
│   ├── resources/    # RPK, SCX, DDS, PTX and CFG loading
│   ├── render/       # bgfx renderer
│   ├── ui/           # OSD, menus and dialogs
│   ├── physics/      # Chassis, suspension and tyre simulation
│   └── platform/     # Windowing, input, audio and video
├── shaders/          # bgfx shader sources
├── patch/            # Java classes shipped with the host
├── scripts/          # Build helper, coverage, benchmark and font tools
├── tests/            # Regression tests
├── docs/             # Engine contract, subsystem references and notes
├── assets/           # Branding, progress charts and validation records
└── third_party/      # bgfx.cmake, script compiler and other dependencies
```

Contributors and coding agents should start with [AGENTS.md](AGENTS.md), the [engine contract](docs/core/ENGINE_CONTRACT.md) and the [documentation index](docs/README.md). Modder documentation — natives, engine objects, and how to write a class, a scene or an OSD — is published at **[eliasfd3s.github.io/openslrr](https://eliasfd3s.github.io/openslrr/)**.

---

## Sources and credits

The project draws on community research to understand SLRR's formats and behavior. Your installation's scripts and resources supply the classes, parts and their parameters; the C++ engine reimplements the functions they expect.

| Source | Contribution |
| --- | --- |
| [SLRR-JVM-decompiler](https://github.com/nedobylskiy/SLRR-JVM-decompiler) | TUFA class format and script instructions |
| [SLRR-JVM-compiler](https://github.com/nedobylskiy/SLRR-JVM-compiler) | Writing and regenerating TUFA classes |
| [SLRR-JVM](https://github.com/nedobylskiy/SLRR-JVM) | Reference for the scripting language and native functions |
| [SLRR_rev](https://github.com/nedobylskiy/SLRR_rev) | RPK/SCX formats, configurations, materials, and physics research |
| [slrr-reverse](https://github.com/EliasFD3S/slrr-reverse) | Additional reference for native contracts, engine behavior and suspension/link research |
| [io_invo_scx](https://github.com/nonamesex/io_invo_scx) | SCX mesh structure |
| [bgfx](https://github.com/bkaradzic/bgfx) and [bgfx.cmake](https://github.com/bkaradzic/bgfx.cmake) | Graphics rendering and CMake build integration |
| [SDL3](https://github.com/libsdl-org/SDL) | Gamepad and multi-peripheral joystick input |

Physics research is being integrated gradually: listing a reference does not mean the entire original simulation has already been reproduced. Thanks to the authors of these tools and research, and to the original game's creators.

---

## Contributing

Issues and pull requests are welcome. When reporting a problem, include your game version, launch command, expected behavior and actual result, plus console output and a screenshot if useful. If you use a mod, name it and check whether the issue also occurs with the reference game data.

---

## License

OpenSLRR is distributed under [GPL-3.0-only](LICENSE). See [NOTICE.md](NOTICE.md) for earlier code and game data. Third-party components retain their respective licenses and copyright notices, including the vendored [SLRR script compiler](third_party/slrrc/LICENSE). Original SLRR game assets and scripts are not covered by this license.

---

<div align="center">

If this project helped you, consider leaving a ⭐

</div>
