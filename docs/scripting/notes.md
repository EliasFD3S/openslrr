# VM and script runtime: issue notes

Verified notes on TREE evaluation, class loading, TUFA validation, native
lookup and GameRef handles, moved from the knowledge base. Garbage
collection is in [vm-gc.md](vm-gc.md); native coverage in
[natives.md](natives.md).

## Script random numbers across desktops (#55)

The script natives used the host C library. After a seed of 42 the
Windows runtime drew 175 out of 32,768, while glibc drew 71,876,166
out of 2,147,483,648. On Windows, the first draw on a new script fiber
also restarted at the default seed. A fixed-seed menu demo could choose
different cars, time of day and pedestrian density across systems.

The three Math natives now share one state per VM. The 32-bit update
and choice of 15 bits follow [SLRR_rev's generator](https://github.com/nedobylskiy/SLRR_rev/blob/cb3820b6323e86b95b462e05f0c7ddf831ed87ef/src/runtime/math-native.ts#L77-L81)
and the existing Windows sequence. Dividing by 32,768 retains OpenSLRR's
Windows float values and keeps the upper bound exclusive. Traffic
placement has its own generator.

The `script_safety` fixture failed on the first draw on Linux and on
the fiber's draw on Windows before the change. It now checks script
thread continuity, VM isolation, a negative seed, the largest draw and
the fixed-seed reset. A separate comparison of five seeds and 100,000
draws each matched the Windows runtime. In a seed-42 Valo City demo,
all 26 one-second Windows samples stayed the same. Linux went from no
matching samples to matching seconds zero through five. Later positions
can diverge during simulation.

## Numeric arrays and saved gear ratios (#55)

The TREE interpreter filled a new `float[]` with integer zeros and kept
the tag of each assigned expression. In a stock Baiern, assigning `1`
to a ratio made `File.write` select its integer overload. The transmission
then read the bits as a float and got about `1.4e-45` in fifth gear.

Array stores now use the same numeric conversions as typed locals. The
element descriptor determines the zero value when allocating or growing
the array. Direct and compound stores share the bounded write path.
This follows the element-type handling in
[SLRR_rev's JavaSourceMachine](https://github.com/nedobylskiy/SLRR_rev/blob/cb3820b6323e86b95b462e05f0c7ddf831ed87ef/packages/slrr-jvm/src/java-source.ts#L236-L244).
OpenSLRR retains the existing growth limit and Java float-to-int rules.

`System.arraycopy` previously bypassed those conversions and filled
skipped slots with null. It now shares the TREE defaults and numeric
conversions in `include/slrr/slot_value.hpp`. It still takes a snapshot
for overlapping copies and grows short destinations. Invalid ranges
and non-finite indices leave the destination unchanged.

`script_safety` checks both conversion directions, gaps, overlapping
copies and object identity. `engine_boot` writes a float array value,
a gap and a copied integer, then reads all three as floats in a second
process. Both passed
on Windows and Linux x64. A fresh MWM save kept all eight gear ratios
after reload. Existing files keep their original typed values. A ratio
already saved with incorrect bits cannot be inferred safely from its
magnitude.

## Map entry during a timed drive (#55)

A fresh career with a stock car could open the garage, then spend its
entire headless frame budget in the first-visit notice during
`MapRegistry.enter`. Increasing the limit from 1,600 to 5,000 frames
only prolonged the wait.

During timed map entry the host looks for the waiting `WarningDialog`
and its single live OK button. It dispatches the ordinary OSD command,
so the script performs the notification and removes the modal shield.
The VM's wait rules and the player's stored hint flags are unchanged by
the host. `menu_debounce` checks hidden and disabled buttons, extra
choices, a yes/no dialog and a notice with no active wait.

## Cooperative shutdown on desktop hosts (#55)

Stopping a script must unwind its native scopes before releasing the
stack. A native that attempted to start another script during shutdown
could change the scheduler's thread table while it was being traversed.
A second sleep from that cleanup could also yield a stack already being
released. The scheduler now rejects new starts during teardown and keeps
a stopping thread from yielding again. `gc_runtime` covers shutdown before
the first tick, suspension, resume, cancellation in sleep, an attempted
restart from cleanup, and the lifetime of a root held by a suspended call.

## Issues #72 / #126: exact TREE integers and integer balances

`src/jvm/tree_eval.cpp:arithmetic` now handles integer operands without
converting through float. Addition, subtraction and multiplication wrap
explicitly at 32 bits; division handles INT_MIN / -1 without a host trap
and remainder handles that pair as zero. The existing divide/remainder
by zero -> zero policy is retained. Both expression dispatchers and
compound arithmetic use the same operation; unary negation and increment/
decrement also avoid signed overflow. Mixed operands still promote to float.
Float inequality compares values, as required by tyre inflation. The
`tree_numbers` regression covers unequal and equal floats, signed zero and NaN.

`src/jvm/tree_eval.cpp:java_f2i` defines NaN -> zero, saturation at integer
limits and truncation otherwise for TREE conversions (locals, casts, fields,
array lengths and indices). Primitive casts clear the completed expression
and class carrier, avoiding the previous value-without-binop failure.
Integer field/local narrowing on mixed compound assignment is preserved.
These are general VM rules: no special case for Racer.money or the ROC.
Stock Racer.money and GameLogic.ROC_ENTRYFEE are both int; the fee is
100000. The tests confirm exact fee subtraction even for odd balances above
2^24, and integer storage after a fractional fee. They do not prove why a
particular historical ROC session went negative. A script spending more
than the balance still gets a negative integer; this change adds no clamp
or entry-eligibility rule. Keep that part of #126 subject to game validation.

Validation: Release host builds; `tree_numbers` compiles a Java fixture to
TUFA, loads it in the VM and checks exact arithmetic, compound operators,
wrapping, casts including infinities/NaN, fee storage and mixed floats.
Handcrafted TREE ordering additionally exercises the value dispatcher for
all five arithmetic tags. The INT_MIN divide/remainder cases run after
other checks pass. The same suite against pre-fix origin/main fails the
precision/fee/compound/cast cases; dangerous division cases are skipped
when earlier assertions fail. The existing save_io suite also passes. Logs
are in `assets/validation/tree-numbers/`. No production Java is modified;
the generated test Java lives only in an isolated temporary fixture.
SLRR_rev's source tree and slrr-reverse TREE evaluator sources were
consulted; no third-party numeric implementation was copied.

Previous vehicle follow-up: the user validated the #132/#116 correction and
authorized merging PR #143; it is merged and both issues are closed.

## Static increment/decrement writeback and career days (#63)

TREE previously computed ++/-- but only wrote back locals, instance fields or
array elements. Static field reads now retain their actual owner/name through
both direct/quick field opcodes and resolved name paths. Statement and
expression ++/-- use a shared field-writeback helper; postfix retains the old
expression result and prefix exposes the stepped value. Instance reads clear
the static target so an earlier static access cannot redirect a later write.
Integer stepping keeps 32-bit wrap and floats remain floats. No GameLogic/day
special case, production Java change or new native is involved.

The actual shipped GameLogic.spendTime TREE now advances day when time crosses
its existing strict `> 24*3600` condition. The exact-midnight boundary is not
changed; a positive step beyond it advances the day. Multi-day steps increment
once per wrap and still notify timeRefresher and call System.syncGameTime.

Validation: static_increment has 0/2 passing on baseline 4de3d3c and 2/2 on the
fix. A compiled generic fixture covers statement/expression pre/post ++/--,
float fields, uninitialized statics, foreign owners, both 0x1b/0x1c encodings,
multiple increments in one expression, int overflow and local/instance
regressions. A TreeHost harness executes the actual GameLogic.class method,
checking exact midnight, single/multiple day crossings and expected notification/
clock-sync calls. It isolates the VM method from the rest of the career; full
career persistence and header display require in-game validation. Evidence:
`assets/validation/static-increment/before.txt` and
`assets/validation/static-increment/after.txt`.

Release build, tree_numbers, class_lifetime and save_io pass. Native coverage
--check remains current; stock registration counts are unchanged.

## Immutable loaded classes and reference overloads (#73, #66)

`Jvm::load_class_file` caches successfully loaded absolute, lexically normalized
paths (case-folded on Windows). Failed/empty loads are not cached. A new file
may introduce new classes, including siblings concatenated with an existing
class; exact loaded class names are never overwritten or reinitialized. Class
storage is published before its literal/static enrichment, so recursive class
queries see the existing definition. Live methods, TREE vectors, statics and
RID initializer metadata remain valid for the VM lifetime. Changed files,
including new blobs appended to a previously loaded path, require restart.
A fresh VM sees the new disk contents. No live hot-reload API is introduced.

`find_method_by_name` scores null as a reference instead of tying primitive
arguments. Primitive arrays are reference parameters as well. This fixes the
ordinary this(null)/this(parent) overload chain without recognizing Dummy or
any particular mod class. Numeric conversion scoring is retained. Selection
among multiple equally scored reference overloads remains declaration-order;
this does not implement full source-language overload inference.

Validation: baseline dede4b5 fails all three class_lifetime scenarios; current
code passes them. Coverage includes repeated/normalized-path load with mutable
statics, reload inside an executing native callback/TREE frame, new concatenated
containers with an existing class and a new sibling, failed-load retry and an
already-loaded file later corrupted on disk. Constructor fixtures cover four
Dummy-shaped overloads, null/int selection and primitive-array parameters.
The actual game Dummy.class is also executed with production GameType natives;
all four constructors produce native roots and preserve parent/flags. This is
not a full career, catalog or suspended-fiber gameplay run. The minimal test
pack setup logs unrelated frontend RID misses. Evidence:
`assets/validation/class-lifetime/before.txt` and
`assets/validation/class-lifetime/after.txt`.

Release build, vm_lookup, tree_numbers, save_io and TUFA corpus checks pass.
The corpus is unchanged: 1,501 files, 1,546 accepted classes and the existing
Dialog.class CONS-kind-2 rejection. vm_lookup now checks immutable definitions
in the running VM and refreshed metadata in a fresh VM. No native signatures
or production Java changed. Static ++ behavior is covered separately by #63 below; the constructor
counter fixture uses explicit addition to isolate constructor dispatch.

## Issues #88 / #89 / #74: reject malformed TUFA before execution

`src/jvm/tufa.cpp` bounds collection counts by remaining bytes before
reserving storage: constants >=8 bytes, field/method records 16/20, trees
4, nodes 3, interfaces 4. File sizing, allocation and reads are inside the
load exception boundary; failed tellg is rejected. Parser failure clears
all previously parsed blobs, so a malformed tail cannot publish a valid
prefix from a concatenated class container. Null nonempty input is rejected.

`parse_one_blob` validates pool links and the constant-bearing TREE opcodes
before the VM seeds static fields. UTF8, Class, Resource and reference
carriers must match the operation, while reference() still accepts the
existing bare UTF8/NameAndType compatibility forms. This prevents malformed
string/RID initializers and lazy RID fixups from encountering bad constants
after class publication. Static enrichment also catches TREE exceptions.
No unsupported constant kinds or new opcode semantics are introduced.

`kTufaMaxLocals` is 65536: method local counts and local load/declaration
slots are checked by the parser. TREE evaluation additionally bounds method
locals/arguments and declarations before allocating or indexing; size_t
arithmetic avoids imm+1 wrapping. These runtime checks also protect
in-memory TREE callers that bypass file parsing.

Validation: Release host compiles. The tufa_validation suite compiles a
valid two-class TUFA container, mutates collection counts, method-local
counts, three extreme declaration slots, static string/RID constants and
the concatenated tail, and checks clean parser/VM rejection. It also checks
the runtime declaration/local-count guards directly and executes the valid
fixture after a rejected file. No production Java is modified.

`-Suite tufa_validation -CorpusOnly` scans actual game classes; with
`-BaselineRef origin/main` it substitutes only the baseline parser. Both
parsers accept 1546 classes from the same 1501 files, rejecting only the
pre-existing `game/system/Scripts/render/osd/Dialog.class` (CONS kind 2).
This wave adds no new corpus rejection. Corpus comparison deliberately
does not run huge-count malformed fixtures against the unsafe parser.
Logs: `assets/validation/tufa-validation/`. Existing tree_numbers and
save_io suites pass. SLRR_rev `SLRR_rev:docs/formats/tufa.md` and
`SLRR_rev:src/formats/tufa.ts` were consulted for container/record contracts;
validation is implemented locally, without copied code.

PR #146 was validated and merged at the user's request; #107/#94 are closed.
For this wave, confirm menu/options, career loading, garage/city and catalog
behaviour in game before merge; parser corpus compatibility is separate
from gameplay validation. RPK TOC count validation remains a separate risk.

## VM lookup costs (#81, #111)

`NativeRegistry::has` and `NativeRegistry::invoke` hash the class and then
the method name. Only overloads on that class are compared, allowing the
omitted void return (`(...)` / `(...)V`). Exact registrations retain
priority when both spellings are registered. Duplicate
exact signatures still throw. Return types and class aliases are not widened.
Late registrations work without negative-cache invalidation.

`Jvm::seed_static_fields` records eligible short-tree RID initializer metadata
once per class load in `static_rids_`. `Jvm::get_static` consults this index
instead of rescanning fields and trees for every small integer. Values remain
mutable; an unresolved local RID is retried against the active resource index,
and loaded definitions and metadata stay immutable until restart (see #73/#66 below).

Validation: Release build; `vm_lookup` before/after compatibility tests cover
void aliases, exact priority, missing/duplicate natives, late registration,
mutable statics, unresolved-to-resolved RIDs and recompile/restart separation. The isolated
100,000-miss / 4,000-registration benchmark measured about 1.43 s before and
7 ms after on this machine; this is not an in-game FPS claim. `tree_numbers`
passes. TUFA corpus remains 1,501 files / 1,546 accepted classes, with the same
pre-existing Dialog.class kind-2 rejection. Evidence:
`assets/validation/vm-lookup/before.txt` and
`assets/validation/vm-lookup/after.txt`. No production Java or native API added.

## City entry script work (#746)

The first Valo City warning dialog repeatedly asks for video dimensions
while building text. When a framebuffer size is available, return it
before looking up Config. Otherwise use the same script fallback. The
controller also rebuilds and loads its ControlSet several times during
the transition. The VM now borrows the immutable TUFA reference strings,
copies TREE arguments in stack order and looks up a native once per call.
For name-only calls the last successful numeric overload per method name
can be reused for the same receiver class, static preference and sequence
of integer and float arguments (including no arguments). Loading a class
clears these entries. Do not keep an incomplete superclass search, an
object argument, the receiver object, or a native binding. This keeps
late registrations visible and reference overloads sensitive to live types.

`vm_lookup` checks exact and omitted-void aliases, late registration,
two receivers, overloads, duplicates and missing natives. In four
alternating Windows Release samples per build, the median for 100,000
zero-argument native calls by name fell from 34.11 to 16.46 ms. In
six headless validation-1 entries per build the second exposed pump
interval took 35.08 / 32.10 ms at the median. Traffic and physics costs
also varied, and the short windowed runs had no consistent all-core
improvement. `gc_runtime` exercises finalization.
See [the entry trace](../rendering/performance.md#entry-intervals) for
real-time validation and the remaining variability.

A separate trace of the warning-dialog interval counted 192,743 TREE
instructions, 38,706 class lookups and 5,064 field-kind queries. For
calls with explicit descriptors, keep the last successful declaration
per method name keyed by receiver class, full descriptor and static
preference. Pass a TREE receiver separately from its existing argument
vector. The VM still roots the receiver and arguments across suspended
calls and checks the live native registry each time. Field-kind entries
cache successful declarations only. Loading a new definition invalidates
both tables, including short-name matches.

After actor preloading, the change took the median second city pump
from 32.46 to 28.17 ms across six alternating headless runs each.
In the three-second windowed replays (three per mode and CPU mask) the
same interval took 33.29 → 32.85 ms on all cores and 55.26 → 56.92 ms
on E4. The worst all-core sample was 34.38 ms. The earlier interval
still includes traffic startup. These measurements do not establish
a general improvement in windowed entry latency. A separate block-read
trial changed the headless median by 0.12 ms and was removed.

The same interval made 7,868 native lookups (10,649 signature probes)
and no classpath searches across the 56 roots. Indexing bindings by class
and method avoids building a composite key for every probe. The diagnostic
signature list retains the original spelling. `vm_lookup` exercises both
levels of rehashing while retaining a previously resolved function pointer.
On six paired headless entries the median interval changed from 28.55
to 27.86 ms. In three pairs of short windowed runs with native Vulkan,
the all-core median changed from 32.70 to 25.39 ms and E4 from 49.76
to 53.13 ms. Other frame costs varied across runs.

## Script input safety (#87, #90)

Native adapters now use checked `native_arg_number`, `native_arg_integer` and
`native_arg_object` helpers (`src/natives/natives_internal.hpp`). Missing or
mistagged values use explicit fallbacks; numeric arguments accept Int/Float,
non-finite floats use the fallback, and float-to-int conversions saturate.
Options getter/setter, display-mode lookup/change, camera priority, time strings
and System.exit(String) no longer read unchecked argument slots/union members.
Incomplete or object-valued renderer-option setters leave settings unchanged.
Text.setPos and RenderRef.setMatrix accept integer coordinates as well as floats.
No native signatures or production Java changed.

TREE direct and compound array writes share `store_array_slot`
(`src/jvm/tree_eval.cpp:store_array_slot`). Existing auto-growth is preserved
below 1,048,576 slots, matching the new-array cap. Negative indices and indices
at or above that limit are ignored, leaving slots/length unchanged; the first
rejection is logged once per process. Compound growth now synchronizes length
as direct growth already did. This is a compatibility limit, not Java bounds
exception semantics. System.arraycopy keeps its separately documented policy;
this limit does not establish a total VM memory budget.

Validation: Release build and `script_safety`, `tree_numbers`, `save_io` suites
pass. The new suite compiles a Java fixture and exercises direct/compound
stores, the last allowed slot, negative/cap/INT32_MAX indices, mutable options,
short/mistagged native calls, Float camera priorities and time flags, Int text
and matrix coordinates, and System.exit with an Int argument. Unsafe old array
behavior was not executed with huge indices. Evidence:
`assets/validation/script-safety/after.txt`. In-game validation remains separate.

## GameRef aliases: events and timers (#93)

`src/resources/gameref.cpp:gameref_set_event_mask` and
`src/resources/gameref.cpp:gameref_add_timer` resolve the canonical node before
creating a new GameType state. Alias writes now reach the same event mask and
timer queue used by reads, clear/remove operations and timer dispatch. Existing
canonical kinds are preserved; unregistered objects still create GameType state.
No Java changes or scene-specific exceptions. This fixes state routing, not the
scheduler itself. Stock paths mostly use direct objects, so the main impact is
aliased native instances and mod scripts.

Release x64 compilation succeeds. Three deterministic GameRef tests cover mask
set/clear and kind preservation, timer canonical destination/one-shot/removal,
and unregistered-object creation. Main 784a760: 1 pass / 2 fail; corrected:
3 pass / 0 fail. Run `./scripts/run_save_io_tests.ps1 -Suite gameref_alias`,
or add `-BaselineRef 784a760` to reproduce. In-game validation remains pending;
these tests exercise the actual state primitives but not Java event dispatch.

PR #121 integration update (2026-11-17): conflicts were limited to this
knowledge base and the test runner; current main's suites and fixes are kept.
Release x64 rebuild succeeds. Against main 4e4b782, gameref_alias still reports
1 pass / 2 fail; the integrated branch reports 3 pass / 0 fail. live_lookup and
trigger_markers pass too. The trigger animation regression now samples two
bob heights and both yaw basis components, avoiding equal-value samples at
animation extrema, and reports caught exceptions instead of aborting silently.
These remain automated host checks; no additional in-game validation is claimed.
Evidence: assets/validation/gameref-alias/integration.txt.

OSD text lines share one bounded glyph batcher and an unlit shader, avoiding per-glyph draws/world-light bindings: `src/render/bgfx_osd.cpp:draw_osd_line`. Measured draw counts and pixel comparison are in [scripting/runtime.md](runtime.md#batched-osd-text-82).

## Live GameRef lookup (#106)

`gameref_find_live` now uses a live-ID hash index rather than scanning g_refs.
The index points at stable unordered_map elements and is erased before their
states are removed. ID allocation is monotonic until clear, without redundant
collision scans or signed overflow; exhaustion returns 0. IDs of entries that
become aliases remain dormant and are filtered at lookup, preserving wrapper
unbind semantics. Alias deletion, canonical deletion and clear remove indexed
entries. This index does not add Java GC roots or change ID ownership.

`prepare_batch` resolves the controlled chassis and validates its script
frame once before the batch. Loose panels can have different owner IDs;
their per-panel lookups remain, now indexed. Seated-driver world traversal
(#112) is unchanged and stays open; caching its results requires reliable
invalidation of all relevant scene changes.

Release build, live_lookup, physics_position and ped_crossing pass. The same
lifetime/alias fixture passes with baseline a15ab7b and current code, covering
stable addresses after rehash, dormant aliases, alias/canonical removal, reused
keys and clear/reset. Isolated 100,000 lookups / 8,000 nodes measured about
2.71 s before and 0.81 ms after; not an in-game FPS measurement. Evidence:
`assets/validation/live-lookup/before.txt` and
`assets/validation/live-lookup/after.txt`. Gameplay validation is separate.

## Chassis.getMass is the assembled car (#413)

`Chassis.getMass` was bound to the same lambda as `Part.getMass`, so it
returned the `_main_*.cfg` body alone: 838.5 kg for a Baiern CoupeSport and
757 kg for every Focer, instead of the assembled car. The physics already
used the whole installed tree. `CarInfo` showed the short mass and a kg/HP
near half the real one (Focer WRC 2.58), and the catalog delivery price
(`chassis.getMass()*5.8`) was low.

The executable binds `Chassis.getMass` at 0x0043CAA0: from the chassis it
reaches the car's vehicle object and returns `1 / inverse mass` of the
vehicle body (`[vehicle+0x13BC]`). `Part.getMass` (0x00469290) returns the
part's own body mass. The host now returns `assembly_mass_center` for the
chassis, the sum the physics body is built from, and keeps `Part.getMass`
as the part's CFG mass. A chassis is always a car (the game keeps no
chassis in the parts inventory, only in the car lot), so there is no
loose-chassis case to match.

Validation: `swaybars` test `chassis_mass_is_the_assembled_car` on the stock
MWM game: Baiern CoupeSport body 838.5 kg, `Chassis.getMass` 1523.6 kg,
equal to the `Part.getMass` sum and to the released physics body. Before
the fix the same test reads 838.5 kg and fails. A VM probe reads Focer
RC 200 / RC 300 / WRC at 1475.3 / 1492.9 / 1395.4 kg (757 kg before), so the
WRC's kg/HP goes from 2.58 to about 4.76. Confirmed in game by the owner:
the stock Focer WRC shows 1395 kg, 4.753 kg/HP and 0.332 kg/Nm (294 HP,
420 Nm); with some parts removed the mass drops to 1241 kg. A Baiern CoupeSport
stripped to its bare body in the garage shows 838 kg, the `_main_` body alone.

## Float literals of rebuilt stock classes (#420)

Recompiling an unmodified stock source gave one-ulp differences in some
float constants (`swaybar_MC_GTB_front` `1.90`: stock `0x3FF33333`, ours
`0x3FF33334`; `swaybar_MC_GTLE_front` `2.65`: stock `0x4029999A`, ours
`0x40299999`), so byte-exact checks of patched classes failed on floats
alone ("known one-ULP differences" in `patch/README.md`).

Cause: the vendored compiler converts literals with the Build 940 exe's
`sscanf("%f")` loop in SSE single precision (setting B,
`third_party/slrrc/floatlit.hpp`). The stock MWM classes were compiled
by x87 builds of the same loop. Checking, for each `sources/**/src/*.java`
that has a stock class, which setting gives the bits found in that class:
no file needs B; D (double precision, values in registers) fits 394 files,
almost all data classes (cars, engines, running gear); A (24-bit precision
control) fits 37 core scripts (`sl/Scripts/game`, `Part`, `DynoData`,
`Block`, `Wheel`, `Osd`, `Gadget`, `ControlSet`, three car `_VT` classes).
142 of the D files are not correctly rounded, so a library parse
(round to nearest) is not the fix either.

Fix: `script_compile_all` takes `ScriptCompileOptions::float_mode`
(`include/slrr/script_compiler.hpp`). `System.compileAll` keeps B, the
conversion of the game's own compiler. `compile_game_sources` defaults to
`auto` (`--float-mode A|B|C|D|auto`): per source unit,
`src/jvm/script_compiler.cpp:choose_float_mode` scans the float tokens,
and each literal whose bits differ between the settings votes for the
settings whose four bytes occur in the existing class (its
`.openslrr.bak` when present). Most votes win; ties go B, D, A, C, so a
unit with no evidence keeps B. The vendored compiler is unchanged.

Validation (compile root copied from the stock MWM install,
`tests/test_float_literal_mode.cpp` 5/5):

- 48 stock anti-roll bar sources: B 42 of 48 byte for byte (MC GTB, GTLE
  and Focer 200 pairs differ by one byte each); auto 48 of 48.
- `sources/` `DynoData.java`: B 14 bytes off the stock class, auto 0.
- The 9 patch sources under `patch/parts/scripts` rebuild their shipped
  classes byte for byte with `--float-mode B`. With auto against the stock
  classes they differ only in the float bytes the vote predicts.

Shipped patch classes compiled with B that auto would rebuild with other
float bits against a stock reference (one byte per literal): D for
`Block_Inline`, `Block_Vee`, `CylinderHead`, `AirFuelDeliverySystem`, the
Baiern Devils 3.6 block, the Einvagen 110 GTK pistons, the Shimutshibu
DDSB8C head and 16 MC/Prime/SuperDuty engine classes; A for `DynoData`,
`Catalog`, `Garage`, `OptionsDialog` and `ControlSet`. The other 107
(racer scripts, new osdx and render classes, the rest) are unchanged.
They were not regenerated: rebuild one with `--float-mode B` to reproduce
the shipped bytes, or with auto when it should match stock.

## Math constants, trigonometry and helpers (#463)

Cause: the stock `Math` class only has `random`, `sqrt`, `randomize` and
`setrandseed` (`pow` since #450). Scripts write pi by hand at five
precisions (`3.14`, `3.142`, `3.1416`, `3.14159265`, 32 digits in
`Tyre.java`), `Suspension` defines its own `DEG2RAD`, `clampTo` exists only
in `Part` (114 calls; 73 more hand-written bounds elsewhere) and
`TestTrack` wraps an angle by hand (`6.28 - diff`, wrong sign, harmless
because only its magnitude is tested). No stock script needs a trigonometric
function, `exp` or `log`; they are for new script physics.

Fix: constants, host natives and script helpers in the patched
`Math.java` (list in [natives.md](natives.md#math-functions-463)). The game
scripts are not changed yet.

Validation:

- Compilation: `slrr_host` Release; `Math.java` compiled with
  `compile_game_sources` (float mode auto chose B: none of the new
  literals are in the stock class).
- `tests/test_script_safety.cpp` (suite `script_safety`): each native,
  its clamps and its 0 fallbacks; a probe compiled against the shipped
  `Math.class` reads `Math.PI` and `Math.DEG2RAD` and calls `clamp`,
  `lerp`, `abs`, `min`, `max`, `sign`, `sin` and `randomInt`.
- Not validated in game.

### Game scripts use them (#465)

The patched scripts and the stock ones whose sources rebuild their MWM
class (same bytes but the compile stamp, repeated in each inner class, and
the case of `misc`/`Misc` and `prime`/`Prime` in two resource paths) now use
them: `TestTrack` (`Math.wrapAngle` for its heading check, `Math.PI` start
directions), `City`, `CarLot` and `ROCTrack` (half turns and headings),
`MainMenu` (`Math.randomInt(numId)`: the 60th face can be drawn),
`MW_Mod/Scripts/DealerTrack` (`Math.randomInt(Car.length)`, and
`Math.randomRange(-0.5, 0.5)` for the steering its comment describes;
removed with the Car Dealer map in #765),
`Tyre`, `DiscBrake`, `CylinderHead`, `Block_Inline` and `Block_Vee`.
`Track` and `CarSelect` rebuild to other sizes (MWM changes) and are left
alone; `Suspension.DEG2RAD` is the same value. The compiler references
`Math.PI` and the other constants as fields rather than folding them, so
the classes grow by a few dozen bytes and need the patched `Math.class`.

Validation: the classes compiled with `compile_game_sources` in
`build/brake-compile-root`; bench drives in `build/needle-game` with them
(TestTrack: same speeds as before, 30.8 / 55.3 km/h at 3 / 5 s; a career
through `MainMenu`, the garage and Tsukuba) with no script message. Not
exercised: `City`, `CarLot`, `ROCTrack`, the dealer.

### Track selector repeats the last map picked

Cause: `script_instance_for` (`src/natives/natives_gameref.cpp`) looked the
track class up by the file name in the resource's `script` path.
`Shutukou.rpk` names `Scripts\Shutukou.class`; the file is `shutukou.class`
and its class `java.game.shutukou`. Windows loads the file, the
case-sensitive lookup missed, and the MapBox entry stayed a blank GameRef with
no `MapName`. TrackSelect reads `element.MapName` with the opcode that also
reads its own statics, so a blank entry showed `TrackSelect.MapName`, which
`Refresh()` sets to the map last picked (Tsukuba in the report). The addon
ships a byte-identical copy of `Shutukou.rpk` under `Shutukou/Textures/`, so
two slots were affected.

Fix: `Jvm` records the classes each `.class` file defined;
`find_class_in_file` returns the one whose name matches the file name without
case (else the first). `script_instance_for` and `script_construct` use it.

Second cause, the duplicate: `rpkScan` is not recursive, but `open_all`
indexes every `.rpk` under the root, and `RpkIndex::children_of` used every
indexed pack. The addon ships a byte-identical copy of `Shutukou.rpk` under
`Shutukou/Textures/` that no pack depends on (a modder's leftover), and it
added a second Shutokou C1 under `MAPS_ROOT`. A map can still span several
packs through its dependencies.

Since #765 the selector's entries are `MapInfo` objects built by
`map_info_for`, and `script_instance_for` serves only the stock
`"load Track script"` alias; see [world/maps.md](../world/maps.md).

Fix: `RpkIndex` marks the packs the game reaches: `open_lib` (so `openLib` and
`rpkScan`), `pack_by_name` (script resource names and dependency paths), the
packs at the game root, and dependencies of reached packs. `children_of`
builds the tree from those only and rebuilds when a pack is newly reached,
so traffic packs, first named when the city spawns them, join then.

Validation: compiled; startup in a copy of `game/` with the four extra addon
maps lists 16 named tracks, Shutokou C1 once. Every other `getChildNodes`
count at startup is unchanged. A Valo City bench drive ran; the traffic packs
it named were reached. Not checked in game: the selector after Tsukuba, the
dealer, the catalog and the car lot.

## Collection pauses in career (#621)

Cause: career Valo City stalled one frame for 40-350 ms at each collection.
The `[gc]` phase split (`src/jvm/gc.cpp:collect_garbage`) showed finalizers took
90-97 % of the pause: ~1,000-1,700 `RenderRef`/`Part`/`GameRef` finalizers per
cycle, each ~200 us, because `src/resources/gameref.cpp:gameref_remove` and
`src/resources/character.cpp:character_forget` scanned whole registries.

Fix: reverse indexes for GameRef aliases and bone-link children, the node's own
children list for orphaned children, and `g_animations` for a character's
animation; swept objects are destroyed at later safe points within 0.5 ms
(`src/jvm/gc.cpp:release_garbage`); the membership index is a flat
`PointerSet`. `SLRR_GC_STATS=1` prints per-class finalizer times and the most
freed classes and strings. Details in [vm-gc.md](vm-gc.md#collection-pauses-621).

Validation: same build tree, back to back, main without the #620 traffic changes:
pauses 38-348 ms before, 11-17 ms after; the worst frames of the GC seconds
are 35-72 ms, the same as the other seconds. `gc_runtime` (7 tests, adds
deferred release and `PointerSet`), `gameref_alias` (5, adds alias/children
removal and bone links), `class_lifetime`, `vm_lookup`, `script_safety`,
`live_lookup`, `map_views`, `physics_recovery`, `car_select_view`,
`ui_lifetime`, `traffic_runtime` and `--probe-gc` pass. Not measured on the
#620 branch; not checked by hand in game beyond the recorded bench drive.
Evidence: assets/validation/gc-pauses-621.txt.

## GC pause and script spikes after a load (#670)

Cause: on main a collection ran every finalizer through registry scans (#621,
PR #622), so pauses grew with the number of GameRefs and finalized objects:
15-58 ms on the bench. The 1.8 s pause of the 20-car session is most likely
the same scans at a larger scale (not reproduced here). With #622 the
collection costs 9-12 ms, all of it now the collector itself: marking runs
twice (before and after the finalizers), each pass roots ~1.9 ms plus trace
~2.5 ms, and the sweep scanned every hotkey for each freed object.

Fix: this branch includes #622. On top of it the sweep forgets hotkeys in one
pass (`src/platform/host_input.cpp:host_input_forget_dead`), root providers
skip null handles, and the pause is split into phases in `[gc]` and in
`Scripts/GC/Pause/...` (`src/jvm/gc.cpp:collect_garbage`). Script thread
slices are timed in `Scripts/Threads/Run time`, with `MAX_PRIORITY loaders`
for threads at priority 10 (`src/jvm/script_threads.cpp`).
`SLRR_THREAD_STATS=1` logs every slice over 2 ms with the thread's name.

Script frames after a load: not reproduced by the bench. No script thread
slice took over 2 ms and no script zone over 8 ms; the bench loads the save
and the map through direct invokes. A 16-16.5 ms `Scripts` frame is the
signature of a MAX_PRIORITY thread using its full slice (1 + priority x 15/10
ms; the scheduling pass allows 16 ms while such a thread is ready); `CarLot`
and `Track` set that priority. The new stat confirms or rules it out in game.

Validation: Release build; frame-locked bench 0 differences in 1355 lines, same
collections. Real time, back to back: main 15-58 ms, #622 9.4-12.5 ms, this
branch 8.7-10.8 ms per collection (sweep 0.65-1.03 to 0.32-0.55 ms).
`--probe-gc`, `gc_runtime`, `gameref_alias` and `menu_debounce` pass.
Evidence: assets/validation/gc-pause-670.txt.

In game (career, Valo City to the car lot and back): no long pause any more
(was about 1.8 s). The worst collection took 37.2-37.5 ms, mostly finalizer
calls (19-25 ms for the objects of the section left). The 16-17 ms script
frames after a load are confirmed as `MAX_PRIORITY` loader threads using their
whole slice (`Scripts/Threads/Run time/MAX_PRIORITY loaders` 16.0-17.1 ms, one
frame 37.8 ms) in the car lot.

Not fixed: the second marking pass (needs write barriers to narrow), GameRef
root enumeration (~1.3 ms per pass for ~10,000 nodes), incremental marking,
the finalizer calls of a section change (19-25 ms), and the loader threads'
full 16 ms slices after a load.

## GC pauses while driving in town (#740)

Cause: each collection marked twice (before and after the finalizers, #670),
serially on the host thread: roots ~2 ms per pass (GameRef nodes and part
records walked one hash-map node at a time) and trace ~3 ms per pass for
~25,000 objects. The career bench paused 10.2-17.3 ms per collection (66 ms
for the first one after the load), every ~7.5 s.

Fix (`src/jvm/gc.cpp`):
- Marking runs on the worker pool while the host waits (`ParallelMarker`):
  root providers and hash-bucket shards of the GameRef and part registries,
  the pinned-object scan and the trace, with an atomic claim of each
  object's mark stamp. Finalizer discovery filters the heap on the pool; the
  host keeps the finalizer order.
- Marking runs once. Objects to finalize stay alive with what they reach
  until the next collection (as a JVM keeps them F-reachable): the collector
  marks from them in the same epoch, sweeps, then calls the finalizers. This
  also finalizes objects a finalizer makes unreachable, which #670 swept
  without their finalizer (detached `RenderRef` children left in the GameRef
  registry).
- The sweep erases dead objects from the membership index on the pool
  (`PointerSet::erase_shared`) and compacts from per-slot notes.
`SLRR_GC_THREADS` sets the thread count. Details and table in
[vm-gc.md](vm-gc.md#parallel-marking-740).

Validation: Release build. Real time, back to back, no other game process
running: all cores median 11.4 -> 2.7 ms, worst 15.6 -> 3.7 ms; four
E-cores median 19.5 -> 6.3 ms, worst 24.9 -> 10.4 ms. Serial re-marking after
each parallel pass found 0 differing objects (78 passes); a trace from the
roots after the finalizers found 0 references to swept objects (11
collections). Frame-locked bench: 1355 `[bench]` lines, 0 differences; 1,055
finalizers instead of 1,051.
`--probe-gc` (also `SLRR_GC_THREADS=1`), `gc_runtime` (8) and
`gameref_alias` pass. Not checked by hand in game. Evidence:
assets/validation/gc-pauses-740.txt.

Not fixed: four E-cores still pause 6.3 ms median (root providers ~3.4 ms
on cores shared with the render, submission and physics threads); finalizer
calls stay on the host; the allocation rate (84% `Vector3`/`Ypr` returned
to scripts) and the trigger are unchanged. Raising the GC threads' priority
was tried and dropped (no gain beyond noise, one 166 ms stall).

## queueEvent verbs (#748)

The checks below describe the original #748 audit. The host now also
handles [`obs_add` and `obs_rem`](../world/notes.md#map-observers-in-the-scripted-demo-55)
for traffic and pedestrian placement.

Cause: `GameRef.queueEvent` dropped every verb no handler knew, without a
trace. The executable's vehicle command parser (around 0x00459000) and the
Controller's (around 0x0042E000) handle them; these are now ported.

- `idle` (0x0045A279) copies the engine's idle speed (engine+0xEC) into the
  car's engine speed (car+0x1E18), which `reset` zeroes (0x00459FC5). It does
  not touch the ignition, the clutch or the controls: `stop` (flag 0x4 at
  car+0x70) and `brake` (0x40000) hold the car, `start` clears both. The host
  sets `engine_omega` to the same idle speed `configure_drive` uses
  (`engine_rpm_idle`, at least 400, +250 rpm cold, #553). Without the
  ignition our engine then spins down, so OpenSLRR adds `idle ignition`: the
  ignition goes on and the engine is running. The patched `City.java` sends
  it on the quick-race and night-race grids (seven calls); `finishNightRace`
  and CarSelect keep plain `idle`.
- `cruise <f>` (0x004598E9) sets flag 0x1000 when f > 0, else clears it. The
  drive step (0x0044E92A) reads the zone speed limit car+0x2104, the value
  `Vehicle.hasCrime` returns (0x00440C61): above the limit the throttle is
  zero, from half the limit it is scaled by `(limit - v) / (0.5 limit)`. It
  is a speed limiter, not a cruise control. `limit_throttle` applies it to
  the player's and the AI's throttle; with no zone (off the roads) nothing
  changes. The stock CRUISE CONTROL key (`Track.CMD_CRUISECONTROL`) toggles it.
- `brake` (0x00459DD2) sets flag 0x40000; the drive step (0x0044EB24) then
  cuts the throttle, brakes and selects neutral. SLRR_rev releases it below
  0.5 m/s, and so does the host (`brake_hold` in `configure_drive`): City and
  the tracks send it at the finish line. `start` also clears it.
- `corpse <seat> <render id>` (0x004593F9) seats a RenderRef in a car, 0
  empties the seat. `pose_driver` now poses, besides the controlled car's
  driver, every render `corpse` seated in another car (`seat_occupants`,
  `pose_seat` without the default driver). Bot sends `corpse 0 0` before the
  car has its state: an empty seat needs none, so it is accepted.
- `RenderRef.id()` of a render placed in a parent now returns a live id,
  assigned on first call, as the executable's instances have. Before, it
  returned the type id, which `corpse` and `renderinstance` cannot resolve.
  Only those two stock commands use an instance's `id()`.
- `osd <id>` on a Controller (0x0042E08A) or a brain binds the HUD:
  `part_vehicle_hud` shows that sender's car (`race_brain_car`) instead of
  the controlled car, `osd 0` unbinds it.
- `lock`/`unlock` on the MouseCursor's GameRef clip the OS pointer to its
  current position (`host_cursor_lock`), as the host's own right-drag does.
  `cursor`, `move`, `enable`, `disable`, `activate`, `deactivate` and `sens`
  on that GameRef are accepted: the host already drives the pointer and
  picking. The constructor sends its first commands before `Input.cursor`
  is set, so the GameRef is also recognised by its type (0x2A, alias
  "Mouse cursor"). `device` on a Controller is accepted: SDL3 assigns the
  devices.
- `renderinstance <render>`: a brain (0x0047ABC9) or a Controller
  (0x0042E15A, controller+0x2194) keeps its driver's figure. `pose_driver`
  seats each live brain's figure in the car it drives (`race_brain_drivers`),
  as SLRR_rev does, and the player's Controller figure in the controlled car
  (`player_render`, with `GameLogic.player.render` as the fallback). A
  script's figure released from a seat leaves the car (`release_driver`), as
  `corpse 0 0` already did.
- Camera `deactivate` (0x0043A91C) unlinks the camera from its controller:
  `mouse_released` stops the mouse turning it, and the MouseCursor's
  `activate <controller> <camera>` gives it back. MouseCursor sends it when
  the garage or the dealer closes.
- `gameref_scene_command` returned false for `render`, `hide`, `look`,
  `move`, `height`, `nearplane`, `farplane` and part of `zoom`: false once
  meant "also forward to `garage_camera_command`", which no longer exists.
  They now return true, so the log no longer names them.
- `camera <id>` on a brain (0x0047AC13) binds its camera to its car. The
  original audit covered the guarded call in City and missed the unconditional
  call in `TrackScene.changeCamFollow`. In the stock demo the car has an AI
  driver and no player controller. `GII_OWNER` returned the map, so the
  command went to a ground reference. The owner query now returns the bound
  script brain even before it starts driving. The camera command follows the
  car and never creates a brain for an unrelated GameRef (#55).
  The synthetic `race_brain` test exercises owner aliases, staged shots,
  a player takeover, both forms of `leave`, reassignment and destruction.
  A 25-second Valo City demo no longer logged an unhandled `camera` command.
- The first unhandled use of each verb is now logged once
  (`natives_gameref.cpp`).

Validation (Release build, needle-game copy of the game):
- `idle ignition` through a temporary hook on a spawned Baiern in Valo City
  after `reset` and `stop`: 1,250 rpm (1,000 idle + 250 cold) with the
  ignition on; 2 s later, at `start`, still 1,250 rpm and running.
- `cruise 1` on a 25 s bench drive at full throttle in a 35 km/h zone: the
  car settles at 30 km/h.
- The rebuilt `City.class` is byte-identical to the shipped one before the
  edit, once the `cars.misc.Police` token is written `cars.Misc.Police` like
  the class's string.
- DEMO run (`--auto-cmd demo`, exit 0): every `corpse 0 <id>` resolves its
  render and is followed by `[driver] vin seated`; the MouseCursor verbs are
  no longer logged. After the camera and `renderinstance` changes, a DEMO
  run reaching Valo City (exit 0) logs only `viewport` and `obs_add`; the
  garage, the parts catalog and the chase camera render as before in their
  screenshots.
- `viewport`: Elias chose to remove it from the scripts. The shipped
  `Track.class` does not rebuild from `sources/`: that source has MW_Mod's
  `Refresher_Start/Stop` and a sky test render, and other blank lines. The
  TREE nodes carry source lines, so diffing the shipped and rebuilt trees
  (op, line) located each extra or missing line; the last difference was
  `MB_Animator.changeCam`, a method reference (0x1A) in the shipped class
  but a bare name (0x12) when `MotionBlur.java` is absent from the compile
  root. `patch/sl/Scripts/scenes/src/Track.java` gives the shipped class byte
  for byte apart from header bytes 9-11 (commit d5a61c55); then the four
  `con.command( "viewport ... )` calls of the camera modes were removed.
- Bench drive in Valo City with the patched `Track.class` (`--spawn-car
  cars/racers/Baiern.rpk:0x6 --bench-map ValoCity --bench-drive 15`, exit 0):
  the chase camera renders, only `obs_add` is logged. The DEMO could not be
  used: its automatic click on the career dialog no longer fired, with the
  stock class too.

Not checked: the night-race and quick-race grids in game (reached only
through the menus); the speed limiter with the CRUISE CONTROL key; `brake`
(the DEMO race does not reach its finish within 400 s); the HUD binding of
`osd`; the cursor lock during a camera drag; an AI racer's seated figure on
screen (the DEMO drives freely in traffic, with no race); the race camera
modes (point, chase, inverse chase) with the patched `Track`.

## Camera and viewport parameters (#748)

Decisions with Elias, per parameter:
- `cam_pri` was already read: `gameref_cameras` sorts active cameras by it,
  then by activation order. The issue's audit predates that.
- `RENDERFLAG_CLEARDEPTH`/`CLEARTARGET`: kept ignored. Every stock preview
  asks for both; the host clears only their depth and they draw over their
  OSD panel. Clearing the target would replace that background.
- `lodBias`/`lodAmp`, `oc`, `pt`: kept ignored. Every stock `new Camera`
  passes the defaults. `getDetail` (0x00480440) reads the instance's level of
  detail by render type, not these; no script calls it.
- `Viewport.unproject` (0x00487A60): projects, despite the name. It finds the
  camera by id among the viewport's, transforms the point by the camera's
  4x4 projection (0x00513840), divides by w, applies a screen matrix
  (camera+0x294) and returns x*0.1, y*-0.1, z*0.1, or null on a miss. The
  host returns OSD coordinates (-1..1, y down) and the distance in front of
  the camera, with the pick ray's basis for the world camera and the preview
  pass's pose for a `setMatrix` camera.
- `Text.getPos` returns the script's last position (`_script_x`/`_script_y`,
  set by `create`, `setPos` and `renderinst.setMatrix`); it used to return
  the mapped position from `create` only.

Validation: a temporary bench hook (Valo City, Baiern, chase camera) passed
the car's position to `unproject` every 2 s: x 0.00 to -0.02, y 0.47 to 0.54,
6.99 to 7.69 m; drawn on the same frame's capture, the point sits on the
car's body. Not checked: a preview camera (`setMatrix` pose), `Text.getPos`
(no stock caller).

## Cursor and input natives (#748)

`MouseCursor.setPointer` stays an OS cursor on purpose. The stock method
sends `mode 0 <letter> <charset id>` to the cursor GameRef, and the exe draws
the `Frontend.pointers` glyph. The host uses the game's `.cur` file for the
letter instead, because an OS pointer follows the mouse without frame lag.

`Input.getAxis(1, a)` with -101 <= a <= -1 sets the mouse sensitivity to
`(-1 - a) * 0.01` in the exe (0x557767) and clears the axes; every mouse
delta is then scaled by `sensitivity / 64` (0x556D4E). OptionsDialog and
`Track` pass `-1 - Config.mouseSensitivity * 100`; the garage screens pass
plain `-1`, which would set 0. The host now keeps
`HostInput::mouse_gain = sensitivity / 0.8` (the stock default) for
`a < -1`, and plain `-1` only resets. The gain scales camera mouse look
(right-drag and raw input in `bgfx_lib_backend.cpp`), so the default setting
keeps the tuned camera speed. The pointer is the OS cursor and keeps the
Windows speed.

`Controller.user_SetAxisForce(vaxis, c, f)` (0x477B20) stores `c` and `f`
on the virtual axis (0x54D7F0). The input tick (0x54DD1F) sends them to the
joystick bound to that axis through 0x555AC0, a DirectInput condition
effect: offset `-c * 10000`, both coefficients `f * 7000`, full saturation,
no dead band, at most every 20 ms. A non-zero `f` also halves the axis'
return to centre (0x54D9B0). The host used `f` as an override of the axis
value (no stock script calls the native). It now keeps
`ControllerInput::axis_forces`; `apply_axis_forces` in `host_input.cpp`
gives each bound device with haptics an SDL spring
(`HostInputDevices::set_springs`), which plays beside the host force
feedback and stops on focus loss. `test_menu_debounce` used the override to
press axes; it now sets a smoothing value.

Validation: `slrr_host` builds; the `menu_debounce` and `sdl_input` suites
pass. The spring is not checked on a wheel, and the sensitivity slider is not
checked in game.

## Small natives (#748)

Decisions with Elias, after reading the exe:
- `Chassis.getCM` (0x0043CB80) returns the car's centre of mass
  (car+0x1EAC), in the frame `getMin`/`getMax` use. The host returned the
  mean wheel position; it now returns `assembly_mass_center`, the sum
  `getMass` already uses. Its only stock caller (CarInfo) does not show it.
- `Float.toString` calls the CRT `sprintf` in the exe (0x00481DD0). The host
  dropped widths and flags and printed `%g` as `%f`; it now hands each float
  conversion, checked (flags, width and precision of at most two digits), to
  `snprintf`. Stock formats only use `%1.Nf`, `%.Nf` and `%%`, which print as
  before. `test_script_safety` covers it.
- `Part.setMesh`/`setRenderType` return 1 in the exe too (0x00469EC5,
  0x0046A0D5): documentation only.
- Kept, documented: `GII_BONE` (Track aims camera `look`/`move` at it; the
  host resolves the live id to the car), `SFX_NOAUTOSTOP` (passed raw to the
  sound engine at 0x0048CFB0; the host never stops a script loop by itself),
  `Chassis.getMin`/`getMax` (exe: a body mesh's vertex extremes offset by the
  centre of mass, with a 0.1 m margin; the sizes CarInfo shows match apart
  from the margin), the `makeTexture` parent (0x0047FFE0 only files the
  texture under it; every stock call passes `system:0x0008r`), and the z of
  `scaleMesh` (0x00480390 scales the mesh; the only stock call is
  `RectangleTemplate` with z = 1).

Validation: `slrr_host` builds; `script_safety` passes. `getCM` is not
checked in game (no stock display).

## Resource cache natives (#748)

Decisions with Elias, after reading the exe:
- The exe has a resource manager with a load level per resource and a load
  queue (0x00618D48). `ResourceRef.load` (0x0047D0A0) locks the resource and
  loads it at level 1.0. `cache` (0x0047E8D0) and `precache` (0x0047E950)
  share 0x0048A920: the same lock with flag 0x20000000 added, a recursive load
  of the sub-resources for type 0xE, and a first argument of 0 (`cache`) or
  1.0 (`precache`), probably a priority (not traced). `unload` (0x0047D170 ->
  0x0048A8F0) releases the lock (vtable +0x1C; type 1 goes through the
  manager at 0x00636338). SLRR_rev only logs the three calls.
- Stock scripts cache about 25 sounds when `Track`, `City`, `GameLogic` and
  `Dialog` load (horn, collision, skid, gears, siren, race countdown). The
  host decoded each one at its first play on the game thread. `cache` and
  `precache` now decode a sound at once and pin it in the effect cache
  (`host_sfx_precache`); `unload` releases the pin. Pins take at most half of
  the 16 MiB cache, so ordinary sounds keep room.
- Kept, documented: `cache`/`precache` on other resources (particles, the
  loading font and texture, race resources) only call `load()`, since the
  host loads them at first use; `unload` of a map or a decal only clears
  `loaded`, since the section change or the owner's `destroy` frees it, and a
  decal the catalog lets go is still owned by the player.
- Mesh and texture streaming through `System.isLoading` stays in #346.

Validation: `slrr_host` builds; `audio_recovery` passes with new pin cases.
In game, a 10 s Valo City bench with a temporary log showed every stock
`cache`/`precache` sound decoded and pinned, with no failure.

## Physics natives (#748)

Decisions with Elias, after reading the exe:
- `WheelRef.setCPatch(halfwidth, angle, offset)` (0x00441700) stores the
  half width, the sine of the angle and the offset. The wheel routine
  (0x004564D6) then moves the contact point along the wheel's x axis by
  `offset - halfwidth * clamp(lean / sin(angle), -1, 1)`, lean being the road
  normal's component along that axis: the patch slides from the tread's
  centre to its edge as the tyre leans, up to `CPatchMaximumAngle`, plus the
  rim offset (`ET * side`). The host had stored it unused; the tyre's
  longitudinal and lateral forces now act at that point
  (`TireParameters::patch_half_width`, `patch_offset`). The support force
  stays under the hub.
- `GroundRef.setWater` (0x004867B0 -> 0x0049B440) gives the physics world the
  plane, density and viscosity; `addWaterLimit` adds half-spaces. Each body
  (0x004A4198) is skipped when its bounding sphere is above the plane or past
  a limit; otherwise 0x004B1580 integrates its shape under the plane: the
  volume times the density times gravity lifts it at the volume's centre,
  and the viscosity times the integrated velocity drags it. The host does
  the same on the body's bounds box in 4 x 3 x 6 cells
  (`physics::water_load`), copied into the physics batch at prepare. Valo
  City's sea (density 300, viscosity 50) floats a car with about half of
  its box under water.
- Kept, documented: `setOppWheel` (rigid-axle path in the exe, no stock
  caller), `setCooling` (cooling rate, replaced by the #553 coolant model),
  `setTorque` (torque curve scale, replaced by the dyno), `setBuck` (a part
  jolt list), `setSteerWheel*` (steering wheel mesh placement),
  `getWheelDamage`/`setWheelDamage` (a bent wheel's offsets, saved by #579
  in its own file) and the `calcDyno` return value (ignored by its caller).
- `setInstantCenter` is copied but not read by the solver; the exe adds the
  force line's slope to each centre to the vertical load (0x00456929). Left
  for #747 §6.

Validation: `slrr_host` builds; `tests/test_water_load.cpp` (built by hand)
passes; a 10 s Valo City bench exits 0. In game, a temporary hook raised the
water 0.6 m above the Baiern's body: 16.3 kN of buoyancy lifted it from
10.43 m to 10.78 m. The patch shift was not felt in game.

## Traffic, audio and route natives (#748)

Cause: four natives stored their arguments without using them. Checked
against the exe one by one; Elias chose what to change.

- `GroundRef.addTrafficN` / `addTrafficP`: the exe (0x484050) keeps
  `lenBegin` and `lenEnd` on each car and sums them as the car's length when
  it picks a lane at a junction (0x57F5E8). The host now spaces lane cars
  with them (`traffic_runtime.cpp`, `extent`): the gap behind a car is the
  follower's `lenEnd`, the leader's `lenBegin` and 1 m (2 m stands for the
  rear of a physical car). Stock Valo City models pass 2 + 5 m, so ordinary
  cars keep the former 8 m and 7 m; coaches and school buses pass 2 + 10 m.
  A new streamed car keeps 12 m, or both models' longer ends and 1 m, from
  visible cars. Cars no addTraffic call describes count as 2 + 5 m.
  `wheelBase` stays unread: the lane pose takes the wheels' own spacing.
  That `lenBegin` is the rear and `lenEnd` the front is inferred from the
  stock values, not read in the exe.
- `GroundRef.setTrafficCarBehaviour`: kept. The exe stores the mode on the car
  (+0x160) and reads it only in the junction lane choice (0x57F5F0), where
  mode 1 (`TC_ACTIVE`) prefers lanes with a property not identified; mode 2
  behaves as the default. The only stock call passes `TC_PASSIVE`.
- `RenderRef.plotRoute`: kept. The exe builds a `line` object with the
  `type` texture and a point every `step` metres; the host's solid ribbon
  shows the same route.
- `Part.setSfxLoopParams`: kept as stored. No stock caller.

Validation: build; 10 s Valo City drive exits 0. The `traffic_runtime`
suite passes 9 of 11 with or without this change: tests 6 and 7 fail on the
base commit as well (random placement; the failing assertion varies). Not
checked in game: a car queueing behind a coach.

## Natives kept on purpose (#748)

Lot 8 of #748: each remaining partial body checked against the exe; Elias
chose to keep them all and document them. Docs only, no code change.

- Camera `torque`: a rotational spring in the exe (stored at 0x43AD44,
  applied at 0x439770: gain times the angle between the view and the
  target). The host keeps its `smooth` look lag; porting the spring would
  change the camera in the garage, on tracks, in the city and at the car
  lot.
- `GroundRef.setFog` near/far: the weather's fog density replaces them
  (#612).
- `registerCallback`: the exe only fills the type's mode table (0x481C40);
  stock uses modes 8 and 28, both run.
- `System.info`: the exe's selectors 0 to 4 are internal VM counts
  (0x47C0C0); only 5 has a host equivalent. No stock caller.
- `System.analyze` (no-op), `System.runFinalization` (0) and
  `Sound.enableDebugDump` (0) match the exe. `has3DHardware`/`hasMixHardware`
  return 1 in the exe only with DirectSound hardware mixing; 0 is kept.
- `System.netHost`/`netJoin`/`netLeave`, `LoadingScreen.<init>` and the
  three `Welder` natives are not in the exe's native table at all.

Validation: `check_knowledge_refs.py` and `render_native_coverage.py --check`.

## sl/Scripts folders (#763)

`sl/Scripts` is sorted by domain instead of one `game` folder. The folder is
only a place on disk: every folder holds package `java.game`, so no class
name changes and RPKs, car scripts, MWM scripts and saves that name
`java.game.<Class>` work unchanged.

| Folder | Classes |
| --- | --- |
| `game` | Init, GameLogic, GameState, Player, Bot, Vehicle, VehicleDescriptor, VehicleModel, VehicleType |
| `menus` | SplashScreen, MainMenu, IngameMenu, OptionsDialog, OsdxOptions |
| `garage` | Garage, GarageScene, Mechanic, Painter, PaintCan, Decal, CarInfo, Inventory, InventoryItem, InventoryItem_Folder, InventoryItem_Paint, InventoryItem_Part, InventoryPanel, VisualInventory |
| `shops` | Catalog, CarLotScene, CarLot, CarMarketScene, CarMarket |
| `scenes` | Scene, TrackScene, Track, MapInfo, MapRegistry, Weather, Navigator, Marker, DMarker, SMarker, Trigger |
| `racing` | Racer, RaceDialog, RaceSetup, TrackSelect, CarSelect, DriverSelect, Roc, RocInfo, Round, ClubInfo |

The maps' own scripts sit beside the map's files since #765, in each map's
`Scripts` folder, also `java.game`: `maps/city/Scripts` (CityScene, City,
ValocityScene, Valocity), `maps/test_track/Scripts` (TestTrackScene,
TestTrack), `maps/ROC_track/Scripts` (ROCTrackScene, ROCTrack); see
[world/maps.md](../world/maps.md#where-a-maps-scripts-live).

Loading (`src/jvm/jvm.cpp:script_folders`, `Jvm::bootstrap_classpath`):

- The six folders above come first, in that order. Any other folder under
  `sl/Scripts` is a mod's: it loads after them, sorted by name without case.
  A modder adds classes by creating `sl/Scripts/<name>/` with the classes
  and, optionally, their sources in `src/`. Only the folders directly under
  `sl/Scripts` load; a `src` folder there is skipped.
- A class name (case ignored) may be in one folder only. Two copies stop the
  game before Init: `[jvm] The same script class is in two sl/Scripts
  folders` lists each class with both files, and the game shows the same
  text in a message box. A mod cannot replace a game class by adding a copy;
  it replaces the file itself.
- A resource that names a stock path, such as `Test_Track.rpk` naming
  `sl\Scripts\Game\TestTrack.class`, loads the class from whichever
  folder holds it now, both to load it and to find the class the file
  defines (`src/jvm/jvm.cpp:moved_script_path`).
- The compiler gives a source in any `sl/Scripts/<folder>/src` the package
  `java.game` when it declares none (`src/jvm/script_compiler.cpp:source_text`),
  and `compile_game_sources.exe <root> sl/Scripts` compiles every folder.

The stock layout with a single `sl/Scripts/game` folder still loads. For an
unpatched installation, use `scripts/prepare_game.py` as described in the
[quick start](../../README.md#quick-start). It copies a game into a new tree,
matches replacement classes and sources across the domain and map folders,
and omits the superseded copies from the new tree. Unchanged classes can stay
in the stock folder. A plain file overlay can leave duplicate classes.

Validation: the `class_lifetime` suite (`script_folders`) compiles a
package-less source in two folders, loads a mod folder, resolves a stock path
and fails on a duplicate. On a hard-linked game copy sorted this way, with
`Navigator.class` moved to a `zz_mod` folder, a ValoCity bench drive and the
stock Test Track (RPK path `sl\Scripts\Game\TestTrack.class`) started and
exited normally, a copy of `Garage.class` in `zz_mod` stopped the boot with
both files named, and the patch sources recompiled in the sorted folders gave
the shipped classes byte for byte except `MainMenu.class`, which the
unsorted layout does not reproduce either (74,106 bytes instead of 74,127).

## GPS markers on the map edge

Cause: the night race start blip (and the garages) disappeared from the GPS
when they were farther than the map shows. `Navigator.updateNavigator` placed
each marker at its map position. The exe (0x482C40, called for both marker
lists) projects each marker through the navigator camera and, past 90% of the
half width or 85% of the half height, scales its offset from the centre so it
sits on that edge. The script relies on it ("the clamper will do it",
`Navigator.addMarker`).

Fix: `natives_renderref.cpp` `updateNavigator` applies the same edge with the
camera's height above the marker, its field of view and the viewport aspect.

Validation: night city entry from a career (23 h): the start trigger and its
marker are created, far markers are scaled back (factors 0.06 to 0.26), and
Elias saw the garage pins and the start flag on the GPS edge in game.

## Race brain parameters (#748)

`ROCTrack` asks `Roc.getCurrentAIParam()` for the opponent's pair before
starting its spline. The values range from 4.0 to 8.1 and 0.36 to 0.42.
`TestTrack` sends the police driver 50.0 and 50.35. The host previously
logged the first command as unhandled. SLRR_rev v221 (b4d2b4e,
`SLRR_rev:src/engine/race-driver.ts`) has no handler for this command.

Static inspection of the supplied MWM executable identified the following
uses. Addresses are virtual addresses in this build.

- At 0x42EBFB–0x42EC69 the command reads two floats into base values at
  brain offsets +0x2588 and +0x258C and working values at +0x2580 and
  +0x2584. The original initialization at 0x4364E5 uses 6.0 and 0.4.
- At 0x433C9A the first value divides speed squared in the braking-distance
  calculation. At 0x433D92 the controller adds twice this deceleration
  times the remaining distance to the target speed squared.
- At 0x434CBB–0x434D95 the second multiplies a wheel term in the speed
  calculation for a bend. The executable also adjusts for grade and
  scales authored speeds at 0x434DC6.

`race_brain_command` accepts a finite positive pair together, preserving
the previous pair on a malformed command. It leaves the selected mode,
route, countdown and ownership intact. The host uses the first value in
m/s² and approximates lateral acceleration by 9.81 times the second,
assuming level ground and unit tyre grip. Corner speed squared is that
acceleration divided by curvature. The existing speed ceilings, signals,
following rules and turn-around limits still apply. Drivers without a
command retain the previous host tuning of 4.0 and 4.5 m/s². Grade,
per-wheel grip and the original per-key speed adjustments remain unmodelled.

The other two items were already live. Map `obs_add` and `obs_rem`
choose the [population observer](../world/notes.md#map-observers-in-the-scripted-demo-55).
They do not create collision obstacles. The controller has priority for
`GII_OWNER`, then the car's bound brain, then its scene parent.

Validation on Windows x64 Release used the registered `queueEvent` native.
The synthetic case varies braking at a fixed distance and grip at a fixed
heading error. It checks a second brain, invalid inputs, the TestTrack pair
and leaving and rejoining. The full `race_brain` suite passed 11/11,
including observer and owner tests. With the ROC_MC pair (5.4, 0.36),
the Baiern and Enula reached all three checkpoints and the finish in order
in 116.3 s and 111.4 s. Their maximum deviations were 1.777 m and 1.774 m.
Three consecutive runs of all 13 `traffic_runtime` cases passed. The
placement failures reported on the older branch did not recur here.
These are simulated laps on the game terrain. Manual tournament play
remains unverified.
