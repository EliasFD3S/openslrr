"""Points a map RPK's script entry at another scene class (#765).

Usage: python scripts/set_map_script.py <in.rpk> <out.rpk> <script path>

A map RPK in maps/Addon_Maps holds one script entry, a child of
GameLogic.MAPS_ROOT, whose payload names the map's scene class
(`script <path>.class`). The patch points Valo_City.rpk at
sl\\Scripts\\scenes\\Valocity.class instead of MW_Mod's ValoCity_Track stub,
and Test_Track.rpk at sl\\Scripts\\scenes\\TestTrack.class instead of the
stock sl\\Scripts\\Game path.

RPAK 0x200 layout (scripts/build_patch_rpks.py): a 16-byte header, 64-byte
dependency records, a 16-byte table header, the entry table, then the
payloads. An entry is super id, type id (u32), typeof, flags (u8), a float,
payload offset and size (u32), an alias length (u8) and the alias; flags & 1
adds 12 floats. Only the script entry's payload changes: the payloads after
it move, so their offsets are rewritten.
"""
import struct
import sys


def entries(data):
    deps = struct.unpack_from("<I", data, 8)[0]
    table = 16 + 64 * deps
    count = struct.unpack_from("<I", data, table + 4)[0]
    pos = table + 16
    out = []
    for _ in range(count):
        flags = data[pos + 9]
        offset, size = struct.unpack_from("<II", data, pos + 14)
        alias_len = data[pos + 22]
        out.append({"at": pos, "offset": offset, "size": size})
        pos += 23 + alias_len + (48 if flags & 1 else 0)
    return out


def main(src, dst, script):
    data = bytearray(open(src, "rb").read())
    if data[:4] != b"RPAK":
        raise SystemExit(f"{src}: not an RPK")
    found = [e for e in entries(data)
             if bytes(data[e["offset"]:e["offset"] + 7]) == b"script "]
    if len(found) != 1:
        raise SystemExit(f"{src}: {len(found)} script entries, expected 1")
    entry = found[0]
    payload = f"script {script}\r\n".encode("ascii")
    delta = len(payload) - entry["size"]
    start, end = entry["offset"], entry["offset"] + entry["size"]
    for e in entries(data):
        if e["offset"] > start:
            struct.pack_into("<I", data, e["at"] + 14, e["offset"] + delta)
    struct.pack_into("<I", data, entry["at"] + 18, len(payload))
    data[start:end] = payload
    open(dst, "wb").write(bytes(data))
    print(f"{dst}: script {script}")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
