"""Generates "Flat Test", an addon map that is one flat asphalt plane (#564).

Usage: python scripts/gen_flat_map.py <output game root>

Writes maps/Addon_Maps/Flat_Test.rpk and maps/Addon_Maps/Flat_Test/
(Meshes/Ground.SCY, Meshes/Ground.SCM, Textures/*.dds|png, Scripts/src/
Flat_Test_Track.java). Compile the track class afterwards with
compile_game_sources.exe <root> maps/Addon_Maps/Flat_Test/Scripts.

The plane is 2 km square at height 0, cut into 50 m tiles (one ground node
each, a POLY render quad and a PHYS collision quad). The texture marks a
10 m grid, and alternate 50 m tiles are a shade darker, so speed, yaw and
line are easy to read. Nothing stands on it: handling tests (steady
circles, slaloms, lane changes) never meet a wall.

Format (docs/world/notes.md, "A flat test map"; src/resources/rpk_index.cpp
parse_rpak, src/resources/scene_instances.cpp walk_ground_node):
- RPAK 0x200, dependencies system.rpk (0x10000) and MW_Mod.rpk (0x20000).
- 0x1 Ground (typeof 1, flags 0x11, bbox): the root node, one child per
  tile, and an RSD naming the native ground, the render 0x4 and the SCM.
- 0x2 the SCY (one material, no geometry), 0x3 the grid texture, 0x4 the
  render (mesh 0x2, texture 0x3), 0x5 the track selector image, 0x6 the
  Track script under MW_Mod's MAP_ROOT (0x20abc), which GameLogic lists.
"""
import os
import struct
import sys
import zlib

NAME = "Flat_Test"
HALF = 1000.0  # m
TILE = 50.0    # m
GRID = 10.0    # m per texture repeat
DIR = f"maps\\Addon_Maps\\{NAME}"


def write_dds(path, rows):
    """An uncompressed 32-bit DDS with its mip chain (as gen_radiators)."""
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
    open(path, "wb").write(header + data)


def write_png(path, rows):
    raw = b"".join(b"\0" + bytes(v for px in row for v in px[:3]) for row in rows)
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", len(rows[0]), len(rows), 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    open(path, "wb").write(png)


def grid_texture(size=256):
    """Asphalt grey with a fine speckle and a white line on two edges: the
    10 m grid once the texture repeats."""
    rows = []
    seed = 12345
    for y in range(size):
        row = []
        for x in range(size):
            seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
            g = 78 + (seed >> 16) % 14
            if x < 3 or y < 3:
                g = 215
            row.append((g, g, g, 255))
        rows.append(row)
    return rows


def image_texture():
    rows = []
    for y in range(128):
        row = []
        for x in range(256):
            line = x % 32 < 2 or y % 32 < 2
            g = 210 if line else 80
            row.append((g, g, g + (20 if not line else 0), 255))
        rows.append(row)
    return rows


def scy():
    """INVO v3, one 104-byte material without geometry, texture slot 0
    (the record of Physic_Lab's Ground.SCY material 0)."""
    rec = bytearray(104)
    struct.pack_into("<4f", rec, 4, 1, 1, 1, 1)          # diffuse
    struct.pack_into("<3f", rec, 20, .9, .9, .9)         # specular
    struct.pack_into("<f", rec, 36, 5.4)                 # shininess
    struct.pack_into("<I", rec, 40, 0)                   # flags
    struct.pack_into("<H", rec, 44, 0)                   # texture slot
    struct.pack_into("<HHH", rec, 46, 0xFFFF, 0xFFFF, 0xFFFF)
    struct.pack_into("<HH", rec, 52, 0xFFFF, 0xFFFF)
    struct.pack_into("<h", rec, 56, -1)                  # no lightmap
    struct.pack_into("<I", rec, 60, 0x40)
    struct.pack_into("<3f", rec, 92, .2, .2, .2)
    struct.pack_into("<I", rec, 0, 104)
    return b"INVO" + struct.pack("<I", 3) + bytes(rec) + struct.pack("<II", 0, 0)


SCM = ("// Flat Test (#564): one dry asphalt material.\r\n"
       "materials 1\r\nmaterial 0 Road\r\nfriction 1.0\r\nrollres 0.0\r\n")


def tile_node(x0, z0, shade):
    x1, z1 = x0 + TILE, z0 + TILE
    corners = [(x0, z0), (x1, z0), (x1, z1), (x0, z1)]
    poly = struct.pack("<IIIII", 1, 1, 0, 4, 2)
    for x, z in corners:
        poly += struct.pack("<3f3fII2f2f2f", x, 0, z, 0, 1, 0, shade, 0,
                            x / GRID, z / GRID, x / GRID, z / GRID, 0, 0)
    # (b - a) x (c - a) points up, as on the stock grounds.
    tris = [(0, 3, 2), (0, 2, 1)]
    for t in tris:
        poly += struct.pack("<3I", *t)
    phys = struct.pack("<I", 2)
    for a, b, c in tris:
        phys += struct.pack("<4I3f", 0, a, b, c, 0, 1, 0)
    phys += struct.pack("<I", 4) + b"".join(struct.pack("<3f", x, 0, z) for x, z in corners)
    body = struct.pack("<II", 0, 0)
    body += b"POLY" + struct.pack("<I", len(poly)) + poly
    body += b"PHYS" + struct.pack("<I", len(phys)) + phys
    return body


def bbox(cx, cy, cz, hx, hy, hz):
    return struct.pack("<12f", cx, cy, cz, hx, hy, hz, 0, 0, 0, 0, 0, 0)


