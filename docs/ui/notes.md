# Interface, OSD, cameras and input: issue notes

Verified notes on OSD drawing, viewports and cameras, the garage paint
booth and input, moved from the knowledge base. Script-side section and
dialog behaviour is in [../scripting/runtime.md](../scripting/runtime.md).

## Tooltip rendering test (#55)

The standalone fixture set the script's `_rect` field but left the render
node unmarked. It now sets `osd_rect` as the Rectangle constructor does.
The test checks that the background appears once through the OSD and
stays out of the ordinary scene on Windows and Linux.

## Three-decimal elapsed time (#131)

format_game_time used %g for seconds, producing variable decimal counts.
Displays with seconds now discard fractional milliseconds before splitting
hours/minutes and emit exactly three decimals. The issue's 1:19.8356 example
becomes 1:19.835 (truncation, not rounding up). Formats hiding seconds keep the
original minute boundary and US am/pm behavior. Physics and stored times are
unchanged; no Java edits. Existing separators remain as before.

Release x64 compiles. Twelve formatting tests cover the reported value, zero,
trailing zeros, minute/hour boundaries, no-seconds clocks, am/pm, no-minutes
and NaN input. Baseline 896e9bd: 4 pass / 8 fail; corrected: 12/12 pass.
Run `./scripts/run_save_io_tests.ps1 -Suite time_format`, optionally with
`-BaselineRef 896e9bd`. Evidence: assets/validation/time-format.
Knowledge reference check: 219 checked, zero errors. In-game check pending:
TestTrack/ROC timer should show exactly three fractional digits; garage clock
should retain its ordinary display.

## Issues #127 / #101 / #77: OSD state and resource lifetime

`src/render/bgfx_lighting.cpp:LibBgfxBackend::bind_baked_light` resets mesh
base/mix UV transforms to identity for groupless draws, including OSD quads
and font glyphs. Previously these could inherit the final world material's
atlas transform and sample a transparent region of a UI texture. This is a
source-backed candidate for #127; the intermittent city HUD disappearance
still needs user confirmation in game. It does not change UI layering or
blend mode.

Widgets now have monotonic native handles independent of vector slots.
`osd_add_widget` returns the handle stored in _osd_wi; setter/binding APIs
resolve it through an index. Retiring a widget immediately clears its Java
pointers and marks it dead. A destroyed Viewport retires its owner's widgets
and removes its text states, while deactivate/hide only suppress visibility.
GC compacts retired entries before marking, remaps hover/string focus, and
uses forget hooks when sweeping. Registry clears never reuse old handles.
Hidden live pages remain rooted and can be reopened. The root snapshot makes
the widget sweep hook a constant-time miss for unrelated garbage objects.

Fonts share immutable CPU data by root plus normalized font name. ResourceRef
aliases are weak VM payloads; live texts and current frontend font slots
continue to root their font references. Sweeping an alias removes its mapping
and expires the last CPU asset owner. GPU font textures use the same asset
key instead of ResourceRef addresses; the next renderer flush destroys cached
font textures whose CPU assets no longer have owners. Alias cleanup only
checks its own asset, not the whole cache for every swept VM object.

Validation: Release host compiles. The ui_lifetime suite checks hidden-page
roots, immediate destruction release, stable IDs after compaction/clear,
hover and text-input focus across compaction, 200 retirement cycles without
vector growth, two refs sharing one real slii24 atlas, live-text retention,
collection of the unused alias, and final CPU asset expiration after owner
destruction. Log: `assets/validation/ui-lifetime/after.txt`. Existing
tree_numbers and save_io suites pass. GPU reclamation and the HUD visual
fix are compiled but not measured/validated in game. SLRR_rev
`SLRR_rev:src/runtime/osd-text-native.ts` and `SLRR_rev:src/osd/osd-layer.ts`
were consulted for text/layer disposal; their browser ownership model is not
a replacement for the VM's mark/sweep and no implementation was copied.

Before merging, test city driving, garage/city re-entry, repeated options and
catalog dialogs, hidden pages reopening, typing/slider focus, and a resolution
change that changes frontend font size. No production Java was modified.

## Full-screen navigator and scene viewport ownership (#65)

Navigator.show creates a small viewport at priority 12; ViewMap recreates the
same independent localroot camera with a 1x1 viewport at priority 5. Track's
map command resizes the driving OSD viewport to (.64, .64, .35, .35).
Previously sync_instances discarded every full-screen secondary camera and
fullscreen_script_camera could instead select the navigator as the main scene
camera, while the main world pass always occupied the entire framebuffer.

Camera ownership now follows the selected scene world via the existing
scene_instance_transform ancestry check. Independent Dummy roots stay separate,
even with an owning parent; resizing the driving viewport does not transfer
main-camera ownership. When no world is selected the legacy full-screen
fallback remains. The legacy fullscreen_script_camera function name is retained.

The renderer collects independent local-world views at full screen as well as
insets, uses the scene viewport rectangle and aspect for the world pass, and
orders inset-world/preview passes by viewport priority (map 5 before scene 10).
It resets the bgfx ordering on the next frame so closing M restores normal
composition. Interface views remain above the camera passes; shadow/reflection
views are outside the reordered range. Full-frame depth occlusion is skipped
for an inset world view. No Java change or new native is needed.

