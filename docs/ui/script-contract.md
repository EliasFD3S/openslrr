# UI script contract: names the host looks up

The host drives the stock UI by **class, method and field name**. A mod that
replaces a UI class (same fully qualified name, new body) must keep every
member below that its screen uses, with the same descriptor and meaning.
Anything missing makes the host skip its behaviour (often silently);
since #533 it logs one warning per class/member, see
[Warnings](#warnings-for-missing-members).

This list comes from grepping `src/boot`, `src/ui`, `src/natives` and
`src/platform` at the commit of this page; static reading, not a runtime trace.
Re-grep `invoke(`, `invoke_by_name(`, `get_static(`, `fields.find(`,
`fields[` and `register_method(` after changing the host. Descriptors use JVM
notation (`(I)V`). "Optional" means the host checks for presence or falls back.

Host-set statics and fields (names starting with `_host`, `_osd`, `_text`,
`_script`, `_sun`, `_autoNewPlayerName`, `_hostGameOptions`) are host-private
state; scripts must not use or clobber them.

## Section machine and boot (`src/boot/section_machine.cpp`, `boot.cpp`)

| Class | Member | Used for |
| --- | --- | --- |
| `java.game.GameLogic` | static `actualState`, `garage`, `player`, `carrerInProgress`, `gameMode`, `MapBox`, `time`, `day`, `timeFactor`, `timeRefresher`, `dayTxt`, `timeTxt`; `load(String)I`, `setTime(F)V`, `changeActiveSection` (host leaf) | section switch, HUD clock, saves |
| any section class | `enter(GameState)V`, `exit(GameState)V` (optional) | called by `change_active_section` |
| any `osdCommand` handler | `osdCommand(I)V` | every OSD/hotkey/slider command (`dispatch_osd_command`, `host_input`, slider handler). **Warns if missing.** |
| `java.game.SplashScreen` | `<init>`, `osdCommand(I)V`, `removeAllTimers()V`, `addTimer(FI)V` | boot flow |
| `java.game.Init` | `<init>(I)V` | boot |
| `java.game.MainMenu` | field `mmd` (a `MainMenuDialog`); `osdCommand(I)V` | `--auto-new`, demo, credits scroll. **Warns if `mmd` missing.** |
| `java.game.MainMenuDialog` | `osdCommand(I)V`; static `CMD_NEW` (=50, host-seeded); fields `player`, `actGroup`, `creditsGroup`, `creditsTxt`, `creditsPos`, `creditLines`, `lastInLine`, `lastOutLine`; `animate()V` | new career, credits scroller. **Warns if `osdCommand` missing.** |
| `java.game.Garage` | `<init>()V`, `osdCommand(I)V` | garage section, stored in `GameLogic.garage` |
| `java.game.CarSelect` | fields `Mode` (int, 0 = career preview), `player`, `TakeButton`, `Cam`; static `CMD_OK` | showroom preview (player swap, Take button) and camera hold. **Warns if `Mode`/`player`/`TakeButton` missing.** The `TakeButton` object needs `disable()`; the discarded car needs `destroy()`. |
| any `GameType` | `handleMessage(Message)V`, `leaveAsyncMode_Script_Real()V`, fields `mp` (MessagePort: `fifo`, `getMessage()`), `t` (thread) | async message pump |
| any `GameRef` subclass | `handleEvent(GameRef,I,I)V` (timers), `handleEvent(GameRef,I,String)V` (cursor), `handleEvent(Hotkey)V` | timers, cursor, hotkeys |

## OptionsDialog (`host_game_options.cpp`, `natives_script.cpp`, `natives_lang.cpp`)

| Member | Used for |
| --- | --- |
| host natives `getRendererOption(I)I`, `setRendererOption(II)V` | registered by the host on `java.game.OptionsDialog`; a replacement keeps them `native` (or empty) |
| `osdCommand(I)V`, `changeMode(I)V` | video page commit; `changeMode` gets the page group id |
| static `CMD_VIDEO_OPTIONS_DONE`, `aspectX`, `aspectY` (optional `OPENSLRR_LIVE_VIDEO`=1 skips the host commit) | pending video mode |
| fields `color_depth`, `windowed`, `optionsGroup`, `actGroup`, `videoGroup`, `loading_primary`, `tmp_lp` | pending video mode, loading-screen toggle |

All except `OPENSLRR_LIVE_VIDEO` are warned about when missing. The host also
reads `java.util.Config` statics/fields for the game options (see
`read_options` in `host_game_options.cpp`) and calls `Config.<init>(I)V` and
`saveConfig(String)I` (auto-save to `save/game/options`), plus natives on
`java.sound.Sound` (`getVolume(I)F`, `setVolume(IF)V`) and
`java.render.GfxEngine` (display-mode list).

## OSD widgets (`src/ui/osd_registry.cpp`, `osd_script.cpp`)

| Class | Member | Used for |
| --- | --- | --- |
| gadgets (Button, Slider, MultiChoice, …) | fields `flags`, `nofocus`, `parent`, `disabled`, `highliteMethod`, `cmd`, `handler`, `osd`, `dropEnabled`, `interactive` | hit-testing, focus, click dispatch |
| gadget group / Osd | fields `actGadget`, `dropGadget`, `dropObject`, `stringValue`, `controlMode`, `pointedGadget`, `lastPointedGadget`, `lastUserActivityTimeStamp`, `tooltipText`, `tooltipRect`, `sliderValue`, `vpLeft`, `vpWidth`; `focus()V` on gadget; `java.render.Osd.deactivateText()V`, `java.render.Text.changeText(String)V`, rect `finalize()` | hover, tooltips, drag |
| `java.render.osd.Slider` | fields `a`, `b`, `x0`, `x1`, `value`, `cmd`, `handler`, `osd`; `setValue(F)V` | track drag. **Warns if any is missing.** |
| slider `handler` that is a `GameType` | field `mp`, `t`; `handleMessage(Event)V`; `java.util.Event.<init>(II)`, field `gadget`; `MessagePort.putMessage` | async delivery |
| other slider `handler` | `osdCommand(I)V` | sync delivery. **Warns if missing.** |
| `java.render.osd.dialog.Dialog` and `Menu`/`MultiChoice` | host-seeded statics `DF_*`, `SIF_NOEMPTY`, `FRF_SAVE`; fields `controller`, `flags`, `shown`; natives `Osd.create*`, `beginGroup`/`endGroup`/`showGroup`/`hideGroup` | dialog building (a class named `java.render.osdx.*` is the OSD v2 host API, see [osd-v2.md](osd-v2.md)) |
| `java.game.InventoryPanel` | fields `inv` (with field `interactive`), `invItem` (`getInfo()String`), `focusHook()V` | drag/drop gating (`osd_registry`), inventory spin, info line |

## Garage screens (`mainloop.cpp`, natives)

| Class | Member | Used for |
| --- | --- | --- |
| `java.game.Mechanic` | fields `inventory` (field `visualsUpdated`), `infoline` (a `Text`), `actualPanel`, `actualPanelChanged`; `handleEvent(GameRef,I,String)V` with part click (event 0x00010000); thread `run` (the host detects it by the exact class name `java.game.Mechanic` as a Thread target) | inventory spin, hover info line, part picking. Static `CMD_SCROLL_UP` = 0 is a valid command. |
| `java.game.Painter` | host natives `paintPart(GameRef,I)V`, `doPaint(GameRef,IIIFFI)V`, `xPaint(GameRef)V` | paint booth, texture strokes |
| `java.game.Navigator` | host native `updateNavigator(GameRef,I)V`; fields `cam`, `gmCamera` | map/GPS camera follow |
| `java.game.Player` | fields `name`, `money`, `prestige`, `club`, `controller`, `car`; natives `showOsd`/`hideOsd` | career seeding, garage HUD |
| `java.io.Controller` | `setcontrol()V` | input binding |

Host natives replaced by a script body (non-`native`, non-empty) are bypassed
only when the host key is an alias match (`native_has_alias`); a replacement
that must keep host behaviour should leave the method `native`.

## Warnings for missing members

`src/ui/ui_contract.*` checks a member (class and superclasses) when the host is
about to use it, and prints once per class/member to stderr:

```
[ui] warning: UI class java.game.CarSelect has no field TakeButton; the host looks it up by name (see docs/ui/script-contract.md)
```

Only the rows marked **Warns** are checked. An unloadable class is not reported
here (the loader already says so), and a method provided only by a host native
counts as present only when the check passes its descriptor. Unit test:
`tests/test_ui_member_warn.cpp` (dedupe and message); the class walk needs a
loaded VM and is untested in isolation.
