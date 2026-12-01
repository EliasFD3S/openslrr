"""Radiators (#553): a stock and a performance radiator for every stock car
pack, with script-generated meshes, fitted to the new stock cars.

Usage:
  python scripts/gen_radiators.py parts <stock game> <patch root>
  python scripts/build_patch_rpks.py <stock game> <patch root>
  python scripts/gen_radiators.py cars <patch root>
  then compile each car pack's scripts (cars\\racers\\<Car>_data\\scripts).

`parts` writes, per car pack:
- two meshes (cars/racers/<Car>_data/meshes/opsl_radiator[_perf].scx), SCX v4
  built on the stock MC radiator's material ("cooler"), in centimetres like
  every car mesh, with a generated texture atlas (textures/opsl_radiator.dds:
  the fins, black plastic or aluminium tanks, rubber or silicone hoses): a
  finned core, two end tanks and two hoses;
  the performance one is an aluminium core twice as thick; both sized and
  placed from the car's front bay (hood underside, bumper, body floor);
- the parts' CFG (on the chassis' radiator slot, added to the Focer, which
  has none) and Java classes (`<Pack>_opsl_radiator`, `..._perf_radiator`,
  extending Radiator with their `cooling`, kW/K at 100 km/h of airflow);
- the RPK resources (radiators_rpk.txt: texture, meshes, renders, click
  shapes, parts) for build_patch_rpks.py.
`cars` adds each pack's radiator to its stock cars' engine parts list: the
performance one on the race versions, the stock one elsewhere.

Cooling: a radiator rejects cooling x airflow x (coolant - air) kW; the stock
one is sized for the pack's most powerful stock car (its coolant takes about
the engine's brake power at full load) at 92 C and 160 km/h, the performance
one 1.7 times that.
"""
import json
import math
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LIST = os.path.join(HERE, "radiators_rpk.txt")
BS = "\\"
TEMPLATE = os.path.join("cars", "racers", "MC_data", "meshes", "radiator.scx")
# The texture atlas (256 px): the finned core on u 0..0.75; at u 0.875 four
# plain swatches down v: black plastic and polished aluminium tanks, black
# rubber and blue silicone hoses. (The MC's own cooler texture is plain grey
# noise; its fins are modelled.)
CORE_U = 0.75
PLASTIC, ALUMINIUM, RUBBER, SILICONE = (0.875, 0.125), (0.875, 0.375), (0.875, 0.625), (0.875, 0.875)


