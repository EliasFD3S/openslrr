"""Turbo and intercooler parts for the stock I4 and I6 packs (#540), merged
from two mods Elias owns: MP_i6 (an inline-6 twin-turbo kit) and a modded
Einvagen_Duhen_Ishima_Focer pack (I4 turbos, a twin-turbo kit, intercoolers).

Usage:
  python scripts/merge_turbo_parts.py assets <Focer mod engines> <MP_i6 engines> <patch root>
  python scripts/build_patch_rpks.py <stock game> <patch root>
  python scripts/merge_turbo_parts.py parts <stock game> <patch root> <Focer mod engines> <MP_i6 engines> <stock sources>

Each mods folder is a game's parts/engines folder: the modded Focer pack's
(Elias's SLRR Reborn install) and MP_i6's (his SLRR Light Edition: the Reborn
copy has its slots at the origin and heavier meshes).

`assets` copies each part's meshes and textures into the stock pack's folder
(patch/parts/engines/<pack>/meshes/t540, textures/t540) and lists the RPK
resources (scripts/turbo_parts_rpk.txt) build_patch_rpks.py appends to the
pack: textures, meshes, renders, click shapes, then the parts.
`parts` reads the ids the patched RPK gave them and writes each part's cfg
(the mod's, with its ids moved and its fitments mapped to stock parts) and
Java source (new fictional names and turbo data), plus the stock cfgs that
must accept the new parts (pipes on the new turbos, the SolarWind turbo header
on the Einvagen heads) and the stock turbos that now come with a factory
intercooler. Compile the packs' scripts afterwards.
"""
import json
import os
import re
import shutil
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LIST = os.path.join(HERE, "turbo_parts_rpk.txt")
BS = "\\"

# Stock pack folders (the same roots in both packs): meshes 0x1, textures
# 0x2, renders 0x3, click shapes 0x4. Part categories (parts.rpk): 0x281
# turbochargers (the catalog's Charging System), 0x282 headers, 0x26f air
# intake, 0x255 intake manifolds.
MESH, TEXTURE, RENDER, CLICK = 0x1, 0x2, 0x3, 0x4
TURBOS, HEADERS, INTAKE, MANIFOLDS = 0x20281, 0x20282, 0x2026F, 0x20255

FOCER = "Einvagen_Duhen_Ishima_Focer"
KIND_TYPE = {"render": 14, "mesh": 5, "click": 9, "texture": 7}
BAIERN = "Baiern_Emer"

# Stock I4 parts the new ones fit (local ids in the Focer pack).
I4_TURBOS = [0x48, 0x113, 0xF4, 0x10D, 0x10C]  # WRZ, BoostMaster, SuperTurizmo, RC x2
I4_TURBO_HEADERS = [0xC8, 0xF2, 0x10A]  # SolarWind, Ishima EX, RC 23W44EX
# The Einvagen heads (110 GT, PerPro GTA): their headers have no turbo slot, so
# the Duhen SolarWind turbo header is made to fit them, as the mod did.
EINVAGEN_HEADS = [0xD8, 0x4C]
I4_HEADS = [0xD8, 0x4C, 0xBC, 0xBD, 0xBA, 0xE9, 0xFE, 0xFF, 0x100]
# Stock I6 cylinder heads (Baiern_Emer): Devils 6SFi, KraftWerk 2.5, GT2, StreetGT.
I6_HEADS = [0x42, 0x50, 0x82, 0x81]


def turbo(cls, alias, mod_id, name, band, p_max, waste, adjust, efficiency, price, desc, **extra):
    return dict(kind="turbo", cls=cls, alias=alias, mod=mod_id, name=name, band=band,
                p_max=p_max, waste=waste, adjust=adjust, efficiency=efficiency, price=price,
                desc=desc, **extra)


def cooler(cls, alias, mod_id, name, efficiency, price, desc):
    return dict(kind="cooler", cls=cls, alias=alias, mod=mod_id, name=name,
                efficiency=efficiency, price=price, desc=desc)


def simple(kind, cls, alias, mod_id, name, price, desc, **extra):
    return dict(kind=kind, cls=cls, alias=alias, mod=mod_id, name=name, price=price,
                desc=desc, **extra)


