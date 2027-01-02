# Driving camera and camera.cfg (#561)

While the player drives a car, the host poses the driving camera. Every view
is described in `system/camera.cfg` (shipped as `patch/system/camera.cfg`).
The file is global: one set of views applies to every car. The views are
placed on anchors the host measures on the driven car (its cfg cameras, its
bounding box, its `ext_camera`), so they fit each car without per-car lines.
A mod changes or adds views by editing that file; no host change and no
script is needed. The game reads the file again within a second of a save,
so it can be tuned while driving. If the file is missing, the host uses a
built-in copy of the shipped file (generated at build time). If the file
cannot be read, the host uses the built-in copy and writes each bad line to
stderr as `[camera] camera.cfg:<line>: ...`.

## Keys

| Key | Action |
|---|---|
| SWITCH CAMERA (rebindable, V by default) | next view of `cycle`: chase, hood, bumper, interior |
| LOOK BACK (rebindable, B by default) | the current view's `back` view, while held |
| F1 (fixed) | next view of `special`: wheel, between the seats, top |
| F2 (fixed) | free camera on/off |
| Right mouse drag | look around against a spring; it springs back after a release |
| Mouse wheel, PgUp/PgDn | chase distance, free camera zoom |

SWITCH CAMERA after F1 returns to the `cycle` view that was on screen.
Changing views blends over `transition` seconds. LOOK BACK cuts at once.

While a camera on the driven car is on screen, the host takes F1 to F5, F9,
SWITCH CAMERA and LOOK BACK. The script hotkeys on those keys (the stock F1
to F5 and F9 view keys of `Track`) do not run. The keys act only while no
dialog has the focus. A script shot that is not on the car, such as the
stock TV view, leaves those keys to the script, so its F3 still returns to
the follow camera.