def texture_pixels(size=256):
    """RGBA rows of the atlas."""
    core = int(size * CORE_U)
    rows = []
    for y in range(size):
        row = []
        for x in range(size):
            if x < core:
                tube = x % 4 == 0  # the flat tubes, the fins between them
                fin = y % 3 == 0
                c = (150, 152, 156) if tube else (58, 60, 64) if fin else (96, 98, 102)
            else:
                c = [(22, 22, 24), (196, 200, 206), (30, 30, 32), (30, 80, 170)][min(3, y * 4 // size)]
            row.append((*c, 255))
        rows.append(row)
    return rows


def write_dds(path, rows):
    """An uncompressed 32-bit DDS with its mip chain."""
    size = len(rows)
    levels = [rows]
    while len(levels[-1]) > 1:
        r = levels[-1]
        n = len(r) // 2
        levels.append([[tuple(sum(r[2 * y + j][2 * x + i][k] for i in (0, 1) for j in (0, 1)) // 4
                              for k in range(4)) for x in range(n)] for y in range(n)])
    header = struct.pack("<4sIIIIIII44x", b"DDS ", 124, 0x1 | 0x2 | 0x4 | 0x8 | 0x1000 | 0x20000,
                         size, size, size * 4, 0, len(levels))
    header += struct.pack("<IIIIIIII", 32, 0x41, 0, 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)
    header += struct.pack("<IIIII", 0x1000 | 0x8 | 0x400000, 0, 0, 0, 0)
    data = b"".join(bytes(v for (r, g, b, a) in row for v in (b, g, r, a)) for level in levels for row in level)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "wb").write(header + data)

# pack: (data folder, model chassis ids, radiator slot, slot position for a
# chassis without one, core width/height (m), most powerful stock car (PS),
# its "engine" folder id or None, race models)
PACKS = {
    "Baiern": ("Baiern_data", [0x6, 0xFD, 0x157], 32, None, (0.60, 0.38), 387, None,
               ["Baiern_CoupeSport_GT_III"]),
    "Duhen": ("Duhen_data", [0x6, 0x126, 0x127, 0x128], 31, None, (0.55, 0.34), 260, None,
              ["Duhen_Racing_SunStrip_2_0_CDVC"]),
    "Einvagen": ("Einvagen_data", [0x6, 0x112, 0x113], 32, None, (0.58, 0.36), 171, 0x144, []),
    "Enula": ("Enula_data", [0x6, 0x17C, 0x17E], 30, None, (0.58, 0.36), 279, 0x18F, []),
    "Focer": ("Focer_data", [0x6, 0x107, 0x108], 32, (0.0, -0.25, -1.88), (0.58, 0.36), 306, None,
              ["Shimutshibu_Focer_WRC"]),
    "MC": ("MC_data", [0x6, 0x109, 0x10A], 40, None, (0.70, 0.42), 453, 0x12C, []),
    "Nonus": ("Nonus_data", [0x6, 0xDF], 30, None, (0.62, 0.40), 478, None,
              ["Emer_MotorSport_Nonus_GT_II"]),
    "Prime": ("Prime_data", [0x6], 30, None, (0.72, 0.45), 333, 0x7, []),
    "SuperDuty": ("SuperDuty_data", [0x6, 0x112], 24, None, (0.75, 0.55), 528, None, []),
}
# Pack folders (the same in every stock car pack): meshes 0x3, textures 0x4,
# renders 0x5, click shapes 0x1. The radiators go to parts.rpk's 0xF300 (the
# pack's dependency 4), the catalog's ENGINE > RADIATORS page (#553).
MESH, TEX, RENDER, CLICK, PARTS = 0x3, 0x4, 0x5, 0x1, 0x4F300


def box(verts, tris, lo, hi, core=False, swatch=PLASTIC):
    """A box; a `core` carries the atlas' fins on its front and back (the
    stock meshes keep their UVs in 0..1), the rest one plain swatch."""
    (x0, y0, z0), (x1, y1, z1) = lo, hi
    faces = [  # normal, four corners (counter-clockwise seen from outside)
        ((0, 0, -1), [(x0, y0, z0), (x0, y1, z0), (x1, y1, z0), (x1, y0, z0)]),
        ((0, 0, 1), [(x1, y0, z1), (x1, y1, z1), (x0, y1, z1), (x0, y0, z1)]),
        ((-1, 0, 0), [(x0, y0, z1), (x0, y1, z1), (x0, y1, z0), (x0, y0, z0)]),
        ((1, 0, 0), [(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)]),
        ((0, 1, 0), [(x0, y1, z0), (x0, y1, z1), (x1, y1, z1), (x1, y1, z0)]),
        ((0, -1, 0), [(x0, y0, z1), (x0, y0, z0), (x1, y0, z0), (x1, y0, z1)]),
    ]
    for normal, corners in faces:
        base = len(verts)
        for (x, y, z) in corners:
            if core and normal[2] != 0:
                u, v = CORE_U * (x - x0) / (x1 - x0), (y1 - y) / (y1 - y0)
            else:
                u, v = swatch
            verts.append((x, y, z, *normal, u, v))
        tris += [base, base + 1, base + 2, base, base + 2, base + 3]


def hose(verts, tris, start, length, radius, segments=10, swatch=RUBBER):
    """A hose along +z (rearward) from `start`."""
    x, y, z = start
    base = len(verts)
    for k in range(segments + 1):
        a = 2 * math.pi * k / segments
        nx, ny = math.cos(a), math.sin(a)
        for dz in (0.0, length):
            verts.append((x + radius * nx, y + radius * ny, z + dz, nx, ny, 0.0, *swatch))
    for k in range(segments):
        a, b = base + 2 * k, base + 2 * k + 2
        tris += [a, b, a + 1, a + 1, b, b + 1]


def radiator_mesh(width, height, thickness, perf=False):
    verts, tris = [], []
    w, h, t = width / 2, height / 2, thickness / 2
    box(verts, tris, (-w, -h, -t), (w, h, t), core=True)  # the finned core
    tank = 0.045
    tanks, hoses = (ALUMINIUM, SILICONE) if perf else (PLASTIC, RUBBER)
    box(verts, tris, (-w - tank, -h - 0.015, -t - 0.01), (-w, h + 0.015, t + 0.01), swatch=tanks)
    box(verts, tris, (w, -h - 0.015, -t - 0.01), (w + tank, h + 0.015, t + 0.01), swatch=tanks)
    hose(verts, tris, (-w - tank / 2, h - 0.05, t + 0.01), 0.09, 0.018, swatch=hoses)
    hose(verts, tris, (w + tank / 2, -h + 0.05, t + 0.01), 0.09, 0.018, swatch=hoses)
    return verts, tris


def write_scx(path, template, verts, tris):
    """SCX v4: the template's material and its chunk 1, then our vertices
    (position, normal, uv: flags 0x241) and triangles. Car meshes are in
    centimetres (the MC radiator is 97 cm wide): the metres are scaled."""
    verts = [(x * 100, y * 100, z * 100, *rest) for (x, y, z, *rest) in verts]
    b = open(template, "rb").read()
    n = struct.unpack_from("<I", b, 8)[0]
    chunks = {}
    for i in range(n):
        t, o = struct.unpack_from("<II", b, 12 + 8 * i)
        size = struct.unpack_from("<II", b, o)[1]
        chunks.setdefault(t, b[o:o + size])
    vdata = struct.pack("<II", len(verts), 0x241) + b"".join(struct.pack("<8f", *v) for v in verts)
    idata = struct.pack("<I", len(tris)) + struct.pack(f"<{len(tris)}H", *tris)
    body = [(0, chunks[0]), (1, chunks[1]),
            (4, struct.pack("<II", 4, 8 + len(vdata)) + vdata),
            (5, struct.pack("<II", 5, 8 + len(idata)) + idata)]
    out = bytearray(b"INVO" + struct.pack("<II", 4, len(body)))
    offset = 12 + 8 * len(body)
    for t, data in body:
        out += struct.pack("<II", t, offset)
        offset += len(data)
    for _, data in body:
        out += data
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "wb").write(out)


