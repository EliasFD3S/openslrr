# Performance baseline (#358)

## Realtime career comparison (#746)

On Windows with a prepared game and an active car in the named save,
run from the repository root. Use `e4` only on a machine where mask
`0xF0000` selects four efficiency cores.

```powershell
.\scripts\perf_baseline.ps1 -SourceRoot game -Out build\city `
    -Scenes day -Cpus all,e4 -Presets saved -Career save/carrer/e-1 `
    -ReplayPath assets/validation/perf-baseline/drive.path -Seed 3 `
    -DriveSeconds 25 -Realtime -TraceFrames
```

The launcher uses a private copy. Change the save name to a career
available there. See the [test setup](../../../docs/rendering/performance.md#reproduction)
for the substitute used here. Omitting `-Career` spawns a stock Baiern.
Omitting `-DriveSeconds` replays the full path. Omit `-Realtime` for
frame-locked scene hashes and paired captures with `-Shots`.

`-TraceFrames` writes the host interval and Vulkan recording CSVs under
`traces/` with a separate name per run. Startup and loading frames are
included. The drive summary uses complete drive windows only. Fixed
windows contain 60 frames. Realtime windows cover at least one second,
so the last partial second can be absent. FPS and mean frame costs use
the frame counts. The p95 and maximum columns average the individual
windows' values. Use the host trace for the largest single interval.

## Camera replay (#746)

`camera.keys` exercises V, F1, F2, forward, lift and roll using the default
bindings. Add `--bench-drive 11 --bench-keys assets/validation/perf-baseline/camera.keys
--bench-shot-every 1 --bench-shots <directory>` to a frame-locked career
or car benchmark. A drive without a kinematic path also checks the physics
hold. The camera log records the active view, simulation clock, position,
field of view, hold state and bump amplitude in degrees every 15 frames.

Use `map.keys` for an 8 s Valo City run to alternate the full map and the
GPS. For the crash and look-back, use `impact.keys` with `--bench-map
TestTrack --spawn-car cars/racers/Baiern.rpk:0x6 --bench-time 13 --seed 3
--bench-drive 14` without a replay path. The shipped camera disables shake.

Each row contains a nondecreasing drive frame at 60 Hz, decimal DirectInput
scan code (1–255) and 1 for pressed or 0 for released. Lines beginning with
`#` are comments. The benchmark keeps live player input disabled.

### Direct map changes

Use a disposable career with a car. For a round trip add `--bench-map Valo
--bench-map-at 120 TestTrack --bench-map-at 240 Valo --bench-drive 6
--bench-time 13 --seed 3`. Each event goes through MapRegistry after
the indicated drive frame. Loading pumps do not advance the drive clock.
Give increasing frame numbers starting at zero or later, strictly before
the end of a fixed drive. Omit replay paths and crash presets.

For matched screenshots add `--bench-keys assets/validation/perf-baseline/travel.keys
--bench-shots <directory> --bench-shot-every 0.25` and use native Vulkan
(`BGFX_VK_PRESENT=native`). F2 holds the car after each map opens and
releases it before the next switch. The last hold starts at frame 265
so the returning camera can settle. This gives 25 captures, including
both endpoints. Run again without the keys to cover full-throttle travel.

## Drive

- `drive.path`: a 135 s drive through Valo City recorded by Elias with
  `--record-path` (4.65 km: downtown with pedestrians, residential streets,
  the expressway and the underpass). It is replayed by `--replay-path`.
- `route-night.jpg`: replay captures at 0, 30, 60, 90, 110 and 130 s, at night.
- `replay-expo-off/`: `scripts/perf_baseline.ps1` on that replay, one CSV per
  run, plus `summary.csv` / `summary.txt` (averages without the two warm-up
  seconds).

Machine: i7-13700KF (8P + 8E, 24 threads), RTX 4080 16 GB, 64 GB DDR5
running at 4000 MT/s (EXPO off), Windows 10 22H2, 2560x1440 window.
Build: `main` at 25d8fd7 plus the #358 benchmark changes.

Reproduce:

```powershell
powershell -File scripts\perf_baseline.ps1 -SourceRoot game -Out <dir> -ReplayPath assets\validation\perf-baseline\drive.path
```

Two replays of the same build differ by about ±2 % in draws and by less than
0.4/255 mean pixel difference: traffic and pedestrians still move a little
differently. The route and camera path are identical.
- `issue359-cascades/`: the same replay by day after the sun cascades moved
  to worker encoders (#359), saved and low presets on every CPU profile.
- `issue359-batch-merge/`: the same, after the parallel batch merge and the
  `sun_collect` zone (#359, second increment).
- `issue359-world-split/`: `before` (prop-batch merge threshold only) and
  `after` (opaque world on workers, 16 encoders), measured in the same session
  (#359, third increment).
- `issue361-cascade-alternation/`, `issue361-occlusion/`: #361, before/after
  in one session (the occlusion prototype was parked).
- `issue362-gpu-passes/`: per-pass GPU times (#362). `overhead-*` checks the
  bgfx profiler cost, `settings/` runs single-setting variants by day,
  `ao-split/` separates the AO prepass from the AO passes.

Since #362, `--perf-log` writes one `gpu_<pass>_ms` column per renderer pass
(`render_debug.hpp:render_gpu_pass`), and `perf_baseline.ps1 -Presets` also
takes `msaa4`, `noao`, `hard` (shadow smoothing 0) and `norefl`, each changing
one setting of `saved`. Close any other 3D application first: a game left
running kept the RTX 4080 at full clock and made GPU times swing between
about 3.8 and 5.8 ms from one run to the next.
