"""Generates "Flat Test", an addon test map (#564, #566).

Usage: python scripts/gen_flat_map.py <output game root>

Writes maps/Addon_Maps/Flat_Test.rpk and maps/Addon_Maps/Flat_Test/
(Meshes/Ground.SCY, Meshes/Ground.SCM, Textures/*.dds|png, Scripts/src/
Flat_Test_Track.java, Flat_Test_TrackScene.java). Compile the track classes afterwards with
compile_game_sources.exe <root> maps/Addon_Maps/Flat_Test/Scripts (in a
whole game copy, docs/scripting/compiler.md).

A 2 km square of flat dry asphalt at height 0 with a 10 m grid (alternate
50 m tiles a shade darker). The car starts at the origin facing -z. On it
(#566):
- ahead: two cone slaloms (18 m and 12 m), a lane change, then a crash zone
  (bins, crates, hydrants, benches, a container wall);
- behind: a 40 m radius skidpad marked with cones;
- east (x 150..350): 200 m squares of grass, gravel, sand and snow, each
  with its grip, rolling drag, tyre particles and mark colour (the dust
  takes the texture's colour, so the snow throws white powder);
- west: kerb platforms of 8, 12 (bevelled 67 degrees, as Valo City's), 15
  and 20 cm, speed bumps, a washboard, a jump ramp and a 15 % hill.

Format (docs/world/notes.md, "A flat test map"; src/resources/rpk_index.cpp
parse_rpak, src/resources/scene_instances.cpp walk_ground_node):
- RPAK 0x200, dependencies system.rpk (0x10000), MW_Mod.rpk (0x20000) and
  objects.rpk (0x30000, the props' types).
- 0x1 Ground (typeof 1, flags 0x11, bbox): the root node, one child node per
  ground tile or obstacle (POLY + PHYS) and one placement child per prop
  (flags 0x21, an RSD `gametype` and `params x,y,z,yaw,pitch,roll`), then an
  RSD naming the native ground, the render 0x4 and the SCM.
- 0x2 the SCY (one material per surface, no geometry), 0x3 and 0x7.. the
  textures, 0x4 the render (mesh 0x2, one texture per SCY slot), 0x5 the
  track selector image, 0x6 the Track script under MW_Mod's MAP_ROOT
  (0x20abc), which GameLogic lists.
"""
import math
import os
import struct
import sys
import zlib

NAME = "Flat_Test"
HALF = 1000.0  # m
TILE = 50.0    # m
DIR = f"maps\\Addon_Maps\\{NAME}"

# --- surfaces ---------------------------------------------------------------
# (name, texture, metres per texture repeat, SCM lines). Particles and marks
# are particles.rpk local ids (0xffff....): 0x102 grass, 0x103 pebbles,
# 0x104 sand, 0x39 the patch's snow (#568); 0x202 the churned-earth mark.
# Rolling drag is the SCM rollres, x 0.05 in the host (ground_surface.cpp).
ROAD, GRASS, GRAVEL, SAND, SNOW, KERB, CONCRETE = range(7)


