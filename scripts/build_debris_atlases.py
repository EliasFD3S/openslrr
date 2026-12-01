"""Builds the tyre debris sprite atlases (#568): procedural, no source art.

Usage: python scripts/build_debris_atlases.py <output folder>

Writes grass_debris.png, gravel_debris.png, sand_debris.png,
snow_debris.png and glass_shards.png: 1024 x 1024 RGBA, a 4 x 4 grid of 256 px tiles, each tile
one sprite centred in it (drawn at twice the size, then filtered down).
particles.rpk names them (scripts/build_patch_rpks.py) and the debris cfgs
pick them with `atlas <alias> 4 4` (fs_particle.sc mode 8 draws one tile
per particle, turned with it).
- grass: clippings (bundles of blades), single blades, turf clods with
  blades and roots, soil crumbs;
- gravel: single stones of several rocks, and small groups;
- sand: wet clumps, clumps with loose grains, sprays of grains;
- snow: chunks, crumbly lumps and powder;
- glass (#577): broken glass, white so a cfg or a spawn can tint it
  (clear for windows, red or amber for lights): angular shards with bright
  edges, cubes of tempered glass and small groups of them.
"""
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

TILE = 256
BIG = TILE * 2  # drawn at twice the size


def smooth_noise(rng, size, scale):
    """Value noise in 0..1, `scale` pixels per cell."""
    cells = max(2, int(size / scale) + 2)
    grid = rng.random((cells, cells))
    ys, xs = np.mgrid[0:size, 0:size] / scale
    x0, y0 = xs.astype(int), ys.astype(int)
    fx, fy = xs - x0, ys - y0
    fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    a, b = grid[y0, x0], grid[y0, x0 + 1]
    c, d = grid[y0 + 1, x0], grid[y0 + 1, x0 + 1]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


def fbm(rng, size, scale, octaves=3):
    total, weight, amp = np.zeros((size, size)), 0, 1.0
    for _ in range(octaves):
        total += amp * smooth_noise(rng, size, scale)
        weight += amp
        amp *= .5
        scale = max(2, scale / 2)
    return total / weight


def blob_mask(rng, size, cx, cy, radius, roughness=.18, harmonics=6, angular=0):
    """An irregular blob: a radius that wanders round the centre (or, with
    `angular` corners, a jittered polygon). Returns the mask (0..1) and a
    height field (1 at the centre, 0 at the rim) for shading."""
    ys, xs = np.mgrid[0:size, 0:size]
    dx, dy = xs - cx, ys - cy
    theta = np.arctan2(dy, dx)
    dist = np.hypot(dx, dy)
    if angular:
        corners = sorted(rng.random(angular) * 2 * math.pi)
        radii = radius * (1 + (rng.random(angular) - .5) * 2 * roughness)
        # Distance to the polygon edge along each direction.
        edge = np.full(theta.shape, radius, dtype=float)
        pts = [(math.cos(a) * r, math.sin(a) * r) for a, r in zip(corners, radii)]
        for k in range(angular):
            (x1, y1), (x2, y2) = pts[k], pts[(k + 1) % angular]
            a1, a2 = corners[k], corners[(k + 1) % angular] + (2 * math.pi if k == angular - 1 else 0)
            t = np.mod(theta - a1, 2 * math.pi)
            inside = t <= (a2 - a1)
            # Ray from the centre at theta against segment (p1, p2).
            ux, uy = np.cos(theta), np.sin(theta)
            ex, ey = x2 - x1, y2 - y1
            den = ux * ey - uy * ex
            den = np.where(np.abs(den) < 1e-6, 1e-6, den)
            s = (x1 * ey - y1 * ex) / den
            edge = np.where(inside, s, edge)
    else:
        edge = np.full(theta.shape, radius, dtype=float)
        for k in range(2, 2 + harmonics):
            edge += radius * roughness / (k - 1) * rng.uniform(-1, 1) * np.sin(k * theta + rng.uniform(0, 6.3))
    rel = dist / np.maximum(edge, 1e-3)
    mask = np.clip((1 - rel) * edge / 2.0, 0, 1)  # about 2 px of soft rim
    height = np.sqrt(np.clip(1 - rel * rel, 0, 1))
    return mask, height


