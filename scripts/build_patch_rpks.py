"""Builds the patch's RPK files (#526) from the stock ones: each listed
resource is appended to its pack. Existing entries keep their ids and
payloads, so every script reference stays valid.

Usage: python scripts/build_patch_rpks.py <stock game root> <patch root>

- sound.rpk: the OpenSLRR sounds under the "vehicles" folder (id 4), next to
  the stock engine sounds.
- parts/engines/Einvagen_Duhen_Ishima_Focer.rpk: the Focer WRC's RC-S6R
  rally transmission, a Transmission part (parts.rpk 0x23b) on the
  RC-T5600R1's mesh and slots.
- parts.rpk (#545): the LE2MWM catalog categories (le2mwm_categories.json);
  DestructionTools.rpk (#545): the Prime Gold Edition parts out of ENGINE KITS.
- particles.rpk (#528): the backfire flame atlas (a texture, typeof 7, under
  the "particle" texture folder 0x7) and the backfire cloud (typeof 14,
  under the "particle" folder 0x100) naming its cfg and that texture.
  A resource text may name an earlier resource's id as {alias}.

RPAK 0x200 layout (src/resources/rpk_index.cpp): a 16-byte header, 64-byte
dependency records, a 16-byte table header (table size, entry count, 0, the
editor's id counter), the entry table, then the payloads. An entry is
super id, type id (u32), typeof, flags (u8), a float, payload offset and size
(u32), an alias length (u8) and the alias (at most 31 characters and a NUL);
flags & 1 adds 12 floats. A sound is typeof 6, flags 4, its payload an RSD
text naming the WAV; a part is typeof 8, its payload naming the class and
the CFG.
"""
import json
import os
import struct
import sys


def sound(alias, wav):
    text = (f"sourcefile sound\\wav\\engine\\{wav}\r\nvolume 1.000\r\n"
            f"instances 4.000\r\n")
    return (4, 6, 4, alias, text)


FOCER = "parts\\engines\\Einvagen_Duhen_Ishima_Focer\\scripts\\"
# Mark's I4 engine and turbo sounds (#532, scripts/port_old_engine_sounds.py),
# under the pack's "Einvagen_Duhen_Ishima_Focer" sound folder (0x5) next to
# the stock engine sounds, in old_engine_sounds.txt order after the RC-S6R
# (ids 0x14A on; the patched blocks name them).
OLD_ENGINE_SOUNDS = [line.split(None, 1) for line in open(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "old_engine_sounds.txt"))
    if line.strip() and not line.startswith("#")]