def noise_texture(base, spread, seed, size=256, stripes=None, joints=None):
    rows = []
    for y in range(size):
        row = []
        for x in range(size):
            seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
            n = (seed >> 16) % (2 * spread + 1) - spread
            r, g, b = base
            if stripes and (x * 2 // size) % 2:
                r, g, b = stripes
            if joints and (x < 2 or y < 2):
                r, g, b = joints
            row.append((max(0, min(255, r + n)), max(0, min(255, g + n)), max(0, min(255, b + n)), 255))
        rows.append(row)
    return rows


def grid_texture(size=256):
    """Asphalt grey with a fine speckle and a white line on two edges: the
    10 m grid once the texture repeats."""
    rows = noise_texture((84, 84, 84), 7, 12345, size)
    for y in range(size):
        for x in range(size):
            if x < 3 or y < 3:
                rows[y][x] = (215, 215, 215, 255)
    return rows


SURFACES = [
    ("Road", "Flat_Test_Grid", grid_texture, 10.0,
     "friction 1.0\r\nrollres 0.0\r\n"),
    ("Grass", "Flat_Test_Grass", lambda: noise_texture((70, 105, 45), 14, 777), 4.0,
     "friction 0.65\r\nrollres 1.6\r\nskid_PS 0xFFFF0102\r\nskid_SM 0xFFFF0202\r\n"
     "skid_SMcolor 0xFF3E4A22\r\n"),
    ("Gravel", "Flat_Test_Gravel", lambda: noise_texture((108, 102, 94), 34, 4242), 4.0,
     "friction 0.7\r\nrollres 0.6\r\nskid_PS 0xFFFF0103\r\nskid_SM 0xFFFF0202\r\n"
     "skid_SMcolor 0xFF5A5650\r\n"),
    ("Sand", "Flat_Test_Sand", lambda: noise_texture((150, 128, 88), 12, 999), 4.0,
     "friction 0.6\r\nrollres 3.0\r\nskid_PS 0xFFFF0104\r\nskid_SM 0xFFFF0202\r\n"
     "skid_SMcolor 0xFF8C7650\r\n"),
    ("Snow", "Flat_Test_Snow", lambda: noise_texture((146, 152, 162), 8, 31337), 4.0,
     "friction 0.35\r\nrollres 1.0\r\nskid_PS 0xFFFF0039\r\nskid_SM 0xFFFF0202\r\n"
     "skid_SMcolor 0xFF6C7482\r\n"),
    ("Kerb", "Flat_Test_Kerb", lambda: noise_texture((170, 28, 28), 6, 55, stripes=(176, 176, 176)), 2.0,
     "friction 0.9\r\nrollres 0.0\r\n"),
    ("Concrete", "Flat_Test_Concrete", lambda: noise_texture((112, 112, 108), 8, 77, joints=(80, 80, 76)), 4.0,
     "friction 0.9\r\nrollres 0.0\r\n"),
]
# Surface squares east of the start: (material, x0, x1, z0, z1), on the 50 m
# tile grid.
PADS = [
    (GRASS, 150, 350, -450, -250),
    (GRAVEL, 150, 350, -200, 0),
    (SAND, 150, 350, 50, 250),
    (SNOW, 150, 350, 300, 500),
]


# --- geometry ---------------------------------------------------------------
class Mesh:
    """One material's triangles: vertices (x, y, z, nx, ny, nz, u, v)."""

    def __init__(self, material):
        self.material = material
        self.verts = []
        self.tris = []

    def quad(self, corners, outward, uv=None):
        """Four corners in order around the face; `outward` the side the face
        looks to. The two triangles are wound so that (b - a) x (c - a)
        points outward, as on the stock grounds."""
        a, b, c, d = corners
        e1 = [b[i] - a[i] for i in range(3)]
        e2 = [c[i] - a[i] for i in range(3)]
        n = [e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]]
        if sum(n[i] * outward[i] for i in range(3)) < 0:
            corners = [a, d, c, b]
            n = [-v for v in n]
        length = math.sqrt(sum(v * v for v in n)) or 1
        n = [v / length for v in n]
        scale = SURFACES[self.material][3]
        base = len(self.verts)
        for k, (x, y, z) in enumerate(corners):
            if uv:
                u, v = uv[k] if corners[0] is a else uv[[0, 3, 2, 1][k]]
            elif abs(n[1]) > .7:
                u, v = x / scale, z / scale
            elif abs(n[0]) > abs(n[2]):
                u, v = z / scale, y / scale
            else:
                u, v = x / scale, y / scale
            self.verts.append((x, y, z, n[0], n[1], n[2], u, v))
        self.tris += [(base, base + 1, base + 2), (base, base + 2, base + 3)]