The free camera moves with W/S (forward), A/D (sideways), Space and Ctrl (up
and down), and Q/E (tilt). These are QWERTY key positions: ZQSD on an AZERTY
keyboard. The arrow keys also move it. Shift moves faster and Alt slower.
The right mouse drag turns it and the wheel zooms. Backspace levels it and
resets the zoom. The free camera holds physics, traffic and the engine
and ambience loops by default (#746). It leaves the script time warp
alone. Dialogs, input, menus and the camera continue to run. Use
`free pause 0` for the live scene. The car then coasts without driving
input, including handbrake, ignition and starter.

## Options

The Options screen, GAME page, WORLD AND DISPLAY column, has two settings,
saved in `save/game/openslrr_options.json`, section `camera`:

- **CAMERA FOV**, 30 to 90, default 42: the vertical angle of a view whose
  `fov` is 1. The chase view also scales by the car's `ext_camera` fov / 120.
- **DYNAMIC FOV** enables the view's motion response. The default cap is
  `dynamic_max 8`. Chase uses signed longitudinal velocity and acceleration.
  Other exterior views use the smoothed speed curve. Seat and numbered
  camera anchors keep a fixed lens unless their view specifies `dynamic 1`.

SWITCH CAMERA is listed in Options > Controls (game keys) and in the classic
controls screen. A controls file from before #561 is migrated on load:
- F1 on slot 35 becomes V;
- F2 on slot 36 is cleared;
- the hidden F5 look back on slot 37 is cleared.

## When the host poses the camera

The player camera director poses the scene camera when that camera is bound
to the driven car (`part_controlled_vehicle`) and is one of these:
- the follow camera (`camera <id>` on the controller);
- the cockpit camera (car `render`).

A script that stages its own shot keeps it: a held follow camera
(`setMatrix`, `angle`), a script-attached one (`move`/`look`), the TV or
chase variants (`follow_variant`), or any camera not bound to the car. When
the script gives the camera back, the view blends in from the staged shot.
After the player presses a camera key, the host also poses a staged camera
bound to the car, until the script activates another camera.

In a demo, `TrackScene.changeCamFollow` sends `camera <id>` to the
script driver returned by `GII_OWNER`. The regular follow path tracks that
driver's car without giving it player input. A later `move` or `look` takes
over the same camera for a staged shot. A driver that has lost the camera
cannot cancel its new owner's shot with `camera 0` or `leave`.

## File format

Lines are `key values`; `#`, `;` and `//` start a comment. Names are
case-insensitive. Lengths are in metres, angles in degrees. Vectors are
written `x,y,z` or as three numbers, in the chassis frame of car cfgs: x
right, y up, -z ahead.

### Global keys

| Key | Meaning |
|---|---|
| `transition <s>` | blend time between views (0 cuts) |
| `dynamic_max <deg>` | most degrees the speed adds |
| `dynamic_speed <from> <to>` | km/h where the widening starts and is complete |
| `dynamic_rate <1/s>` | how fast the angle follows the speed |
| `shake_bump <deg>` | degrees the aim kicks on a bump or knock (0: off) |
| `shake_threshold <m/s²>` | jolt it starts from (25) |
| `cycle <view>...` | SWITCH CAMERA order |
| `special <view>...` | F1 order |
| `free speed/fast/slow/mouse/roll_rate <v>`, `free fov <min> <max>` | free camera |
| `free pause 0\|1` | hold world simulation, default 1 |
| `free bind <action> <scan> [alternate]` | replace a key pair using decimal or 0x-prefixed DirectInput scan codes, 0 disables that key |

The free-camera actions are `forward`, `backward`, `left`, `right`, `up`,
`down`, `roll_left`, `roll_right`, `fast`, `slow` and `reset`. For example,
`free bind up 0x39 0xC9` assigns Space and Page Up. These settings are
optional and work with an unchanged distributed camera.cfg.

### Views

```
view <name>
  <key> <values>
  ...
end
```

A second block with the same name changes the existing view. Every key is
optional:

| Key | Default | Meaning |
|---|---|---|
| `rig chase\|mounted` | chase | chase follows the car; mounted is fixed to it |
| `anchor <a>` | origin | mounted: where the eye sits (below) |
| `offset x,y,z` | 0,0,0 | added to the anchor, in the anchor's frame |
| `look x,y,z` | 0,0,-10 | mounted: aim, from the eye, in the anchor's frame |
| `fov <k>` | 1 | times CAMERA FOV |
| `dynamic 0\|1` | 0 for seat, seats and numbered cameras, otherwise 1 | enable motion response |
| `dynamic_model longitudinal\|curve` | longitudinal for chase, curve for mounted | signed speed and acceleration, or the global speed curve |
| `roll <0..1>` | 0 | 1 rolls with the car, 0 keeps the horizon level |
| `level 0\|1` | 0 | mounted: follow the heading only (no pitch or roll) |
| `znear <m>` | 0.2 | near clip plane |
| `back <view>\|turn` | none | LOOK BACK view; `turn` turns this view round |
| `orbit <yaw> <pitch>` | 180 60 | mouse look limits |
| `spring <hz> <ratio>` | 1.2 0.75 | spring holding the mouse look to the centre: frequency, damping ratio |
| `mouse <rad/px>` | 0.0018 | drag sensitivity (lower is heavier) |
| `resist <0..1>` | 0.7 | the drag stiffens toward the limit (0 none, 1 stiff) |
| `hold <0..1>` | 0.3 | share of the spring while the button is held still |
| `return <delay>` | 0 | seconds after a release before the spring brings it back |
| `hide_head 0\|1` | 0 | hide the driver's head (eyes inside it) |
| `shake <k>` | 0 | times the bump shake; 0 is off |

Anchors:
- `origin`: the chassis origin.
- `center`: the middle of the box.
- `seat`: the car cfg's `camera` 0 with its rotation, with the driver's head
  lean.
- `camera <n>`: the car cfg's `camera` n with its rotation.
- `seats`: camera 0 moved to the centre line, without its rotation.
- `hood`: above the bonnet, 35 % of the length back from the nose.
- `front`, `rear`: the nose and the tail at bumper height.
- `wheel`: the rear-left hub shifted out by the tyre half-width, including
  suspension travel. Missing wheel data falls back to the body box.
- `top`: the middle of the roof.

The box anchors use the bounding box of the drawn chassis and body panels,
measured every half second.

Chase rig keys. The chase is the stock follow camera on the car's
`ext_camera` (see below), with no slide, lag or lean effects:

| Key | Default | Meaning |
|---|---|---|
| `distance <k>` | 1 | times the car's distance (7 m on the stock line `5`) |
| `height <m>` | 1.4 | eye lift over the followed point |
| `focus <m>` | 1.1 | followed point above the car origin |
| `stiffness <1/s>` | 5 | how fast the eye reaches its place |
| `accel_reach <m>` | 0.12 | metres back per m/s² of acceleration |

The chase view reads the car's `ext_camera` relative to the stock line
`120 0,1.8,0 0,1,-2 0,0,0 5`, as the follow camera did before #561 (#529):
- the angle scales by fov / 120 and the distance by distance / 5;
- the followed point moves by `move - 0,1.8,0`;
- the aim moves by `look - 0,1,-2`.

A car with the stock line or none keeps the stock view. Walls pull the eye
in toward the followed point.

### Stock camera parameters (#746)

The MWM configuration reader at 0x442732–0x44276e scales exterior distance
by `Config.camera_distance / 5`. The `camera` and `ext_camera` handlers at
0x443b00 and 0x443dc3 apply `Config.camera_FOV`. Keep the host's vertical
angle as the baseline and scale it by the setting divided by 0.625. The
seventh `camera` field scales a mounted lens relative to 90. The external
lens stays relative to 120. Zero or missing settings use stock values.
Script-staged lenses remain under script control.

The move target is on the car and the optional attach vector is on the
camera (0x43ab92, 0x439907–0x439cbf). At equilibrium the eye moves by
minus the right and up components plus the forward component. Turning the
camera turns this offset. A later `move` without an attach triple clears it.
The chase response follows 0x4541e3 with forward speed in m/s and filtered
forward acceleration in m/s². The relative change is 0.003 times speed
plus 0.004 times acceleration. The host retains its angle cap and easing.

### Shake

The shake reacts only to bumps and knocks: kerbs, potholes, landings and
crashes. It does nothing at a steady speed. A jolt is the change of the
chassis' velocity over at least a 60 Hz frame:
- vertical changes count fully;
- braking and cornering count only past 4 g.

Past `shake_threshold`, the jolt kicks the aim by up to `shake_bump`
degrees, and the kick dies out in a few tenths of a second. The eye does
not move.

### Seat position

The interior view sits on each car's cfg `camera` 0 (the driver's eyes).
Its `offset` moves the seat for every car. For example, this moves the eyes
2 cm up and 4 cm forward:

```
view interior
  offset 0,0.02,-0.04
end
```

## Code

- `include/slrr/camera_config.hpp`, `src/resources/camera_config.cpp`: the
  parser. The tests are in
  `tests/test_camera_config.cpp`.
- `include/slrr/camera_director.hpp`, `src/resources/camera_director.cpp`: the
  views, the input and the blend.
- `gameref.cpp` `world_camera_pose` asks the director first;
  `gameref_orbit_world_camera` hands it the drag.
- `host_input.cpp` `host_input_check_hotkeys` holds back the camera hotkeys.
- `part_runtime.cpp` `part_car_camera_shape` gives the box and the cfg cameras;
  `pose_driver` hides the head for `hide_head` views.
- `host_game_options.cpp`: options 34 (`camera.fov`) and 35
  (`camera.dynamic_fov`).
