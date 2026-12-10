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
         └─ <AddonMap>     an add-on map (one class, or a scene and a logic)
Scene
 └─ GarageScene            the club and ROC garage rooms, lights, camera, jack
     └─ Garage             the garage's logic (modes, OSD, commands, jack lift)
```

A **scene script** (`<Map>Scene`) holds what the place is: its ground, its
objects, its camera, its lights and its spawn points. The **logic script**
(the leaf, which keeps the stock class name) holds what happens there. The
host and the saves name the leaf (`java.game.Valocity`, `java.game.Garage`),
so the split uses inheritance and changes no class name.

The map entry of the track selector is a `MapInfo`
(`patch/sl/Scripts/scenes/src/MapInfo.java`): `MapName`, `MapDescription`,
`MapAuthor`, `MapImage`, `TS_Version`, `sceneClass` (the class name) and
`sceneType` (the map's RPK resource).

## Loading

1. `GameLogic` calls `MapRegistry.scan()` at start: it scans
   `maps\Addon_Maps\`, and for each child of `MAPS_ROOT` asks the host for its
   `MapInfo` (`GameRef.create(..., "map info")`). The host reads the class's
   `Map*` statics without building it (`src/natives/natives_gameref.cpp:map_info_for`).
   `GameLogic.MapBox` holds the list for `TrackSelect`.
2. `MapRegistry.load(info)` (or `load("Valocity")`) asks the host to build the
   scene (`GameRef.create(..., "load scene")`): the class is loaded and its
   constructor runs (`src/natives/natives_gameref.cpp:map_scene_for`). Then
   `GameLogic.changeActiveSection` enters it.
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
4. Ship `maps\Addon_Maps\<Map>.rpk` with a `MAP_ROOT` child whose `script`
   entry names the compiled class: `maps\Addon_Maps\<Map>\Scripts\<Class>.class`,
   or a mod folder `sl\Scripts\<mod>\<Class>.class` (sl/Scripts folders,
   [scripting/notes.md](../scripting/notes.md#slscripts-folders-763)). Put the
   sources beside the class under `src/`.
5. `StartMap()` is no longer called. An old add-on that has one still loads:
   its constructor and `enter()` do the work.

The class must be found under exactly one `sl/Scripts` folder (a class in two
folders stops the game). `scripts/gen_flat_map.py` generates a complete
example (Flat Test), and `scripts/set_map_script.py` rewrites the `script`
entry of a map RPK.

`--bench-map NAME` starts the first map whose class name or `MapName`
contains NAME, without case (`ValoCity`, `TestTrack`, `Drag`, `Flat`).

## Limits

- The ROC track is entered from its career event (`Garage` with
  `testMode`), not from the selector.
- The MW_Mod maps (dealer, damage, drift, Nevada) and the third-party add-ons
  stay single classes; the contract allows it.
- `MultiPlayer` is not shipped with MWM and is unchanged.
- `CarLot` and `CarMarket` are not split.
- Not checked against the original executable.
