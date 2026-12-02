# Career script contract: members the host uses

The career logic is script code: `java.game.GameLogic`, `Player` (a
`Racer`), `Vehicle`, `java.util.Config`, the `Track` subclasses and the
`Scene`/`GameState` screens. The host reaches into some of these classes
**by member name**. A mod that replaces one of them (same fully qualified
name, new body) must keep every member below with the same type and meaning,
or lose the host feature that uses it.

Since #534 these lookups fail soft. They go through
`src/jvm/script_contract.cpp` (`include/slrr/script_contract.hpp`). When the
class, or its superclasses, does not declare the member, the host logs one
line the first time and then carries on:

```text
[script-contract] missing java.game.GameLogic.timeFactor (static field read): the class does not declare it; the host continues without it (docs/scripting/career-contract.md)
```

- A read returns what the slot holds (usually Void); the caller's fallback
  applies, as listed in the last column.
- A write is still stored, because other host code may read it back.
- A static call is skipped and returns Void.
- A class that cannot be found is reported the same way ("the class is not
  loaded"), naming the class and member.
- Each `class.member` is reported once per process.
- Names starting with `_` (`_autoNewPlayerName`, `_hostVehicleHud`) are
  host-private slots. They are never checked, and scripts must not use them.
- A write made before its class has loaded (the boot seeds in
  `src/natives/natives_boot.cpp:CLUBMEMBERS`) is not checked. Loading the
  class there would run its static initializers early.

UI classes (`MainMenu`, `OptionsDialog`, `CarSelect`...) have their own
list and warning helper: [ui/script-contract.md](../ui/script-contract.md).

Evidence: static reading of `src/` at the #534 change (base `84093fe`);
re-grep `java.game.GameLogic`, `java.util.Config`, `"java.game.Player"` and
`"java.game.Vehicle"` after changing the host. The helper itself is tested
with synthetic classes (`tests/test_career_packs.cpp`). The same test checks,
when a stock MWM 2.2.1 copy is at `game/`, that the stock `GameLogic`,
`Player`/`Racer`, `Vehicle` and `Config` class files declare every member
listed here, so the stock game logs no contract line. No replaced career
class has been played in game.

## java.game.GameLogic (statics and static methods)

| Member | Access | Host code | Why | If missing |
| --- | --- | --- | --- | --- |
| `actualState` | read | `src/boot/mainloop.cpp:mainloop_adopt_section`, `src/boot/boot.cpp:start_init`, `src/boot/boot.cpp:run_tree_smokes` | adopt the section the script switched to (`changeActiveSection`) | the host keeps its current section |
| `actualState` | write | `src/boot/section_machine.cpp:change_active_section` | host-driven section changes (`--auto-new`, `--bench-career`, `--spawn-car`) | stored anyway |
| `garage` | read | `src/boot/boot.cpp:boot_probe` | adopt the Garage that `Init` built | the host builds its own `Garage` |
| `garage` | write | `src/boot/section_machine.cpp:set_garage` | publish the host-built Garage | stored anyway |
| `player` | read | `src/boot/section_machine.cpp:ensure_player`, `src/boot/section_machine.cpp:begin_selector_preview`, `src/platform/host_input.cpp:host_input_player_controller`, `src/natives/natives_resref.cpp:player_car_pack`, `src/resources/part_runtime.cpp:player_render`, `src/resources/part_runtime.cpp:part_vehicle_hud`, `src/render/debug_overlay.cpp:draw_vehicle_tab` | the career player: controller for hotkeys, current car's pack for the catalog, driver render, vehicle HUD, debug panel | no hotkeys, car pack, driver or HUD from the player |
| `player` | write | `src/boot/section_machine.cpp:ensure_player` | seed a `Player` before `Init` when there is none (menus need `player.controller`) | stored anyway |
| `carrerInProgress` | write, read | `src/boot/boot.cpp:boot_probe` (`--bench-career`), `src/boot/section_machine.cpp:auto_new_career` (log only) | mark a benchmark career as running | stored anyway; log shows -1 |
| `gameMode` | write | `src/boot/boot.cpp:boot_probe` (`--bench-career`) | career mode for the benchmark | stored anyway |
| `MapBox` | read | `src/boot/boot.cpp:boot_probe` (`--bench-map`) | find the track to start (a `Vector`) | "no MapBox track matches" |
| `time` | read | `src/boot/mainloop.cpp:mainloop_frame`, `src/resources/part_runtime.cpp:part_lamp_lit` | sun clock, clock text, night lamps | sun clock stops following the script; lamps assume midnight |
| `time` | write | `src/natives/natives_io.cpp:syncGameTime`, `src/natives/natives_boot.cpp:CLUBMEMBERS` (seed 12:00) | `System.syncGameTime`; default before `GameLogic` runs | stored anyway |
| `timeFactor` | read, write | `src/boot/mainloop.cpp:mainloop_frame`, `src/render/debug_overlay.cpp:draw_render_session` | clock speed; debug clock-speed slider | slider starts at 4x |
| `timeRefresher` | read | `src/boot/mainloop.cpp:mainloop_frame` | the host clock tick runs only without a live script refresher | the host ticks the clock text |
| `dayTxt`, `timeTxt`, `day` | read | `src/boot/mainloop.cpp:mainloop_frame` | compatibility clock text when no refresher runs | no host clock text |
| `day`, `CLUBMEMBERS` | write | `src/natives/natives_boot.cpp:CLUBMEMBERS` | boot seeds (unchecked, class not loaded yet) | stored anyway |
| `CARCOLORS` | read | `src/resources/part_runtime.cpp:vehicle_spawn_stock` | default paint of a `--spawn-car` | no default paint |
| `_autoNewPlayerName` | write | `src/boot/boot.cpp:boot_probe`, `src/boot/section_machine.cpp:auto_new_career` | host-private: the name the new-career dialog leaf fills in | never checked |
| `load(String)I` | call | `src/boot/boot.cpp:boot_probe` (`--bench-career`) | load a career for the benchmark | "career load failed", exit 12 |
| `setTime(F)V` | call | `src/boot/boot.cpp:boot_probe` (`--bench-time`), `src/render/debug_overlay.cpp:draw_render_session` | set the hour; the host sun follows | only the host sun moves |
| `changeActiveSection(GameState)V` | name match | `src/jvm/jvm.cpp:SceneTransitionScope` | a call to this method on `GameLogic` is bracketed as a scene transition | not a lookup, nothing to log |
| `kismajomCheck(String[])I` | host native | `src/natives/natives_script.cpp:kismajomCheck` | the host binds it | keep it `native` |
| `save`, `load`, `loadDefaults` | script | `src/natives/natives_lang.cpp:loadDefaults` (comment) | the script writes the career through `java.io.File`; the host only stores the bytes | — |
| `SAVEFILEID_MAIN` (0x87654321) | mirrored | `src/natives/save_json.cpp:kCareerId`, `src/natives/natives_io.cpp:kCareerFileId` | names the career layout in JSON; marks a career main file for the missing-pack list | a different id is saved as `values` and not treated as a career |

`boot_probe` returns 4 when `--probe` (`run_tree_smokes`) cannot load
`GameLogic` at all. That is a development smoke test, not the game path.

## Player (`java.game.Player` extends `Racer`)

| Member | Access | Host code | Why | If missing |
| --- | --- | --- | --- | --- |
| `car` | read | `src/natives/natives_resref.cpp:player_car_pack`, `src/render/debug_overlay.cpp:draw_vehicle_tab` | current car's pack (catalog), debug vehicle tab | treated as no car |
| `car` | write | `src/boot/boot.cpp:boot_probe` (`--spawn-car`) | give the spawned car to the player | stored anyway |
| `controller` | read, write | `src/platform/host_input.cpp:host_input_player_controller`, `src/boot/section_machine.cpp:ensure_player` | hotkeys; a `Controller` is created when absent | no hotkeys |
| `osd` | read | `src/resources/part_runtime.cpp:part_vehicle_hud` | the vehicle HUD viewport | no host HUD |
| `render` | read | `src/resources/part_runtime.cpp:player_render` | the player's driver figure | no driver figure |
| `name`, `money`, `prestige`, `club` | write (defaults) | `src/boot/section_machine.cpp:ensure_player` | `Racer` defaults the garage HUD shows before a career loads | stored anyway |
| `showOsd()V`, `hideOsd()V` | host natives | `src/natives/natives_io.cpp:showOsd` | toggle the host HUD (`_hostVehicleHud`) | keep them `native` |

The car-select preview swaps `player`/`car` on `CarSelect` through plain
field access; it is listed in the UI contract.

## Vehicle (`java.game.Vehicle`)

| Member | Access | Host code | Why |
| --- | --- | --- | --- |
| `chassis` | read | `src/natives/natives_resref.cpp:player_car_pack` | the chassis part's pack; falls back to the car object itself, so it is not reported |
| `chassis` | write | `src/resources/part_runtime.cpp:vehicle_spawn_stock` | the host-built `Vehicle` of `--spawn-car` |
| `getSpeedSquare()F`, `getHorn()I`, `hasCrime()F` | host natives | `src/resources/part_runtime.cpp:register_part_natives` | the host answers them; keep them `native` |

## java.util.Config (statics)

| Members | Access | Host code | Why |
| --- | --- | --- | --- |
| `video_x`, `video_y`, `video_depth`, `video_windowed`, `camera_ext_viewrange`, `shadow_detail`, `shadow_size`, `shadows`, `flares`, `player_transmission`, `player_steeringhelp`, `player_abs`, `player_asr`, `gpsMode`, `metricSystem`, `deformation`, `internal_damage`, `player_damage_multiplier`, `head_move_steer`, `head_move_vel`, `head_move_acc`, `trafficDensity`, `pedestrianDensity`, `ForceFeedBack`, `FFB_strength` | read | `src/platform/host_game_options.cpp:read_options` | apply the options; a missing one keeps its default |
| `video_x`, `video_y`, `video_depth`, `video_windowed` | write | `src/platform/host_game_options.cpp:write_video_mode` | the applied video mode |
| `player_steeringhelp` | write | `src/platform/host_game_options.cpp:host_game_options_set_steering_help` | steering-help changes from the host |
| `video_windowed` | read | `src/natives/natives_script.cpp:changeVideoMode` | `GfxEngine.changeVideoMode` keeps the window mode |
| `ground_friction` | read | `src/natives/natives_resref.cpp:spawn_ground_shell` | ground friction (1 when absent) |
| `trafficDensity` | write | `src/boot/boot.cpp:boot_probe` (`--bench-traffic`) | benchmark traffic |

`java.game.Config` is not a script class. It is a host-only mirror:
`write_video_mode` copies the video mode into it, `Text.getWidth` reads it
(`src/natives/natives_osd.cpp:video_axis`), and `natives_boot.cpp` seeds
`majomParade`. It is not checked.

## Adding career content

Everything the career shows is a section (`GameState`). A `Track` subclass is a place in the world, the way
`MW_Mod`'s `DealerTrack` and the `Flat_Test` add-on map are. A `Scene`
subclass, or any `GameType` that implements `GameState` as `Catalog` does,
is an OSD screen. The host needs nothing from such a class beyond the section
contract: `enter`/`exit(GameState)` and `osdCommand(I)V`. Map packs found
by `GameLogic` appear in `GameLogic.MapBox`. Other entry points still need a
script that reaches the new class (a menu command, a trigger). There is no
engine registration hook for career content. A mod manifest hook is tracked
separately (#486) and is not implemented.

## Missing packs in a career

A career that refers to a car or part whose pack is gone still loads. The
missing pack paths are listed for the player and the launcher by
`java.io.CareerPacks`, and saving keeps them. See
[saves/json-schema.md](../saves/json-schema.md#packs-missing-from-the-game-root).
The career does not record which mods were active. A save names packs only
through the resources it holds.