I4_PARTS = [
    turbo("SL_Tuners_T22_turbocharger", "t540_T22_turbo", 0x548, "SL Tuners T22 turbocharger",
          (2200, 7200), 1.40, 0.9, (0.4, 1.3), 0.72, 460,
          "A small ball-bearing turbo that spools early: full boost from about 3,400 rpm."),
    turbo("Ishima_WR_RH5_turbocharger", "t540_RH5_turbo", 0x648, "Ishima WR RH5 turbocharger",
          (2400, 7400), 1.30, 0.8, (0.4, 1.2), 0.70, 430,
          "A twin-scroll road turbo with a quick response; full boost from about 3,700 rpm."),
    turbo("Einvagen_PerPro_K39_turbocharger", "t540_K39_turbo", 0x648, "Einvagen PerPro K39 turbocharger",
          (1800, 6200), 1.20, 0.8, (0.4, 1.0), 0.70, 380,
          "A small low-rpm turbo for torque: full boost from about 2,900 rpm, breathless past 5,000."),
    turbo("Einvagen_PerPro_K43_turbocharger", "t540_K43_turbo", 0x748, "Einvagen PerPro K43 turbocharger",
          (3000, 8000), 1.60, 1.0, (0.5, 1.5), 0.74, 520,
          "A mid-size turbo for a strong top end: full boost from about 4,300 rpm."),
    turbo("Duhen_Racing_TD4_turbocharger", "t540_TD4_turbo", 0x848, "Duhen Racing TD4 turbocharger",
          (2800, 7800), 1.50, 1.0, (0.5, 1.4), 0.72, 490,
          "A versatile street turbo: full boost from about 4,000 rpm to 6,500."),
    turbo("SL_Tuners_F2_turbocharger", "t540_F2_turbo", 0x948, "SL Tuners F2 turbocharger",
          (3800, 9000), 2.00, 1.2, (0.6, 1.9), 0.75, 640,
          "A big race turbo: lazy below 5,000 rpm, very strong to the redline."),
    turbo("SL_Tuners_TT_turbocharger", "t540_TT_turbo", 0xA48, "SL Tuners twin-turbo set",
          (3200, 9200), 2.20, 1.3, (0.6, 2.0), 0.76, 760,
          "Two turbochargers on the SL Tuners twin-turbo header: full boost from about 4,700 rpm."),
    simple("header", "SL_Tuners_TT_exhaust_header", "t540_TT_header", 0x9F2,
           "SL Tuners twin-turbo exhaust header", 30,
           "The exhaust header for the SL Tuners twin-turbo set.", efficiency=0.99),
    simple("manifold", "SL_Tuners_turbo_intake_manifold", "t540_turbo_manifold", 0x3C6,
           "SL Tuners turbo intake manifold", 70,
           "A short-runner intake manifold for boost: it flows more air than the stock ones.",
           efficiency=0.88),
    cooler("SL_Tuners_FMIC_FWD_intercooler", "t540_fmic_fwd", 0x254, "SL Tuners front-mount intercooler (FWD)",
           0.80, 80, "A chromed front-mount intercooler for front-drive cars. Effectiveness 80%."),
    cooler("SL_Tuners_FMIC_RWD_intercooler", "t540_fmic_rwd", 0xB254, "SL Tuners front-mount intercooler (RWD)",
           0.80, 81, "A chromed front-mount intercooler for rear-drive cars. Effectiveness 80%."),
    cooler("Factory_I4_intercooler", "t540_ic_factory", 0x354, "Factory-style top-mount intercooler",
           0.65, 40, "A small top-mount intercooler like the factory ones. Effectiveness 65%."),
    cooler("Factory_I4_hidden_intercooler", "t540_ic_hidden", 0x454, "Factory-style hidden intercooler",
           0.60, 30, "A small intercooler hidden behind the bumper. Effectiveness 60%."),
    cooler("SL_Tuners_TT_FWD_intercooler", "t540_tt_ic_fwd", 0x954, "SL Tuners twin-turbo intercooler (FWD)",
           0.85, 170, "A large intercooler for the twin-turbo set, front-drive cars. Effectiveness 85%."),
    cooler("SL_Tuners_TT_RWD_intercooler", "t540_tt_ic_rwd", 0xC254, "SL Tuners twin-turbo intercooler (RWD)",
           0.85, 171, "A large intercooler for the twin-turbo set, rear-drive cars. Effectiveness 85%."),
    # Air filters on the turbo's inlet (slot 59), which the stock turbos leave open.
    simple("filter", "Factory_I4_turbo_air_filter", "t540_af_stock", 0x559,
           "Factory-style turbo air filter", 20, "A paper filter in a box on the turbo's inlet.",
           file="air_filter_stock", tt=False),
    simple("filter", "SL_Tuners_turbo_hidden_air_filter", "t540_af_1", 0x159,
           "SL Tuners hidden sport air filter", 30, "A cotton sport filter hidden behind the bumper.",
           file="air_filter_1", tt=False),
    simple("filter", "SL_Tuners_turbo_hidden_big_air_filter", "t540_af_2", 0x259,
           "SL Tuners hidden big air filter", 40, "A big cotton filter hidden behind the bumper.",
           file="air_filter_2", tt=False),
    simple("filter", "SL_Tuners_turbo_mini_air_filter", "t540_af_3", 0x359,
           "SL Tuners mini sport air filter", 35, "A small open cone filter on the turbo's inlet.",
           file="air_filter_3", tt=False),
    simple("filter", "SL_Tuners_turbo_big_air_filter", "t540_af_4", 0x459,
           "SL Tuners big air filter", 40, "A big open cone filter on the turbo's inlet.",
           file="air_filter_4", tt=False),
    simple("filter", "SL_Tuners_TT_hidden_air_filters", "t540_af_tt_1", 0xF59,
           "SL Tuners twin-turbo hidden air filters", 130, "Two cotton filters hidden behind the bumper, for the twin-turbo set.",
           file="air_filter_tt_1", tt=True),
    simple("filter", "SL_Tuners_TT_glass_air_filters", "t540_af_tt_2", 0xE59,
           "SL Tuners twin-turbo glass-box air filters", 230, "Two filters in a glass airbox, for the twin-turbo set.",
           file="air_filter_tt_2", tt=True),
    simple("filter", "SL_Tuners_TT_top_air_filters", "t540_af_tt_3", 0xD59,
           "SL Tuners twin-turbo top air filters", 60, "Two open cone filters on top, for the twin-turbo set.",
           file="air_filter_tt_3", tt=True),
]

