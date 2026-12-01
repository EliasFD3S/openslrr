"""Running gear kits for the stock cars (#545): one `Set` per stock car model
that puts its factory running gear in the inventory: suspensions, springs,
shock absorbers, brakes, anti-roll bars, rims and tyres, as many as the car
carries.

Usage:
  1. The spawn logs of gen_engine_kits.py (one per stock car).
  2. python scripts/gen_running_gear_kits.py <logs> <patch root>
  3. python scripts/build_patch_rpks.py <stock game> <patch root>
  4. Compile parts\\scripts\\rgkits.

The parts are those the host created after the spawned car's chassis whose
class is under java.game.parts.running_gear (parts.rpk) or
java.game.parts.wheels (parts\\wheels.rpk). The kits live in the patched
parts.rpk under the catalog's RUNNING GEAR KITS category (0xF249), their
classes in parts/scripts/rgkits (running_gear_kits_rpk.txt for
build_patch_rpks.py).
"""
import glob
import json
import os
import re
import sys

from gen_engine_kits import TITLES

TITLES = dict(TITLES, Shimutshibu_Focer_WRC="Shimutshibu Focer WRC")  # no engine kit of ours

HERE = os.path.dirname(os.path.abspath(__file__))
LIST = os.path.join(HERE, "running_gear_kits_rpk.txt")
BS = "\\"
REFS = {"parts.rpk": "parts", "parts\\wheels.rpk": "parts.wheels"}


def running_gear_of(log):
    text = open(log, encoding="latin1").read()
    packs = {int(n): p for p, n in re.findall(r"\[rpk\] openLib (\S+\.rpk) -> (\d+)", text)}
    creates = re.findall(r"\[part\] create id=0x\w+ type=0x([0-9a-f]+) class=java\.game\.([\w.]+)", text)
    car = start = None
    for i, (_, cls) in enumerate(creates[:-1]):  # the chassis followed by its engine
        name = cls.rsplit(".", 1)[-1]
        if cls.startswith("cars.") and name in TITLES and creates[i + 1][1].startswith("parts.engines."):
            car, start = name, i
            break
    if car is None:
        return None
    parts = []
    for type_id, cls in creates[start + 1:]:
        if cls.startswith("cars.") and cls.rsplit(".", 1)[-1] in TITLES:
            break
        if not cls.startswith(("parts.running_gear.", "parts.wheels.")):
            continue
        pack = packs.get(int(type_id, 16) >> 16)
        if pack not in REFS:
            raise SystemExit(f"{log}: {cls} in {pack}")
        parts.append((REFS[pack], int(type_id, 16) & 0xFFFF, cls.rsplit(".", 1)[-1]))
    return car, parts


def java(cls, title, parts):
    lines = "\n".join(f"\t\tinv.insertItem( {ref}:0x{i:08X}r ); // {n}" for ref, i, n in parts)
    return f"""package java.game.parts.rgkits;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;

// OpenSLRR #545 (scripts/gen_running_gear_kits.py): the {title}'s factory running gear.
public class {cls} extends Set
{{
	public {cls}( int id )
	{{
		super( id );
		name = "{title} running gear kit";
		description = "The {title}'s factory running gear: suspensions, springs, shock absorbers, brakes, anti-roll bars, rims and tyres.";
	}}

	public void build( Inventory inv )
	{{
{lines}
	}}
}}
"""


def main(logs, patch):
    rows, seen = [], {}
    for log in sorted(glob.glob(os.path.join(logs, "*.log"))):
        got = running_gear_of(log)
        if not got or not got[1]:
            print("no running gear in", log)
            continue
        car, parts = got
        key = tuple((r, i) for r, i, _ in parts)
        if key in seen:
            print(car, "same running gear as", seen[key])
            continue
        seen[key] = car
        cls = f"kit_{car}_running_gear"
        src = os.path.join(patch, "parts", "scripts", "rgkits", "src", cls + ".java")
        os.makedirs(os.path.dirname(src), exist_ok=True)
        open(src, "w", encoding="latin1", newline="\r\n").write(java(cls, TITLES[car], parts))
        rows.append(["parts.rpk", 0xF249, 8, 0, f"r545_{car}"[:31],
                     f"script parts{BS}scripts{BS}rgkits{BS}{cls}.class\r\n"])
        print(f"{cls}: {len(parts)} parts")
    with open(LIST, "w", newline="\n") as f:
        f.write("# OpenSLRR #545 (gen_running_gear_kits.py): pack, super, typeof, flags, alias, text\n")
        for r in rows:
            f.write(json.dumps(r) + "\n")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