PACKS = {
    "sound.rpk": [
        sound("gear_whine_acc", "gear_whine_acc.wav"),  # 0x2c
        sound("gear_whine_dec", "gear_whine_dec.wav"),  # 0x2d
        sound("gear_grind", "gear_grind.wav"),  # 0x2e
        sound("ignition_key", "ignition_key.wav"),  # 0x2f
        sound("backfire_1", "backfire_1.wav"),  # 0x30
        sound("backfire_2", "backfire_2.wav"),  # 0x31
        sound("backfire_3", "backfire_3.wav"),  # 0x32
        sound("backfire_4", "backfire_4.wav"),  # 0x33 (#528), the ignition cut's
    ],
    "particles.rpk": [
        # 0x32
        (0x7, 7, 4, "backfire_flames",
         "sourcefile particles\\textures\\particle_clouds\\backfire_flames.png\r\n"),
        # 0x33 (surface_effects.cpp kCloudBackfire)
        (0x100, 14, 0, "backfire",
         "mesh 0x00000003\r\nflags 256.000\r\n"
         "particle particles\\scripts\\particle_clouds\\backfire.cfg\r\n"
         "texture 0x{backfire_flames:08X}\r\n"),
        # The tyre debris atlases (#568, scripts/build_debris_atlases.py),
        # picked by the debris cfgs' `atlas` key: 0x34-0x37.
        (0x7, 7, 4, "grass_debris",
         "sourcefile particles\\textures\\particle_clouds\\grass_debris.png\r\n"),
        (0x7, 7, 4, "gravel_debris",
         "sourcefile particles\\textures\\particle_clouds\\gravel_debris.png\r\n"),
        (0x7, 7, 4, "sand_debris",
         "sourcefile particles\\textures\\particle_clouds\\sand_debris.png\r\n"),
        (0x7, 7, 4, "snow_debris",
         "sourcefile particles\\textures\\particle_clouds\\snow_debris.png\r\n"),
        # 0x38 sand's grains (sand.cfg's `companion`); 0x39 a snow dust whose
        # companion is 0x3A, its clumps. The stock sand texture (0x0E)
        # shapes the snow puffs.
        (0x100, 14, 0, "sand_grains",
         "mesh 0x00000003\r\nflags 256.000\r\n"
         "particle particles\\scripts\\particle_clouds\\sand_grains.cfg\r\n"
         "texture 0x{sand_debris:08X}\r\n"),
        (0x100, 14, 0, "snow",
         "mesh 0x00000003\r\nflags 256.000\r\n"
         "particle particles\\scripts\\particle_clouds\\snow.cfg\r\n"
         "texture 0x0000000E\r\n"),
        (0x100, 14, 0, "snow_clumps",
         "mesh 0x00000003\r\nflags 256.000\r\n"
         "particle particles\\scripts\\particle_clouds\\snow_clumps.cfg\r\n"
         "texture 0x{snow_debris:08X}\r\n"),
        # 0x3B the broken glass atlas, 0x3C its cloud (#577,
        # surface_effects.cpp surface_glass_cloud): windows and lights that
        # shatter.
        (0x7, 7, 4, "glass_shards",
         "sourcefile particles\\textures\\particle_clouds\\glass_shards.png\r\n"),
        (0x100, 14, 0, "glass",
         "mesh 0x00000003\r\nflags 256.000\r\n"
         "particle particles\\scripts\\particle_clouds\\glass.cfg\r\n"
         "texture 0x{glass_shards:08X}\r\n"),
    ],
    os.path.join("parts", "engines", "Einvagen_Duhen_Ishima_Focer.rpk"): [
        # 0x149 (0x147 and 0x148 are taken above the pack's id counter)
        (0x2023B, 8, 0, "Shimutshibu_RC_S6R_transmission",
         f"script {FOCER}Shimutshibu_RC_S6R_transmission.class\r\n"
         f"native part {FOCER}Shimutshibu_RC_T5600R1_transmission.cfg\r\n"),
    ] + [
        (0x5, 6, 4, f"mark_{old_id}",
         f"sourcefile {source.strip()}\r\nvolume 1.000\r\ninstances 2.000\r\nmindist 2.000\r\n")
        for old_id, source in OLD_ENGINE_SOUNDS
    ],
}
# The I6 and V8 blocks' EngineSounds loops (#538, gen_i6_v8_sound_tables.py),
# under each pack's sound folder (0x5); the blocks find their ids by alias.
for _pack, _alias, _source in (line.split(None, 2) for line in open(
        os.path.join(os.path.dirname(os.path.abspath(__file__)), "es_engine_sounds.txt"))
        if line.strip() and not line.startswith("#")):
    PACKS.setdefault(os.path.join("parts", "engines", _pack + ".rpk"), []).append(
        (0x5, 6, 4, _alias,
         f"sourcefile {_source.strip()}\r\nvolume 1.000\r\ninstances 2.000\r\nmindist 2.000\r\n"))
# The I4 and I6 turbo and intercooler parts (#540, merge_turbo_parts.py
# assets): textures, meshes, renders and click shapes, then the parts, each a
# JSON list (pack, super id, typeof, flags, alias, text naming earlier aliases).
# The engine kits (#542, gen_engine_kits.py) come in the same format, after.
# The running gear kits (#545, gen_running_gear_kits.py) name their RPK
# ("parts.rpk") instead of an engine pack.
# The adjustable race suspension parts (#551, gen_race_suspension.py) likewise.
for _list in ("turbo_parts_rpk.txt", "engine_kits_rpk.txt", "running_gear_kits_rpk.txt",
              "race_suspension_rpk.txt", "radiators_rpk.txt"):
    _list = os.path.join(os.path.dirname(os.path.abspath(__file__)), _list)
    if not os.path.exists(_list):
        continue
    for _line in open(_list):
        if _line.strip() and not _line.startswith("#"):
            _pack, _super, _typeof, _flags, _alias, _text = json.loads(_line)
            _rpk = _pack if _pack.endswith(".rpk") else os.path.join("parts", "engines", _pack + ".rpk")
            PACKS.setdefault(_rpk, []).append((_super, _typeof, _flags, _alias, _text))

# The LE2MWM catalog categories (#545, le2mwm_categories.py): folders added to
# parts.rpk at their LE2MWM ids (a resource's sixth field fixes its id), and
# the engine packs' parts filed in them as the Reborn packs do.
RESUPER, ALIAS_RESUPER = {}, {}
_LE2MWM = os.path.join(os.path.dirname(os.path.abspath(__file__)), "le2mwm_categories.json")
if os.path.exists(_LE2MWM):
    _cats = json.load(open(_LE2MWM))
    PACKS.setdefault("parts.rpk", []).extend(
        (_super, 8, 0, _name, "", _id) for _super, _id, _name in _cats["categories"])
    for _pack, _moves in _cats["resuper"].items():
        RESUPER[os.path.join("parts", "engines", _pack + ".rpk")] = {
            int(_id): _super for _id, _super in _moves.items()}
    for _pack, _moves in _cats["alias_resuper"].items():
        ALIAS_RESUPER[os.path.join("parts", "engines", _pack + ".rpk")] = _moves