I6_PARTS = [
    simple("header", "SL_Tuners_I6_TT_exhaust_header", "t540_i6_header", 0xA95,
           "SL Tuners inline-6 twin-turbo exhaust header", 300,
           "The exhaust header for the SL Tuners inline-6 twin-turbo kit.", efficiency=0.99,
           turbo_slot=700),
    turbo("SL_Tuners_I6_TT_turbocharger", "t540_i6_turbo", 0xA93, "SL Tuners inline-6 twin-turbo set",
          (2600, 7600), 1.60, 0.9, (0.4, 1.5), 0.74, 799,
          "Two mid-size turbos for the Baiern and Emer inline-6 engines: full boost from about 3,900 rpm.",
          slots=[(702, "intake pipe"), (703, "air filter"), (704, "downpipe"), (705, "intercooler pipe")]),
    simple("pipe", "SL_Tuners_I6_TT_downpipe", "t540_i6_downpipe", 0xA91,
           "SL Tuners inline-6 twin-turbo downpipe", 113, "The downpipe of the inline-6 twin-turbo kit."),
    simple("pipe", "SL_Tuners_I6_TT_intake_pipe", "t540_i6_intake", 0xA92,
           "SL Tuners inline-6 twin-turbo intake pipe", 13, "The intake pipe of the inline-6 twin-turbo kit.",
           needs=(22, "air filter")),
    simple("filter", "SL_Tuners_I6_TT_air_filter", "t540_i6_filter", 0xA89,
           "SL Tuners inline-6 twin-turbo air filter", 86, "The air filter of the inline-6 twin-turbo kit."),
    simple("pipe", "SL_Tuners_I6_TT_charge_pipe", "t540_i6_charge", 0xA88,
           "SL Tuners inline-6 twin-turbo charge pipe", 200,
           "Carries the charge from the turbos to the intercooler.", needs=(520, "intercooler")),
    cooler("SL_Tuners_I6_FMIC_intercooler", "t540_i6_ic1", 0xB90, "SL Tuners inline-6 front-mount intercooler",
           0.78, 160, "A front-mount intercooler for the inline-6 twin-turbo kit. Effectiveness 78%."),
    cooler("SL_Tuners_I6_FMIC_L_intercooler", "t540_i6_ic2", 0xB91, "SL Tuners inline-6 large intercooler",
           0.82, 180, "A larger front-mount intercooler for the inline-6 twin-turbo kit. Effectiveness 82%."),
    cooler("SL_Tuners_I6_FMIC_XL_intercooler", "t540_i6_ic3", 0xB92, "SL Tuners inline-6 race intercooler",
           0.86, 200, "A race intercooler for the inline-6 twin-turbo kit. Effectiveness 86%."),
    cooler("SL_Tuners_I6_pipe_intercooler", "t540_i6_ic0", 0xB89, "SL Tuners inline-6 pipe intercooler",
           0.62, 140, "A small intercooler that replaces the charge pipe. Effectiveness 62%."),
]