def build_rpk():
    n = int(2 * HALF / TILE)
    tiles = []
    for i in range(n):
        for j in range(n):
            x0, z0 = -HALF + i * TILE, -HALF + j * TILE
            shade = 0xFFFFFFFF if (i + j) % 2 == 0 else 0xFFD0D0D0
            tiles.append((x0, z0, tile_node(x0, z0, shade)))
    rsd = (f"gametype 0x00010035\r\nparams 0x00000004,0,0,0,0,0,0,{DIR}\\Meshes\\Ground.SCM\r\n").encode()
    child = 23 + 48
    root_size = 8 + child * len(tiles) + 8 + len(rsd)

    texts = [
        # (super, id, typeof, flags, alias, payload)
        (0x10007, 0x2, 5, 4, "Ground", f"sourcefile {DIR}\\Meshes\\Ground.SCY\r\n"),
        (0x10008, 0x3, 7, 4, "Texture", f"sourcefile {DIR}\\Textures\\Flat_Test_Grid.dds\r\n"),
        (0x10003, 0x4, 14, 0, "Render", "mesh 0x00000002\r\ntexture 0x00000003\r\n"),
        (0x10008, 0x5, 7, 4, "Image", f"sourcefile {DIR}\\Textures\\Flat_Test_Image.png\r\n"),
        (0x20ABC, 0x6, 8, 0, "Script", f"script {DIR}\\Scripts\\Flat_Test_Track.class\r\n"),
    ]
    deps = [(0x10000, "system.rpk"), (0x20000, "MW_Mod.rpk")]
    table = 23 + len("Ground") + 1 + 48 + sum(23 + len(t[4]) + 1 for t in texts)
    start = 16 + 64 * len(deps) + 16 + table

    # Payloads: the root node, the tiles, then the text resources.
    offset = start + root_size
    root = struct.pack("<II", 0, len(tiles))
    leaves = b""
    for k, (x0, z0, body) in enumerate(tiles):
        root += struct.pack("<IIBBfIIB", 0x1, 0x100 + k, 1, 1, 0.0, offset + len(leaves), len(body), 0)
        root += bbox(x0 + TILE / 2, 0, z0 + TILE / 2, TILE / 2, .5, TILE / 2)
        leaves += body
    root += b"RSD\0" + struct.pack("<I", len(rsd)) + rsd
    assert len(root) == root_size
    payloads = root + leaves
    entries = struct.pack("<IIBBfIIB", 0x10004, 0x1, 1, 0x11, 2.0, start, root_size, 7) + b"Ground\0"
    entries += bbox(0, 0, 0, HALF, 1, HALF)
    for sup, rid, typeof, flags, alias, text in texts:
        data = text.encode()
        entries += struct.pack("<IIBBfIIB", sup, rid, typeof, flags, 1.0, start + len(payloads),
                               len(data), len(alias) + 1) + alias.encode() + b"\0"
        payloads += data
    assert len(entries) == table
    header = b"RPAK" + struct.pack("<III", 0x200, len(deps), 0)
    for did, path in deps:
        header += struct.pack("<I56sI", did, path.encode(), 0)
    count = 1 + len(texts)
    header += struct.pack("<IIII", table, count, 1, count - 1)
    return header + entries + payloads


TRACK = r'''package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.render.*;
import java.render.osd.*;
import java.sound.*;

// Flat Test (#564): an endless-looking flat asphalt plane for handling tests,
// generated by scripts/gen_flat_map.py. 2 km square, a 10 m grid.
public class Flat_Test_Track extends Track
{
	final static String MapName = "Flat Test";
	final static String MapDescription = "A 2 km square of flat dry asphalt with a 10 m grid and nothing on it: steady circles, slaloms and lane changes without walls.";
	final static String MapAuthor = "Author: OpenSLRR";
	final static ResourceRef MapImage = new ResourceRef(Maps.Addon_Maps.Flat_Test:0x00000005r);
	final static float TS_Version = 1.0;

	public Flat_Test_Track()
	{
		posStart = new Vector3( 0.0, 0.5, 0.0 );
		oriStart = new Ypr( 0.0, 0.0, 0.0 );

		map = new GroundRef( Maps.Addon_Maps.Flat_Test:0x00000001r );
		nav = new Navigator( -5.317-2.64, -15.996, 2.64, maps.test_track.smallmap:0x00000001r, maps.test_track.smallmap:0x00000002r, maps.test_track.smallmap:0x00000005r, 6, 8, 10 );
	}

	public void StartMap()
	{
		GameLogic.changeActiveSection( new Flat_Test_Track() );
	}

	public void enter( GameState prev_state )
	{
		Frontend.loadingScreen.show();
		GfxEngine.flush();

		super.enter( prev_state );
	}

	public void exit( GameState next_state )
	{
		super.exit( next_state );
	}
}
'''


def main(root):
    base = os.path.join(root, "maps", "Addon_Maps")
    folder = os.path.join(base, NAME)
    for sub in ("Meshes", "Textures", os.path.join("Scripts", "src")):
        os.makedirs(os.path.join(folder, sub), exist_ok=True)
    open(os.path.join(folder, "Meshes", "Ground.SCY"), "wb").write(scy())
    open(os.path.join(folder, "Meshes", "Ground.SCM"), "wb").write(SCM.encode())
    write_dds(os.path.join(folder, "Textures", "Flat_Test_Grid.dds"), grid_texture())
    write_png(os.path.join(folder, "Textures", "Flat_Test_Image.png"), image_texture())
    open(os.path.join(folder, "Scripts", "src", "Flat_Test_Track.java"), "w", newline="\r\n").write(TRACK)
    data = build_rpk()
    open(os.path.join(base, NAME + ".rpk"), "wb").write(data)
    print(f"{NAME}.rpk {len(data)} bytes")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
