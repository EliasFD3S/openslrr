# Debug menu and stats registry (#632)

Ctrl+F12 opens the OpenSLRR debug menu (`src/render/debug_overlay.cpp`). Its
numbers come from the debug stats registry (`include/slrr/debug_stats.hpp`,
`src/platform/debug_stats.cpp`); the stat panels are in
`src/render/debug_menu_stats.cpp`.

## Stats registry

Any subsystem publishes a number under a path such as
`Physics/Sync/Prepare batch`. The menu builds its trees from the paths, so a
new measurement needs no menu code.

| Kind | Update | Shown |
| --- | --- | --- |
| Time (ms) | `add(ms)` or `dbg::Timer` on a scope; the calls of a frame are summed | average per frame over the last second, the worst frame of that second, calls per second |
| Value | `set(v)` keeps the last value | last, range and average over the last second |
| Count | `add(n)` counts events | per second, the most in one frame, the total |

```cpp
static auto& prepare = dbg::stat("Physics/Sync/Prepare batch", dbg::Kind::Time, {}, "tooltip");
dbg::Timer timer(prepare);
```

Keep the reference in a static or a struct of references: `dbg::stat` takes a
lock. `add` and `set` are atomic and may run on any thread, a step team
helper included. The host calls `dbg::end_frame(frame_ms)` at the end of
each outer frame (`src/boot/boot.cpp`). It measures elapsed time at the
same boundary where the counters roll over, independently of the clock
that advances the simulation. It rolls the one-second windows, keeps one history
point per second (60 points), the last 600 frame times, and logs spikes: a
frame above 1.5 times the last window's median and at least 4 ms above it,
with the ten Time stats that cost the most in that frame. A frame of 250 ms
or more (`kLongFrameMs`) is also printed to stdout as a `[long frame]` line
with those causes, since the spike log keeps only the newest 24 (#676).

The frame profiler zones (`perf::Zone`, `src/platform/frame_profiler.cpp`)
are mirrored into the registry under `CPU/Main thread/...` and `CPU/Threads/...`
(`kZonePaths`). They only run while the profiler is on: opening the menu or
`--perf-log` turns it on.

What is measured:

- `CPU/...`: the profiler zones (scripts, physics sync, traffic, render flush
  and its phases, GC; physics thread and render workers).
- `Physics/Thread/...`: solver steps summed over the frame, split into car
  steps (the step team, #627), car pairs, loose and free bodies, publish; the
  slowest single car step; the step team's threads.
- `Physics/Sync/...`: the host side of the free-running physics thread:
  catch-up wait, join, commit (with its crush cages, #634, split into
  their step and the publish of their shapes, #654), engine
  audio/skids/tyres, feedback/flaps/poses/particles (split into force
  feedback, flaps, render poses, steering wheels and needles, driver,
  pedestrians and particles, #652), prepare batch (AI peers,
  cars split into kinematic, drive and wheel setup and state copies, loose
  and free bodies, shells), pending damage. `Physics/Cages/Active` counts
  the crush cages stepping. The active cars' setup is split into
  configure, wheels (with their part tree walks), wheel rates, anti-roll,
  drive (AI input, engine curves) and aero (#636). AI input is split
  (#668) into brain lookup, halted check (street and lane projections),
  traffic route, pursuit route (obstacle rays, road query), enter traffic,
  following speed, lane change and reverse, with traffic and pursuit route
  calls per second. `Physics/Park chassis`
  and `Physics/Park chassis (known contact)` time setMatrix parking and
  the lane cars' shift; `Scripts/Natives/GameRef.getPos on a car` times
  that native.
- `CPU/Main thread/Scripts/{Threads, Async messages, Callbacks, Timers}`
  (#676): the four blocks of the script zone (script thread slices, queued
  messages, per-frame callbacks, GameType timers).
- `CPU/Main thread/Frame blocks/...` (#638): the main loop's blocks that no
  profiler zone covers (window pump, section adopt, input, camera orbit,
  section UI, mechanic inventory, collision events, ambience and
  triggers, camera/audio/pointers). `Ambience and triggers/Ambience` (with
  the map's emitter count and the emitters updated this frame) and
  `Ambience and triggers/Triggers` (with `Vehicle positions`, `Volume
  tests` and the trigger and vehicle counts) split that block (#671).
- `Physics/Sync/Feedback, flaps, poses, particles/Pedestrians/...` (#671):
  the pedestrian tick's phases (finished steps taken back, walk area,
  prune, car block, spawn, walker placement, step submission).
  `Render flush/Scene collection/Scene instances/Walker
  palettes/{Scan, Build, Publish, New palettes}` split the walker palettes:
  the in-view scan, the pose builds (on the job pool past eight walkers),
  their publication, and the palettes built per second. `Render flush/Debug menu build`
  is this menu's own cost in the collection (the ImGui widgets, `ImGui::Render`
  and the Vehicle tab's vehicle list, built only while that tab is shown);
  `CPU/Submission thread/OSD + debug submission/Debug menu render` and
  `.../Debug menu stats` are its submission side (the draw lists to bgfx, then the renderer
  counters and bgfx stats copied after the frame for the next build, #676).
- `CPU/Threads/Render workers/Job N` and `CPU/Submission thread/Worker
  window/...` (#640): each render worker job, the submission thread's work
  inside the window and the delay until the first job starts.
  `CPU/Submission thread/Game OSD`, `.../Flares, skid marks, particles` and
  `.../Viewport preview draws` time those submissions.
- `CPU/Submission thread` (#676) is the submission thread's whole frame:
  shadows, reflections, world submission, OSD and debug submission,
  present wait, ambient occlusion and GPU residency.
  `CPU/Main thread/Render flush/Wait for submission` is the main thread's
  wait for the previous frame's submission before it collects; the
  Performance tab reports the frame as submission bound when that wait
  passes 1 ms.
- `CPU/Submission thread/GPU residency/{Texture decode, Mesh prepare,
  Create, Release}` (#744): the phases of a residency change (new meshes'
  textures decoded and CPU halves built on the job pool, their bgfx
  resources created serially, unused meshes released).
  `Render/Residency/New meshes` counts the meshes made resident and
  `Render/Residency/Behind the loading screen` those of a city warmed while
  the loading screen was up.
- `Render/Sun casters/{Instances, Instances kept, Prop batches}` (#669):
  the sun cascades' outer-frustum collection (inside `Sun cascades/Caster
  collection`); `Prop batches/{Collect, Far LOD swap}` time the rebuild of
  the cached map-prop batches (at most every 60 frames).
- `Render/World list/{Entries built, Entries kept, Relinks}` (#642): the
  world list kept between frames. Kept entries only get their matrix, fade
  and lighting; a relink follows a change in the node sequence (a lamp
  switching on or off is handled in place since #664).
  `Render/World list/{Collect posed, Drawn scan, In place, Relink}` (#664)
  time the list's phases.
- `Physics/Cars/...`, `Physics/Bodies/...`, `Physics/Contacts/...`,
  `Physics/Clock/...`: cars in the batch (stepped, kinematic, coarse rate),
  loose and free bodies, pair sweeps and contacts, impacts, solver rate,
  steps per second, thread load, time dropped, frames waiting.
- `Traffic/...`: the tick, its phases (#656: setup and rejoins, visibility
  and caps, lane cars with following and stops, speed and lanes, poses;
  spawns, police; occlusion rays, #660) and its script events; streamed cars, racers and
  police against their caps, registrations, pool, kinematic cars; hidden
  cars, police and far spawns, cars created, bots rejoining (#620).
- `Scripts/GC/...`: collections, objects freed and finalized, heap after a
  collection, next threshold. `Scripts/GC/Pause/{Last, Worst}` is the last and
  the longest collection in ms; `Scripts/GC/Pause/{Roots, Trace, Finalizer
  discovery, Finalizer calls, Sweep}` split the last one. Since #740 marking
  runs once, on the worker pool, and the trace starts while root providers
  still run: Roots ends when the last provider returned, Trace is the rest of
  that marking plus the marking from the finalized objects. They are values,
  so they stay readable between collections.
- `Scripts/Threads/Run time` (#670): script thread slices per frame;
  `MAX_PRIORITY loaders` is the part run by threads at priority 10, which may
  take up to 16 ms of a frame.

## Tabs

- **Overview**: FPS, average, median, p99 and worst of the last 600 frames, a
  frame graph with 60 and 30 FPS lines, a CPU/GPU/physics-bound hint (GPU
  above 85 % of the frame or present wait above 2 ms: GPU or VSync; catch-up
  wait above 1 ms: physics), the main thread split with the unmeasured rest,
  headline numbers for physics, traffic, scripts and audio, and the spike log.
  The main thread split shows the render flush as two bars (#742): its work
  (collection and the start of the submission, which includes this menu's
  own build while it is open) and, in grey, its wait for the previous
  frame's submission. That wait is the GPU, VSync or the submission thread
  showing through, not main-thread work: a GPU-bound frame at 144 Hz spends
  about 5 ms of 7 there. The submission thread line splits its frame the same
  way into work and present wait (`bgfx::frame` waiting for the render
  thread, the GPU and VSync).
  **Copy full report**, **Save full report** (`perf/debug_report_*.txt` next to
  `slrr_host.exe`) and **Reset stats**.
- **CPU**, **Physics**, **Traffic**, **Scripts**: the stats under that root as a
  tree with a one-minute sparkline. A folder without its own timer shows the
  sum of the timers right under it. Hover a name for its path and help. The
  filter box (`a,-b` syntax) flattens the list; **Show idle** shows stats not
  updated yet.
- **World**: game clock, clock speed and weather (#612), moved out of the
  renderer's session section. `World/Sky clock/Behind script time` and
  `World/Sky clock/Jumps` (#644) show how far the sky clock trails the
  script's game time and how many changes it took at once.
- **Renderer**, **Vehicle**, **Tuning**, **Section**, **OSD**, **Input**: as before
  (docs/platform/build-and-run.md). The renderer also shows the render flush
  tree. Renderer timings are now sampled whenever the menu is open, so the
  report has them whichever tab is shown. Its CPU frame phases (and the
  report's `CPU ...` lines) end with the render flush and the submission
  thread split into work and wait (#742).
  The Renderer tab's **Temporal AO (High)** control compares the accumulated
  result with a single frame at the same resolution. AO reference sampling
  always bypasses history. Both are temporary debug overrides (#746).
- **All stats**: every stat.

The full report holds the time, section, physics clock, the frame summary,
the spikes, every active stat and the renderer snapshot (`render_timing_dump`).
`--debug-report FILE` writes the stats part when the game loop ends, for
example at the end of a bench, without opening the menu.

## Limits

- Windows are one second long: a stat shows the previous second, and a
  per-frame average hides which frame of the second was slow. The spike log
  covers that case.
- A Time stat added on several threads in one frame (the step team) sums
  their times: it is CPU time, not wall time.
- Spike causes list parent and child timers side by side (a child's time is
  inside its parent's).
- Since #746 the spike log, `[long frame]` and performance samples include
  each nested presentation once. `host` ends a main-loop tick, `pump` a modal
  script frame, `loading` a loading-screen update and `present` a direct
  presentation. A host timer spanning a pump contributes its elapsed portion
  at each boundary and one call on return. A concurrent job reports on
  completion, so it can appear one interval later.
- Set `SLRR_FRAME_TRACE` to a writable CSV path for one row per interval.
  It includes collection, depth cells, prop arrays, the four residency
  stages, submission and present waits. `[entry]` shows timers over 1 ms on
  intervals of at least 33 ms among the first 120. The last five columns
  are decimal processor masks for host, submission, bgfx render, physics
  and step-team work. A bit marks a logical processor sampled by that
  role on Windows in group zero. Zero means no sample.
- Profiler zones are off until the menu is opened or `--perf-log` is given;
  the registry's own stats always run (a few atomics per update).