# The mod's turbocharger_2 and _3 share an id in its RPK (a mod bug); each
# part names its own cfg file.
MOD_FILES = {0x548: "turbocharger_1", 0x648: "turbocharger_2", 0x748: "turbocharger_4",
             0x848: "turbocharger_5", 0x948: "turbocharger_6", 0xA48: "turbocharger_twin",
             0x9F2: "ex_head_tt", 0x3C6: "turbo_intake_manifold", 0x254: "intercooler_1",
             0xB254: "intercooler_2", 0x354: "intercooler_stock", 0x454: "intercooler_stock_hide",
             0x954: "intercooler_twin", 0xC254: "intercooler_twin_1",
             0xA95: "mp_exhaust_header_turbo_bi", 0xA93: "mp_turbocharger_bi",
             0xA91: "mp_turbocharger_bi_exhaust", 0xA92: "mp_turbocharger_universal_intake",
             0xA89: "air_filter", 0xA88: "mp_turbocharger_bi_out", 0xB90: "mp_intercooler",
             0xB91: "mp_intercooler_2", 0xB92: "mp_intercooler_3", 0xB89: "mp_intercooler_0"}
I4_PARTS[2]["file"] = "turbocharger_3"
I4_PARTS[5]["file"] = "turbocharger_6"
I4_PARTS[4]["file"] = "turbocharger_5"
I4_PARTS[3]["file"] = "turbocharger_4"

SETS = [  # (mod RPK, mod pack folder name, stock pack, parts)
    (f"{FOCER}.rpk", FOCER, FOCER, I4_PARTS),
    ("MP_i6.rpk", "MP_i6", BAIERN, I6_PARTS),
]


def rpk_entries(path):
    b = open(path, "rb").read()
    dep_a, dep_b = struct.unpack_from("<II", b, 8)
    th = 16 + 64 * (dep_a + dep_b)
    _, count, _, _ = struct.unpack_from("<IIII", b, th)
    off, out = th + 16, {}
    for _ in range(count):
        sup, tid, ty, fl, _, o, sz, al = struct.unpack_from("<IIBBfIIB", b, off)
        name = b[off + 23:off + 23 + al].split(b"\0")[0].decode("latin1")
        # Keyed by id and type: the modded pack reuses a few ids across types.
        out.setdefault((tid, ty), dict(id=tid, sup=sup, ty=ty, fl=fl, name=name,
                                       text=b[o:o + sz].decode("latin1")))
        off += 23 + al + (48 if fl & 1 else 0)
    return out


def cfg_lines(path):
    return open(path, encoding="latin1").read().replace("\r\n", "\n").split("\n")


def file_of(part):
    return part.get("file") or MOD_FILES[part["mod"]]


