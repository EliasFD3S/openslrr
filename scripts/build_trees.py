"""Builds the map trees (#613 follow-up) from EZ-Tree (MIT,
github.com/dgreenheck/ez-tree): SCX v4 meshes and DXT5 textures written over
the stock tree files, so objects.rpk and maps/textures.rpk keep pointing at
them.

Usage:
  node tools/tree_gen/gen.mjs <work>        (needs `npm install` in tools/tree_gen)
  python scripts/build_trees.py <work> <patch root>

Meshes (objects/meshes/...):
  fa_tibi/fa03a.SCX            oak, 3.4 m      Lomb3 + tree04tru
  fa_tibi/fa06a_03.scx / _04   oak / ash, 6.4 m
  fa_tibi/fa12a_03.scx / _04   oak / ash, 10.6 m
  fa03a/lod_fa3.scx, fa06a/lod_fa6.scx, fa12a/lod_fa12.scx   far oak, fa_lod
The near trees keep the stock layout: a leaf section (two-sided alpha cutout,
texture 0) then a bark section (opaque, texture 1). The far meshes have one
texture, fa_lod: an atlas with the oak leaves on the left half and the bark
on the right.

Textures (maps/textures/): Lomb3.dds oak leaves, Lomb4.dds ash leaves,
tree04tru.dds oak bark (Poly Haven bark_brown_02, CC0), fa_lod.dds the far
atlas. Leaf mips keep the alpha-tested coverage of the top level, so distant
crowns do not thin out.

Units: centimetres, like the stock object meshes. Axes: EZ-Tree is
right-handed with Y up; the engine reflects SCX Z on upload,
so Z is negated here to keep the authored winding (the bark is culled).
"""
import json
import os
import struct
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
EZ = os.path.join(HERE, "..", "tools", "tree_gen", "node_modules", "@dgreenheck", "ez-tree", "src", "lib", "assets")

MESHES = {
    "fa03a": "objects/meshes/fa_tibi/fa03a.SCX",
    "fa06a_03": "objects/meshes/fa_tibi/fa06a_03.scx",
    "fa06a_04": "objects/meshes/fa_tibi/fa06a_04.scx",
    "fa12a_03": "objects/meshes/fa_tibi/fa12a_03.scx",
    "fa12a_04": "objects/meshes/fa_tibi/fa12a_04.scx",
    "lod_fa3": "objects/meshes/fa03a/lod_fa3.scx",
    "lod_fa6": "objects/meshes/fa06a/lod_fa6.scx",
    "lod_fa12": "objects/meshes/fa12a/lod_fa12.scx",
}
LEAF_FLAGS = 0xA2000000   # stock leaves: alpha cutout + two-sided
BARK_FLAGS = 0x80000000
VERTEX_FLAGS = 0x3C1      # position, normal, two dwords, uv (40 bytes)


# ---------------------------------------------------------------- SCX v4
def chunk(kind, payload):
    return struct.pack("<II", kind, 8 + len(payload)) + payload


def material(name, flags, texture, scale=(1.0, 1.0), alpha_reference=None):
    props = struct.pack("<I", 0x08000000) + name.encode()[:31].ljust(32, b"\0")
    props += struct.pack("<I", 0) + bytes([255, 255, 255, 255])
    props += struct.pack("<IIIIffff", 0x06000000, texture, 0, 3, scale[0], scale[1], 0.0, 0.0)
    count = 3
    if alpha_reference is not None:
        props += struct.pack("<II", 0x05000000, alpha_reference)
        count += 1
    return struct.pack("<III", 0, flags, count) + props


def vertices(part, uv_map=None):
    p = np.asarray(part["positions"], np.float32).reshape(-1, 3)
    n = np.asarray(part["normals"], np.float32).reshape(-1, 3)
    uv = np.asarray(part["uvs"], np.float32).reshape(-1, 2)
    if uv_map is not None:
        uv = uv_map(uv)
    out = bytearray()
    for i in range(len(p)):
        # SCX object meshes are in centimetres (the stock trees: 604 units high).
        out += struct.pack("<3f3fII2f", p[i, 0] * 100, p[i, 1] * 100, -p[i, 2] * 100,
                           n[i, 0], n[i, 1], -n[i, 2],
                           0xFFFFFFFF, 0, uv[i, 0], 1.0 - uv[i, 1])
    return struct.pack("<II", len(p), VERTEX_FLAGS) + bytes(out)