Validation: map_views fails on baseline 67cd581 and passes on the fix. The test
uses real camera activation, world isolation/ancestry and viewport lifetime,
including a local root owned by the scene, the GPS-to-full-screen transition,
a resized driving view and map closure. It does not render GPU pixels. Release
build and driver_selector regression pass; visual in-game validation is pending.
Check M in Valo: map tiles/roads and available markers, bottom-right driving
view, then M again; repeat, drive to move the GPS and check garage/catalog
previews. Evidence is in assets/validation/map-views/{before,after}.txt.

### Cockpit camera as the scene camera (#318)

- Stock `Track.changeCamInternal` (F1) hides the follow camera on the OSD
  viewport, then calls `car.command("render <viewport> <controller> <cam>")`.
  The host answers with a `_hostCockpitCamera` per chassis
  (`src/resources/part_runtime.cpp:part_command`, verb `render`) that has
  `cockpit_index >= 0`, follows the car and has no parent.
- The ancestry check above then rejected it: the camera is not under the
  selected world, so no world camera remained and only the clear colour and
  the OSD were drawn. `src/resources/gameref.cpp:fullscreen_script_camera` now
  checks the followed car's ancestry for a cockpit camera, so a car stored in a
  local world (inventory, preview) still never supplies the scene camera.
- Tests: `map_views` case `cockpit_camera_is_scene_camera` fails on `main`
  (84517db) and passes with the fix. In game (`--bench-drive`, ValoCity,
  Baiern, F1 posted as WM_KEYDOWN): before, an empty world; after, the city
  seen from the car's first cfg camera.

### OSD plates over preview cameras (#348)

- `src/render/bgfx_osd.cpp` draws OSD plates either on `kOsdUnder` (view 7,
  below the preview cameras that start at view 8) or on `kOsdView` (70, above
  everything). A non-fullscreen plate that overlapped a preview used to go
  under it unconditionally, for the garage parts bar whose slot cameras live
  in the same viewport (InventoryPanel, priority 15).
- That put the driving GPS frame (`Player` Osd, priority 18, `frontend:0x0083`)
  under the navigator map (`Navigator.show`, viewport priority 12): the map
  covered the bezel's top and left edges and its glass. A plate now goes
  under a preview only when the preview's viewport priority is >= the plate's
  layer (its Osd viewport priority). A plate above a lower-priority preview
  stays on `kOsdView`, even when it is the lowest page-background layer.
- Catalog (Osd 10 / CarViewport 12) and MultiPlayer (Osd 10 / car viewports
  12) keep their plates under the cars.