def assets(roots, patch):
    resources = []  # (pack, super, typeof, flags, alias, text)
    for rpk, mod_pack, pack, parts in SETS:
        mods = roots[mod_pack]
        entries = rpk_entries(os.path.join(mods, rpk))
        mod_dir = os.path.join(mods, mod_pack)
        done = {}

        def copy_file(rel, kind):
            src = os.path.join(mods, "..", "..", rel.replace(BS, os.sep))
            src = os.path.normpath(src)
            if not os.path.exists(src):
                raise SystemExit(f"missing {src}")
            name = os.path.basename(src)
            out_rel = f"parts{BS}engines{BS}{pack}{BS}{kind}{BS}t540{BS}{name}"
            dst = os.path.join(patch, out_rel.replace(BS, os.sep))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
            if kind == "meshes":  # the mesh's material file beside it
                stem = os.path.splitext(src)[0]
                for ext in (".tex", ".TEX"):
                    if os.path.exists(stem + ext):
                        shutil.copyfile(stem + ext, os.path.splitext(dst)[0] + ".tex")
            return out_rel

        def take(rid, ty):
            """Copies one mod resource (and what it names); returns its new alias."""
            if (rid, ty) in done:
                return done[(rid, ty)]
            e = entries[(rid, ty)]
            tag = f"t540_{mod_pack[:2].lower()}_{rid:x}_{ty}"
            text = e["text"]
            if e["ty"] == 7:  # texture
                rel = re.search(r"sourcefile (\S+)", text).group(1)
                text = f"sourcefile {copy_file(rel, 'textures')}\r\n"
                res = (TEXTURE, 7, 4)
            elif e["ty"] == 5:  # mesh
                rel = re.search(r"sourcefile (\S+)", text).group(1)
                text = f"sourcefile {copy_file(rel, 'meshes')}\r\n"
                res = (MESH, 5, 4)
            elif e["ty"] == 9:  # click shape
                rel = re.search(r"shape (\S+)", text).group(1)
                text = f"shape {copy_file(rel, 'meshes')}\r\n"
                res = (CLICK, 9, 0)
            elif e["ty"] == 14:  # render
                lines = []
                for line in text.replace("\r\n", "\n").split("\n"):
                    m = re.match(r"(mesh|texture)\s+0x([0-9A-Fa-f]+)", line)
                    if m:
                        ref = int(m.group(2), 16)
                        if ref == 0 or ref == 0x117:  # none / the stock inline4 atlas
                            lines.append(f"{m.group(1)} 0x{ref:08X}")
                        else:
                            ref_ty = 5 if m.group(1) == "mesh" else 7
                            lines.append(f"{m.group(1)} 0x{{{take(ref, ref_ty)}:08X}}")
                    elif line.strip():
                        lines.append(line.strip())
                text = "\r\n".join(lines) + "\r\n"
                res = (RENDER, 14, 0)
            else:
                raise SystemExit(f"{rpk}: resource 0x{rid:x} of type {e['ty']}")
            done[(rid, ty)] = tag
            resources.append((pack,) + res + (tag, text))
            return tag

        for part in parts:
            cfg = os.path.join(mod_dir, "scripts", file_of(part) + ".cfg")
            for line in cfg_lines(cfg):
                m = re.match(r"(render|mesh|click|texture)\s+0x([0-9A-Fa-f]+)", line)
                if m and int(m.group(2), 16) not in (0, 0x117):
                    take(int(m.group(2), 16), KIND_TYPE[m.group(1)])
        for part in parts:
            sup = {"turbo": TURBOS, "cooler": TURBOS, "pipe": TURBOS, "header": HEADERS,
                   "filter": INTAKE, "manifold": MANIFOLDS}[part["kind"]]
            scripts = f"parts{BS}engines{BS}{pack}{BS}scripts{BS}"
            resources.append((pack, sup, 8, 0, part["alias"],
                              f"script {scripts}{part['cls']}.class\r\n"
                              f"native part {scripts}{part['cls']}.cfg\r\n"))
    with open(LIST, "w", newline="\n") as f:
        f.write("# OpenSLRR #540 (merge_turbo_parts.py): pack, super, typeof, flags, alias, text\n")
        for r in resources:
            f.write(json.dumps(r) + "\n")
    print(len(resources), "resources")


def rpk_alias_ids(path):
    return {e["name"]: e["id"] & 0xFFFF for e in rpk_entries(path).values()}


def new_ids(patch, pack):
    return rpk_alias_ids(os.path.join(patch, "parts", "engines", pack + ".rpk"))


def write_cfg(path, lines):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "w", encoding="latin1", newline="").write("\r\n".join(lines).rstrip("\r\n") + "\r\n")


def part_cfg(mods, mod_pack, pack, part, ids, mod_to_alias, extra_attach):
    """The mod part's cfg with moved ids and mapped fitments."""
    out = [f"# OpenSLRR #540: {part['name']} (merged from the {mod_pack} mod).",
           f"# resource alias of this part: \"{part['alias']}\""]
    entries_done = set()
    for line in cfg_lines(os.path.join(mods, mod_pack, "scripts", file_of(part) + ".cfg")):
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        m = re.match(r"(render|mesh|click|texture)\s+0x([0-9A-Fa-f]+)(.*)", s)
        if m and int(m.group(2), 16) in (0, 0x117):
            out.append(f"{m.group(1)}		0x{int(m.group(2), 16):08X}")
            continue
        if m:
            ty = KIND_TYPE[m.group(1)]
            tag = f"t540_{mod_pack[:2].lower()}_{int(m.group(2), 16):x}_{ty}"
            out.append(f"{m.group(1)}\t\t0x{ids[tag]:08X}")
            continue
        m = re.match(r"attach\s+0x([0-9A-Fa-f]+)\s+(\d+)", s)
        if m:
            ref, slot = int(m.group(1), 16), int(m.group(2))
            if ref >> 16 == 6 and pack == BAIERN:  # MP_i6: dependency 6 is Baiern_Emer
                ref &= 0xFFFF
            target = mod_to_alias.get(ref)
            if target is not None:
                local = ids[target]
            elif ref in STOCK_OK[pack]:
                local = ref
            else:
                continue  # a part of the mod that is not merged
            if (local, slot) not in entries_done:
                entries_done.add((local, slot))
                out.append(f"attach\t\t0x{local:08X} {slot}")
            continue
        out.append(re.sub(r"\s*;.*$", "", s) if s.startswith("slot") else s)
    for local, slot in extra_attach:
        if (local, slot) not in entries_done:
            entries_done.add((local, slot))
            out.insert(_first_attach(out), f"attach\t\t0x{local:08X} {slot}")
    return out


