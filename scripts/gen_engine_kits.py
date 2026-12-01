"""Engine kits for the stock engines (#542): one `Set` per stock car model's
engine, which puts every part of that engine in the inventory, as the stock
`kit_Focer_WRC_engine` does.

Usage:
  1. Spawn each stock car with the dyno log, one log per car:
       SLRR_DYNO_LOG=1 slrr_host --game --root <game> --spawn-car cars/racers/<Car>.rpk:<id>
           --bench-map ValoCity --bench-time 2 > <logs>/<Car>_<id>.log 2>&1
  2. python scripts/gen_engine_kits.py <logs> <patch root>
  3. python scripts/build_patch_rpks.py <stock game> <patch root>
  4. Compile the engine packs' scripts.

Step 2 reads, after the spawned car's chassis, the engine parts the host
created (`[part] create ... type=0xPPIIII class=java.game.parts.engines...`,
PP the pack's runtime index from the `[rpk] openLib` lines) and the car's
first dyno run for the kit's power. It writes each kit's source into the
block's pack and lists the kits for build_patch_rpks.py (engine_kits_rpk.txt:
the packs' "Engine" kit category, parts.rpk 0xF23C). Identical engines get
one kit. The Focer WRC keeps its stock kit.
"""
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LIST = os.path.join(HERE, "engine_kits_rpk.txt")
KITS = 0x2F23C
BS = "\\"
SKIP = {"Shimutshibu_Focer_WRC"}  # has the stock kit_Focer_WRC_engine

# Kit titles: the stock car whose engine it is.
TITLES = {
    "Baiern_CoupeSport": "Baiern CoupeSport", "Baiern_CoupeSport_GT_III": "Baiern CoupeSport GT III",
    "Baiern_DevilSport": "Baiern DevilSport",
    "Duhen_SunStrip_1_5_DVC": "Duhen SunStrip 1.5 DVC", "Duhen_SunStrip_1_8_DVC": "Duhen SunStrip 1.8 DVC",
    "Duhen_SunStrip_2_2_DVC": "Duhen SunStrip 2.2 DVC",
    "Duhen_Racing_SunStrip_2_0_CDVC": "Duhen Racing SunStrip 2.0 CDVC",
    "Einvagen_110_GT": "Einvagen 110 GT", "Einvagen_110_GTK": "Einvagen 110 GTK",
    "Einvagen_140_GTA": "Einvagen 140 GTA",
    "Ishima_Enula_WRY": "Ishima Enula WRY", "Ishima_Enula_WRZ": "Ishima Enula WRZ",
    "Ishima_Enula_WR_SuperTurizmo": "Ishima Enula WR SuperTurizmo",
    "Shimutshibu_Focer_RC_200": "Shimutshibu Focer RC 200",
    "Shimutshibu_Focer_RC_300": "Shimutshibu Focer RC 300",
    "MC_GT": "MC GT", "MC_GTB": "MC GTB", "MC_GTLE": "MC GTLE",
    "Emer_Nonus_Street_GT": "Emer Nonus Street GT", "Emer_MotorSport_Nonus_GT_II": "Emer MotorSport Nonus GT II",
    "Prime_DLH_500": "Prime DLH 500",
    "Hauler_s_SuperDuty_500": "Hauler's SuperDuty 500",
    "Hauler_s_SuperDuty_Extra_750": "Hauler's SuperDuty Extra 750",
}


def engine_of(log):
    text = open(log, encoding="latin1").read()
    packs = {int(n): os.path.splitext(os.path.basename(p.replace(BS, "/")))[0]
             for p, n in re.findall(r"\[rpk\] openLib (parts\\engines\\\w+\.rpk) -> (\d+)", text)}
    creates = re.findall(r"\[part\] create id=0x\w+ type=0x([0-9a-f]+) class=java\.game\.([\w.]+)", text)
    # The dealer creates every chassis first; the spawned car is the chassis
    # whose next part is an engine part.
    car = start = None
    for i, (_, cls) in enumerate(creates[:-1]):
        name = cls.rsplit(".", 1)[-1]
        if cls.startswith("cars.") and name in TITLES and creates[i + 1][1].startswith("parts.engines."):
            car, start = name, i
            break
    if car is None:
        return None
    parts = []
    for type_id, cls in creates[start + 1:]:
        if cls.startswith("cars.") and cls.rsplit(".", 1)[-1] in TITLES:
            break  # the next car
        if not cls.startswith("parts.engines."):
            continue
        pack_index, local = int(type_id, 16) >> 16, int(type_id, 16) & 0xFFFF
        if pack_index not in packs:
            raise SystemExit(f"{log}: pack {pack_index} of {cls} not opened")
        parts.append((packs[pack_index], local, cls.rsplit(".", 1)[-1]))
    # The car's dyno run is logged around its chassis (the create lines come
    # when the parts get their renders): take the nearest one.
    lines = text.splitlines()
    chassis = [n for n, line in enumerate(lines) if f"class=java.game.cars.{car} " in line]
    near = chassis[-1] if chassis else 0
    runs = [(abs(n - near), float(m.group(1))) for n, line in enumerate(lines)
            for m in [re.match(r"\[dyno\] ([0-9.]+) hp", line)] if m]
    return car, parts, min(runs)[1] if runs else 0.0


def java(pack, cls, title, parts):
    lines = "\n".join(f"\t\tinv.insertItem( parts.engines.{p}:0x{i:08X}r ); // {n}" for p, i, n in parts)
    return f"""package java.game.parts.engines.{pack};

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #542 (scripts/gen_engine_kits.py): the stock engine of the {title[1]}.
public class {cls} extends Set
{{
	public {cls}( int id )
	{{
		super( id );
		name = "{title[0]}";
		description = "Every part of the {title[1]}'s stock engine, ready to assemble: block, rotating assembly, heads, valvetrain, intake, fuel delivery, exhaust header, charger, clutch and transmission as the factory fits them.";
	}}

	public void build( Inventory inv )
	{{
{lines}
	}}
}}
"""


def main(logs, patch):
    seen, rows = {}, []
    for log in sorted(glob.glob(os.path.join(logs, "*.log"))):
        got = engine_of(log)
        if not got:
            print("no car in", log)
            continue
        car, parts, hp = got
        if car in SKIP or not parts:
            continue
        key = tuple((p, i) for p, i, _ in parts)
        if key in seen:
            print(car, "same engine as", seen[key])
            continue
        seen[key] = car
        block = next((x for x in parts if x[2].endswith("_block")), parts[0])
        pack = block[0]
        cls = f"kit_{car}_engine"
        title = (f"{hp:.0f} HP {TITLES[car]} engine kit", TITLES[car])
        src = os.path.join(patch, "parts", "engines", pack, "scripts", "src", cls + ".java")
        os.makedirs(os.path.dirname(src), exist_ok=True)
        open(src, "w", encoding="latin1", newline="\r\n").write(java(pack, cls, title, parts))
        alias = f"k542_{car}"[:31]
        rows.append([pack, KITS, 8, 0, alias,
                     f"script parts{BS}engines{BS}{pack}{BS}scripts{BS}{cls}.class\r\n"])
        print(f"{cls}: {len(parts)} parts, {title[0]}")
    with open(LIST, "w", newline="\n") as f:
        f.write("# OpenSLRR #542 (gen_engine_kits.py): pack, super, typeof, flags, alias, text\n")
        for r in rows:
            f.write(json.dumps(r) + "\n")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