- Validation: bench drive in ValoCity (Baiern, `--bench-shots`). Before, the
  map covered the frame; after, the frame is drawn over it. The
  `scene_mesh_cache` test (#746) now calls the renderer's
  `osd_plate_view` with the captured widget and viewport data. It checks
  the bezel, parts strip, catalog, modal purchase plate, fullscreen page
  and dialog, edge contacts and mixed priorities in both orders.

### GPS after an impact (#746)

In TestTrack the navigator frame stayed visible after the crash but the
map vanished. The camera and all 70 draws were present. A diagnostic
clear showed the missing geometry. This started when the last world
pass had 48 draws and qualified for Vulkan worker recording. Binding
the particle index buffer alone reproduced it, even with the particle
draw itself removed. See [the Vulkan fix](../rendering/backend.md#index-width-after-worker-draws-746).

For the 60 Hz replay use `--bench-map TestTrack --spawn-car
cars/racers/Baiern.rpk:0x6 --seed 3 --bench-time 13 --bench-drive 14`,
`--bench-shots <out> --bench-shot-every 0.25` and
`--bench-keys assets/validation/perf-baseline/impact.keys`. B looks
back at the damaged nose. Before, captures 39, 41, 42 and 43 lost the
map. After, all 57 kept it, with car instancing on and off. Both worker
runs passed synchronization validation. The 15 vehicle fingerprints
also matched the corresponding serial runs.

## File texture replacement and hidden preview viewports

The MWM DriverSelect chain uses ResourceRef.makeTexture, duplicate,
RenderRef.changeResource and RenderRef.create. makeTexture supplies a file path
rather than an RPK texture ID. RenderRef now stores per-instance
texture_file_replacements alongside RPK replacements; duplicate and instance
creation copy the paths by value. Scene collection maps the original texture
resource to matching mesh slots and publishes the replacement path. Replacing
the same source updates its file entry; replacing it with an RPK texture clears
the file entry. Geometry/shared mesh textures are unchanged. This closes the
file-backed material path without changing production Java or inventing an
executable special case for DriverSelect. It does not implement all possible
dynamic texture resource queries such as standalone makeTexture IDs.

`gameref_active_cameras` excludes bound aliases and cameras whose non-null
viewport is inactive or missing. Cameras with no viewport retain their prior
eligibility. Thus Osd.hide / Viewport.deactivate stops the scene preview even
when a script retains its scene camera and render objects. Reactivating the
viewport makes its camera eligible again; no model is forcibly destroyed.

Reference checks: DriverSelect.java RefreshRender/exit and Osd.hide, SLRR_rev
src/runtime/viewport-native.ts deactivate, plus slrr-reverse native signatures
for makeTexture/changeResource. No external implementation copied.

Release build and driver_selector, driver_mask, physics_position pass. The
selector fixture uses actual humans.rpk / vin.SCX and verifies the file path
reaches a collected material slot through registered natives; subsequent
changes preserve prior copies. It also tests viewport deactivate/reactivate/
destroy against fullscreen camera selection. Synthetic paths do not assert
image decoding or a visual skin comparison; gameplay remains to validate.
Evidence: `assets/validation/driver-selector/after.txt`.


PR #155 gameplay validation (17 November 2026): the user confirmed seated
driver behavior and then the MWM DriverSelect skin/menu fixes. No production
Java was modified. scripting/natives.md now records file-backed texture propagation,
viewport lifetime eligibility and remaining dynamic-texture-ID limits; its
stock registration totals are synchronized with the Python checker (339
bodies, 3 explicit no-ops, 34 missing, 376 total; 31 active missing plus 3
leftovers). ENGINE_CONTRACT.md states the generic material/camera rules.

## Garage paint booth (#64)

Body paint, spray and decals were inert: the three `Painter` natives were
unbound, and no world-pointer event ever reached `Painter.handleEvent`, because
only the Mechanic received part clicks.

Events. `MouseCursor.addHandler` registers `EVENT_CURSOR` on the cursor
GameRef. `src/boot/mainloop.cpp:dispatch_world_pointer` now emits `EC_HOVER`,
`EC_LEAVE`, `EC_LDOWN`, `EC_LUP` and `EC_LCLICK` from that GameRef whenever
the Mechanic thread is not running (see scripting/runtime.md). The
press/release edges come from `HostInput::world_press` / `world_release`,
set only for a left press that missed every OSD widget. `GameRef.getInfo`
answers `GII_CATEGORY` (7) with `GIR_CAT_PART` (9) for parts, which the
Painter, CarMarket and garage drop handlers test. Vehicles are not yet
reported as `GIR_CAT_VEHICLE`.

Natives. `src/natives/natives_painter.cpp:register_painter_natives` binds
`paintPart`, `doPaint` and `xPaint`. Each picks the part under the pointer
with `src/resources/scene_instances.cpp:scene_instances_pick_surface`, which
also returns the hit mesh, its paint slot and the hit point and normal in the
mesh frame. The executable (slrr-reverse notes on 0x004827D0, 0x00482960,
0x00482C00) queues `paint 0 0 <color> 0 -1` and `bigdecal ...` commands on the
picked part; the host draws directly instead:

- `paintPart` fills the part's own texture with the can colour.
- `doPaint` projects the brush (`misc.garage:0x0102`, a soft dot) or a decal
  with `src/resources/paint_texture.cpp:paint_stamp_mesh`: a square `size`
  metres wide, along the hit normal, oriented to screen up (including
  mirrored part frames), turned by
  `rot` and mirrored by `flip`. Only paint-slot triangles facing the stamp
  inside a depth slab are painted; each texel blends once per stamp. Other
  panels whose bounds the stamp reaches
  (`src/resources/scene_instances.cpp:scene_instances_paint_targets`) and
  whose triangles it covers (`src/resources/paint_texture.cpp:paint_stamp_reaches`)
  are painted too, in their own frames, so a decal across a door seam lands
  on both parts. A preview can therefore span several textures.
  `temp = 1` (the decal preview) is drawn over a copy and replaced by the next
  preview.
- `xPaint` and `painter_tick` (two host frames without a refresh) take the preview off.
  A texture created only for a preview gives the part its previous texture
  back.

These orientation, size and expiry rules are host approximations.

Textures. `paint_texture.hpp` keeps Painter textures in host memory with ids
`0xFFFFxxxx`. `src/resources/part_runtime.cpp:assign_texture` shows them in
the part's paint slot like a pack colour (`Part.setTexture` accepts them) and
reclaims one after three host frames without a live part, resource wrapper
or open save reader using it. This also reclaims unused loaded-skin textures and preserves
ids through synchronous part rebuilds. A part draws on a copy when it
shares its texture. `scene_instances_texture` maps the id to a `paint:` path;
`src/render/bgfx_osd.cpp:paint_texture_handle` uploads it with a box-filtered
mip chain and again on each change. Images start from the part's current
paint (DXT/DDS/PNG/PTX decoded by `paint_image_from_texture`).

File-backed decals. Stock `Decal(String)` calls `ResourceRef.makeTexture`,
then Painter receives only `brush.id()`. Previously `makeTexture` stored a
filename but left that ID at zero. It now allocates a live native texture ID
and type 7. `scene_instances_texture` resolves its canonical wrapper's file;
file-texture duplication creates an independent handle, and aliases carry the
type so career saves can serialize purchased decal sets. The PNG serializer
also accepts these file resources. Loaded image resources stay alive while
native resource wrappers refer to them (`gameref_uses_resource`).

Saves. `Part.save` and `Vehicle.saveSkin` write the texture through
`File.write(ResourceRef)`: `ResourceRef.set` types it 7 and its save blob
(SDAT trailer or JSON `blobs` entry) carries a PNG (`paint_png_encode`,
fixed-Huffman deflate).
`src/natives/natives_io.cpp:sdat_load_texture_blob` restores it on
`readResID`; an empty stock blob reads the JPEG side file `<save>.<ordinal>`
that the original game writes. Stock MWM saves with painted parts therefore
load their paint. OpenSLRR saves are not meant to be read by the original
executable.

Paint-can preview follow-up. Paint cans share the resource flags (640) used
by the host's reconstructed world-cue animation. Applying its half-metre bob
and transparency in the tiny inventory cells moved the cans partly or entirely
offscreen. `src/resources/scene_instances.cpp:collect_root` now applies that
world-space animation only when collecting the active world, not the separate
local worlds of inventory previews. The stock script's preview camera remains
authoritative. The real-asset `trigger_markers` regression checks stationary,
opaque paint cans in a local preview and preserves the active-world marker's
rotation/bobbing and sensor behavior.

Decal picker. Painter is the only stock user of the legacy
`Osd.createButton(rid, ...)`: `Osd.createIcon` creates a `native button`
type (`misc.garage:0x008C`) in the Osd group and `Osd.event_handler` turns its
`EC_LCLICK` into `osdCommand(CMD_DECALBUTTONS + i)` by matching the object's
`id()`. `src/natives/natives_gameref.cpp:bind_icon_button` gives that GameRef
a live id and a hit-only OSD widget sized from the cfg render mesh; the click
handler in `src/boot/boot.cpp` emits `EC_LCLICK` from the icon instead of an
osdCommand. Before this the slots took no clicks, so only the first decal of
the shown page could be painted.

The garage builds the Mechanic's parts bin even when it reopens straight
into body paint. Its never-shown `InventoryPanel` Osds had visible hit boxes
at layer 15 over the paint-can and decal slots, so after a catalog visit those
clicks reached the parts bin. `osd_on_field_write("vp")` now keeps an Osd's
widgets hidden until its viewport is activated (ENGINE_CONTRACT.md).

Decal thumbnails. `setDecalButtons` duplicates the button render type,
swaps its texture for the decal and creates
`RenderRef(slot, copy.id(), "decal button")`. A duplicated render type is now
a live resource (`ResourceRef.duplicate` in `src/natives/natives_resref.cpp`),
so `copy.id()` aliases the copy and the instance inherits its replacement.
`RenderRef.create` (`src/natives/natives_renderref.cpp`) then draws that
texture as a flat picture over the slot's hit box, and destroying the instance
removes it. The button mesh itself is not drawn.
Projection/preview behavior remains the host approximation described above.

## Per-axis gamepad fallback (#96)

`src/platform/host_input_mapping.hpp` shares the production mapping and analog
steering policy between mapped_axis and host_input_update_controller. Defaults
(left stick steering, RT throttle, LT brake, B handbrake) remain available when
an unrelated pad action is added. An explicit pad binding for a driving axis
replaces that axis's default. A physical channel assigned elsewhere cannot
also drive its default action; the two steering halves are checked separately.
Keyboard steering retains priority and its digital classification. Explicit
analog steering still uses its configured transfer function. Smoothing, forced
axes and the Y/reverse fallback are unchanged. SDL3 peripheral polling (#188)
now lives in `src/platform/host_input_devices.cpp`; device 2 preserves the legacy
pad schema while slots 3+ expose simultaneous signed joystick axes/buttons/hats.
Explicit wheel/pedal bindings replace the corresponding pad default, and analog
classification uses actual peripheral axis metadata. Unavailable signed bindings
are skipped to avoid a false midpoint value on focus loss or disconnect.
The `sdl_input` suite exercises these paths with SDL virtual devices.

Release build, pad_fallback and script_safety pass. The new fixture supplies
synthetic physical values to the same pure production mapping helpers, testing
extra horn/camera buttons, per-axis overrides, reassigned triggers/B, half-stick
claims, keyboard priority, explicit analog remaps and short input spans. No
hardware or full options-screen interaction is asserted. Evidence:
`assets/validation/pad-fallback/after.txt`. Native coverage --check remains
current; no native signatures or production Java changed.

## Rebind listener on a sim rig (four peripherals)

Report: on a rig with four peripherals (wheel base, pedals, shifter, button
box) one control could not be assigned; the button stayed on "PRESS A KEY...".

Cause, from the code (not reproduced on that rig): both Options screens
(`OsdxOptions.captureTick`, `OptionsDialog.animate`) first waited until
`Input.activeAxis` returned -1 on every device, then took the first device in
list order with an active channel. A channel that never rests blocked the
first step forever: an H-shifter in gear, a latched toggle, a rotary encoder
position held as a button, or an axis whose SDL initial value differs from
its rest. Even past that step, a lower device id with any active channel won
over the one the player touched. The old screen also scanned only
`controlSet.nDevices`, the devices present when the set was made. Separately,
a wheel with an SDL gamepad mapping could become the primary pad, whose raw
channels the listener never reads, so its extra buttons and pedals could not
be bound.

Fix: `InputCapture` (`src/platform/host_input_capture.hpp`) watches every
channel of every device, snapshots the rest once nothing moves, ignores what
stays held, takes the farthest move and waits for its release; each screen
shows the steps in a dialog (`OsdxOptions.buildCapture`). Only an SDL device
of gamepad type can be the primary pad. `InputDevices.applyCapture` derives the
range from the rest and the direction instead of the old "above 0.95"
guess. Device classes (`InputKind`: keyboard, mouse, pad, wheel) are exposed to
the host filters and to Java; `drive_steer_kind` reports the steering class.

Validation: Release build; `sdl_input` 2/2 (adds `capture_on_a_rig`: a stuck
shifter, an end-stop and a reversed pedal, a centred wheel, a toggle, a noisy
axis, a late device, the cancel click; and a gamepad-mapped wheel that must
not take the pad alias); `pad_fallback` passes. Both patched screens compiled
with `compile_game_sources` (the compile root first rebuilt HEAD's three
classes byte for byte). Not run in game, not checked on a real rig.

Not done: per-class filter settings (separate dead zone and gamma for pad and
wheel); today the Options sliders still apply to every class.

## Car controls per device class (#405)

Request: the input classes split by #393 (keyboard, pad, wheel) should each
have their own car controls in the menu, and the force feedback settings
should go further.

Change: the patched `ControlSet` has 118 controls; `carSlot(class, column,
c)` gives each class a primary and a secondary slot per car control (stock
0-9 and 15-24 stay the keyboard and mouse ones). In OSD v2, CAR CONTROLS has
a tab per class (`OsdxOptions.buildCarKeys`, one sub-page each, a `TabBar`)
and opens on the wheel tab when a wheel is connected, else the pad tab. The
listener takes only the tab's class (`InputDevices.captureBeginKinds`), so a
wheel at rest cannot steal a keyboard binding. On opening, `sortCarControls`
moves a binding that sits in another class's slot (an older file, or the
classic screen) to a free slot of its class. The steering halves pair inside
any column (`ControlSet.carControl`). The force feedback settings moved from
the RESPONSE column to their own sub-page (see the vehicles notes, #405).
Game and suspension controls are unchanged.

Validation: the io and game classes compiled with `compile_game_sources` (the
stock `ControlSet.java` first rebuilt the MWM class with only 1-ULP float
constant differences); `sdl_input` 2/2. Not run in game.

Limitations: the classic Options screen still shows only slots 0-9 and
15-24, so pad and wheel bindings sorted into their slots are not shown there
(they still work). The stock game reads the file but drops the pad and wheel
slots. Gamma and dead zone stay shared by every class.

## Live input, analog handbrake, transmission and clutch, framerate option

Requests: make the handbrake an axis; show the transmission and the clutch
as two choices; remove FRAMERATE (useless since the 1000 Hz physics); a
player saw no LIVE INPUT meters with his device until he rebound a key, while
a pad worked and driving was fine.

LIVE INPUT cause: the meters read `Input.getInput`, the player's controller.
`Dialog.show` resets that controller to the menu group alone
(`ControlSet.MENUSET`), and the car controls are group 1 (`DRIVERSET`),
activated only by the garage and the track. So in Options no keyboard or
wheel car binding existed on the controller; only the pad's built-in
fallback (`input_mapping::pad_fallback`: steer, throttle, brake, handbrake)
moved the meters. A rebind calls `setcontrol(cs)`, which adds every group,
hence "fixed after a remap". Fix: `OsdxOptions.buildControls` calls
`setcontrol` with the loaded set, as a rebind does; `OptionsDialog`'s
`Dialog.hide` restores the previous groups.

Handbrake: `HostInput::drive_handbrake` is a 0..1 float (was `axis > .5`);
`drive.handbrake` is `0.3 x pull` (a key still gives the old 0.3), the slide
correction stops past 5 % pull, the HUD lamp lights past 5 %. A lever bound
through CAR CONTROLS already maps as an analog half axis
(`InputDevices.applyCapture`). LIVE INPUT shows it; RESPONSE has a HANDBRAKE
DEAD ZONE (no gamma: the handbrake has no smoothing entry, and the stock
`vasp` order is fixed). The dead zone handler wrote only the keyboard slots
(`c`, `c + 15`), so since #405 pad and wheel bindings ignored every dead zone
slider; it now writes all six slots of the control (`ControlSet.carSlot`),
and the steering one both halves.

Transmission: still one `Config.player_transmission` (0 manual, 1 auto,
2 manual + clutch pedal, 5 semi-auto; `read_options` accepts only these), so
the GAME page shows TRANSMISSION (AUTO, SEMI-AUTO, MANUAL) and CLUTCH (AUTO,
MANUAL) and `OsdxOptions.setTransmission` combines them. A manual clutch
exists only with the manual gearbox: choosing it moves the gearbox to MANUAL,
another gearbox shows the clutch as AUTO and remembers the choice for the
session.

Framerate: removed from both Options screens; the host always blends car
poses (see [physics-tick.md §2](../vehicles/physics-tick.md)).

Validation: Release build; `options_retry`, `pad_fallback`, `menu_debounce`
pass. `OptionsDialog` and `OsdxOptions` compiled with `compile_game_sources`
in a copy of the game root (HEAD's sources first rebuilt both shipped classes
byte for byte). Not run in game; the LIVE INPUT fix is not checked with a
wheel or keyboard yet.

Limitations: while Options are open every group is on the controller, as
after any rebind (look keys included). The classic OptionsDialog screen keeps
its combined TRANSMISSION list. No handbrake gamma.

## Pointer gestures and race cameras: review notes on PR #308 (#295-#299)

Verified on the PR branch (f422ebb), by reading the code; not run in game.

- The loading dialog's click/Enter to continue does not use window messages:
  `src/boot/mainloop.cpp:mainloop_frame` polls `GetAsyncKeyState`
  (VK_LBUTTON, RETURN, SPACE, ESCAPE) with its own armed/held edge. Gating
  `WM_LBUTTONDOWN` under the plate therefore cannot break the skip.
- Stock `ControlSet.java` binds look keys only in group 3 (`CAMTURNSET`):
  arrows at 0.005 (yaw) and 0.003 (pitch), the same constants the host had
  hard-coded. No group binds axes 7/8 on a gamepad, so routing the look
  through `host_input_camera_axis(controller, axis)` keeps stock speed.
- `angle offset gain rate` is used beyond ROC: `City.java` night races
  (start orbit around the bot, finish orbit) call `angle 0 4.0 0.7853` then
  `dist 5.5 6.5`, and `angle 0 0` with `dist 8.0 16.0` at the start. These
  paths were not run in game by the PR.
- A held follow camera (`follow_hold`, set by `setMatrix` on the bound
  follow camera or by a positive `angle` gain) is clamped to the `dist`
  range every frame and released only when gain is 0 and the eye is more
  than `dist max + 0.5` from the car, or on a right-drag. A staging point
  beyond `dist max` is pulled in at once; City day races stage at about
  7.2 m with the default `dist 1 10`, so they hold.
- `zoom` keeps `aov_goal`; the camera constructor (`natives_osd.cpp`) and
  the cockpit camera rebind (`part_runtime.cpp`) set `half_aov` directly but
  not `aov_goal`, so a reused camera eases back to an older zoom goal.
- `host_input_cancel_pointer_gestures` turns a held world button into a
  `world_release`, which `dispatch_world_pointer` emits as cursor event 2
  in the frame after the boundary, without a matching press in that scene.

## Chase camera reads ext_camera (#529)

Request (Elias): put `ext_camera 100 0,1.1,-0.3 0.0,1.0,-2.0 0,0.0,0.0 5`
(the Rotaro Mx7 mod's) on every car. The host read no `ext_camera`: the
chase view was fixed at 7 m, 1.4 m of lift over a point 1.1 m above the car,
and 42 deg.

What the exe does:
- The cfg handler 0x443d40 reads `%f %f,%f,%f %f,%f,%f %f,%f,%f %f` into the
  last `driver`/`controller` entry (0x90 bytes from car +0x1784).
- It multiplies the fov by `Config.camera_FOV` (0.625) and the distance by
  `Config.camera_distance` x 0.2 (5 x 0.2 = 1).
- Without the line, the entry defaults to: move 0,0,0; look
  0,0,-camera_look_ahead; attach 0,-(go_above+1),-(go_behind+10);
  distance 1; fov 100.
- Taking the camera (0x449752 -> 0x48ce30) sends `look <car> <look> 0,0,-1`,
  `move <car> <move> <distance> <attach>` and `zoom <fov>` (when the fov is
  past a threshold).
- So the first vector is the point followed on the car and the second the
  point looked at; the third is `move`'s attach offset (0 on every car, not a
  tilt). The last number is the distance (m).

Change (OpenSLRR):
- `part_config` parses `ext_camera` (`PartConfig::ExtCamera`, the last line
  wins) and `part_ext_camera` returns it.
- `driving_camera_pose` uses it for the normal chase view, not the cockpit,
  TV or script-attached views. The chase view was tuned by eye with the
  stock line `120 0,1.8,0 0,1,-2 0,0,0 5`, and the host's angles are vertical
  degrees, not the exe's zoom (stock 75), so a car moves the view by its
  difference from that line:
  - angle 42 x fov / 120. The speed widening (up to +20 deg on 42) and the
    acceleration pull-back (up to 1.2 m back and 0.8 m in at 7 m) are
    proportional to the car's angle and distance, so they follow its
    ext_camera (Elias: the dynamic FOV did not follow it);
  - default distance 7 x distance / 5;
  - followed point 1.1 m above the car plus (move - 0,1.8,0): sideways and
    lengthways along the car, upward in the world;
  - aim: the followed point plus (look - 0,1,-2).
- Walls now pull the eye in toward the followed point (it was the aim, the
  same point before).
- The 24 patch racer cfgs carry Elias's line. With it the angle is 35 deg, the
  eye 0.7 m lower and the followed point 0.3 m further forward.

Validation:
- Build: `slrr_host` Release.
- CoupeSport on Tsukuba, bench drive at 10 s: with the stock line the view is
  as before; with the new line the camera sits lower and closer, the car fills
  more of the frame and its exhausts show above the HUD.
- Not checked in game by Elias yet.

## Camera settings and validation (#746)

The options reader now samples both Config multipliers. The parser keeps
the lens on each numbered camera and the host uses the spring attachment
in camera space. The wheel anchor reads the hub and tyre width on every
query. Seat-mounted views default to a fixed lens. Configurable free-camera
controls no longer actuate the handbrake, ignition or starter. See
[the camera contract](camera.md#stock-camera-parameters-746) and
[the input replay](../../assets/validation/perf-baseline/README.md#camera-replay-746).

Release tests passed for camera config, part config, options, SDL input
and race camera ownership. Two 11 s frame-locked career drives with the
substitute save described in [performance.md](../rendering/performance.md#reproduction)
captured chase, hood, bumper, interior, wheel, seats, top and free views in
Valo City and TestTrack. At TestTrack the interior stayed at 48.30° at
frames 180 and 195. The chase changed from 38.46° to 38.85° over frames
600–660. Free flight moved the eye at simulation time 22.53333 s from
frame 390 through 465. Driving resumed by frame 480 at 22.73333 s.
Script timers and an externally replayed car path still run during a
simulation hold. The traffic, fake racer and police cfg files stay stock.

The TestTrack Baiern run with `impact.keys` stayed at zero shake on the
shipped configuration. Enabling `shake_bump 2` and chase `shake 1` in a
disposable copy gave zero at 95.08 km/h (frame 540). The car hit the
barrier around 9.2 s. The chase amplitude before blending measured
1.1733°, 0.1588°, 0.0215° and 0.0029° at frames 555, 570, 585 and 600
and returned to zero by frame 630. This checks the impact envelope.
It does not quantify perceived judder on every surface. In Valo City
`map.keys` showed the chase inset over the large map and restored the
GPS in the main view twice.

## Driving camera director and camera.cfg (#561)

Request (Elias): rebuild the driving camera on `ext_camera`. Ihor's camera
PRs (#476, #493, #492, #500) had behaviour worth keeping but a script
backend. The new camera should have:
- one SWITCH CAMERA key with blended changes (chase, hood, interior, plus a
  new front bumper view);
- LOOK BACK;
- F1 for wheel, between the seats and top;
- F2 for a free camera;
- a global `camera.cfg` (one set of views for every car, no per-car lines)
  that changes every view, seat position included, without host code;
- options for the FOV and the dynamic FOV, with a clamped widening (it went
  to +20 deg).

Design: the views are computed host-side, at draw time, on the drawn car
pose. Ihor's providers ran in the script VM: they cost about 8 natives and 6
allocations per frame and read a one-frame-old car pose (2.2-2.6 px judder on
NEAR). From his work the director keeps:
- frame-rate-independent `1 - exp(-dt k)` smoothing;
- the bumper and hood eye placement from the bounding box.

His slide, lag, lean and speed-shake effects were tried and removed (see
the tester feedback below).

Not kept:
- the provider and mod-key APIs;
- the patched `Track`: Track is a MWM class without a byte-exact source.

The host withholds the camera hotkeys in `host_input_check_hotkeys` instead
of patching Track.

Tester feedback (Elias):
- First try: the shake was uncontrolled. It moved the eye by up to 0.15 m at
  9 to 18 Hz, and raw velocity steps set off its jolt.
- Second try: the UG2-style follow effects were too much for SLRR, where
  cars are rarely at 300 km/h, and gave headaches. Those effects were the
  yaw toward the slide, the heading lag, the lean, the aim ahead and a
  permanent speed shake. A chase built straight from the ext_camera points
  no longer matched the view he knew.

Now:
- the chase is the stock follow camera from before #561, with the #529
  ext_camera mapping;
- the speed widening keeps the `dynamic_max` clamp (8 deg);
- the shake fires only on bumps and knocks (a vertical velocity change past
  25 m/s^2, or braking and cornering past 4 g). It turns the aim and dies
  out at 8/s.
- Orbit (Elias): the mouse look should resist like a spring. The drag
  weakens toward the limit (`resist`); a held button lets a share of the
  spring draw it back (`hold`); after a release, a damped spring brings it
  home (`spring`, `return`). Before, it was an exponential ease. Elias
  then asked for no return delay (`return 0`) and a heavier drag: 0.0018
  rad per pixel instead of 0.003 (`mouse`), resist 0.7.
- Shaking at speed: the chase eye rode with the car only on the camera
  step. The physics thread can publish the car between that step and the
  draw, and the eye then lagged it by a tick. It now rides on every query,
  as the stock follow camera does. The mouse was also applied on each of
  the ~8 pose queries per frame; it is now applied once.
- Third try: Elias set every shake value to 0. The shipped camera.cfg and
  the code defaults have no shake; `shake_bump` and the views' `shake`
  turn it back on.

Fixed on the way: `gameref_orbit_world_camera` seeded every follow camera at
7 m, so `ext_camera`'s distance never reached the chase view (#529). It now
starts at 7 x distance / 5.

C is the clutch's default key, so SWITCH CAMERA defaults to V.

Validation:
- Build: `slrr_host` Release builds without warnings.
- `tests/test_camera_config.cpp` (standalone `cl`; this build has
  BUILD_TESTING off): passes.
- Java: on `build/opts454-root`, ControlSet, OptionsDialog and OsdxOptions
  first rebuilt the shipped classes byte for byte (header aside), then
  compiled with the change.
- Bench drive (CoupeSport, ValoCity, `--bench-shots`, a temporary hook
  pressing a camera key every 10 s):
  - chase, hood, bumper, wheel, between the seats, top and top look-back
    render as intended;
  - interior showed the inside of the driver's neck with `znear 0.03`, and
    renders the dashboard with 0.2, the stock cockpit's value.
- Same drive with free-running physics (`--bench-realtime`), camera pose
  logged at every query, director against the stock follow path: the same
  eye jerk (both under 1 mm per frame at 45 km/h).
- In game (Elias): chase follow, shake removal and the orbit spring were
  tuned over four rounds, then approved for merge.

Limitations at #561 (see [the later checks](#camera-settings-and-validation-746))

- The free camera, the F1 views and the blend between views were not
  reported on in game; the bench car crashed into a house within 10 s and
  stood still for most bench views.
- The shaking Elias reported at speed was not reproduced on the bench
  (straight line, 45 km/h). Its likely cause (the eye riding with the car
  only on the camera step) is fixed, but not confirmed by a measurement.
- The wheel anchor is a box estimate (left side, rear wheel), not the wheel
  hub.
- The free camera has fixed keys. It leaves the car coasting; it does not
  pause the game.
- A script camera that is not on the driven car (the stock TV view) leaves
  the stock F1 to F9 keys to the script, so F3 still returns to the follow
  camera. A staged chase on the car is posed by the host only after a camera
  key is pressed.

## Reborn (LE2MWM) catalog with engine-type pages (#545)

Request (Elias): adapt SLRR Reborn's `Catalog.java`, LE2MWM's.

Change:
- `patch/sl/Scripts/shops/src/Catalog.java` is Reborn's, with two changes:
  - Buying a car uses the stock MWM car lot (the current car goes to the lot,
    the new one to the garage); Reborn's `GarageCars` fosse is not ported.
  - Its `CMD_INTERNET` handler (Reborn's `Internet` section, no button calls
    it) is removed.
  - The part pages keep the original layout and black names (Elias): Reborn
    had moved the parts (a fixed 0.39 top, other row spacing) and coloured
    the names 0xFF751A00.
  - Its pages already cover OpenSLRR's catalog changes: SWAY BARS reads
    `parts:0x021F` (the stock anti-roll bars' parent), and the pulleys are
    filed under each engine type's MISC page.
- Its engine pages sort parts by engine type: inline 4 (0xA...), inline 6
  (0xB...), V6, V8 (0xC...), V10, V12, V16, other. They read categories
  LE2MWM added to `parts.rpk`. `scripts/le2mwm_categories.py` (stock game,
  Reborn game) lists them and the Reborn engine packs' filing into
  `scripts/le2mwm_categories.json`; `build_patch_rpks.py`:
  - writes a patched `parts.rpk` with the 63 new folders at their LE2MWM
    ids (Reborn re-declares some stock ids, such as "veesix" on 0x25D and
    0xF23C; the game resolves those to the stock folders, so they are left
    out);
  - files the three engine packs' parts as Reborn does (146, 75 and 80
    parts; ids unchanged), the #540 turbo parts and the RC-S6R by kind in
    their pack's engine type; engine kits stay in the "Engine" kit folder
    the ENGINE KITS page reads.

- ENGINE KITS showed the Prime "Gold Edition" taillights, hood, mask and
  grill (Elias): the MWM DestructionTools pack files them under parts.rpk
  0xF23C (its dependency 4 is parts.rpk), the kits' category, in the stock
  catalog too. The patched DestructionTools.rpk moves the taillights to the
  lights (0xF24C) and the rest to the Prime's body ">Replacement" folder.

- The RUNNING GEAR page drops Reborn's FACTORY SUSPENSIONS, SHOCK
  ABSORBERS, SPRINGS, BRAKE SYSTEMS and SWAY BARS entries (Elias: nothing is
  filed there).
- RUNNING GEAR KITS (parts.rpk 0xF249) gets one kit per stock car model
  (24, the WRC included): `scripts/gen_running_gear_kits.py` reads the same
  spawn logs as `gen_engine_kits.py` and lists the car's running gear
  (parts.rpk) and wheels (parts\wheels.rpk) as many times as the car
  carries them: four suspensions, two springs, shocks and brakes per axle,
  the anti-roll bars, four rims and four tyres. The kits are
  `parts/scripts/rgkits/kit_<car>_running_gear` in the patched parts.rpk.

Validation:
- Build: `Catalog` compiles in the game scripts; the packs keep every id.
- Not checked in game yet.

Limitations:
- No stock V6, V10, V12 or V16 engine: those pages are empty unless a mod
  fills them.
- Reborn's GarageCars and Internet sections are not ported.
