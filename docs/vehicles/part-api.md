# Part API for mods

**API version 1** (OpenSLRR, #535, from `main` at 84093fe). This page lists
what the native physics reads from a car's parts: script fields, chassis
CFG keys and the `WheelRef` natives, with units, defaults and what happens
when a mod leaves them out. It is derived from the code at that commit
(`src/resources/part_runtime.cpp`, `src/resources/part_config.cpp`,
`src/physics/`, `patch/parts/scripts/src/WheelRef.java`). The version goes
up when a field, key, native, unit or default listed here changes; the
changelog at the end says what changed.

Status of the claims: everything below is static reading of the code. The
corner resolution (§3) is covered by the `part_roles` unit test on synthetic
CFGs. Nothing here was checked in game unless the [notes](notes.md) say so.

## 1. How the engine finds the parts

| What | How it is identified | Source |
|---|---|---|
| Chassis | The part whose RPK `native` property is `car <cfg>` | `load_part_config` |
| Engine | The first chassis child with a `dynodata` field (any class) | `configure_drive` |
| Clutch, flywheel | Any installed part of class `…reciprocatingenginepart.Clutch` / `Flywheel` | `dynamics_wheels` |
| Transmission | Its class name against the stock tables (§5.3); any `…reciprocatingenginepart.Transmission` the tables do not know is logged | `stock_diff`, `stock_gearbox` |
| Radiator | Chassis children of class `java.game.parts.enginepart.Radiator` | `configure_drive` |
| Wheels (rims) | Chassis slots whose `slottype` is 101–104 (wheel 1–4); the scripts size the one on slot id 101 + i | `dynamics_wheels` |
| Tyre | The `…reciprocatingrgearpart.Tyre` in the corner's first wheel slot's assembly | `corner_tyre` |
| Anti-roll bars | A `java.game.parts.rgearpart.Swaybar` on chassis slot **701** (front) or **702** (rear) | `configure_anti_roll` |
| Brakes, suspension, dampers, springs, arms | By corner and role, §3 | `part_resolve_corners` |

Corner `i` (0-based in code, 1–4 in CFGs and logs) is the `i`-th `wheel`
line of the chassis CFG; corners 1 and 2 are the front axle.

## 2. Chassis CFG keys

Units: metres, radians, kilograms unless stated. "Default" is the value when
the key is absent.

| Key | Fields read | Default |
|---|---|---|
| `body` | pose, mass (kg, ≥ 0), shape `box` half extents / `sphere` radius / `.scx` mesh | — (mass 0) |
| `wheel` | pose of the wheel centre; 8th value: steering share | — |
| `type` (before `wheel`) | unsprung mass in kg and `sphere R` radius | mass 0 (massless ray), radius 0 |
| `spring` (before `wheel`) | base, travel, damping (all > 0) | 0.29, 0.10, 0.05 |
| `slot` | pose, id (missing id is 0) | — |
| `slottype` | the slot's frame: 0 part root, 11 steering, 101–104 wheel i, 201–204 hub of wheel i, 301–304 body side of wheel i, ≥ 500 the frame of the slot with that id | 0 |
| `attach` / `compatible` | which parts fit | — |
| `slotrole` (OpenSLRR) | role and corner of the slot's part, §3.1 | none |
| `maxsteer` | max steer (rad), Ackermann length | 0.6, 0 |
| `brakepower` | pedal and handbrake scale | 1000, 2000 |
| `enginepower` | 6th value: `brake_inertia`, the stock brake torque divisor | 50 |
| `wing` | aero panels, at most 16 | none |
| `steering`, `seat`, `pedals`, `shifter`, `camera`, `ext_camera`, `cockpit_rpm`/`cockpit_speed`, `osd_*` | driver, cameras and dashboard | see [notes](notes.md) |

Unknown keys are kept in `PartConfig::unknown` and never invalidate a CFG;
a malformed `slotrole` line is reported there too.

## 3. Suspension corners and roles

Native physics groups the parts on the chassis's own slots by corner for
three things: the corner's **unsprung mass** (#494), the brake rotor's
share of the wheel's **spin inertia** (#497) and the **default damper curve**
(#502). Only direct children of the chassis count (a brake hung on a
suspension part is inside that part's subtree mass).

### 3.1 Resolution order

For each part on a chassis slot:

1. **Role**: the slot's `slotrole` → the part's class → the stock slot id.
2. **Corner**: the `slotrole` corner → the `slottype` wheel code (101–104,
   201–204, 301–304; a ≥ 500 locator followed once) → the stock slot id.

| Class (or `slotrole`) | Role | Share of the unsprung mass |
|---|---|---|
| `…reciprocatingrgearpart.Brake` (`brake`) | brake | whole; also the rotor in the spin inertia |
| `java.game.parts.rgearpart.Suspension` (`suspension`) | suspension | 0.6 (1.0 on a live axle) |
| `…rgearpart.ShockAbsorber`, `Pneumatic_ShockAbsorber` (`damper`) | damper | 0.5 |
| `…rgearpart.Spring` (`spring`) | spring | 0.5 |
| — (`arm`) | other link | 0.5 |
| — (`none`) | ignored | — |

`slotrole` syntax, after the `slot` line (an OpenSLRR extension):

```
slot      0.000 0.000 0.000   0 0 0   2104
slottype  0
slotrole  damper 1        ; brake | suspension | damper | spring | arm | none, corner 1-4 or fl/fr/rl/rr
```

The corner is optional when the `slottype` already names one.

**Stock slot-id fallback** (the stock chassis layout): 111–114 brake,
121–124 (hub) and 131–134 (hub up) suspension, 301–304 damper, 311–314
spring, 351–354 lower arm; the last digit is the corner. It applies only
when neither the CFG nor the class names the role or corner. On the stock
cars the classes and slottypes agree with these ids, and every group is summed
in ascending slot id, so the stock cars' masses are bit-identical to #494's.

The damper curve's default (no `WheelRef.setDampingCurve`) reads
`ShockAbsorber.whats_inside` (0 gas, 1 oil, 2 gas-oil) from the corner's
first damper or spring slot, in ascending id, that holds a `ShockAbsorber`.

### 3.2 The log

Each case below prints one `stderr` line per car, once, as
`[parts] <car class>: <reason>`:

- a running-gear part (by class or `slotrole`) on a slot that names no
  corner: `part <class> on slot <id>: ignored: a <role> by its <source>, but
  the slot names no corner (slottype <n>); …`;
- a part with no running-gear class or `slotrole` on a corner's hub or body
  slot: `… ignored: no running-gear class … so it is not in the corner's
  unsprung mass`;
- `slotrole none`, a corner beyond the CFG's wheels, or a `slottype` whose
  corner differs from the stock slot id's;
- a corner with no parts, whose unsprung mass falls back to the CFG `type`
  mass; a corner with no `ShockAbsorber`, whose damper curve takes the gas
  monotube default;
- a `Transmission` that the stock tables do not know (§5.3).

`SLRR_PART_ROLE_LOG=1` also prints every resolved part with its role,
corner and their sources.

## 4. Suspension, tyres and brakes: the `WheelRef` natives

The part scripts reach the physics through `the_car.getWheel(i)`, a
`WheelRef`. Setters ignore calls with non-finite values. "OpenSLRR" natives are
declared only by the patched `WheelRef.java` the engine patch installs.

### 4.1 Springs and dampers

| Native | Unit | Default when unset |
|---|---|---|
| `setForce(k)` | N/m at the spring | 0 (a wheel without spring rests on its stop) |
| `setDamping(c)` / `setDamping(bump, rebound)` | N s/m; one value sets rebound = 0.7 × bump | 0 |
| `setRestLen`, `setMinLen`, `setMaxLen` | m | CFG `spring` |
| `setMotionRatio(r)` (OpenSLRR) | 0.3–1.2 | 0.71 |
| `setDampingCurve(kneeBump, highBump, kneeRebound, highRebound)` (OpenSLRR) | knees 0.01–1 m/s, slopes 0.05–2 × `setDamping` | by `whats_inside`: gas 0.10/0.45 bump, 0.13/0.55 rebound; oil 0.15/0.6, 0.18/0.7; gas-oil 0.10/0.4, 0.13/0.5 |
| `setDampingCurve(slowB, fastB, kneeB, slowR, fastR, kneeR)` (OpenSLRR) | N/(m/s), m/s | as above |
| `setBumpStop(length, rate)` (OpenSLRR) | 0–0.1 m, 0–1000 N/mm | none |

### 4.2 Geometry and kinematics

Defaults are "typical" figures by suspension type: *linked front* (an arm
shorter than 20 m), *independent rear*, *live axle* (an arm of 20 m or more,
or `setLiveAxle`) and *no arm*.

| Native | Unit | Default |
|---|---|---|
| `setArm(len, pivot xyz, axis xyz)`, `setHub(…)` | m | no arm |
| `setInstantCenter(Hx, Hy, Hz, Lx, Ly, Lz)` | m from the wheel | none |
| `setAnti(braking, driving)` (OpenSLRR) | share 0–1.5 | front 0.15 / 0.10, rear 0.30 / 0.40, live axle 0.30 / 0.80, no arm 0 |
| `setCamberGain(gain, progression)` (OpenSLRR) | deg per 25 mm, its change per 25 mm | front strut -0.5 fading 0.1; other arms their geometry |
| `setBumpSteer(toe, progression)` (OpenSLRR) | deg toe-in per 25 mm | front -0.05, rear 0.1, else none |
| `setComplianceSteer(lateral, braking)` (OpenSLRR) | deg per kN | front -0.10 / -0.03, rear 0.03 / 0.05 |
| `setBushingCompliance(lateral, longitudinal)` (OpenSLRR) | mm per kN | front 0.3 / 1.0, rear 0.2 / 0.8 |
| `setLiveAxle(rollSteer)` (OpenSLRR) | deg per deg of roll | 0.08 on a 20 m+ arm |
| `setRollCenterHeight(h)` (OpenSLRR) | m | front 0.07, rear 0.10, live axle 0.38, no arm 0 |
| `setRollCenterMigration(rate)` (OpenSLRR) | m per m of bump | front strut -2, other front -1, rear -1.5, live axle -0.5 |
| `setPanhardRod(length, side)` (OpenSLRR) | m, ±1 | none |
| `setUnsprungMass(kg)` (OpenSLRR) | kg | the corner's parts, §3; with none, the CFG `type` mass |
| `setAxleMass(kg)` (OpenSLRR) | kg | 50 on a live axle |
| `setAxleWrap(rate, damping)` (OpenSLRR) | kN/mm, ratio | 0.4, 0.15 |

### 4.3 Tyres

| Native or field | Unit | Default |
|---|---|---|
| `setRadius` | m | CFG `type … sphere R` |
| `setWidth` | m (tyre width; clamped to 0.5) | 0 |
| `setFriction`, `setFrictn_x`, `setSliction`, `setStiffness`, `setMaxLoad`, `setLoadSmooth`, `setPacejka(0–16, v)` | the stock tyre model's coefficients | 0 |
| `setRollRes`, `setBearing` | rolling resistance, bearing drag | 0 |
| `setCPatch(halfwidth, angle, offset)` | m, rad, m | 0 |
| `setRelaxation(len)` (OpenSLRR) | m, used 0.05–2 | 0.3 |
| `setLongitudinalRelaxation(len)` (OpenSLRR) | m, used 0.02–1 | half the lateral |
| `setTyreSpec(compound)` (OpenSLRR) | 0 street, 1 sport, 2 supersport, 3 drag radial | no thermal model |
| `Tyre.inflation` | cold pressure (field) | 0 |
| `Tyre.flat_spot`, `flat_spot_angle` | wear state (fields) | 0 |

### 4.4 Brakes

| Native or field | Unit | Default |
|---|---|---|
| `setBrake(t)`, `setHBrake(t)` | torque at full pedal / lever | 0 |
| `setBrakeSpec(pad, rotor, diameter)` (OpenSLRR) | pad 0–2, rotor 0–3, m | none: the stock torque law (`brake_inertia`, `brakepower`) |
| Spin inertia | from the rim, tyre and brake masses (§3) | 1.6 kg m² without a rim |

## 5. Engine and driveline

### 5.1 Chassis script fields

| Field | Unit | Default / use |
|---|---|---|
| `ratio[1..7]`, `gears`, `rearend_ratio` | – | needed for a drive (`gears` ≥ 1, 1–6 used) |
| `maxRPM` | rpm | > 0 needed for a drive |
| `engine_rpm_idle` | rpm | at least 400 (+250 cold) |
| `RPM_limit` | rpm | at least idle + 100 |
| `engine_inertia` | Chassis sum | × 0.02 kg m², at least 0.10 |
| `starter_torque` | Nm | 0 |
| `diff_lock` | 0–1 | the default differential, §5.3 |
| `C_drag`, `drag_center` | drag of missing panels, point | 0 |
| `brake_balance`, `tank_nitro`, `consumption_nitro` | – | see [driving-model.md](driving-model.md) |

### 5.2 `DynoData` (the engine's `dynodata`)

| Field | Unit | Default |
|---|---|---|
| torque curve | from the DynoData natives (`dyno_model.cpp`) | — |
| `Displacement` | m³ | heat capacity 35 + 15 kJ/K per litre (at least 0.5 l) |
| `P_turbo_max`, `P_turbo_waste`, `charger_type` | as the DynoData scripts set them; `charger_type` ≥ 1 a supercharger | no boost |
| `clutch_torque` | Nm | 1.6 × peak torque × clutch grip, at least 50 |
| `driveline_stiffness` | Nm/rad | 10000 |
| `driveline_damping` | ratio, 0.02–2 | 0.2 |
| `gearbox_type` | 1 synchromesh, 2 dog H, 3 sequential | stock box table, else synchromesh |
| `upshift_time`, `downshift_time` | s | with `gearbox_type` |
| `ignition_cut`, `auto_blip`, `straight_cut` | > 0 on | with `gearbox_type` |

Clutch grip = `Clutch.maxF` / 500 × `Flywheel.surface_roughness`, clamped
0.2–5 (1 without either part). A radiator cools by its `cooling` field
(kW/K) times its wear and tear; without one the engine overheats.

### 5.3 Differentials

Per axle: a wheel's `setDifferential` / `setDifferentialRamps`
(OpenSLRR; the left wheel wins) → the stock transmission's unit (by class
name, `stock_diff`) → `diff_lock`: 1 locked, between 0 and 1 a clutch
pack with preload 50 × lock Nm, power lock × 1 and coast × 0.5, 0 open.
Centre: `setCenterDifferential` → the stock centre extension's viscous unit
→ open. Types: 0 open, 1 clutch pack (preload 0–2000 Nm, power and coast
0–1), 2 viscous (Nm per rad/s 0–1000), 3 Torsen (bias 1–10), 4 locked.

## 6. Limitations (API version 1)

- New natives are declared by patched stock classes (`WheelRef`, `Tyre`,
  `DynoData`…). The engine patch overwrites them, so a mod cannot ship its
  own copies; a mod calling an OpenSLRR native needs the OpenSLRR patch.
- Anti-roll bars still need chassis slots 701 / 702.
- Only direct chassis children are grouped by corner; the shares (whole,
  0.6, 0.5) are typical, not each layout's.
- Driven and steered wheels come from the scripts (`setDrive`, `setSteer`)
  and the CFG `wheel` line, not from part roles.
- Transmissions outside the stock tables take the defaults of §5.3 unless
  their scripts set `gearbox_type` and the differential natives.

## Changelog

- **1** (#535): first version; `slotrole`, corner resolution by class and
  slottype with the stock slot ids as fallback, the `[parts]` log.