def _first_attach(lines):
    for i, line in enumerate(lines):
        if line.startswith("attach"):
            return i
    return len(lines) - 1


STOCK_OK = {
    FOCER: set(I4_TURBOS + I4_TURBO_HEADERS + I4_HEADS + EINVAGEN_HEADS),
    BAIERN: set(I6_HEADS),
}

JAVA_HEAD = """package java.game.parts.engines.{pack};

import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.game.parts.*;
import java.game.parts.enginepart.*;
import java.game.parts.enginepart.airfueldeliverysystem.*;
import java.game.parts.enginepart.airfueldeliverysystem.charger.*;
import java.game.cars.*;

// OpenSLRR #540 (scripts/merge_turbo_parts.py): merged from the {mod} mod.
"""


def jstr(text):
    return text.replace("\\", "\\\\").replace('"', '\\"')


def java_source(pack, mod_pack, part):
    head = JAVA_HEAD.format(pack=pack, mod=mod_pack)
    cls, name, desc = part["cls"], jstr(part["name"]), jstr(part["desc"])
    if part["kind"] == "turbo":
        lo, hi = part["band"]
        amin, amax = part["adjust"]
        checks = ""
        for slot, what in part.get("slots", []):
            checks += (f"\t\tif (!partOnSlot({slot}))\n"
                       f"\t\t\treturn \"the turbocharger is missing its {what}.\";\n")
        dyno = ""
        if checks:
            dyno = ("\n\tpublic String isDynoable()\n\t{\n" + checks +
                    "\t\treturn super.isDynoable();\n\t}\n")
        return head + f"""public class {cls} extends TurboCharger
{{
	public {cls}( int id )
	{{
		super( id );
		name = "{name}";
		description = "{desc} \\n Working band {lo:.0f} to {hi:.0f} RPM; the wastegate opens at {part['waste']:.2f} bar ({part['waste'] * 14.5:.1f} psi), adjustable from {amin:.2f} to {amax:.2f} bar.";

		value = tHUF2USD({part['price']});
		brand_new_prestige_value = 109.30;

		calculateOptandRange ({lo:.1f}, {hi:.1f});
		P_turbo_max	= {part['p_max']:.2f};
		default_P_turbo_waste	= {part['waste']:.2f};
		P_turbo_waste	= default_P_turbo_waste;
		compressor_efficiency	= {part['efficiency']:.2f};

		max_waste	= {amax:.2f};
		min_waste	= {amin:.2f};
	}}

	public void updatevariables()
	{{
		setMaxWear(kmToMaxWear(200000.0));
	}}
{dyno}}}
"""
    if part["kind"] == "cooler":
        return head + f"""public class {cls} extends AirCooler
{{
	public {cls}( int id )
	{{
		super( id );
		name = "{name}";
		description = "{desc}";

		value = tHUF2USD({part['price']});
		brand_new_prestige_value = 16.76;
		efficiency = {part['efficiency']:.2f};

		setMaxWear(kmToMaxWear(500000.0));
		check4warnings();
	}}
}}
"""
    if part["kind"] == "header":
        dyno = ""
        if part.get("turbo_slot"):
            dyno = (f"\n\tpublic String isDynoable()\n\t{{\n"
                    f"\t\tif (!partOnSlot({part['turbo_slot']}))\n"
                    f"\t\t\treturn \"the exhaust header is missing its turbochargers.\";\n"
                    f"\t\treturn super.isDynoable();\n\t}}\n")
        return head + f"""public class {cls} extends ExhaustHeader
{{
	public {cls}( int id )
	{{
		super( id );
		name = "{name}";
		description = "{desc}";

		value = tHUF2USD({part['price']});
		brand_new_prestige_value = 40.45;
		efficiency = {part['efficiency']:.2f};

		setMaxWear(kmToMaxWear(210000.0));
	}}
{dyno}}}
"""
    if part["kind"] == "manifold":
        return head + f"""public class {cls} extends IntakeManifold
{{
	public {cls}( int id )
	{{
		super( id );
		name = "{name}";
		description = "{desc}";

		value = tHUF2USD({part['price']});
		brand_new_prestige_value = 51.26;
		setMaxWear(kmToMaxWear(510000.0));
		fuel_rail_slot_ID=25;
		efficiency = {part['efficiency']:.2f};
	}}

	public void updatevariables()
	{{
		mixture_ratio = 1.0;
		max_fuel_consumption = 0.0;
		max_air_consumption = 0.200;
		mixture_H = 1.0;
		time_burn = 0.1;

		Part unsafePart;
		if ( (unsafePart = partOnSlot(25)) && unsafePart instanceof AirFuelDeliverySystem)
		{{
			AirFuelDeliverySystem mixture_intake = unsafePart;
			mixture_intake.updatevariables();
			mixture_ratio = mixture_intake.mixture_ratio;
			max_fuel_consumption = mixture_intake.max_fuel_consumption;
			mixture_H = mixture_intake.mixture_H;
			time_burn = mixture_intake.time_burn;
		}}
	}}
}}
"""
    base = "AirFilter" if part["kind"] == "filter" else "EnginePart"
    flow = ""
    if part["kind"] == "filter":  # free flowing at I4/I6 turbo flows, as the stock filters
        flow = "\n\t\tstock_max_air_consumption = 0.3;\n\t\tdusted_efficiency = 0.25;"
    dyno = ""
    if part.get("needs"):
        slot, what = part["needs"]
        dyno = (f"\n\tpublic String isDynoable()\n\t{{\n"
                f"\t\tif (!partOnSlot({slot}))\n"
                f"\t\t\treturn \"the {jstr(part['name'])} is missing its {what}.\";\n"
                f"\t\treturn super.isDynoable();\n\t}}\n")
    return head + f"""public class {cls} extends {base}
{{
	public {cls}( int id )
	{{
		super( id );
		name = "{name}";
		description = "{desc}";

		value = tHUF2USD({part['price']});{flow}
		setMaxWear(kmToMaxWear(500000.0));
		check4warnings();
	}}
{dyno}}}
"""