def indices(part):
    idx = part["indices"]
    if max(idx) > 0xFFFF:
        raise SystemExit("more than 65535 vertices in a section")
    return struct.pack("<I", len(idx)) + struct.pack("<%dH" % len(idx), *idx)


def write_scx(path, sections):
    chunks = []
    for mat, part, uv_map in sections:
        chunks += [(0, mat), (1, b"\0\0\0\0"), (4, vertices(part, uv_map)), (5, indices(part))]
    header = 12 + 8 * len(chunks)
    body, directory, offset = b"", b"", header
    for kind, payload in chunks:
        c = chunk(kind, payload)
        directory += struct.pack("<II", kind, offset)
        body += c
        offset += len(c)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"INVO" + struct.pack("<II", 4, len(chunks)) + directory + body)


# ---------------------------------------------------------------- textures
def rgb565(c):
    c = np.clip(np.round(c), 0, 255).astype(np.uint32)
    return ((c[..., 0] >> 3) << 11) | ((c[..., 1] >> 2) << 5) | (c[..., 2] >> 3)


def unpack565(v):
    r = ((v >> 11) & 31) * 255 / 31
    g = ((v >> 5) & 63) * 255 / 63
    b = (v & 31) * 255 / 31
    return np.stack([r, g, b], -1)


