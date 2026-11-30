"""LE2MWM catalog categories for the Reborn catalog (#545).

Usage: python scripts/le2mwm_categories.py <stock game> <SLRR Reborn game>

The Reborn (LE2MWM) `Catalog.java` sorts engine parts by engine type: its
pages read catalog categories that LE2MWM added to `parts.rpk` (inline 4
0xA..., inline 6 0xB..., V8 0xC..., and so on), and its engine packs file
their parts there. This writes scripts/le2mwm_categories.json for
build_patch_rpks.py:
- "categories": the folders Reborn's parts.rpk adds, kept at their ids (the
  pages name them). Reborn also re-declares some stock ids ("veesix" on
  0x25D, 0xF23C...); the game resolves those to the stock folders, so they
  are left out, as is its DeLorean neon part.
- "resuper": for each stock engine pack, the category Reborn files each of
  its parts in (same id and alias). Engine kits keep the stock "Engine" kit
  category (parts.rpk 0xF23C), which the ENGINE KITS page reads.
- "alias_resuper": the OpenSLRR parts appended to those packs (#540 turbo
  parts, #526 RC-S6R), filed by kind in the pack's engine type.
"""
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "le2mwm_categories.json")
PACKS = ["Einvagen_Duhen_Ishima_Focer", "Baiern_Emer", "MC_Prime_SuperDuty"]
KITS = 0x2F23C
# Engine type prefix of each pack's categories in LE2MWM: inline 4, inline 6.
TYPE = {"Einvagen_Duhen_Ishima_Focer": "a", "Baiern_Emer": "b"}


def entries(path):
    b = open(path, "rb").read()
    dep_a, dep_b = struct.unpack_from("<II", b, 8)
    th = 16 + 64 * (dep_a + dep_b)
    _, count, _, _ = struct.unpack_from("<IIII", b, th)
    off, out = th + 16, []
    for _ in range(count):
        sup, tid, ty, fl, _, o, sz, al = struct.unpack_from("<IIBBfIIB", b, off)
        name = b[off + 23:off + 23 + al].split(b"\0")[0].decode("latin1")
        out.append(dict(id=tid, sup=sup, ty=ty, fl=fl, name=name, text=b[o:o + sz].decode("latin1")))
        off += 23 + al + (48 if fl & 1 else 0)
    return out


def main(game, reborn):
    stock = entries(os.path.join(game, "parts.rpk"))
    stock_ids = {e["id"] for e in stock}
    categories = []
    for e in entries(os.path.join(reborn, "parts.rpk")):
        if e["id"] in stock_ids or e["ty"] != 8 or e["text"]:
            continue  # a stock id, a part (the DeLorean neon) or a non-folder
        categories.append([e["sup"], e["id"], e["name"]])
    known = stock_ids | {c[1] for c in categories}
    categories = [c for c in categories if (c[0] & 0xFFFF) in known or c[0] < 0x100]
    resuper = {}
    for pack in PACKS:
        ours = entries(os.path.join(game, "parts", "engines", pack + ".rpk"))
        theirs = {(e["id"] & 0xFFFF, e["name"]): e["sup"]
                  for e in entries(os.path.join(reborn, "parts", "engines", pack + ".rpk")) if e["ty"] == 8}
        moved = {}
        for e in ours:
            if e["ty"] != 8 or e["sup"] == KITS or not e["text"]:
                continue
            new = theirs.get((e["id"] & 0xFFFF, e["name"]))
            if new is not None and new != e["sup"] and (new & 0xFFFF) in known:
                moved[str(e["id"] & 0xFFFF)] = new
        resuper[pack] = moved
    # The #540 parts (merge_turbo_parts.py), by their stock category.
    by_kind = {0x20281: "b4", 0x20282: "282", 0x2026F: "26f", 0x20255: "26f"}
    alias_resuper = {}
    rows = [json.loads(line) for line in open(os.path.join(HERE, "turbo_parts_rpk.txt"))
            if line.strip() and not line.startswith("#")]
    for pack, sup, typeof, _, alias, _ in rows:
        if typeof != 8 or pack not in TYPE or sup not in by_kind:
            continue
        kind = by_kind[sup]
        local = int(f"{TYPE[pack]}{kind}", 16) if kind != "b4" else int(f"{TYPE[pack]}b4", 16)
        alias_resuper.setdefault(pack, {})[alias] = 0x20000 | local
    # OpenSLRR's own transmission (#526), with the I4 transmissions.
    alias_resuper.setdefault("Einvagen_Duhen_Ishima_Focer", {})["Shimutshibu_RC_S6R_transmission"] = 0x2A24B
    json.dump({"categories": categories, "resuper": resuper, "alias_resuper": alias_resuper},
              open(OUT, "w"), indent=1)
    print(len(categories), "categories;", {p: len(m) for p, m in resuper.items()}, "parts moved;",
          {p: len(m) for p, m in alias_resuper.items()}, "#540 parts filed")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
