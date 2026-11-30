"""Builds the patch's sound.rpk (#526): the stock sound.rpk with the OpenSLRR
sounds appended under its "vehicles" folder (id 4), next to the stock engine
sounds. Existing entries keep their ids, so every script reference stays
valid.

Usage: python scripts/build_sound_rpk.py <stock sound.rpk> <output sound.rpk>

RPAK 0x200 layout (src/resources/rpk_index.cpp): a 16-byte header, 64-byte
dependency records, a 16-byte table header (table size, entry count, 0, the
highest resource id), the entry table, then the payloads. An entry is
super id, type id (u32), typeof, flags (u8), a float, payload offset and size
(u32), an alias length (u8) and the alias; flags & 1 adds 12 floats. A sound
is typeof 6, flags 4, its payload an RSD text naming the WAV.
"""
import struct
import sys

VEHICLES = 4
# (alias, wav under sound\wav\engine, volume, instances)
SOUNDS = [
    ("gear_whine_acc", "gear_whine_acc.wav", 1.0, 4),
    ("gear_whine_dec", "gear_whine_dec.wav", 1.0, 4),
    ("gear_grind", "gear_grind.wav", 1.0, 4),
    ("ignition_key", "ignition_key.wav", 1.0, 4),
]


def main(source, target):
    data = open(source, "rb").read()
    if data[:4] != b"RPAK" or struct.unpack_from("<I", data, 4)[0] != 0x200:
        raise SystemExit("not an RPAK 0x200 file")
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
        raise SystemExit("entry table does not end at the payloads")
    names = {e[7].split(b"\0")[0] for e in entries}

    payloads = data[payload_start:]
    used = max(e[1] & 0xFFFF for e in entries)
    added = []
    for alias, wav, volume, instances in SOUNDS:
        if alias.encode() in names:
            raise SystemExit(f"{alias} is already in {source}")
        used += 1
        text = (f"sourcefile sound\\wav\\engine\\{wav}\r\nvolume {volume:.3f}\r\n"
                f"instances {instances:.3f}\r\n").encode()
        added.append([VEHICLES, used, 6, 4, 1.0, payload_start + len(payloads), len(text),
                      alias.encode() + b"\0"])
        payloads += text

    grow = sum(23 + len(e[7]) for e in added)
    table = b""
    for e in entries:
        e[5] += grow  # every stock payload moves down by the added entries
    for e in added:
        e[5] += grow
    for e in entries + added:
        super_id, type_id, typeof, flags, value, payload, size, tail = e
        alias_len = len(tail) - (48 if flags & 1 else 0)
        table += struct.pack("<IIBBfIIB", super_id, type_id, typeof, flags, value, payload, size,
                             alias_len) + tail
    header = data[:table_header] + struct.pack("<IIII", len(table), len(entries) + len(added),
                                               reserved, max(top_id, used))
    open(target, "wb").write(header + table + payloads)
    for e in added:
        print(f"0x{e[1]:x} {e[7][:-1].decode()}")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
