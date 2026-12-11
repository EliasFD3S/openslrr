# Performance roadmap

State on `main` at `a847cf7a` (4 Dec 2026, after #711), issue #713, updated
on 6 Dec 2026 for #714, #737, #740 and #744. This document covers the whole
engine (rendering, physics, traffic, scripts, threads); the renderer's own
limitations and choices stay in [rendering/roadmap.md](../rendering/roadmap.md),
and the measurements behind each figure stay in the subsystem notes cited
next to it. Item 1 is done (#744), the Direct3D 11 removal (item 4) has
landed and item 5 is done (#772); the rest is the plan to come back to.

Every figure below comes from a cited note. Unless a row says otherwise, the
machine is Elias's: i7-13700KF (8 performance and 8 efficiency cores, 24
logical processors), RTX 4080, 2560x1440, Windows 10. The bench profiles
restrict the process with its affinity ([performance.md](../rendering/performance.md)
"Baseline on a recorded drive (#358)"):

- `all`: every logical processor;
- `p4`: four performance cores with Hyper-Threading (logical CPUs 0-7);
- `e4`: four efficiency cores (logical CPUs 16-19), which stands in for a
  low-end CPU.

## Current state

### Steady driving is not machine-bound

- **GPU.** The passes of a day replay total 3.89 ms (night 3.30 ms) with the
  saved settings ([performance.md](../rendering/performance.md) "GPU time per
  pass (#362)"). Elias in play, VSync at 144 Hz, Valo City by day: frame
  6.95 ms, GPU 4.7 ms; the submission thread spends 3.3 of its 5.3 ms waiting
  in present, so the frame is VSync-bound with CPU headroom
  ([performance.md](../rendering/performance.md) "Measurement in play (#676,
  step 2d)"). With traffic on rails the recorded drive's GPU is about 5 ms
  ([world/traffic-races.md](../world/traffic-races.md) "Traffic on rails,
  kinematic contacts (#620)").
- **CPU frame.** Career bench, all cores, frame-locked: 7.3-7.9 ms a frame by
  day and night, against 15.2-16.2 ms on `e4` (#676, step 2d).
- **Physics.** The solver runs free at 1000 Hz on its own thread
  (`src/resources/part_runtime.cpp:PhysicsWorker`, #203, #380). Player car
  alone in Valo City: 0.40 ms of physics thread per 60 Hz frame
  ([vehicles/physics-tick.md](../vehicles/physics-tick.md) "Update #380").
  Dense career traffic (15-17 physical cars a step): 0.10 ms a solver step
  and 3.4 ms of physics thread a frame with the step team, and the host no
  longer waits for it ([vehicles/notes.md](../vehicles/notes.md) "Parallel
  car steps (#627)").
- **Scripts.** Under 1 ms a frame in the city drive
  ([MILESTONES.md](MILESTONES.md) M7).

### What is left: one-off hitches, mostly at city entry

The city entry went from a first frame of 0.4-0.7 s to no frame of 100 ms or
more on all cores (three runs, #705), through #699, #701, #703, #705, #707,
#709 and #711 ([performance.md](../rendering/performance.md) from "City entry
frame (#699)" on; [world/notes.md](../world/notes.md) "Racers and police
spread at launch (#711)"). On `e4` frames of 105-178 ms remain (#705: 141,
150, 178, 105 ms; #711: worst frames 150 and 160 ms). Their parts:

| Cost | Where | Measured | Source |
| --- | --- | --- | --- |
| Creating the city's new meshes and textures | submission thread (`GPU residency`, 53 ms) and render thread after the first city submission | about 60 ms | #705 "Not fixed"; since #744 the city maps' models and prop arrays are made under the loading screen, entry frame 75-79 → 45-52 ms (all), 151-158 → 81 ms (e4) |
| First traffic tick | game thread, `Traffic/Tick` | e4 58-60 ms, all cores 27 ms | #711 |
| of which the spawns | `Traffic/Tick/Spawns` (not split further) | e4 18-28 ms | #711 "Not fixed" |
| Physics batch for the new cars | game thread, `src/resources/part_runtime.cpp:prepare_batch` | 20-30 ms | #707, #709 "Not fixed" |
| Present-wait spike in the first second of driving | submission thread | e4 140-250 ms | #676 step 2d; [rendering/roadmap.md](../rendering/roadmap.md) |

Other one-off costs, outside the city entry:

- **Garbage collection.** Done in #740: marking runs once, on the worker
  pool. Career pauses went from 11.4 ms median (15.6 worst) to 2.7 ms (3.7)
  on all cores, 19.5 to 6.3 ms on `e4`
  ([scripting/vm-gc.md](../scripting/vm-gc.md) "Parallel marking (#740)").
- **First pipelines on Vulkan.** Done in #737: a pipeline cache in memory and
  the pipelines built at load on a thread of their own; warm, 49 are built
  there and 2 at their first draw (2.2 ms)
  ([rendering/backend.md](../rendering/backend.md) "Pipelines built at load
  (#737)").
- **The police fine.** A 0.6-1.7 s frame in some bench runs is the game's
  modal dialog (`Object.wait` running nested frames), not a stall (#676,
  step 2d).

## Real limits

These are not choices: each comes from the game's design, the libraries or
the platform. Work can go around them, not remove them.

### The 1000 Hz solver is sequential in time

Each solver step starts from the state the previous one left, so steps
cannot run side by side. Only the cars within one step run in parallel: each
`sim_step_car` reads and writes its own car, and `simulate_step` merges the
outputs in car order (#627, [KNOWLEDGE_BASE.md §5.10](../core/KNOWLEDGE_BASE.md#510-threads-and-the-worker-pool)).
Car pairs, loose bodies and free bodies stay serial, about 0.1 ms a step
(#627 "Not fixed").

Measured per step with 15-17 physical cars: 0.33 ms serial (about 20 µs a
car), 0.10 ms with the caller and three helpers (#627). Every step ends on a
barrier, a thousand times a second, so the work a helper gets between two
barriers is a few cars. The default team stops at the caller and three
helpers (`src/platform/step_team.cpp:step_team_default_helpers`: a quarter
of the processors the process may use, minus the caller, one to three
helpers, none below four processors). `SLRR_PHYSICS_THREADS` overrides it,
up to 16 threads. A larger team was not measured; with a serial 0.1 ms per
step left and a few cars per helper, more threads would mostly add
synchronisation.

When the thread falls behind, the solver halves its rate down to 250 Hz and
the frame waits up to 50 ms
([ENGINE_CONTRACT.md §6](../core/ENGINE_CONTRACT.md#host-threads-and-the-worker-pool)).

### Full-physics traffic does not fit in a frame

With about 100 streamed cars all in the solver, the recorded drive ran at
40 FPS against 181 without traffic: physics waited 22 ms a frame (22.10 ms in
the table), every traffic car running the player's 1000 Hz solver
([world/traffic-races.md](../world/traffic-races.md) #620). Traffic is
kinematic since #620 (see "Physics LOD" below); full physics stays available
with `SLRR_TRAFFIC_FULL_PHYSICS=1` for the physical traffic tests.

### bgfx has one render thread

Whatever the backend, bgfx replays the submitted frame on a single render
thread, which makes every graphics API call and creates every buffer,
texture and pipeline at its first use
([KNOWLEDGE_BASE.md §5.10](../core/KNOWLEDGE_BASE.md#510-threads-and-the-worker-pool),
[rendering/backend.md](../rendering/backend.md)). Recording is already
parallel: the sun cascades and the opaque world submit from worker encoders
(#359, [performance.md](../rendering/performance.md)), and the submission
has its own thread (#676). In steady driving this thread is not the limit;
it is where the city entry's creation cost lands.

### The original Java scripts run on one thread

The stock scripts rely on cooperative scheduling between their threads, so
they run as fibers on the host thread and parallel Java would break them
([ENGINE_CONTRACT.md §6](../core/ENGINE_CONTRACT.md#host-threads-and-the-worker-pool),
[MILESTONES.md](MILESTONES.md) M7 "Not planned"). Script-side hitches (the
collector, modal waits, a script building many parts in one frame) can only
be made cheaper or moved behind a loading screen, not spread over cores.

### Windows 10 schedules hybrid CPUs poorly

Elias's machine is an i7-13700KF on Windows 10. Windows 10 does not use
Intel's Thread Director hints, which Windows 11 reads to place demanding
threads on performance cores, so the game, submission, physics or bgfx
render thread can run on an efficiency core. The `e4` profile shows what
that costs when every thread is there: the bench frame doubles (7.3-7.9 to
15.2-16.2 ms) and the city entry keeps frames of 105-178 ms. Not measured:
how often Windows 10 actually moves a critical thread to an efficiency core
in normal play on the full machine.

## What large engines do, and how it applies here

| Technique | What it is | Here |
| --- | --- | --- |
| Streaming with a per-frame time budget | New objects are integrated a slice per frame (so many milliseconds or megabytes), so loading never shows as one long frame | Done for the depth cells only: `create_depth_cells` hands bgfx 8 MB a frame (#703, `src/render/bgfx_shadows.cpp:create_depth_cells`). The cars' residency uploads and traffic spawns at city entry are not budgeted; the maps' models and prop arrays are made under the loading screen instead (#744). Candidate 2 |
| Prefetch by anticipation | Load what the player is heading for before it is needed | Partial: the next chained map parses in parallel (`src/natives/natives_resref.cpp:spawn_ground_shell`), mesh-body masses load on two threads as scripts build cars (#707, `src/resources/part_runtime.cpp:MassThreads`), `city.walk` reads while the map loads (#703), and the city maps' models and prop arrays are made resident under the loading screen (#744, `src/render/bgfx_lib_backend.cpp:warm_residency`). The first traffic population and the cars' residency are built in the first driving frames |
| Cooked, offline-prepared data | Assets are converted at build time into the engine's runtime layout, so loading is a copy | Not done. OpenSLRR parses the original SCX, CFG and RPK files at every launch and indexes collision at load (#701, #709); a cold mesh-body mass took 1.2 s in #699. A cache of prepared data (collision indexes, depth cells, prop arrays), keyed by the source files and the engine version, could remove that; the original files stay the source of truth |
| Physics LOD | Full simulation only where it matters | Done. Traffic follows its lanes kinematically with contact bodies (#620); the player, racers and police keep full physics; distant native traffic steps at about 125 Hz, or 60 Hz past 150 m (ENGINE_CONTRACT §6); hidden racers past 300 m wait on rails (#711); crush cages step at 120 Hz |
| Multithreaded rendering on Vulkan | Command lists recorded on several threads straight into the API | Partly done in OpenSLRR's bgfx fork: offscreen views (scene, shadows, reflections, HUD target) are recorded into secondary command buffers on up to four workers (#719), with pooled device memory (#717). The window view and resource creation stay on bgfx's render thread; the pipelines a previous run used are built at load on a thread of their own (#737). No frame gain measured yet: the drive is GPU-bound on all cores, and below 8 processors the workers are off ([rendering/backend.md](../rendering/backend.md) #719) |
| Frame pipelining | Frame N is submitted while frame N+1 updates | Done since #676: one frame of display latency, bench 10.5 to 7.7 ms ([rendering/roadmap.md](../rendering/roadmap.md) "Assumed choices") |
| Critical threads on performance cores | Engines on hybrid CPUs keep the game, render and audio threads off efficiency cores | Not done. Thread teams size on the process affinity (#691), but nothing chooses which cores the threads use. Candidate 3 |

## Candidate work

In priority order. Each item is its own issue and PR, with Before/After rows
from the same session, and the frame-locked bench unchanged.

### 1. City-entry resource creation behind the loading screen, or time-sliced

Done for the city maps' models and the prop texture arrays in #744
([performance.md](../rendering/performance.md) "City entry behind the
loading screen (#744)"): the worst entry frame went from 75-79 to 45-52 ms on
all cores and from 151-158 to 81 ms on `e4`, for 50-80 ms more of loading
screen. The cars' and pedestrians' meshes, the depth cells and what else
remains in the entry frames are not split yet. The original plan:

- **Problem.** After the first city submission the render thread creates
  the new meshes and textures in one `bgfx::frame`, about 60 ms (#705).
- **Approach.** Run the first city submission and its `bgfx::frame` while the
  loading screen is still up, so the creation is paid there. Where that is
  not possible (traffic models streamed in later), hand the creations to
  bgfx under a per-frame budget, as `create_depth_cells` already does, and
  draw what is not created yet as the depth passes do until
  `depth_cells_ready()`.
- **Expected gain.** The largest single hitch left on all cores (about
  60 ms); more on `e4`, where the render thread shares four cores.
- **Cost.** Medium. Renderer code: start after the Direct3D 11 removal
  (item 4) has landed. GPU residency has no incremental update in career
  ([rendering/roadmap.md](../rendering/roadmap.md) "LOD, draws and
  residency"), and a time-sliced object appears a few frames late.
- **Measure.** Realtime career bench (`--bench-career`, `--bench-realtime`,
  warm), long-frame threshold lowered to 60 ms in a local build, `all` and
  `e4`, `main` and the branch alternated: the frames of 60 ms or more in the
  first seconds, the submission thread's `present` zone, and the loading
  time.

### 2. Spread the first traffic tick's spawns over frames

- **Problem.** The first traffic tick spends 18-28 ms in
  `Traffic/Tick/Spawns` on `e4` (#711), and `prepare_batch` sets up the new
  cars' physics for another 20-30 ms in the same frame (#707, #709).
- **Approach.** Split `Traffic/Tick/Spawns` first (it is not split yet).
  Then cap the spawns per tick by count or time while the population fills,
  or build the initial population behind the loading screen. Spawns already
  must stay out of the camera's view, so a gradual fill should not show.
- **Expected gain.** Up to 40-55 ms off the entry frame on `e4`, less on
  all cores (`Traffic/Tick` 27 ms there).
- **Cost.** Low to medium, in `src/resources/traffic_runtime.cpp`. Risk: an
  empty street for the first second, and racers or patrols (#711) placed
  later than the scripts expect.
- **Measure.** `Traffic/Tick`, `Traffic/Tick/Spawns`, physics prepare and the
  frame in the first traffic tick, `e4` and `all`, realtime career bench;
  the population after 5 s must match `main`.

### 3. Keep the game, render and physics threads on performance cores

- **Problem.** Windows 10 can put a critical thread on an efficiency core
  (see "Real limits").
- **Approach.** Measure first: sample the processor each critical thread
  runs on (`GetCurrentProcessorNumberEx`) and count the frames where one ran
  on an efficiency core, in normal play on the full machine. If it happens,
  read the CPU sets with their `EfficiencyClass`
  (`GetSystemCpuSetInformation`, available on Windows 10) and select the
  most performant class for the host, submission, physics and step-team
  threads and bgfx's render thread (`SetThreadSelectedCpuSets`); the worker
  pool and the mass, pedestrian and audio threads keep every core. Respect
  the process affinity the user or the bench sets, and do nothing when every
  CPU set has the same class (non-hybrid CPUs).
- **Expected gain.** Unknown until the first measurement: none if Windows 10
  already keeps these threads on performance cores, up to the `all` / `e4`
  gap on frames where it does not.
- **Cost.** Low (one platform module). bgfx's render thread is created by
  bgfx, so its handle must be found or the selection made from that thread.
- **Measure.** The sampled core counts above, then frame p95, p99 and
  maximum over the recorded drive (`scripts/perf_baseline.ps1`, all cores),
  before and after.

### 4. Direct3D 11 removal (done)

Done in #714 ([rendering/backend.md](../rendering/backend.md) "Vulkan only
(#714)"). The bgfx fork followed: pooled device memory (#717), parallel
recording of offscreen views (#719), DXGI presentation on Windows (#729),
smaller uniform blocks (#733) and the pipelines built at load (#737). What
it changed here:

- one backend to measure and tune;
- the first-frame pipeline creation is gone once warm: the pipelines are
  built at load (#737, see "Current state");
- items 1 and 3's renderer side could start (item 1 is done, #744).

### 5. A frame-locked bench scene fingerprint

Done in #772: the bench prints a `[fingerprint]` line every simulated second,
and the frame-locked bench now replays the same scene from run to run
([platform/build-and-run.md](../platform/build-and-run.md), notes in
[world/notes.md](../world/notes.md) "Bench fingerprint (#772)"). What it took:

- **Problem.** With `--replay-path` the bench car is kinematic, so its
  `[bench] t=` lines (`src/boot/boot.cpp`) report speed 0. The "0 of 301
  lines" comparisons of #699-#711 only proved the frame count, not that the
  scene behaved the same ([world/notes.md](../world/notes.md) #711 "Not
  fixed").
- **Approach.** Print, every N frames of the frame-locked bench, a hash of
  every car's position and heading (rounded), the impact count and the
  traffic population, with `--seed` fixed. Compare it like the `[bench]`
  lines.
- **Expected gain.** No frame time: it lets the perf PRs above prove they
  changed nothing in the simulation. Cheap enough to do first, or with item 2,
  which changes traffic.
- **Cost.** Low.
- **Measure.** Two runs of the same build give identical fingerprints; a run
  with another `--seed` gives different ones.
- **Result.** The traffic was not repeatable: two runs with `--seed 1` drifted
  apart from the second second. The script clock, the scheduler's time
  slices, the car list's hash order and the player's mouse all fed the
  simulation; see the notes.

### Not planned

- Running script threads in parallel (see "Real limits").
- Full physics for all traffic (#620).
- Multithreaded API calls inside bgfx, or leaving bgfx for it.

## How to measure

- Steady state: `scripts/perf_baseline.ps1 -ReplayPath assets\validation\perf-baseline\drive.path`
  replays the reference drive by day and night on `all`, `p4` and `e4`
  ([platform/build-and-run.md](../platform/build-and-run.md)).
- City entry: the realtime career bench, warm, `main` and the branch
  alternated, with the long-frame threshold (`kLongFrameMs` in
  `src/platform/debug_stats.cpp`, 250 ms) lowered to 60-100 ms in a local
  build, as in #699-#711. `--debug-report FILE` writes every stat at the end.
- Correctness: the frame-locked bench's `[fingerprint]` lines must stay
  identical with the same `--seed` (#772).
- Report `all` and `e4` (and `p4` when threads move), in-game checks
  separately from the bench.