def tile_mesh(material, x0, z0):
    m = Mesh(material)
    m.quad([(x0, 0, z0), (x0 + TILE, 0, z0), (x0 + TILE, 0, z0 + TILE), (x0, 0, z0 + TILE)], (0, 1, 0))
    return m


def platform(material, x0, x1, z0, z1, h, bevel=0.0):
    """A raised block from z1 (met first, driving towards -z) to z0. `bevel`:
    the horizontal run of a chamfer on both ends' top edges, over the whole
    height (a 67 degree face is 5 cm on a 12 cm kerb)."""
    m = Mesh(material)
    m.quad([(x0, h, z0 + bevel), (x1, h, z0 + bevel), (x1, h, z1 - bevel), (x0, h, z1 - bevel)], (0, 1, 0))
    # entry (+z) and exit (-z) faces, slanted by the bevel
    m.quad([(x0, 0, z1), (x1, 0, z1), (x1, h, z1 - bevel), (x0, h, z1 - bevel)], (0, .3, 1))
    m.quad([(x0, 0, z0), (x1, 0, z0), (x1, h, z0 + bevel), (x0, h, z0 + bevel)], (0, .3, -1))
    for x, s in ((x0, -1), (x1, 1)):
        m.quad([(x, 0, z0), (x, 0, z1), (x, h, z1 - bevel), (x, h, z0 + bevel)], (s, 0, 0))
    return m


def profile_strip(material, x0, x1, z_start, z_end, height_at, step):
    """A strip from z_start down to z_end whose surface follows height_at(z)
    (from 0 at both ends), with side walls."""
    m = Mesh(material)
    n = max(1, int(round(abs(z_start - z_end) / step)))
    zs = [z_start + (z_end - z_start) * i / n for i in range(n + 1)]
    for za, zb in zip(zs, zs[1:]):
        ha, hb = height_at(za), height_at(zb)
        m.quad([(x0, ha, za), (x1, ha, za), (x1, hb, zb), (x0, hb, zb)], (0, 1, 0))
        for x, s in ((x0, -1), (x1, 1)):
            if ha > 1e-3 or hb > 1e-3:
                m.quad([(x, 0, za), (x, 0, zb), (x, hb, zb), (x, ha, za)], (s, 0, 0))
    return m


def bumps(material, x0, x1, z_first, count, spacing, length, height):
    """Speed bumps: a raised cosine `length` long and `height` high, every
    `spacing` metres from z_first towards -z."""
    meshes = []
    for k in range(count):
        zc = z_first - k * spacing
        meshes.append(profile_strip(
            material, x0, x1, zc + length / 2, zc - length / 2,
            lambda z, zc=zc: height * .5 * (1 + math.cos(2 * math.pi * (z - zc) / length)), length / 16))
    return meshes


def washboard(material, x0, x1, z_start, z_end, amplitude, wavelength):
    return profile_strip(
        material, x0, x1, z_start, z_end,
        lambda z: amplitude * .5 * (1 - math.cos(2 * math.pi * (z_start - z) / wavelength)), wavelength / 8)


def ramp(material, x0, x1, z_start, run, height, top):
    """A jump: a slope up `run` metres to `height`, a `top` metre plateau and
    a vertical drop."""
    m = Mesh(material)
    za, zb, zc = z_start, z_start - run, z_start - run - top
    m.quad([(x0, 0, za), (x1, 0, za), (x1, height, zb), (x0, height, zb)], (0, 1, .1))
    m.quad([(x0, height, zb), (x1, height, zb), (x1, height, zc), (x0, height, zc)], (0, 1, 0))
    m.quad([(x0, 0, zc), (x1, 0, zc), (x1, height, zc), (x0, height, zc)], (0, 0, -1))
    for x, s in ((x0, -1), (x1, 1)):
        m.quad([(x, 0, za), (x, height, zb), (x, height, zc), (x, 0, zc)], (s, 0, 0))
    return m


