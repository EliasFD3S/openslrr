"""Builds the patch's RPK files (#526) from the stock ones: each listed
resource is appended to its pack. Existing entries keep their ids and
payloads, so every script reference stays valid.

Usage: python scripts/build_patch_rpks.py <stock game root> <patch root>

- sound.rpk: the OpenSLRR sounds under the "vehicles" folder (id 4), next to
  the stock engine sounds.
- parts/engines/Einvagen_Duhen_Ishima_Focer.rpk: the Focer WRC's RC-S6R
  rally transmission, a Transmission part (parts.rpk 0x23b) on the
  RC-T5600R1's mesh and slots.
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
import os
import struct
import sys


def sound(alias, wav):
    text = (f"sourcefile sound\\wav\\engine\\{wav}\r\nvolume 1.000\r\n"
            f"instances 4.000\r\n")
    return (4, 6, 4, alias, text)


FOCER = "parts\\engines\\Einvagen_Duhen_Ishima_Focer\\scripts\\"
FOCER_SOUNDS = "parts\\engines\\Einvagen_Duhen_Ishima_Focer\\sounds\\i4\\"
# The I4 engine samples (#532, scripts/convert_engine_sounds.py), under the
# pack's "Einvagen_Duhen_Ishima_Focer" sound folder (0x5) next to the stock
# engine sounds; their ids follow the RC-S6R's (EngineSound_I4.java).
I4_SOUNDS = [(brand, name) for brand, names in [
    ("duhen", ["idle", "revup", "revdown", "exhaust", "exhaust_tuned"]),
    ("einvagen", ["idle", "revup", "revdown", "exhaust", "revup_tuned", "revdown_tuned",
                  "exhaust_tuned"]),
    ("ishima", ["idle", "revup", "revdown", "exhaust", "revup_tuned", "revdown_tuned",
                "exhaust_tuned"]),
    ("shimutshibu", ["idle", "revup", "revdown", "exhaust", "revup_tuned", "revdown_tuned",
                     "exhaust_tuned"]),
] for name in names]
PACKS = {
    "sound.rpk": [
        sound("gear_whine_acc", "gear_whine_acc.wav"),  # 0x2c
        sound("gear_whine_dec", "gear_whine_dec.wav"),  # 0x2d
        sound("gear_grind", "gear_grind.wav"),  # 0x2e
        sound("ignition_key", "ignition_key.wav"),  # 0x2f
        sound("backfire_1", "backfire_1.wav"),  # 0x30
        sound("backfire_2", "backfire_2.wav"),  # 0x31
        sound("backfire_3", "backfire_3.wav"),  # 0x32
        sound("backfire_4", "backfire_4.wav"),  # 0x33 (#528)
        sound("backfire_5", "backfire_5.wav"),  # 0x34, a volley
        sound("backfire_6", "backfire_6.wav"),  # 0x35
        sound("backfire_7", "backfire_7.wav"),  # 0x36
        sound("turbo_whine", "turbo_whine.wav"),  # 0x37 (#532)
        sound("bov_1", "bov_1.wav"),  # 0x38
        sound("bov_2", "bov_2.wav"),  # 0x39
        sound("bov_3", "bov_3.wav"),  # 0x3a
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
    ],
    os.path.join("parts", "engines", "Einvagen_Duhen_Ishima_Focer.rpk"): [
        # 0x149 (0x147 and 0x148 are taken above the pack's id counter)
        (0x2023B, 8, 0, "Shimutshibu_RC_S6R_transmission",
         f"script {FOCER}Shimutshibu_RC_S6R_transmission.class\r\n"
         f"native part {FOCER}Shimutshibu_RC_T5600R1_transmission.cfg\r\n"),
    ] + [
        (0x5, 6, 4, f"i4_{brand}_{name}",
         f"sourcefile {FOCER_SOUNDS}{brand}\\{name}.wav\r\nvolume 1.000\r\n"
         f"instances 2.000\r\nmindist 2.000\r\n")
        for brand, name in I4_SOUNDS
    ],
}


def append(source, target, resources):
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
    for super_id, typeof, flags, alias, text in resources:
        if len(alias) > 31 or alias.encode() in names:
            raise SystemExit(f"{source}: bad or duplicate alias {alias}")
        used += 1
        while used in taken:
            used += 1
        ids[alias] = used
        text = text.format(**ids).encode()
        added.append([super_id, used, typeof, flags, 1.0, payload_start + len(payloads),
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
        append(os.path.join(game, pack), os.path.join(patch, pack), resources)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