def cooling(ps, factor):
    # Full-load coolant heat ~ the brake power; 1.6 airflow at 160 km/h; 92 C
    # coolant in 20 C air.
    kw = ps * 0.7355
    return round(factor * kw / (1.6 * 72), 2)


def java(pack, cls, name, desc, cool, price, prestige):
    return f"""package java.game.cars;

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;

// OpenSLRR #553 (scripts/gen_radiators.py).
public class {cls} extends Radiator
{{
	public {cls}( int id )
	{{
		super( id );
		name = "{name}";
		description = "{desc} It moves {cool:.2f} kW per degree of coolant over the air at 100 km/h.";
		cooling = {cool:.2f};

		value = tHUF2USD({price});
		brand_new_prestige_value = {prestige};
	}}
}}
"""


def scx_points(path):
    """Vertex positions of an SCX v4 mesh, in metres."""
    b = open(path, "rb").read()
    out = []
    for i in range(struct.unpack_from("<I", b, 8)[0]):
        t, o = struct.unpack_from("<II", b, 12 + 8 * i)
        if t != 4:
            continue
        size, count = struct.unpack_from("<II", b, o + 4)
        if count:
            stride = (size - 16) // count
            out += [tuple(c / 100 for c in struct.unpack_from("<3f", b, o + 16 + stride * k))
                    for k in range(count)]
    return out


def cfg_slots(text):
    out = {}
    for m in re.finditer(r"^slot\s+(\S+)\s+(\S+)\s+(\S+)\s+\S+\s+\S+\s+\S+\s+(\d+)", text, re.M):
        out.setdefault(int(m.group(4)), tuple(float(m.group(k)) for k in (1, 2, 3)))
    return out


def rpk_sources(path):
    """Resource id -> the file its payload's `sourcefile` names."""
    b = open(path, "rb").read()
    dep_a, dep_b = struct.unpack_from("<II", b, 8)
    th = 16 + 64 * (dep_a + dep_b)
    _, count, _, _ = struct.unpack_from("<IIII", b, th)
    off, out = th + 16, {}
    for _ in range(count):
        sup, tid, ty, fl, _, o, sz, al = struct.unpack_from("<IIBBfIIB", b, off)
        m = re.search(rb"sourcefile\s+(\S+)", b[o:o + sz])
        if m:
            out[tid & 0xFFFF] = m.group(1).decode("latin1").replace(BS, os.sep)
        off += 23 + al + (48 if fl & 1 else 0)
    return out