def hill(material, x0, x1, z_start, run, height, top):
    """Up `run` metres at height / run, a `top` metre plateau, down again."""
    m = Mesh(material)
    za, zb, zc, zd = z_start, z_start - run, z_start - run - top, z_start - 2 * run - top
    m.quad([(x0, 0, za), (x1, 0, za), (x1, height, zb), (x0, height, zb)], (0, 1, .1))
    m.quad([(x0, height, zb), (x1, height, zb), (x1, height, zc), (x0, height, zc)], (0, 1, 0))
    m.quad([(x0, height, zc), (x1, height, zc), (x1, 0, zd), (x0, 0, zd)], (0, 1, -.1))
    for x, s in ((x0, -1), (x1, 1)):
        m.quad([(x, 0, za), (x, height, zb), (x, height, zc), (x, 0, zd)], (s, 0, 0))
    return m


def obstacles():
    """The west half's obstacle lanes, each 6 m wide, driven towards -z."""
    out = []
    # Kerb platforms 10 m long every 40 m: 8, 12 (bevelled), 15 and 20 cm.
    for x, h, bevel in ((-160, .08, 0), (-190, .12, .05), (-220, .15, 0), (-250, .20, 0)):
        for k in range(5):
            z1 = -40 - 40 * k
            out.append(platform(KERB, x - 3, x + 3, z1 - 10, z1, h, bevel))
    # Speed bumps (7 cm, 3.6 m long) every 25 m.
    out += bumps(CONCRETE, -283, -277, -40, 8, 25, 3.6, .07)
    # A washboard: 3 cm ripples every 0.8 m over 200 m.
    out.append(washboard(CONCRETE, -313, -307, -40, -240, .03, .8))
    # A jump: 10 m up to 1 m, 4 m plateau, then a drop.
    out.append(ramp(CONCRETE, -355, -345, -60, 10, 1.0, 4))
    # A 15 % hill: 30 m up to 4.5 m, 20 m plateau, 30 m down.
    out.append(hill(CONCRETE, -410, -390, -60, 30, 4.5, 20))
    return out


# --- props ------------------------------------------------------------------
# objects.rpk types (dependency slot 3): (id, half extents for the bbox).
BOLLARD = (0xD3, (.21, .46, .21))    # bolya: 0.9 m post, 4 kg: the cones
BIN = (0x178, (.53, .64, .5))        # kuka_d, 50 kg
BIN_SMALL = (0x179, (.42, .55, .4))  # kuka_e, 50 kg
CRATE = (0x16E, (.35, .46, .25))     # lada_a, 100 kg
CRATE_SMALL = (0x170, (.21, .31, .16))  # lada_c, 50 kg
HYDRANT = (0x161, (.25, .35, .25))   # tuzcsap, 70 kg
BENCH = (0x222, (1.25, .56, .48))    # pad, 10 kg
BARRIER = (0x160, (.37, .63, .42))   # utlezaro
CONTAINER = (0x527, (2.7, 1.35, 1.35))  # kontener, static