def shade(height, light=(-.6, -.7)):
    """Fake lambert from the height field's gradient, light from the top left."""
    gy, gx = np.gradient(height * 40)
    nx, ny, nz = -gx, -gy, np.ones_like(height)
    length = np.sqrt(nx * nx + ny * ny + nz * nz)
    lx, ly = light
    lz = .6
    ll = math.sqrt(lx * lx + ly * ly + lz * lz)
    return np.clip((nx * lx + ny * ly + nz * lz) / (length * ll), 0, 1)


def compose(layers, size=BIG):
    """Layers of (rgb array HxWx3 in 0..1, alpha HxW): over, back to front."""
    rgb = np.zeros((size, size, 3))
    alpha = np.zeros((size, size))
    for colour, a in layers:
        a = np.clip(a, 0, 1)
        rgb = colour * a[..., None] + rgb * (1 - a[..., None])
        alpha = a + alpha * (1 - a)
    return rgb, alpha


def to_tile(rgb, alpha):
    data = np.dstack([np.clip(rgb, 0, 1) * 255, np.clip(alpha, 0, 1) * 255]).astype(np.uint8)
    return Image.fromarray(data, "RGBA").resize((TILE, TILE), Image.LANCZOS)


# --- grass ------------------------------------------------------------------
def blade_layer(rng, size, base, angle, length, width, green):
    """One tapered, slightly curved blade from `base` along `angle`."""
    img = Image.new("L", (size, size), 0)
    draw = ImageDraw.Draw(img)
    bend = rng.uniform(-.5, .5)
    steps = 16
    left, right, mid = [], [], []
    for i in range(steps + 1):
        t = i / steps
        a = angle + bend * t * t
        x = base[0] + math.cos(angle) * length * t + math.cos(a + math.pi / 2) * bend * length * .15 * t * t
        y = base[1] + math.sin(angle) * length * t + math.sin(a + math.pi / 2) * bend * length * .15 * t * t
        w = width * (1 - t) ** .7 * .5 + .4
        nx, ny = math.cos(a + math.pi / 2), math.sin(a + math.pi / 2)
        left.append((x + nx * w, y + ny * w))
        right.append((x - nx * w, y - ny * w))
        mid.append((x, y))
    draw.polygon(left + right[::-1], fill=255)
    mask = np.asarray(img, dtype=float) / 255
    rib = Image.new("L", (size, size), 0)
    ImageDraw.Draw(rib).line(mid, fill=255, width=max(1, int(width * .25)))
    rib = np.asarray(rib.filter(ImageFilter.GaussianBlur(1)), dtype=float) / 255
    tone = np.ones((size, size, 3)) * np.array(green)
    tone = tone * (.82 + .3 * rib[..., None])
    return tone, mask


def greens(rng):
    base = np.array([rng.uniform(.22, .36), rng.uniform(.42, .6), rng.uniform(.12, .22)])
    if rng.random() < .25:  # a dry, yellowing one
        base = np.array([rng.uniform(.5, .62), rng.uniform(.52, .6), rng.uniform(.2, .28)])
    return base


def clipping(rng, blades):
    layers = []
    c = BIG / 2
    main = rng.uniform(0, 2 * math.pi)
    for _ in range(blades):
        angle = main + rng.uniform(-.6, .6)
        length = rng.uniform(.6, .9) * BIG
        base = (c - math.cos(angle) * length * .5 + rng.uniform(-30, 30),
                c - math.sin(angle) * length * .5 + rng.uniform(-30, 30))
        layers.append(blade_layer(rng, BIG, base, angle, length, rng.uniform(22, 38), greens(rng)))
    return compose(layers)