def stock_cfg_attach(game, patch, pack, cfg_name, attach):
    """A stock cfg that must also accept new parts: the patched copy if any,
    else the stock one, with the attach lines added before the first one."""
    rel = os.path.join("parts", "engines", pack, "scripts", cfg_name)
    target = os.path.join(patch, rel)
    base = target if os.path.exists(target) else os.path.join(game, rel)
    lines = cfg_lines(base)
    have = set()
    for line in lines:
        m = re.match(r"\s*attach\s+0x([0-9A-Fa-f]+)\s+(\d+)", line)
        if m:
            have.add((int(m.group(1), 16), int(m.group(2))))
    at = next(i for i, line in enumerate(lines) if line.strip().startswith("attach"))
    for local, slot in attach:
        if (local, slot) not in have:
            lines.insert(at, f"attach\t\t0x{local:08X} {slot}\t; OpenSLRR #540")
    write_cfg(target, lines)


def parts(game, patch):
    for rpk, mod_pack, pack, plist in SETS:
        mods = MODS_FROM_LIST[mod_pack]
        ids = new_ids(patch, pack)
        mod_to_alias = {}
        for p in plist:  # a duplicated mod id maps to its first part
            mod_to_alias.setdefault(p["mod"], p["alias"])
        new_turbos = [ids[p["alias"]] for p in plist if p["kind"] == "turbo"]
        for p in plist:
            extra = []
            if pack == FOCER and p["kind"] == "turbo" and p["alias"] != "t540_TT_turbo":
                extra = [(h, 53) for h in I4_TURBO_HEADERS]
            if pack == FOCER and p["kind"] == "cooler":
                extra = [(t, 57) for t in I4_TURBOS + new_turbos]
            if pack == FOCER and p["kind"] == "filter":
                singles = [ids[q["alias"]] for q in plist
                           if q["kind"] == "turbo" and q["alias"] != "t540_TT_turbo"]
                extra = [(ids["t540_TT_turbo"], 59)] if p["tt"] else [(t, 59) for t in I4_TURBOS + singles]
            if pack == FOCER and p["alias"] in ("t540_TT_header", "t540_turbo_manifold"):
                extra = [(h, 49 if p["kind"] == "header" else 27) for h in I4_HEADS]
            if pack == BAIERN and p["kind"] == "header":
                extra = [(h, 13) for h in I6_HEADS]
            cfg = part_cfg(mods, mod_pack, pack, p, ids, mod_to_alias, extra)
            scripts = os.path.join(patch, "parts", "engines", pack, "scripts")
            write_cfg(os.path.join(scripts, p["cls"] + ".cfg"), cfg)
            src = os.path.join(scripts, "src", p["cls"] + ".java")
            os.makedirs(os.path.dirname(src), exist_ok=True)
            open(src, "w", encoding="latin1", newline="\r\n").write(java_source(pack, mod_pack, p))
        if pack == FOCER:
            # The stock pipes go on the new single turbos too; the SolarWind
            # turbo header goes on the Einvagen heads (they had no turbo option).
            singles = [ids[p["alias"]] for p in plist if p["kind"] == "turbo" and p["alias"] != "t540_TT_turbo"]
            tt = ids["t540_TT_turbo"]
            stock_cfg_attach(game, patch, pack, "turbocharger_exhaust_pipe.cfg",
                             [(t, 55) for t in singles + [tt]])
            stock_cfg_attach(game, patch, pack, "turbocharger_air_out_pipe.cfg",
                             [(t, 57) for t in singles + [tt]])
            stock_cfg_attach(game, patch, pack, "Duhen_SolarWind_exhaust_header.cfg",
                             [(h, 49) for h in EINVAGEN_HEADS])
            for cls, (alias, label) in FACTORY_INTERCOOLERS.items():
                stock_turbo_intercooler(patch, cls, ids[alias], label)
        print(pack, {p["alias"]: hex(ids[p["alias"]]) for p in plist})