def props():
    out = []  # (type, x, y, z, yaw)
    for k in range(15):
        out.append((BOLLARD, 0.0, 0.0, -50.0 - 18 * k, 0.0))   # 18 m slalom
        out.append((BOLLARD, 30.0, 0.0, -50.0 - 12 * k, 0.0))  # 12 m slalom
    # A lane change: a 3 m lane, a 3.5 m sidestep over 25 m, back.
    for z, x in ((-50, 60), (-60, 60), (-70, 60), (-95, 63.5), (-105, 63.5), (-115, 63.5),
                 (-140, 60), (-150, 60), (-160, 60)):
        out.append((BOLLARD, x - 1.6, 0.0, float(z), 0.0))
        out.append((BOLLARD, x + 1.6, 0.0, float(z), 0.0))
    # The skidpad behind the start: 24 cones on a 40 m radius about (0, 100).
    for k in range(24):
        a = 2 * math.pi * k / 24
        out.append((BOLLARD, 40 * math.cos(a), 0.0, 100 + 40 * math.sin(a), 0.0))
    # The crash zone ahead.
    for k in range(8):
        out.append((BIN if k % 2 else BIN_SMALL, -12.0 + 3 * k, 0.0, -470.0, 0.0))
    for i in range(3):
        for j in range(3):
            for level in range(2):
                out.append((CRATE, -20.0 + 0.8 * i, 0.93 * level, -500.0 - 0.6 * j, 0.0))
    for k in range(4):
        out.append((HYDRANT, 10.0 + 4 * k, 0.0, -500.0, 0.0))
    for k in range(3):
        out.append((BENCH, -5.0 + 5 * k, 0.0, -520.0, 0.0))
    for k in range(10):
        out.append((CRATE_SMALL, -15.0 + 3 * k, 0.0, -540.0, 0.0))
    for k in range(6):
        out.append((BARRIER, -9.0 + 3.6 * k, 0.0, -560.0, 0.0))
    for k in range(5):
        out.append((CONTAINER, -11.0 + 5.5 * k, 1.35, -600.0, 0.0))
    return out


# --- files ------------------------------------------------------------------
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


