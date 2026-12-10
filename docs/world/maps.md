# Maps as scenes (#765)

Every map is a scene: a section the game enters with
`GameLogic.changeActiveSection`. Valo City, the Test Track, the ROC track and
every add-on map load the same way, through `MapRegistry`
(`patch/sl/Scripts/scenes/src/MapRegistry.java`). There is no special-case
spawning and no half-built track object.

## The classes

```
Scene                      sky, sun, weather (stock)
 └─ TrackScene             cameras, mirror, triggers, OSD and player fields,
     │                     scene resources and unloading (OpenSLRR)
     └─ Track              driving logic: the player's car, controls, pause,
         │                 the in-game menu, races (stock, now smaller)
         ├─ CityScene      night-race scenery, parking cars, crowd
         │   └─ City       the city's logic: races, police, traffic
         │       └─ ValocityScene   Valo City's ground, garages, map entry
         │           └─ Valocity    (empty: the class the career names)
         ├─ TestTrackScene ground, elevator, markers, lights, map entry
         │   └─ TestTrack  the test track's logic (exits, garage return)
         ├─ ROCTrackScene  ground, fences, crowd, start and finish
         │   └─ ROCTrack   the ROC's runs and results
         ├─ Flat_Test_TrackScene   ground, navigator, start place
         │   └─ Flat_Test_Track    free driving
         └─ <AddonMap>     an add-on map (one class, or a scene and a logic)
Scene
 ├─ GarageScene            the club and ROC garage rooms, lights, camera, jack
 │   └─ Garage             the garage's logic (modes, OSD, commands, jack lift)
 └─ CarMarketScene         the new and used dealers' showrooms, places, camera
     └─ CarMarket          cars for sale, prices, buying and selling
GameType
 └─ CarLotScene            the multi-storey car park, its light and camera
     └─ CarLot             the player's cars on the floors, loading, saving
```

Tsukuba Circuit (a third-party add-on) follows the same split:
`Tsukuba_CircuitScene` (map entry, ground, navigator, start places per mode,
pit details, drag finish line) and `Tsukuba_Circuit` (mode dialog, opponents,
lap timer, countdown). Its scripts are kept in the private game data
(openslrr-data), not in this repository's patch.

A **scene script** (`<Map>Scene`) holds what the place is: its ground, its
objects, its camera, its lights and its spawn points. The **logic script**
(the leaf, which keeps the stock class name) holds what happens there. The
host and the saves name the leaf (`java.game.Valocity`, `java.game.Garage`),
so the split uses inheritance and changes no class name.