def bay(game, patch, pack, data, slot):
    """The room in front of the engine around the radiator slot, over every
    model's chassis and every hood, bumper and headlight variant (chassis
    metres): the hood's underside above it, the bumper's lowest edge below,
    the bumper's rearmost point ahead and the headlights' inner edge."""
    sources = rpk_sources(os.path.join(game, "cars", "racers", pack + ".rpk"))
    scripts = os.path.join(game, "cars", "racers", data, "scripts")
    mains = [os.path.join(patch, "cars", "racers", data, "scripts", f)
             for f in sorted(os.listdir(os.path.join(patch, "cars", "racers", data, "scripts")))
             if f.startswith("_main_") and f.endswith(".cfg")]
    mains = mains or [os.path.join(scripts, f) for f in sorted(os.listdir(scripts))
                      if f.startswith("_main_") and f.endswith(".cfg")]

    def placed(chassis, pattern):
        for cfg in sorted(os.listdir(scripts)):
            if not re.fullmatch(pattern, cfg):
                continue
            text = open(os.path.join(scripts, cfg), encoding="latin1").read()
            own = cfg_slots(text)
            m = re.search(r"^mesh\s+0x([0-9A-Fa-f]+)", text, re.M)
            if not own or not m or int(m.group(1), 16) not in sources:
                continue
            sid = next(iter(own))
            if sid not in chassis:
                continue
            off = [chassis[sid][k] - own[sid][k] for k in range(3)]
            yield [(x + off[0], y + off[1], z + off[2])
                   for x, y, z in scx_points(os.path.join(game, sources[int(m.group(1), 16)]))]

    tops, bottoms, backs, inner, floors, at = [], [], [], [], [], None
    for main in mains:
        main_text = open(main, encoding="latin1").read()
        chassis = cfg_slots(main_text)
        _, ry, rz = at = chassis[slot]
        m = re.search(r"^mesh\s+0x([0-9A-Fa-f]+)", main_text, re.M)
        if m and int(m.group(1), 16) in sources:
            floor = [y for x, y, z in scx_points(os.path.join(game, sources[int(m.group(1), 16)]))
                     if abs(x) < 0.3 and rz - 0.1 <= z <= rz + 0.2]
            if floor:
                floors.append(min(floor))
        for pts in placed(chassis, r"hood(_\d+)?\.cfg"):
            near = [y for x, y, z in pts if abs(x) < 0.3 and rz - 0.08 <= z <= rz + 0.15]
            if near:
                tops.append(min(near))
        for pts in placed(chassis, r"F_bumper(_\d+)?\.cfg"):
            centre = [(y, z) for x, y, z in pts if abs(x) < 0.3]
            if centre:
                bottoms.append(min(y for y, z in centre))
                backs.append(max(z for y, z in centre))
        for pts in placed(chassis, r"L_headlights(_\d+)?\.cfg"):
            inner.append(-max(x for x, y, z in pts))
    _, ry, rz = at
    # The bottom: the bumper's lower edge, at most 10 cm under the body
    # shell's front floor (the GT III's hung under the car with its bumper
    # off), and down to 20 cm under the slot even past a high bumper edge
    # (the MC's own radiator reaches 0.37 m under its bumper's 0.26).
    bottom = min(max(bottoms) + 0.03, ry - 0.20) if bottoms else ry - 0.25
    if floors:
        bottom = max(bottom, min(floors) - 0.10)
    return (ry, rz, min(tops) - 0.03 if tops else ry + 0.10, bottom,
            max(backs) if backs else None, min(inner) if inner else 1.0)


def fit(game, patch, pack, data, slot, width, height):
    """Core width and height and the mesh offset from the slot: the radiator
    as tall as the bay lets it (up to the pack's size), its top under the
    hood, its face behind the bumper (#553: the slot alone put it through
    the grille on the GT III, above the bumper on the Nonus)."""
    ry, rz, top, bottom, back, inner = bay(game, patch, pack, data, slot)
    outer = min(height + 0.03, top - bottom)
    core_w = min(width, 2 * inner + 0.10 - 0.09)
    dy = top - outer / 2 - ry
    print(f"{pack}: bay {bottom:.3f}..{top:.3f}, core {core_w:.2f} x {outer - 0.03:.2f} m, "
          f"centre {ry + dy:.3f} (slot {ry:.3f})")
    return core_w, outer - 0.03, dy, rz, back