def turf(rng):
    c = BIG / 2
    r = rng.uniform(.26, .36) * BIG
    mask, height = blob_mask(rng, BIG, c, c + 20, r, roughness=.3)
    noise = fbm(rng, BIG, 30)
    soil = np.array([.34, .24, .15]) * (.75 + .5 * noise[..., None])
    speck = (rng.random((BIG, BIG)) < .01)[..., None] * .25
    light = .55 + .6 * shade(height)
    soil = (soil + speck) * light[..., None]
    layers = []
    # Roots hanging from the bottom.
    roots = Image.new("L", (BIG, BIG), 0)
    rd = ImageDraw.Draw(roots)
    for _ in range(rng.integers(3, 7)):
        x = c + rng.uniform(-r * .6, r * .6)
        y = c + 20 + r * .6
        pts = [(x, y)]
        for _ in range(5):
            x += rng.uniform(-14, 14)
            y += rng.uniform(10, 22)
            pts.append((x, y))
        rd.line(pts, fill=255, width=3)
    layers.append((np.ones((BIG, BIG, 3)) * np.array([.62, .54, .4]), np.asarray(roots, dtype=float) / 255 * .9))
    layers.append((soil, mask))
    for _ in range(rng.integers(5, 11)):
        angle = -math.pi / 2 + rng.uniform(-.9, .9)
        base = (c + rng.uniform(-r * .7, r * .7), c + 20 - r * rng.uniform(.2, .6))
        layers.append(blade_layer(rng, BIG, base, angle, rng.uniform(.25, .5) * BIG * .5,
                                  rng.uniform(12, 20), greens(rng)))
    return compose(layers)


def crumbs(rng, soil=(.32, .23, .15), count=(4, 9), size=(.07, .16)):
    layers = []
    for _ in range(rng.integers(*count)):
        cx, cy = rng.uniform(.25, .75) * BIG, rng.uniform(.25, .75) * BIG
        mask, height = blob_mask(rng, BIG, cx, cy, rng.uniform(*size) * BIG, roughness=.35)
        noise = fbm(rng, BIG, 16)
        colour = np.array(soil) * (.7 + .5 * noise[..., None]) * (.5 + .7 * shade(height))[..., None]
        layers.append((colour, mask))
    return compose(layers)


def grass_atlas(rng):
    tiles = []
    for k in range(6):
        tiles.append(clipping(rng, int(rng.integers(3, 8))))
    for k in range(4):
        tiles.append(clipping(rng, int(rng.integers(1, 3))))
    for k in range(4):
        tiles.append(turf(rng))
    for k in range(2):
        tiles.append(crumbs(rng))
    return tiles


# --- gravel -----------------------------------------------------------------
ROCKS = [(.52, .52, .5), (.44, .4, .35), (.6, .57, .5), (.32, .31, .3), (.55, .48, .4), (.47, .47, .5)]


def stone(rng, cx, cy, radius, rock):
    """A rock: a jittered polygon (its corners round the centre), its height
    the mask blurred, so the faces bevel towards the edge."""
    corners = int(rng.integers(6, 11))
    angles = np.sort(rng.random(corners)) * 2 * math.pi
    pts = [(cx + math.cos(a) * radius * rng.uniform(.7, 1.05), cy + math.sin(a) * radius * rng.uniform(.7, 1.05))
           for a in angles]
    img = Image.new("L", (BIG, BIG), 0)
    ImageDraw.Draw(img).polygon(pts, fill=255)
    mask = np.asarray(img.filter(ImageFilter.GaussianBlur(1.2)), dtype=float) / 255
    height = np.asarray(img.filter(ImageFilter.GaussianBlur(radius * .3)), dtype=float) / 255
    height = np.clip(height * 1.4, 0, 1) ** .7
    noise = fbm(rng, BIG, radius * .3)
    fine = rng.random((BIG, BIG))
    colour = np.array(rock) * (.8 + .35 * noise[..., None] + .12 * (fine[..., None] - .5))
    light = .35 + .85 * shade(height)
    spec = np.clip(shade(height, (-.4, -.5)) - .85, 0, 1) * 2
    colour = colour * light[..., None] + spec[..., None] * .25
    return colour, mask


def gravel_atlas(rng):
    tiles = []
    for k in range(12):
        tiles.append(compose([stone(rng, BIG / 2, BIG / 2, rng.uniform(.3, .42) * BIG,
                                    ROCKS[int(rng.integers(len(ROCKS)))])]))
    for k in range(4):
        layers = []
        for _ in range(rng.integers(3, 6)):
            layers.append(stone(rng, rng.uniform(.3, .7) * BIG, rng.uniform(.3, .7) * BIG,
                                rng.uniform(.1, .18) * BIG, ROCKS[int(rng.integers(len(ROCKS)))]))
        tiles.append(compose(layers))
    return tiles