The map entry of the track selector is a `MapInfo`
(`patch/sl/Scripts/scenes/src/MapInfo.java`): `MapName`, `MapDescription`,
`MapAuthor`, `MapImage`, `TS_Version`, `sceneClass` (the class name) and
`sceneType` (the map's RPK resource).

## Where a map's scripts live

A map's scripts sit beside its files, in a `Scripts` folder, with their
sources under `Scripts/src`. Only the engine's map classes stay in
`sl/Scripts/scenes` (`Scene`, `TrackScene`, `Track`, `MapRegistry`,
`MapInfo`, the navigator, markers and triggers).

| Map | Files | Scripts |
| --- | --- | --- |
| Valo City | `maps/city` | `maps/city/Scripts`: `CityScene`, `City`, `ValocityScene`, `Valocity` |
| Test Track | `maps/test_track` | `maps/test_track/Scripts`: `TestTrackScene`, `TestTrack` |
| ROC track | `maps/ROC_track` | `maps/ROC_track/Scripts`: `ROCTrackScene`, `ROCTrack` |
| Flat Test | `maps/Addon_Maps/Flat_Test` | `maps/Addon_Maps/Flat_Test/Scripts` |
| Tsukuba Circuit | `maps/Addon_Maps/Tsukuba_Circuit` | `maps/Addon_Maps/Tsukuba_Circuit/Scripts` |

Every `Scripts` folder under `maps/` is a script folder like those of
`sl/Scripts`: it holds package `java.game` and is on the classpath from the
start, after the `sl/Scripts` folders (`src/jvm/jvm.cpp:map_script_folders`).
The career can therefore name `City` or `Valocity` before Valo City is
loaded. A class name in two script folders (`sl/Scripts` or a map's) stops
the game with both files. A source there without `package` compiles as
`java.game` (`src/jvm/script_compiler.cpp`). Class names do not change, so
saves keep working. The map's data packs stay where they are
(`maps/city.rpk` is named `maps.city` by compiled resource references).

Compile a map's scripts with
`compile_game_sources.exe <root> maps/city/Scripts`.

## Loading

1. `GameLogic` calls `MapRegistry.scan()` at start: it scans
   `maps\Addon_Maps\`, and for each child of `MAPS_ROOT` asks the host for its
   `MapInfo` (`GameRef.create(..., "map info")`). The host reads the class's
   `Map*` statics without building it (`src/natives/natives_gameref.cpp:map_info_for`).
   `GameLogic.MapBox` holds the list for `TrackSelect`.
2. `MapRegistry.load(info)` (or `load("Valocity")`) asks the host to build the
   scene (`GameRef.create(..., "load scene")`): the class is loaded and its
   constructor runs (`src/natives/natives_gameref.cpp:map_scene_for`). Then it
   calls the scene's `StartMap()`. `TrackScene.StartMap` only sets
   `startDefault`, and `MapRegistry` enters the scene with
   `GameLogic.changeActiveSection`. A map that asks for options first
   overrides `StartMap`: it shows its dialog and, on OK, enters a new scene
   built with those options (Tsukuba's mode dialog). A scene is never entered
   from one of its own methods.
3. `enter()` creates the world, `exit()` removes it (`TrackScene.unloadScene`).

The main menu, the garage's TEST TRACK button, the track selector and
`--bench-map` all call `MapRegistry.load`.

## Add-on map contract

To add a map:

1. Write a class in package `java.game` that extends `Track`, or one of the
   scenes (`TestTrackScene`, `CityScene`) to reuse a place. A map may be one
   class, or a `<Map>Scene` with the place and a `<Map>` with the logic.
2. Give it the statics the selector shows:
   ```java
   final static String MapName = "My Map";
   final static String MapDescription = "...";
   final static String MapAuthor = "Author: me";
   final static ResourceRef MapImage = new ResourceRef( Maps.Addon_Maps.My_Map:0x00000005r );
   final static float TS_Version = 1.0;
   ```
3. Give it a no-argument constructor that only sets data: `map` (a
   `GroundRef`), `nav`, `posStart`/`oriStart`. Create objects, triggers and
   lights in `enter()` (after `super.enter`) and remove them in `exit()`.
   The constructor runs when the map is picked, not at start.
4. Put the map in one folder, `maps\Addon_Maps\<Map>\` (meshes,
   textures, `Scripts\` with the classes and `Scripts\src\` with the
   sources), and ship `maps\Addon_Maps\<Map>.rpk` with a `MAP_ROOT` child
   whose `script` entry names the logic class:
   `maps\Addon_Maps\<Map>\Scripts\<Class>.class`. Valo City follows the
   same layout (`maps\city\Scripts\Valocity.class`).
5. `StartMap()` is optional. Leave it out to be entered at once. Override it
   to show options first, then call
   `GameLogic.changeActiveSection( new <Map>() )` when the player confirms
   (do not enter `this`). An old add-on's `StartMap` (`changeActiveSection(
   new X())`) keeps working.

Each class name must be unique across all script folders (a class in two
folders stops the game). `scripts/gen_flat_map.py` generates a complete
example (Flat Test), and `scripts/set_map_script.py` rewrites the `script`
entry of a map RPK.

`--bench-map NAME` enters the first map whose class name or `MapName`
contains NAME, without case (`ValoCity`, `TestTrack`, `Drag`, `Flat`,
`Tsukuba`), through `MapRegistry.enter`: without the map's options, so
Tsukuba starts in its default mode (`RaceOption` 0).

## Limits

- The ROC track is entered from its career event (`Garage` with
  `testMode`), not from the selector.
- The add-on maps are Valo City, the Test Track, Flat Test and Tsukuba. The
  MWM add-ons without sources (MW_Mod's dealer, damage, drift, MP1 and Nevada
  tracks; Caynon, Dead Island, Physic Lab, Top Gear, Drag Track) were left
  out of the game data rather than split; a third-party add-on that is one
  class still loads.
- `test_scene_shadow_gpu`'s Drag Track bounds check now skips: the add-on is
  no longer in the game data.
- `MultiPlayer` is not shipped with MWM and is unchanged.
- Not checked against the original executable.