def parts_phase(game, patch):
    rows = []
    template = os.path.join(game, TEMPLATE)
    for pack, (data, models, slot, new_slot, (width, height), ps, engine, race) in PACKS.items():
        base = os.path.join("cars", "racers", data)
        if new_slot:  # the Focer's chassis has no radiator slot
            x, y, z = new_slot
            for cfg in sorted(os.listdir(os.path.join(patch, base, "scripts"))):
                if not cfg.startswith("_main_") or not cfg.endswith(".cfg"):
                    continue
                p = os.path.join(patch, base, "scripts", cfg)
                text = open(p, encoding="latin1", newline="").read()
                nl = "\r\n" if "\r\n" in text else "\n"
                text = re.sub(r"[^\n]*\(OpenSLRR #553\)[^\n]*\n", "", text)
                if "; radiator" in text:
                    continue
                line = f"slot\t\t{x:.3f} {y:.3f} {z:.3f}\t0.000 0.000 0.000\t{slot}\t; radiator (OpenSLRR #553)"
                # Before the bumper's slot: a slot's attach/compatible lines
                # follow it, and the bumper lost its own when this came after.
                text = re.sub(r"(slot[^\n]*; F_bumper[^\n]*\n)", lambda m: line + nl + m.group(1), text, count=1)
                open(p, "w", encoding="latin1", newline="").write(text)
        core_w, core_h, dy, rz, back = fit(game, patch, pack, data, slot, width, height)
        tex_rel = f"cars{BS}racers{BS}{data}{BS}textures{BS}opsl_radiator.dds"
        os.makedirs(os.path.join(patch, base, "textures"), exist_ok=True)
        write_dds(os.path.join(patch, base, "textures", "opsl_radiator.dds"), texture_pixels())
        rows.append([f"cars\\racers\\{pack}.rpk", TEX, 7, 4, "opsl_radiator_tex", f"sourcefile {tex_rel}\r\n"])
        car_name = {"Duhen": "Duhen SunStrip", "Focer": "Shimutshibu Focer", "Nonus": "Emer Nonus",
                    "Enula": "Ishima Enula", "SuperDuty": "Hauler's SuperDuty", "Prime": "Prime",
                    "MC": "MC", "Baiern": "Baiern CoupeSport", "Einvagen": "Einvagen"}[pack]
        for kind in ("stock", "perf"):
            perf = kind == "perf"
            thickness = 0.064 if perf else 0.032
            mesh_name = "opsl_radiator_perf" if perf else "opsl_radiator"
            verts, tris = radiator_mesh(core_w, core_h, thickness, perf)
            # Face 1 cm behind the bumper's rearmost point.
            dz = max(0.0, back + 0.01 - (rz - thickness / 2 - 0.01)) if back is not None else 0.0
            verts = [(x, y + dy, z + dz, *rest) for (x, y, z, *rest) in verts]
            mesh_rel = f"cars{BS}racers{BS}{data}{BS}meshes{BS}{mesh_name}.scx"
            write_scx(os.path.join(patch, base, "meshes", mesh_name + ".scx"), template, verts, tris)
            a = f"opsl_{kind}_rad"
            rows.append([f"cars\\racers\\{pack}.rpk", MESH, 5, 4, a + "_mesh", f"sourcefile {mesh_rel}\r\n"])
            rows.append([f"cars\\racers\\{pack}.rpk", RENDER, 14, 0, a + "_render",
                         f"mesh 0x{{{a}_mesh:08X}}\r\nflags 8.000\r\nlod_amp 3.000\r\n"
                         f"texture 0x{{opsl_radiator_tex:08X}}\r\n"])
            rows.append([f"cars\\racers\\{pack}.rpk", CLICK, 9, 0, a + "_click", f"shape {mesh_rel}\r\n"])
            cls = f"{pack}_opsl_{'perf_' if perf else ''}radiator"
            cfg_name = f"opsl_radiator{'_perf' if perf else ''}"
            cfg = [f"# OpenSLRR #553 (scripts/gen_radiators.py): the {kind} radiator.",
                   "render\t\t0x{%s_render:08X}" % a, "mesh\t\t0x{%s_mesh:08X}" % a,
                   "click\t\t0x{%s_click:08X}" % a, "", "category\t2", "",
                   f"slot\t\t0.000 0.000 0.000\t0.000 0.000 0.000\t{slot}\t; radiator"]
            cfg += [f"attach\t\t0x{m:08X} {slot}\t; chassis->radiator" for m in models]
            cfg += ["", "body\t\t0.000 0.000 0.000\t0.000 0.000 0.000\t%.3f\tsphere\t0.1" % (5.5 if perf else 7.0),
                    "nocollision", "", "eof"]
            cfg_path = os.path.join(patch, base, "scripts", cfg_name + ".cfg.template")
            os.makedirs(os.path.dirname(cfg_path), exist_ok=True)
            open(cfg_path, "w", newline="\r\n").write("\n".join(cfg) + "\n")
            name = (f"SL Tuners aluminium performance radiator ({car_name})" if perf
                    else f"{car_name} radiator")
            desc = ("A two-row aluminium racing core, twice as thick as the stock one." if perf
                    else "The stock copper-brass radiator.")
            src = java(pack, cls, name, desc, cooling(ps, 1.7 if perf else 1.0),
                       260 if perf else 120, 60.0 if perf else 40.0)
            src_path = os.path.join(patch, base, "scripts", "src", cls + ".java")
            os.makedirs(os.path.dirname(src_path), exist_ok=True)
            open(src_path, "w", encoding="latin1", newline="\r\n").write(src)
            rows.append([f"cars\\racers\\{pack}.rpk", PARTS, 8, 0, a,
                         f"script cars{BS}racers{BS}{data}{BS}scripts{BS}{cls}.class\r\n"
                         f"native part cars{BS}racers{BS}{data}{BS}scripts{BS}{cfg_name}.cfg\r\n"])
    with open(LIST, "w", newline="\n") as f:
        f.write("# OpenSLRR #553 (gen_radiators.py): pack, super, typeof, flags, alias, text\n")
        for r in rows:
            f.write(json.dumps(r) + "\n")
    print(len(rows), "resources")