# --- sand -------------------------------------------------------------------
SAND = (.74, .63, .44)


def grains(rng, count, spread, centre=(BIG / 2, BIG / 2), stretch=1.0, angle=0.0, colour=SAND):
    img = np.zeros((BIG, BIG))
    tone = np.zeros((BIG, BIG, 3))
    ca, sa = math.cos(angle), math.sin(angle)
    for _ in range(count):
        u, v = rng.normal(0, spread) * stretch, rng.normal(0, spread)
        x, y = centre[0] + u * ca - v * sa, centre[1] + u * sa + v * ca
        r = rng.uniform(1.5, 4.5)
        x0, x1 = int(max(0, x - r - 2)), int(min(BIG, x + r + 3))
        y0, y1 = int(max(0, y - r - 2)), int(min(BIG, y + r + 3))
        if x1 <= x0 or y1 <= y0:
            continue
        ys, xs = np.mgrid[y0:y1, x0:x1]
        d = np.hypot(xs - x, ys - y)
        a = np.clip(r + .5 - d, 0, 1)
        shadeg = np.clip(1 - (xs - x + ys - y) / (2 * r + 1e-3) * .4, .6, 1.2)
        c = np.array(colour) * rng.uniform(.8, 1.15)
        img[y0:y1, x0:x1] = np.maximum(img[y0:y1, x0:x1], a)
        tone[y0:y1, x0:x1] = np.where(a[..., None] > 0, c * shadeg[..., None], tone[y0:y1, x0:x1])
    return tone, img


def sand_clump(rng, loose):
    c = BIG / 2
    mask, height = blob_mask(rng, BIG, c, c, rng.uniform(.18, .3) * BIG, roughness=.35)
    noise = fbm(rng, BIG, 10)
    fine = rng.random((BIG, BIG))
    colour = np.array(SAND) * .85 * (.8 + .3 * noise[..., None] + .25 * (fine[..., None] - .5))
    colour = colour * (.5 + .7 * shade(height))[..., None]
    layers = []
    if loose:
        layers.append(grains(rng, loose, BIG * .16))
    layers.append((colour, mask * (.75 + .25 * (fine > .3))))
    return compose(layers)


def sand_atlas(rng):
    tiles = []
    for k in range(5):
        tiles.append(sand_clump(rng, 0))
    for k in range(5):
        tiles.append(sand_clump(rng, int(rng.integers(40, 90))))
    for k in range(6):
        tiles.append(compose([grains(rng, int(rng.integers(90, 180)), BIG * .08,
                                     stretch=rng.uniform(1.5, 3), angle=rng.uniform(0, math.pi))]))
    return tiles


# --- snow -------------------------------------------------------------------
def snow_chunk(rng, radius, rough=.3, centre=None):
    cx, cy = centre or (BIG / 2, BIG / 2)
    mask, height = blob_mask(rng, BIG, cx, cy, radius, roughness=rough)
    noise = fbm(rng, BIG, radius * .25)
    light = shade(height)
    lit = np.array([.97, .98, 1.0])
    shadowed = np.array([.62, .7, .82])
    colour = shadowed + (lit - shadowed) * np.clip(light * 1.2 - .1 + (noise - .5) * .3, 0, 1)[..., None]
    sparkle = (rng.random((BIG, BIG)) < .0025) * mask
    colour = np.minimum(1, colour + sparkle[..., None] * .4)
    holes = fbm(rng, BIG, radius * .18)
    # Crumbly only near the rim: the core stays solid.
    return colour, mask * np.clip((holes - .32) * 5 + height * 2.5, 0, 1)


def snow_atlas(rng):
    tiles = []
    for k in range(6):
        tiles.append(compose([snow_chunk(rng, rng.uniform(.26, .4) * BIG)]))
    for k in range(5):
        layers = [snow_chunk(rng, rng.uniform(.08, .16) * BIG, .4,
                             (rng.uniform(.3, .7) * BIG, rng.uniform(.3, .7) * BIG))
                  for _ in range(rng.integers(3, 7))]
        tiles.append(compose(layers))
    for k in range(5):
        tone, a = grains(rng, int(rng.integers(120, 220)), BIG * .11, colour=(.92, .95, 1.0))
        tiles.append(compose([(tone, a * .9)]))
    return tiles