# The catalog's ENGINE > RADIATORS page (#553) reads parts.rpk 0xF300, where
# the car packs' radiators are filed (scripts/gen_radiators.py).
PACKS.setdefault("parts.rpk", []).append((8, 8, 0, "Radiators", "", 0xF300))

# The MWM DestructionTools pack files the Prime "Gold Edition" parts under
# parts.rpk 0xF23C, the ENGINE KITS page's category (#545). They go to the
# lights (taillights, parts.rpk 0xF24C) and to the Prime's body
# ">Replacement" folder (hood, mask, grill; its dependency 5 is prime.rpk).
PACKS.setdefault("DestructionTools.rpk", [])
RESUPER["DestructionTools.rpk"] = {0x43: 0x4F24C, 0x47: 0x4F24C, 0x72: 0x50131, 0x76: 0x50131,
                                   0x80: 0x50131}


def append(source, target, resources, resuper=None, alias_resuper=None):
    data = open(source, "rb").read()
    if data[:4] != b"RPAK" or struct.unpack_from("<I", data, 4)[0] != 0x200:
        raise SystemExit(f"{source}: not an RPAK 0x200 file")
    dep_a, dep_b = struct.unpack_from("<II", data, 8)
    table_header = 16 + 64 * (dep_a + dep_b)
    table_size, count, reserved, top_id = struct.unpack_from("<IIII", data, table_header)
    table_start = table_header + 16
    payload_start = table_start + table_size

    entries = []
    offset = table_start
    for _ in range(count):
        super_id, type_id, typeof, flags, value, payload, size, alias_len = struct.unpack_from(
            "<IIBBfIIB", data, offset)
        extra = 48 if flags & 1 else 0
        tail = data[offset + 23:offset + 23 + alias_len + extra]
        if resuper and typeof == 8 and (type_id & 0xFFFF) in resuper:
            super_id = resuper[type_id & 0xFFFF]
        entries.append([super_id, type_id, typeof, flags, value, payload, size, tail])
        offset += 23 + alias_len + extra
    if offset != payload_start:
        raise SystemExit(f"{source}: the entry table does not end at the payloads")
    names = {e[7].split(b"\0")[0] for e in entries}

    payloads = data[payload_start:]
    # The header's last field is the editor's id counter, not always the
    # highest id (the engine packs hold a few above it): each resource takes
    # the first free id after it, and the counter follows.
    taken = {e[1] & 0xFFFF for e in entries}
    used = top_id
    added = []
    ids = {}
    for super_id, typeof, flags, alias, text, *fixed in resources:
        if fixed:  # a catalog folder at its LE2MWM id (its name may repeat)
            if len(alias) > 31 or fixed[0] in taken:
                raise SystemExit(f"{source}: bad alias or taken id {alias} 0x{fixed[0]:x}")
            rid = fixed[0]
            taken.add(rid)
        else:
            if len(alias) > 31 or alias.encode() in names:
                raise SystemExit(f"{source}: bad or duplicate alias {alias}")
            used += 1
            while used in taken:
                used += 1
            rid = used
            ids[alias] = used
        if alias_resuper and alias in alias_resuper:
            super_id = alias_resuper[alias]
        text = text.format(**ids).encode()
        added.append([super_id, rid, typeof, flags, 1.0, payload_start + len(payloads),
                      len(text), alias.encode() + b"\0"])
        payloads += text

    grow = sum(23 + len(e[7]) for e in added)
    table = b""
    for e in entries + added:
        e[5] += grow  # the payloads move down by the added entries
        super_id, type_id, typeof, flags, value, payload, size, tail = e
        alias_len = len(tail) - (48 if flags & 1 else 0)
        table += struct.pack("<IIBBfIIB", super_id, type_id, typeof, flags, value, payload, size,
                             alias_len) + tail
    header = data[:table_header] + struct.pack("<IIII", len(table), len(entries) + len(added),
                                               reserved, used)
    os.makedirs(os.path.dirname(target) or ".", exist_ok=True)
    open(target, "wb").write(header + table + payloads)
    for e in added:
        print(f"{os.path.basename(target)} 0x{e[1]:x} {e[7][:-1].decode()}")


def main(game, patch):
    for pack, resources in PACKS.items():
        append(os.path.join(game, pack), os.path.join(patch, pack), resources,
               RESUPER.get(pack), ALIAS_RESUPER.get(pack))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