def rpk_alias_ids(path):
    b = open(path, "rb").read()
    dep_a, dep_b = struct.unpack_from("<II", b, 8)
    th = 16 + 64 * (dep_a + dep_b)
    _, count, _, _ = struct.unpack_from("<IIII", b, th)
    off, out = th + 16, {}
    for _ in range(count):
        sup, tid, ty, fl, _, o, sz, al = struct.unpack_from("<IIBBfIIB", b, off)
        out[b[off + 23:off + 23 + al].split(b"\0")[0].decode("latin1")] = tid & 0xFFFF
        off += 23 + al + (48 if fl & 1 else 0)
    return out


def cars_phase(patch):
    for pack, (data, models, slot, _, _, _, _, race) in PACKS.items():
        ids = rpk_alias_ids(os.path.join(patch, "cars", "racers", pack + ".rpk"))
        scripts = os.path.join(patch, "cars", "racers", data, "scripts")
        for tmpl in [f for f in os.listdir(scripts) if f.endswith(".cfg.template")]:
            text = open(os.path.join(scripts, tmpl)).read()
            open(os.path.join(scripts, tmpl[:-9]), "w", newline="").write(text.format(**ids))
            os.remove(os.path.join(scripts, tmpl))
        ref = pack.lower()
        for src in os.listdir(os.path.join(scripts, "src")):
            path = os.path.join(scripts, "src", src)
            text = open(path, encoding="latin1", newline="").read()
            m = re.search(r"stock_parts_list_E\s*=\s*new int\[(\d+)\];", text)
            if not m or "OpenSLRR #553" in text:
                continue
            n = int(m.group(1))
            perf = src[:-5] in race
            part = ids["opsl_perf_rad" if perf else "opsl_stock_rad"]
            nl = "\r\n" if "\r\n" in text else "\n"
            text = text.replace(m.group(0), f"stock_parts_list_E  = new int[{n + 1}];")
            last = list(re.finditer(r"stock_parts_list_E\[\s*\d+\]\s*=[^\n]*\n", text))[-1]
            line = (f"\t\tstock_parts_list_E[ {n}] = cars.racers.{ref}:0x{part:08X}r; "
                    f"// \"{'performance ' if perf else ''}radiator\" (OpenSLRR #553) //{nl}")
            text = text[:last.end()] + line + text[last.end():]
            open(path, "w", encoding="latin1", newline="").write(text)
            print(src, "radiator", hex(part))


if __name__ == "__main__":
    if sys.argv[1:2] == ["parts"] and len(sys.argv) == 4:
        parts_phase(sys.argv[2], sys.argv[3])
    elif sys.argv[1:2] == ["cars"] and len(sys.argv) == 3:
        cars_phase(sys.argv[2])
    else:
        raise SystemExit(__doc__)
