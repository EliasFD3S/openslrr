<div align="center">

<img src="assets/branding/open-slrr.png" alt="Open SLRR" width="600">

**Rebuild the engine. Return to the garage.**

A C++20 reimplementation of the *Street Legal Racing: Redline* engine that runs the original game's scripts, cars and resources.

[![Stars](https://img.shields.io/github/stars/antomys/openslrr?style=flat-square&color=yellow)](https://github.com/antomys/openslrr/stargazers)
[![Forks](https://img.shields.io/github/forks/antomys/openslrr?style=flat-square&color=blue)](https://github.com/antomys/openslrr/network/members)
[![License](https://img.shields.io/github/license/antomys/openslrr?style=flat-square)](LICENSE)
<br>
![Status](https://img.shields.io/badge/status-in_development-8b5cf6?style=flat-square)
![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20%7C%20macOS-0078d4?style=flat-square)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599c?style=flat-square)
![Reference](https://img.shields.io/badge/reference-SLRR_2.2.1_MWM-c0c0c0?style=flat-square)

[**Documentation**](docs/README.md) · [Features](#features) · [Progress](#progress) · [Quick start](#quick-start) · [Build](#build) · [Run](#run) · [Credits](#sources-and-credits)

</div>


OpenSLRR targets Windows, Linux and macOS on x64 and ARM64. The engine is in development.
Use a separate, writable copy of SLRR 2.2.1 MWM with the matching OpenSLRR
patch. The original game data is distributed separately. CI uses synthetic
fixtures. The [local integration tests](docs/platform/build-and-run.md#regression-tests)
also exercise installed game data. Full gameplay compatibility is still
being tested.

---

## Features

- **Runs the stock game** — menus, career dialogs, catalog, showrooms and track selection come straight from your SLRR scripts
- **Drive on the Test Track** — assemble a car in the garage, then drive with keyboard or SDL3 wheels, pedals and shifters, with chase and cockpit cameras, instruments and GPS
- **Full script VM** — TUFA classes, cooperative fibers, garbage collection and an embedded `compileAll` compiler
- **Native rendering** — bgfx with Metal on macOS and Vulkan on Linux and Windows. Includes shadows, environment reflections, skydomes and sun flares.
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
| Script scheduling | ✅ Cooperative Win32 fibers or Boost.Context stacks with run/sleep/wait, isAlive, stop, suspend/resume, and frame budgets. GameType callback lists and notification routing. See [scripting/runtime.md](docs/scripting/runtime.md) |
| VM memory | ✅ Mark/sweep garbage collection, pin/unpin and finalizers; conservative native roots. See [scripting/vm-gc.md](docs/scripting/vm-gc.md) |
| Resources | ✅ RPK packs, SCX models, DDS mipmaps, PTX textures and CFG configurations. Packs, meshes, map objects and textures load on every CPU core |
| Rendering | ✅ Metal on macOS, Vulkan on Windows and Linux (OpenSLRR's bgfx fork: pooled GPU memory, offscreen views recorded on worker threads, DXGI presentation on Windows), skydomes, sun flares, environment reflections, car shadow maps and multilayer track materials. See [rendering/backend.md](docs/rendering/backend.md) |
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

| Download | Graphics | Window and input |
| --- | --- | --- |
| `OpenSLRR-windows-x64` or `OpenSLRR-windows-arm64` | Native Vulkan 1.1 driver | Win32, SDL3 peripherals |
| `OpenSLRR-linux-x64` or `OpenSLRR-linux-arm64` | Vulkan 1.1 driver | SDL3 on X11 or Wayland |
| `OpenSLRR-macos-universal` | Metal | SDL3 on Apple Silicon or Intel |

1. Sign in to GitHub and open a successful run under **Actions → CI** in this repository. Download the artifact for your machine. Extract the ZIP, then the `.tar.gz` inside it on Linux or macOS with `tar -xzf OpenSLRR-<platform>.tar.gz`. You can also [build from source](#build).
2. If you already have a writable game folder prepared for the same revision, skip to [Run](#run). Otherwise download the source at the commit listed in the package’s `REVISION` file. Use `slrr_host --version` to check the running build. You need its `patch` folder, Python 3.9+ and your own **SLRR 2.2.1 MWM** installation.
3. From the extracted engine folder, create a **new** game directory. Replace the two example source paths below with yours. On Windows use `py -3` in place of `python3`.

```sh
python3 prepare_game.py "/path/to/SLRR" "game" --patch "/path/to/openslrr/patch"
```

The setup command copies the game and saves, applies the patch, and handles scripts that moved to new folders. It refuses to overwrite a destination, follow links inside either tree, or leave conflicting game classes. Add `--check` to check the layout without copying. Allow enough disk space for a second installation. Keep your original saves backed up.

## Run

From the engine folder on Linux or macOS, run

```sh
./slrr_host --game --window --root "game"
```

From PowerShell on Windows, run

```powershell
.\slrr_host.exe --game --window --root "game"
```

The executable also starts the game with no arguments when the data is in `game/` beside it. An explicit `--root` takes precedence over `SLRR_GAME_ROOT` and automatic discovery. A valid root contains `system/Scripts/lang/System.class`. For quick checks without game files, run `./slrr_host --probe-pacejka --probe-dyno` or `./physics_lab --hz 1000`.

To check the whole engine package before setup, run the following command from a writable engine folder with CMake 3.21 or newer. It compiles temporary scripts, starts a game section and loads a save in a second process. It also opens and closes a game window. On a headless machine omit `-DWINDOW=ON`. This check uses a dummy audio device and leaves your game folder alone.

```sh
cmake -DWINDOW=ON -P check_engine.cmake
```

On Windows, install the Microsoft Visual C++ Redistributable for your engine architecture if runtime DLLs are missing. The native Windows ARM64 build needs an ARM64 Vulkan driver for windowed play. The Linux packages are built on Ubuntu 22.04 with glibc 2.35. Build locally for distributions with older system libraries. The macOS packages target macOS 12 or newer and use ad hoc signatures for local testing. They have no Apple notarization. Original Cinepak movies with PCM audio use the built-in decoder on every desktop. Additional video codecs through VLC or Windows are specific to Windows.

## Build

### Requirements

Use a 64-bit C++20 toolchain, CMake 3.21+, Git and an internet connection for the first configure. CMake downloads pinned versions of the graphics, audio and input dependencies. The first build also builds the shader compiler. Use the same checkout for the engine and `patch/`.

```sh
git clone https://github.com/antomys/openslrr.git
cd openslrr
```

While [the desktop port PR](https://github.com/antomys/openslrr/pull/2) is open, run `git switch feature/55-cross-platform-support` in the new clone before building. After the PR merges, build from `main`.

**Linux** — install your GPU's Vulkan driver and the build dependencies. On Ubuntu 22.04 or 24.04, run

```sh
sudo apt-get update
sudo apt-get install -y build-essential cmake ninja-build pkg-config libboost-context-dev \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev \
  libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev libasound2-dev \
  libpulse-dev libudev-dev libgl1-mesa-dev libvulkan-dev libxtst-dev libxkbcommon-x11-dev \
  libdrm-dev libgbm-dev libegl-dev libusb-1.0-0-dev
```

**macOS** — install Xcode with the macOS SDK, CMake and Ninja. With Homebrew, run `brew install cmake ninja`. Boost.Context and Boost.Charconv build from pinned source by default. To include Intel and Apple Silicon in the same binary, configure a new build directory with `'-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64' -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0`.

### Linux and macOS

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
python3 scripts/prepare_game.py "/path/to/SLRR" data/game
./build/slrr_host --game --window --root data/game
```

### Windows

Install Visual Studio with the **Desktop development with C++** workload, MSVC and the Windows SDK. Use CMake 3.21+ for [Visual Studio 2022](https://cmake.org/cmake/help/latest/generator/Visual%20Studio%2017%202022.html) or 4.2+ for [Visual Studio 2026](https://cmake.org/cmake/help/latest/generator/Visual%20Studio%2018%202026.html).

The PowerShell example targets x64. On Windows on Arm, install the ARM64 C++ tools and replace `-A x64` with `-A ARM64`. Use a fresh build directory when changing architectures.

```powershell
cmake -S . -B build -A x64 -DBUILD_TESTING=ON -DSLRR_COMPILE_JOBS=2
cmake --build build --config Release --parallel 3
ctest --test-dir build -C Release --output-on-failure
py -3 scripts/prepare_game.py "D:\Games\SLRR" data/game
.\build\Release\slrr_host.exe --game --window --root data/game
```

The tests compile a synthetic game folder and boot the engine without a display. For the same diagnostic with your own **writable copy**, run `./slrr_host --game --headless-frames 8 --root game`. This executes game scripts and can write options and saves. The frame limit does not impose a time limit on scripts. A missing Init class stops startup with exit code 4.

With an unpatched 2.2.1 MWM installation you can also [run the private game tests](docs/platform/build-and-run.md#private-game-tests). The `check_game_data`, `check_game_drive` and `check_game_desktop` targets use disposable copies.

On a machine with a working display and graphics driver, add `-DSLRR_GPU_TESTS=ON` at configure time to also check windowed boot, input, shader programs, mesh caching and rendered pixels. A default CMake install places `slrr_host` under `bin/`. To stage a portable engine folder, run `cmake --install build --config Release --component engine --prefix engine`. The staged folder contains the host, compiler, Physics Lab, setup helper, self-check and notices. Supply the matching patch and your game separately.

#### Faster builds

- Use `--parallel` to control the build jobs. MSVC also accepts `-DSLRR_COMPILE_JOBS=<n>` to cap compiler processes per project.
- Set `SLRR_TOOLS_CACHE_DIR` to share a Release build of `shaderc` across checkouts. This mode uses Git source revisions for the cache key.
- See [Building and running in detail](docs/platform/build-and-run.md) for offline dependencies, diagnostics and the Windows branch helper.

### Controls

| Input | Action |
|-------|--------|
| **Ctrl+F12** | Toggle the ImGui debug panel |
| **Escape** | Skip the intros |
| **Right-drag**, **arrow keys**, **scroll wheel** | Garage camera |
| Keyboard / SDL3 peripherals | Drive on the Test Track — connect wheels, pedals and shifters before opening the control options, then bind them there |

Game, advanced game and sound settings are saved to `save/game/options` and restored at startup.

On Windows, if the window or an overlay misbehaves with your driver, `$env:BGFX_VK_PRESENT = "native"` presents through the Vulkan swap chain instead of DXGI, and `$env:BGFX_VK_RECORD_THREADS = "0"` records every view on bgfx's render thread. The log prints `[bgfx] present: DXGI flip model` when DXGI is used, and nothing about presentation otherwise.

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
├── patch/            # Matching scripts, configuration and resource updates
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

Open pull requests from a branch of `antomys/openslrr` into `main` in the same fork. When reporting a problem, include your game version, launch command, expected behavior and actual result, plus console output and a screenshot if useful. If you use a mod, name it and check whether the issue also occurs with the reference game data.

---

## License

OpenSLRR is distributed under [GPL-3.0-only](LICENSE). See [NOTICE.md](NOTICE.md) for earlier code and game data. Third-party components retain their respective licenses and copyright notices, including the vendored [SLRR script compiler](third_party/slrrc/LICENSE). Original SLRR game assets and scripts are not covered by this license.

---

<div align="center">

If this project helped you, consider leaving a ⭐

</div>