# The stock turbo cars whose real counterpart has an intercooler get one in
# place of the turbo's charge pipe when the car is built (addStockParts).
FACTORY_INTERCOOLERS = {
    "Ishima_WRZ_turbocharger": ("t540_ic_factory", "Factory_I4_intercooler"),  # Impreza WRX
    "Ishima_WR_SuperTurizmo_turbocharger": ("t540_ic_factory", "Factory_I4_intercooler"),  # 22B
    "Shimutshibu_RC_M3FCR15W7_turbocharger": ("t540_ic_hidden", "Factory_I4_hidden_intercooler"),  # Evo VI
    "Shimutshibu_RC_MWFCR22W12_turbocharger": ("t540_fmic_fwd", "SL_Tuners_FMIC_FWD_intercooler"),  # Evo WRC
    "Duhen_Racing_BoostMaster_turbocharger": ("t540_fmic_fwd", "SL_Tuners_FMIC_FWD_intercooler"),  # race
}
STOCK_SOURCES = None  # the stock Java sources folder (parts phase, 5th argument)


def stock_turbo_intercooler(patch, cls, part_id, label):
    rel = os.path.join("parts", "engines", FOCER, "scripts", "src", cls + ".java")
    target = os.path.join(patch, rel)
    base = target if os.path.exists(target) else os.path.join(STOCK_SOURCES, rel)
    text = open(base, encoding="latin1", newline="").read()
    old = re.search(r"addPart\( parts\.engines\.Einvagen_Duhen_Ishima_Focer:0x00000054r, "
                    r"\"turbocharger_air_out_pipe\", desc \);", text)
    old = old or re.search(r"addPart\( parts\.engines\.Einvagen_Duhen_Ishima_Focer:0x[0-9A-F]{8}r, "
                           r"\"\w+\", desc \); // OpenSLRR #540: factory intercooler", text)
    if old:
        text = text.replace(old.group(0),
                            "addPart( parts.engines.Einvagen_Duhen_Ishima_Focer:"
                            f"0x{part_id:08X}r, "
                            f"\"{label}\", desc ); // OpenSLRR #540: factory intercooler")
    elif f"0x{part_id:08X}r" not in text:
        raise SystemExit(f"{cls}: no charge pipe to replace")
    os.makedirs(os.path.dirname(target), exist_ok=True)
    open(target, "w", encoding="latin1", newline="").write(text)


MODS_FROM_LIST = None

if __name__ == "__main__":
    if sys.argv[1:2] == ["assets"] and len(sys.argv) == 5:
        assets({FOCER: sys.argv[2], "MP_i6": sys.argv[3]}, sys.argv[4])
    elif sys.argv[1:2] == ["parts"] and len(sys.argv) == 7:
        MODS_FROM_LIST = {FOCER: sys.argv[4], "MP_i6": sys.argv[5]}
        STOCK_SOURCES = sys.argv[6]
        parts(sys.argv[2], sys.argv[3])
    else:
        raise SystemExit(__doc__)