def image_texture():
    rows = []
    colours = [s[2]()[8][8] for s in SURFACES[:5]]
    for y in range(128):
        row = []
        for x in range(256):
            c = colours[min(4, x * 5 // 256)]
            line = x % 32 < 2 or y % 32 < 2
            row.append((215, 215, 215, 255) if line else c)
        rows.append(row)
    return rows


def scy():
    """INVO v3, one 104-byte material per surface without geometry, texture
    slot = its index (the record of Physic_Lab's Ground.SCY material 0)."""
    out = b"INVO" + struct.pack("<I", 3)
    for slot in range(len(SURFACES)):
        rec = bytearray(104)
        struct.pack_into("<I", rec, 0, 104)
        struct.pack_into("<4f", rec, 4, 1, 1, 1, 1)          # diffuse
        struct.pack_into("<3f", rec, 20, .9, .9, .9)         # specular
        struct.pack_into("<f", rec, 36, 5.4)                 # shininess
        struct.pack_into("<I", rec, 40, 0)                   # flags
        struct.pack_into("<H", rec, 44, slot)                # texture slot
        struct.pack_into("<HHH", rec, 46, 0xFFFF, 0xFFFF, 0xFFFF)
        struct.pack_into("<HH", rec, 52, 0xFFFF, 0xFFFF)
        struct.pack_into("<h", rec, 56, -1)                  # no lightmap
        struct.pack_into("<I", rec, 60, 0x40)
        struct.pack_into("<3f", rec, 92, .2, .2, .2)
        out += bytes(rec) + struct.pack("<II", 0, 0)
    return out


def scm():
    # The text form must start with `materials` (ground_surface.cpp
    # parse_ground_materials), so the comment goes last.
    text = f"materials {len(SURFACES)}\r\n"
    for i, s in enumerate(SURFACES):
        text += f"material {i} {s[0]}\r\n{s[4]}"
    return text + "// Flat Test (#564, #566): one material per surface, in SCY order.\r\n"


def mesh_node(mesh, shade=0xFFFFFFFF):
    poly = struct.pack("<IIIII", 1, 1, mesh.material, len(mesh.verts), len(mesh.tris))
    for x, y, z, nx, ny, nz, u, v in mesh.verts:
        poly += struct.pack("<3f3fII2f2f2f", x, y, z, nx, ny, nz, shade, 0, u, v, u, v, 0, 0)
    for t in mesh.tris:
        poly += struct.pack("<3I", *t)
    # PHYS: the same triangles on their own vertex list.
    phys = struct.pack("<I", len(mesh.tris))
    for a, b, c in mesh.tris:
        nx, ny, nz = mesh.verts[a][3:6]
        phys += struct.pack("<4I3f", mesh.material, a, b, c, nx, ny, nz)
    phys += struct.pack("<I", len(mesh.verts)) + b"".join(struct.pack("<3f", *v[:3]) for v in mesh.verts)
    body = struct.pack("<II", 0, 0)
    body += b"POLY" + struct.pack("<I", len(poly)) + poly
    body += b"PHYS" + struct.pack("<I", len(phys)) + phys
    xs = [v[0] for v in mesh.verts]
    ys = [v[1] for v in mesh.verts]
    zs = [v[2] for v in mesh.verts]
    box = ((min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2, (min(zs) + max(zs)) / 2,
           max(.5, (max(xs) - min(xs)) / 2), max(.5, (max(ys) - min(ys)) / 2), max(.5, (max(zs) - min(zs)) / 2))
    return body, box


def placement_node(kind, x, y, z, yaw):
    rsd = f"gametype 0x0003{kind[0]:04X}\r\nparams {x:.3f},{y:.3f},{z:.3f},{yaw:.3f},0.000,0.000\r\n".encode()
    body = struct.pack("<II", 0, 0) + b"RSD\0" + struct.pack("<I", len(rsd)) + rsd
    hx, hy, hz = kind[1]
    return body, (x, y + hy, z, hx, hy, hz)


def bbox(cx, cy, cz, hx, hy, hz):
    return struct.pack("<12f", cx, cy, cz, hx, hy, hz, 0, 0, 0, 0, 0, 0)


def surface_at(x, z):
    for material, x0, x1, z0, z1 in PADS:
        if x0 <= x < x1 and z0 <= z < z1:
            return material
    return ROAD


def build_rpk():
    n = int(2 * HALF / TILE)
    nodes = []  # (flags, body, box)
    for i in range(n):
        for j in range(n):
            x0, z0 = -HALF + i * TILE, -HALF + j * TILE
            material = surface_at(x0 + TILE / 2, z0 + TILE / 2)
            shade = 0xFFFFFFFF if (i + j) % 2 == 0 or material != ROAD else 0xFFD0D0D0
            body, box = mesh_node(tile_mesh(material, x0, z0), shade)
            nodes.append((1, body, box))
    for mesh in obstacles():
        body, box = mesh_node(mesh)
        nodes.append((1, body, box))
    for kind, x, y, z, yaw in props():
        body, box = placement_node(kind, x, y, z, yaw)
        nodes.append((0x21, body, box))

    rsd = (f"gametype 0x00010035\r\nparams 0x00000004,0,0,0,0,0,0,{DIR}\\Meshes\\Ground.SCM\r\n").encode()
    child = 23 + 48
    root_size = 8 + child * len(nodes) + 8 + len(rsd)

    # Textures: the grid at 0x3, the other surfaces from 0x7 on.
    texture_ids = [0x3] + [0x7 + k for k in range(len(SURFACES) - 1)]
    texts = [
        # (super, id, typeof, flags, alias, payload)
        (0x10007, 0x2, 5, 4, "Ground", f"sourcefile {DIR}\\Meshes\\Ground.SCY\r\n"),
        (0x10003, 0x4, 14, 0, "Render",
         "mesh 0x00000002\r\n" + "".join(f"texture 0x{t:08X}\r\n" for t in texture_ids)),
        (0x10008, 0x5, 7, 4, "Image", f"sourcefile {DIR}\\Textures\\Flat_Test_Image.png\r\n"),
        (0x20ABC, 0x6, 8, 0, "Script", f"script {DIR}\\Scripts\\Flat_Test_Track.class\r\n"),
    ]
    for tid, surface in zip(texture_ids, SURFACES):
        texts.append((0x10008, tid, 7, 4, "Texture", f"sourcefile {DIR}\\Textures\\{surface[1]}.dds\r\n"))
    deps = [(0x10000, "system.rpk"), (0x20000, "MW_Mod.rpk"), (0x30000, "objects.rpk")]
    table = 23 + len("Ground") + 1 + 48 + sum(23 + len(t[4]) + 1 for t in texts)
    start = 16 + 64 * len(deps) + 16 + table

    # Payloads: the root node, the child nodes, then the text resources.
    offset = start + root_size
    root = struct.pack("<II", 0, len(nodes))
    leaves = b""
    for k, (flags, body, box) in enumerate(nodes):
        root += struct.pack("<IIBBfIIB", 0x1, 0x100 + k, 1, flags, 0.0, offset + len(leaves), len(body), 0)
        root += bbox(*box)
        leaves += body
    root += b"RSD\0" + struct.pack("<I", len(rsd)) + rsd
    assert len(root) == root_size
    payloads = root + leaves
    entries = struct.pack("<IIBBfIIB", 0x10004, 0x1, 1, 0x11, 2.0, start, root_size, 7) + b"Ground\0"
    entries += bbox(0, 2, 0, HALF, 3, HALF)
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


TRACK_SCENE = r'''package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.render.*;
import java.render.osd.*;
import java.sound.*;

// Flat Test (#564, #566): a test ground generated by scripts/gen_flat_map.py.
// 2 km of flat asphalt with a 10 m grid, cone slaloms, a skidpad, a crash
// zone, grass / gravel / sand / snow squares and obstacle lanes.
//
// The map's scene (#765, docs/world/maps.md): its map entry (the statics the
// track selector shows), the ground, the navigator and the start place. The
// constructor only sets data; the world is created when it is entered.
public class Flat_Test_TrackScene extends Track
{
	final static String MapName = "Flat Test";
	final static String MapDescription = "A 2 km square of flat asphalt with a 10 m grid. Ahead: cone slaloms, a lane change and a crash zone. Behind: a 40 m skidpad. East: grass, gravel, sand and snow. West: kerbs, speed bumps, a washboard, a jump and a hill.";
	final static String MapAuthor = "Author: OpenSLRR";
	final static ResourceRef MapImage = new ResourceRef(Maps.Addon_Maps.Flat_Test:0x00000005r);
	final static float TS_Version = 1.0;

	public Flat_Test_TrackScene()
	{
		posStart = new Vector3( 0.0, 0.5, 0.0 );
		oriStart = new Ypr( 0.0, 0.0, 0.0 );

		map = new GroundRef( Maps.Addon_Maps.Flat_Test:0x00000001r );
		nav = new Navigator( -5.317-2.64, -15.996, 2.64, maps.test_track.smallmap:0x00000001r, maps.test_track.smallmap:0x00000002r, maps.test_track.smallmap:0x00000005r, 6, 8, 10 );
	}
}
'''

TRACK = r'''package java.game;

import java.io.*;
import java.util.*;
import java.util.resource.*;
import java.game.*;
import java.render.*;
import java.render.osd.*;
import java.sound.*;

// Flat Test's logic (#765): free driving, nothing more. The place is
// Flat_Test_TrackScene; the RPK's script entry names this class.
public class Flat_Test_Track extends Flat_Test_TrackScene
{
	public Flat_Test_Track()
	{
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
    open(os.path.join(folder, "Meshes", "Ground.SCM"), "wb").write(scm().encode())
    for surface in SURFACES:
        write_dds(os.path.join(folder, "Textures", surface[1] + ".dds"), surface[2]())
    write_png(os.path.join(folder, "Textures", "Flat_Test_Image.png"), image_texture())
    open(os.path.join(folder, "Scripts", "src", "Flat_Test_Track.java"), "w", newline="\r\n").write(TRACK)
    open(os.path.join(folder, "Scripts", "src", "Flat_Test_TrackScene.java"), "w", newline="\r\n").write(TRACK_SCENE)
    data = build_rpk()
    open(os.path.join(base, NAME + ".rpk"), "wb").write(data)
    print(f"{NAME}.rpk {len(data)} bytes")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