def dxt5(img):
    """img: HxWx4 float 0..255, H and W multiples of 4. A simple range fit."""
    h, w = img.shape[:2]
    blocks = img.reshape(h // 4, 4, w // 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)
    rgb, a = blocks[..., :3], blocks[..., 3]
    # Colour endpoints from the visible texels when there are any.
    vis = (a > 8)[..., None]
    has = vis.any(1)
    lo = np.where(has, np.where(vis, rgb, 1e9).min(1), rgb.min(1))
    hi = np.where(has, np.where(vis, rgb, -1e9).max(1), rgb.max(1))
    c0, c1 = rgb565(hi), rgb565(lo)
    swap = c0 < c1
    c0, c1 = np.where(swap, c1, c0), np.where(swap, c0, c1)
    p0, p1 = unpack565(c0), unpack565(c1)
    pal = np.stack([p0, p1, (2 * p0 + p1) / 3, (p0 + 2 * p1) / 3], 1)
    ci = np.argmin(((rgb[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(-1), -1)
    ci = np.where((c0 == c1)[:, None], 0, ci)
    cbits = (ci.astype(np.uint64) << (2 * np.arange(16, dtype=np.uint64))).sum(1)
    a0 = np.clip(np.round(a.max(1)), 0, 255)
    a1 = np.clip(np.round(a.min(1)), 0, 255)
    apal = np.stack([a0, a1] + [((7 - k) * a0 + k * a1) / 7 for k in range(1, 7)], 1)
    ai = np.argmin(np.abs(a[:, :, None] - apal[:, None, :]), -1)
    ai = np.where((a0 == a1)[:, None], 0, ai)
    abits = (ai.astype(np.uint64) << (3 * np.arange(16, dtype=np.uint64))).sum(1)
    out = np.zeros((len(blocks), 16), np.uint8)
    out[:, 0], out[:, 1] = a0, a1
    for k in range(6):
        out[:, 2 + k] = (abits >> np.uint64(8 * k)) & np.uint64(255)
    out[:, 8] = c0 & 255
    out[:, 9] = c0 >> 8
    out[:, 10] = c1 & 255
    out[:, 11] = c1 >> 8
    for k in range(4):
        out[:, 12 + k] = (cbits >> np.uint64(8 * k)) & np.uint64(255)
    return out.tobytes()


def fill_transparent(img):
    """Gives fully transparent texels the colour of nearby leaves, so filtering
    and the bilinear fetch at a cutout edge do not pull in black."""
    rgb, a = img[..., :3], img[..., 3:] / 255.0
    acc, wsum = rgb * a, a.copy()
    blur_rgb, blur_w = acc.copy(), wsum.copy()
    for _ in range(6):
        blur_rgb = sum(np.roll(np.roll(blur_rgb, dy, 0), dx, 1) for dy in (-1, 0, 1) for dx in (-1, 0, 1)) / 9
        blur_w = sum(np.roll(np.roll(blur_w, dy, 0), dx, 1) for dy in (-1, 0, 1) for dx in (-1, 0, 1)) / 9
    mean = (acc.sum((0, 1)) / max(wsum.sum(), 1e-6))
    fill = np.where(blur_w > 1e-4, blur_rgb / np.maximum(blur_w, 1e-4), mean)
    img = img.copy()
    img[..., :3] = np.where(a > 0.02, rgb, fill)
    return img


def mips(img, cutout):
    levels = [img]
    coverage = (img[..., 3] > 127).mean()
    while min(levels[-1].shape[:2]) > 4:
        prev = levels[-1]
        h, w = prev.shape[0] // 2, prev.shape[1] // 2
        q = prev.reshape(h, 2, w, 2, 4)
        a = q[..., 3].mean((1, 3))
        weight = q[..., 3:4] + 1e-3
        rgb = (q[..., :3] * weight).sum((1, 3)) / weight.sum((1, 3))
        if cutout:
            # Keep the share of texels that pass the 50 % test.
            lo_s, hi_s = 0.25, 8.0
            for _ in range(24):
                s = (lo_s + hi_s) / 2
                if (np.clip(a * s, 0, 255) > 127).mean() < coverage:
                    lo_s = s
                else:
                    hi_s = s
            a = np.clip(a * hi_s, 0, 255)
        levels.append(np.concatenate([rgb, a[..., None]], -1))
    return levels


def write_dds(path, img, cutout):
    levels = mips(img, cutout)
    h, w = img.shape[:2]
    header = bytearray(128)
    header[0:4] = b"DDS "
    struct.pack_into("<IIIIIII", header, 4, 124, 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000, h, w,
                     max(1, w // 4) * max(1, h // 4) * 16, 0, len(levels))
    struct.pack_into("<II4s", header, 76, 32, 0x4, b"DXT5")
    struct.pack_into("<I", header, 108, 0x1000 | 0x8 | 0x400000)
    data = b"".join(dxt5(level) for level in levels)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(bytes(header) + data)


def load(path, size, tint=None):
    img = Image.open(path).convert("RGBA").resize((size, size), Image.LANCZOS)
    arr = np.asarray(img, np.float32)
    if tint is not None:
        arr[..., :3] *= np.asarray(tint, np.float32) / 255.0
    return arr


def tint_of(value):
    return [(value >> 16) & 255, (value >> 8) & 255, value & 255]


# ---------------------------------------------------------------- main
def main(work, patch):
    trees = {name: json.load(open(os.path.join(work, name + ".json"))) for name in MESHES}
    for name, rel in MESHES.items():
        t = trees[name]
        path = os.path.join(patch, *rel.split("/"))
        if t["lod"]:
            # fa_lod atlas: leaves on the left half, bark (one solid spot) right.
            sections = [
                (material("leaves", 0xA2000000, 0, alpha_reference=128), t["leaves"],
                 lambda uv: np.stack([uv[:, 0] * 0.5, uv[:, 1]], 1)),
                (material("bark", BARK_FLAGS, 0), t["branches"],
                 lambda uv: np.tile([[0.75, 0.5]], (len(uv), 1)).astype(np.float32)),
            ]
        else:
            scale = t["barkScale"]
            sections = [
                (material("leaves", LEAF_FLAGS, 0, alpha_reference=128), t["leaves"], None),
                (material("bark", BARK_FLAGS, 1, (scale["x"], scale["y"])), t["branches"], None),
            ]
        write_scx(path, sections)
        print("%-9s %5d tris -> %s" % (name, t["triangles"], rel))

    textures = os.path.join(patch, "maps", "textures")
    oak = fill_transparent(load(os.path.join(EZ, "leaves", "oak_color.png"), 1024, tint_of(14013901)))
    ash = fill_transparent(load(os.path.join(EZ, "leaves", "ash_color.png"), 1024))
    bark = load(os.path.join(EZ, "bark", "oak_color_1k.jpg"), 1024)
    bark[..., 3] = 255
    write_dds(os.path.join(textures, "Lomb3.dds"), oak, True)
    write_dds(os.path.join(textures, "Lomb4.dds"), ash, True)
    write_dds(os.path.join(textures, "tree04tru.dds"), bark, False)
    atlas = np.zeros((512, 512, 4), np.float32)
    atlas[:, :256] = fill_transparent(load(os.path.join(EZ, "leaves", "oak_color.png"), 512, tint_of(14013901)))[:, ::2]
    atlas[:, 256:, :3] = load(os.path.join(EZ, "bark", "oak_color_1k.jpg"), 512)[:, :256, :3]
    atlas[:, 256:, 3] = 255
    write_dds(os.path.join(textures, "fa_lod.dds"), atlas, True)
    print("textures -> maps/textures: Lomb3.dds Lomb4.dds tree04tru.dds fa_lod.dds")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
