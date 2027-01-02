# Renderer and camera captures (#746)

Windows x64 Release, Vulkan, RTX 4060 Laptop, 1920 × 1080, seed 3.
The JPEGs are 1440 × 810 copies of in-game frames. Each pair uses
the same camera, save or stock car, simulation time and shot index.
The earlier images come from the branch before the corresponding fix.
The camera and menu replays themselves were added on this branch.
These are visual checks. The [realtime measurements](../../../docs/rendering/performance.md#city-entry-and-vulkan-recording-746)
use separate runs without screenshots.

| Scene | Before | After |
|---|---|---|
| Valo City, start. The driver's left arm protruded through the door when the car lacked a steering wheel. | ![Driver before](driver-before.jpg) | ![Driver after](driver-after.jpg) |
| TestTrack, 10.5 s. The GPS bezel survived a crash but the map disappeared after a worker drew particles. | ![GPS before](gps-before.jpg) | ![GPS after](gps-after.jpg) |
| ROC work bay at 20:00, 2 s. Check the car, floor and canopy. | ![ROC before](roc-before.jpg) | ![ROC after](roc-after.jpg) |
| Dealer at 13:00, 2 s. Check the car, floor and wall under the fittings. | ![Dealer before](dealer-before.jpg) | ![Dealer after](dealer-after.jpg) |

## Reproduce

Use an isolated, patched MWM installation. The requested `save/carrer/e-1`
was unavailable. The supplied `Elias-1` had a main file but no player car.
The disposable `validation-1` career used a copy of that main file with
`cars/racers/ROC_cars/ROC_MC_1` and its numbered sidecars copied as
`PlayerCar0` with the same suffixes. The dealer uses a new career.
No save or game files are included here.

Run `slrr_host` from the repository root with
`--game --window --root <copy> --no-vsync --seed 3 --bench-shots <output>`
and one set of flags below. Use a separate output directory for each run.
The TestTrack pair used `BGFX_VK_PRESENT=native`. The other three pairs
used the Windows default. Omit `--bench-realtime` to keep fixed steps.

| Scene | Additional arguments |
|---|---|
| Driver | `--bench-career save/carrer/validation-1 --bench-map ValoCity --bench-time 13 --bench-drive 11 --replay-path assets/validation/perf-baseline/drive.path --bench-keys assets/validation/perf-baseline/camera.keys --bench-shot-every 1` |
| GPS | `--spawn-car cars/racers/Baiern.rpk:0x6 --bench-map TestTrack --bench-time 13 --bench-drive 14 --bench-shot-every 0.25` |
| ROC | `--bench-career save/carrer/validation-1 --bench-time 20 --bench-ui 3 --bench-osd 30 java.game.Garage 128 --bench-shot-every 1` |
| Dealer | `--auto-new --bench-time 13 --bench-ui 4 --bench-osd 60 java.game.Garage 112 --bench-shot-every 1` |

## Other scene checks

- For the crushed front end, add `--bench-keys assets/validation/perf-baseline/impact.keys`
  to the GPS run. The hood and detached wheel remained visible during
  the look back. Smoke varies between runs. The lamp glass still uses
  the existing lens offset.
- For low sun, use the driver route without the key file at
  `--bench-time 6.5 --bench-drive 13 --bench-shot-every 0.1`. The
  sampled sequences at 8.0–9.1 s and 11.3–12.8 s showed cutout foliage,
  long pole shadows, passing people and moving cars. There was no obvious
  full-shadow dropout or jump. Fine shimmer between samples remains possible.
- Three paired addon drives used the same career with
  `--bench-time 13 --bench-drive 6 --bench-shot-every 1`, native
  presentation and `--bench-map Top`, `Drag` or `Dead`. Omit the Valo path
  and keys. All 21 one-second scene fingerprints repeated. The images
  differ slightly, including smoke and dust. TopGearTrack displayed a
  map. Drag and Dead Island showed an empty bezel in both runs. The Drag
  script and installed Dead Island class contain no navigator reference.
  The base Track script only shows a navigator when one is present.

See the [camera and map replays](../perf-baseline/README.md#camera-replay-746)
and [mixed index width regression](../../../docs/rendering/backend.md#index-width-after-worker-draws-746).