# --- glass ------------------------------------------------------------------
def shard_polygon(rng, cx, cy, radius, corners, stretch):
    angle = rng.uniform(0, math.pi)
    turns = np.sort(rng.uniform(0, 2 * math.pi, corners))
    points = []
    for t in turns:
        r = radius * rng.uniform(.55, 1.0)
        x, y = math.cos(t) * r * stretch, math.sin(t) * r
        points.append((cx + x * math.cos(angle) - y * math.sin(angle),
                       cy + x * math.sin(angle) + y * math.cos(angle)))
    return points


def glass_piece(layer, edge, points, rng):
    """One piece: a faint pane with a sheen across it and bright edges."""
    mask = Image.new("L", (BIG, BIG), 0)
    ImageDraw.Draw(mask).polygon(points, fill=255)
    outline = Image.new("L", (BIG, BIG), 0)
    ImageDraw.Draw(outline).line(points + [points[0]], fill=255, width=int(rng.integers(3, 6)))
    area = np.asarray(mask, float) / 255
    rim = np.asarray(outline, float) / 255 * area
    xs = np.linspace(0, 1, BIG)
    sheen_angle = rng.uniform(0, math.pi)
    gx, gy = np.meshgrid(xs, xs)
    band = np.cos((gx * math.cos(sheen_angle) + gy * math.sin(sheen_angle)) * rng.uniform(8, 16)
                  + rng.uniform(0, 6)) * .5 + .5
    layer[:] = np.maximum(layer, area * (.28 + .3 * band ** 3))
    edge[:] = np.maximum(edge, rim)


def glass_tile(rng, pieces, radius, corners=(3, 5), stretch=(1.0, 2.2), spread=0.0):
    layer = np.zeros((BIG, BIG))
    edge = np.zeros((BIG, BIG))
    for _ in range(pieces):
        cx = BIG / 2 + rng.uniform(-spread, spread)
        cy = BIG / 2 + rng.uniform(-spread, spread)
        glass_piece(layer, edge, shard_polygon(rng, cx, cy, radius * rng.uniform(.6, 1.0),
                                               int(rng.integers(corners[0], corners[1] + 1)),
                                               rng.uniform(*stretch)), rng)
    tone = np.clip(.82 + .18 * edge, 0, 1)
    rgb = np.dstack([tone * .93, tone * .97, tone])
    return rgb, np.clip(np.maximum(layer, edge * .95), 0, 1)


def glass_atlas(rng):
    tiles = []
    for k in range(6):  # long sharp shards, as from laminated glass or a lens
        tiles.append(glass_tile(rng, 1, BIG * rng.uniform(.3, .42), (3, 4), (1.6, 2.6)))
    for k in range(5):  # chunky pieces
        tiles.append(glass_tile(rng, 1, BIG * rng.uniform(.26, .36), (4, 6), (1.0, 1.4)))
    for k in range(5):  # tempered glass: a few small cubes
        tiles.append(glass_tile(rng, int(rng.integers(3, 7)), BIG * .1, (4, 4), (1.0, 1.3), BIG * .2))
    return tiles


def atlas(tiles, path):
    sheet = Image.new("RGBA", (TILE * 4, TILE * 4), (0, 0, 0, 0))
    for k, (rgb, alpha) in enumerate(tiles[:16]):
        sheet.paste(to_tile(rgb, alpha), ((k % 4) * TILE, (k // 4) * TILE))
    sheet.save(path, optimize=True)
    print(path)


def main(folder):
    os.makedirs(folder, exist_ok=True)
    atlas(grass_atlas(np.random.default_rng(568)), os.path.join(folder, "grass_debris.png"))
    atlas(gravel_atlas(np.random.default_rng(569)), os.path.join(folder, "gravel_debris.png"))
    atlas(sand_atlas(np.random.default_rng(570)), os.path.join(folder, "sand_debris.png"))
    atlas(snow_atlas(np.random.default_rng(571)), os.path.join(folder, "snow_debris.png"))
    atlas(glass_atlas(np.random.default_rng(577)), os.path.join(folder, "glass_shards.png"))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
