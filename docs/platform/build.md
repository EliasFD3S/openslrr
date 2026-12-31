# Build system: issue notes

CMake and generated-header notes, moved from the knowledge base. Build
instructions are in the [README](../../README.md); build-speed edge cases
in [AGENTS.md](../../AGENTS.md#build-speed-and-its-edge-cases).

## Desktop portability (#55)

The host originally depended on Win32 for the window, scan codes, stackful
script threads and file replacement. Non-Windows paths lacked working window
handles and the build rejected them. See the [rendering notes](../rendering/backend.md#native-desktop-windows-and-shaders-55)
for the renderer and [script runtime](../scripting/runtime.md#threads) for scheduling.

Windows uses MSVC and native Win32 windows on x64 and ARM64. Linux and macOS
use SDL3 for video, input, cursor and clipboard on the host thread. The two
Unix targets use Boost.Context for script continuations. Mac builds use
Boost.Charconv for locale-independent floating input on deployment targets
where libc++ does not provide it. Build flags, system libraries and generated
shaders are scoped to the target platform. `slrr_runtime` shares the same
objects between the host and the game-independent CTest executables.

The game uses mixed-case Windows paths. `game_path` resolves existing
components on case-sensitive volumes, accepts either slash and preserves
the spelling of new filenames. The script file natives verify containment
after resolution. Unix save and class writes use a temporary sibling,
flush the file and publish with `rename`. Native Windows publishing keeps
`MoveFileExW`. The setup command creates a separate copy of the user's data.

The macOS build can target `arm64;x86_64` in a single invocation. The
combined Boost.Context assembly selects its implementation for each CPU.
Only the host runs the shader compiler. Its private dependencies build
for that CPU, while libraries shared with the engine keep both slices.
CI verifies both slices in all three installed programs and runs the Intel
tests. The scripts use an explicit null backend for `--headless-frames`.
A modal wait used to pump frames forever in a headless run. The frame limit
now counts nested frames, and duplicate-class errors use stderr without
opening a native dialog in that mode. The test compiles a timer that calls
`Object.wait()` with no input, then verifies a two-frame exit.

The C++ library in Xcode 16.4 lacks `std::jthread` and `std::stop_token`.
The job pool, physics, loading and pedestrian workers now share
[WorkerThread](../../include/slrr/worker_thread.hpp). Each stop request
sets the flag under the same mutex used by the condition variable and
wakes idle or timed waits before joining. The job-system suite exercises
shutdown after worker-vector growth, including repeated stop requests.

Linux with libc++ 18 lacks floating-point `std::from_chars` and
`std::atomic_ref`. macOS targets before 13.3 lack floating-point `std::to_chars`.
CMake checks both conversions on Linux and selects Boost.Charconv when
needed. The macOS build uses Boost.Charconv for both. The save writer checks
the fixed spelling when Boost would emit an exponent. A round-trip test
covers 2,560 bit patterns across all float exponents. [AtomicRef](../../include/slrr/atomic_ref.hpp) uses the C++20
implementation where available and compiler atomics on the same integer
fields otherwise. The fallback keeps the GC and scene worker memory orders
and has been exercised on ARM64 with Clang 18.

Clang with libstdc++ 13 instantiated the save parser's recursive vector of
pairs while `Json` was still incomplete. Defining the constructor after the
type fixes compilation without changing the save format. The Linux engine
suite also runs with Clang's undefined behavior sanitizer enabled.

On Linux SDL_mixer cached position-independent code after the engine and
SDL targets were created. Reconfiguring changed the compiler flags and
triggered over 500 build steps on Ubuntu 22.04. CMake now sets that default
before creating any targets. The dependency-path test compares compiler
commands for SDL and the engine across two configurations.

The Ubuntu 24.04 binaries required glibc 2.38 and GLIBCXX_3.4.31. On Ubuntu
22.04 and Debian 12 they failed before entering the host. The Ubuntu 22.04
build uses glibc 2.35. Its ARM64 package completed the Vulkan startup and
save checks as an unprivileged user on Debian 12 and Fedora 43. On cold Mesa 23 caches
the shadow suite spent 139 seconds compiling and running shaders. The
Linux timeout for that suite includes extra time for slower machines.

Validation includes Metal on Apple Silicon and Vulkan on Linux ARM64 with
X11 and Wayland, a synthesized classpath and movie, game-path and save
round trips, suspension and cancellation of native calls, and physics tests.

With a patched 2.2.1 MWM copy, Windows x64 and Linux x64 (WSL2) booted
the game, opened an empty career garage and completed the scripted demo.
Each host ran the same ten-second seed-42 Baiern drive in Valo City
three times with the physics thread and once with `--physics-inline`.
All eight drives matched through five seconds, with 21 cars, 58.95 km/h
and fingerprint `f15dbe82434cc2bf` at t=5 s. After the collision, samples
at t=6, 9 and 10 s varied, including between runs on the same host.
The final speed ranged from 1.39 to 1.40 km/h. Windows hardware Vulkan
and Linux software Vulkan both rendered the HUD and the city. On Windows,
SDL_mixer opened WASAPI and streamed all four music sets with playback
muted. These short drives do not establish full career compatibility or
cross-platform physics determinism.

### Unattended game startup (#55)

`--auto-new` sent the interactive New Career command before the input
pump existed. The name dialog returned without a response and the host
exited with code 10. The shortcut now initializes the player's garage
with `GameLogic.loadDefaults` and applies the requested name after the
script sets up its default portrait. It retains the main menu as the
garage's return section and skips the immediate career save. The normal
interactive button still runs the Java dialogs.

The career loader can succeed with no active car. Starting a driving
benchmark then bypassed the garage checks, let the map autosave and
failed in `City.startNightRace`. The host now rejects that combination
before entering the map. Both systems opened the garage and rejected
the direct drive with status 12. The copied profile files were unchanged
after rejection.

A separate test fixture initialized a new career and installed an
80-part stock Baiern, then let the game's scripts save it. Windows
loaded the Linux files through a mixed-case path and entered Valo City.
Linux loaded the Windows autosave and repeated the drive. Both runs
acknowledged one first-visit notice, completed four seconds in 364
frames at 52.37 km/h and left the career and vehicle files byte-identical
to the originals. See the [map entry notes](../scripting/notes.md#map-entry-during-a-timed-drive-55)
and [stock paint check](../vehicles/notes.md#stock-body-colour-after-a-save-and-reload-55).

### Private test programs (#55)

GCC 15 exposed a missing `<algorithm>` include in the car selector test.
The test programs now include the algorithms they use. The race brain
test reads its starting point through `game_path` because MWM spells the
folder `ROC_track` and the script uses `ROC_Track`. Tests with temporary
VM roots share the code for copying classes, including mixed-case extensions.

All 25 stock-data programs listed under `game_test_programs` or built
with a separate `--synthetic` mode passed when run directly on Windows
and Linux x64 with a patched MWM copy. The optional Tsukuba check in
`map_props` skipped because that pack was absent. The font check used
locally baked TTFs and the generated CFF fixture. The sway bar comparison
also used an unpatched copy.

Windows builds with a standalone CMake installation no longer need the
Visual Studio CMake extension to run the version and dependency tests.
The test helper tries the bundled executable, then CMake on `PATH`.
The font tests now use the native spelling of the protected game path
and isolate the missing-dependencies probe from `PYTHONPATH`.

### Windows on Arm

The original Windows guard rejected ARM64. The save test runner also
linked x64 libraries regardless of the generated project. The host now
accepts the native MSVC ARM64 target, and the runner reads the Release
platform from the Visual Studio project. The branch helper uses a separate
ARM64 build directory and the shared shader compiler cache includes the
target architecture. Use a matching Vulkan driver for rendering.
The test workflow checks the loader and driver architectures before
enabling SwiftShader because Windows on Arm can have x64 apps installed.

Windows 11 ARM64 with Visual Studio 2026 and Windows x64 with Visual Studio
2022 both passed 77 engine tests using SwiftShader, the separate save test
and the installed engine check. The incremental build fixtures run with
Ninja, NMake and Visual Studio. They query the installed CMake generators
because Visual Studio 2026 reports its product line as `18`. Converting
that field directly into a year produced an invalid generator name.
Windowed play on a physical ARM64 device still needs testing.

### Windows patch installation

The Windows branch helper copied only folders. It could report success
while the game still used the original sound, parts and particle indexes.
The helper now includes root RPKs in the same backup, copy and verification
process as nested files. The PowerShell fixture checks the replacement and
the backup of an existing index, the manifest, saves and excluded README.

### Installation layouts

The default install places the host in `bin/`. Portable components initially
also wrote a duplicate host, README and LICENSE to the prefix root, which
could overwrite files in a shared prefix. The portable rules are now
`EXCLUDE_FROM_ALL`. Select `--component engine` to get the self-contained
folder. CI installs each layout into a separate directory, runs the hosts
and checks that only the portable layout gets the top-level files.

## Version metadata before compilation on every generator (#103)

CMakeLists.txt now defines slrr_version as an always-run custom target whose
byproduct is generated/slrr_version.h. slrr_host depends on that target, and
src/boot/boot.cpp explicitly lists the header as OBJECT_DEPENDS.
The old TARGET PRE_BUILD command behaved as PRE_LINK outside Visual Studio,
so Ninja/Makefiles could compile or reuse objects with the previous version.
Configure-time generation no longer hides that ordering problem on first build.

cmake/write_version.cmake still writes only when the computed content changes:
revision count and short hash follow HEAD, and a dirty checkout adds +. The
version target is checked every build, but an unchanged header does not trigger
compilation/relinking. The window-title consumer rebuilds in the same invocation after a
Git-only metadata change. Paths passed to the generator are quoted.

Validation: tests/test_version_build.py extracts the actual production version
rule into independent Git fixtures with spaces in their paths and compiles a
small main plus a header-consuming boot function at the production source paths. It checks
initial clean build, metadata-only dirty state, new commit without C++ edits,
an unchanged rebuild (header and executable timestamps preserved), and clean
rebuild after generated outputs are removed. Ninja, NMake Makefiles and Visual
Studio 17 2022 all pass. Baseline 9df8920 fails the first dirty-metadata Ninja
rebuild, reporting the previous clean version from the boot consumer. These are
build-graph tests, not a game launch or a full Ninja build of the bgfx project.
The full game's Visual Studio Release target also builds. Native bindings and
runtime gameplay are unchanged. Evidence: assets/validation/version-order.

## CMake dependency paths and toolchain guard (#114)

CMakeLists.txt reads the resolved BGFX_DIR/BIMG_DIR definitions from the
already-added bgfx.cmake directory scope. This follows its actual choice of
explicit paths, in-tree checkouts or FetchContent sources, including custom
FETCHCONTENT_BASE_DIR and FETCHCONTENT_SOURCE_DIR overrides. It does not infer
source paths from the host build directory or overwrite cache preferences.
ImGui sources, shader includes and bimg third-party headers now use the same
checkout as the corresponding libraries. A missing resolved directory fails
configuration with a direct diagnostic.

Windows requires MSVC targeting x64 or ARM64. The other desktop targets
are 64-bit Linux and macOS. Run `python3 tests/test_cmake_dependency_paths.py
--build-dir build` after configuring the project. Its nine guard tests model
CMake input variables. Five more configure the real project offline with
default and custom caches, source overrides, in-tree dependencies and relative
paths. They check the resolved include and source paths in the generated
projects. Fixtures and logs stay under the specified build directory.

## Shared shaderc key scoped to bgfx.cmake's own files (#721)

Cause: the `SLRR_TOOLS_CACHE_DIR` key ran `git rev-parse HEAD`, `git diff HEAD`
and `git ls-files --others` in the local bgfx.cmake wrapper folder. That folder is
usually a plain copy ignored by OpenSLRR's `.gitignore` (worktrees reach it
through a junction), not its own repository, so git answered for the whole
OpenSLRR checkout. Every commit or edit anywhere gave a new `shaderc-<key>` and
a 13-minute shaderc build; the cache had collected 14 keys by 2026-12-05.

Fix: `CMakeLists.txt` hashes every file in the selected bgfx.cmake wrapper (path
and SHA-256, sorted), leaving out `.git` and any in-tree bgfx, bimg or bx
checkout. bgfx, bimg and bx keep their git revision and diff keys. The key is
computed at configure time; bgfx.cmake's CMake files are configure
dependencies, so editing them reconfigures.

Validation (configure only, Visual Studio 17 2022): an uncommitted edit and a
commit to `README.md` kept the key `shaderc-7c688df6ef26a28c`; a copy of
bgfx.cmake with the same content gave the same key, and appending a line to
its shaderc CMake file gave `shaderc-edf93394e933719a`.
