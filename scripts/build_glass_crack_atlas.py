"""Builds the glass impact atlas (#577): procedural, no source art.

Usage: python scripts/build_glass_crack_atlas.py <output.png>

Writes a 2048 x 1024 RGB image, a 4 x 2 grid of 512 px tiles, each one
impact on laminated glass, white cracks on black (fs_vehicle.sc samples the
red channel as a mask): a chipped white core, 25 to 45 thin radial cracks
that run straight with sudden kinks and branch, mostly short and a few running to the rim, and a
few broken arcs between neighbouring cracks near the centre. Each tile is
drawn at twice the size, then filtered down, and fades out before its edge
so a tile never shows a square border. The patch ships the result as
parts/textures/glass_crack.png.
"""
import math
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

TILE = 512
BIG = TILE * 2
COLS, ROWS = 4, 2


def wander(rng, draw, x, y, angle, length, width, bright, rim, depth=0):
    """One crack from (x, y): a random walk that keeps its heading, thinning
    as it goes, and may branch."""
    walked = 0.0
    cx = cy = BIG / 2
    points = [(x, y)]
    heading = angle
    while walked < length:
        step = rng.uniform(6, 14)
        # Straight runs with sudden kinks, pulled back toward the radial
        # direction: glass does not curl.
        if rng.random() < 0.09:
            angle += rng.choice([-1, 1]) * rng.uniform(0.12, 0.4)
        angle += (heading - angle) * 0.08 + rng.normal(0, 0.012)
        x += math.cos(angle) * step
        y += math.sin(angle) * step
        walked += step
        if math.hypot(x - cx, y - cy) > rim:
            break
        points.append((x, y))
        if depth < 2 and rng.random() < 0.03 * (1 if depth == 0 else 0.5):
            side = 1 if rng.random() < 0.5 else -1
            wander(rng, draw, x, y, angle + side * rng.uniform(0.3, 0.8),
                   (length - walked) * rng.uniform(0.25, 0.6), max(1, width - 1),
                   bright * 0.85, rim, depth + 1)
    for k in range(1, len(points)):
        t = k / max(1, len(points) - 1)
        w = max(1, round(width * (1 - 0.6 * t)))
        b = int(bright * (1 - 0.35 * t))
        draw.line([points[k - 1], points[k]], fill=b, width=w)
    return points


def impact(rng):
    image = Image.new("L", (BIG, BIG), 0)
    draw = ImageDraw.Draw(image)
    cx = cy = BIG / 2
    rim = BIG * 0.47
    count = int(rng.integers(25, 46))
    angles = np.sort(rng.uniform(0, 2 * math.pi, count))
    cracks = []
    for a in angles:
        # Mostly short, a few to the rim.
        length = rim * (0.15 + 0.85 * rng.random() ** 1.4)
        start = rng.uniform(2, 10)
        x, y = cx + math.cos(a) * start, cy + math.sin(a) * start
        cracks.append(wander(rng, draw, x, y, a, length, int(rng.integers(2, 4)),
                             rng.uniform(190, 255), rim))
    # Broken arcs between neighbouring cracks, near the centre.
    for k in range(count):
        a, b = cracks[k], cracks[(k + 1) % count]
        for _ in range(int(rng.integers(1, 4))):
            r = rim * rng.uniform(0.04, 0.4) ** 1.3 / 0.4 ** 0.3
            pa = min(a, key=lambda p: abs(math.hypot(p[0] - cx, p[1] - cy) - r))
            pb = min(b, key=lambda p: abs(math.hypot(p[0] - cx, p[1] - cy) - r))
            if abs(math.hypot(pa[0] - cx, pa[1] - cy) - r) > 12 or \
               abs(math.hypot(pb[0] - cx, pb[1] - cy) - r) > 14 or rng.random() < 0.35:
                continue
            mx, my = (pa[0] + pb[0]) / 2, (pa[1] + pb[1]) / 2
            d = math.hypot(mx - cx, my - cy) or 1
            bow = rng.uniform(0.0, 0.05) * r
            mid = (mx + (mx - cx) / d * bow + rng.normal(0, 2), my + (my - cy) / d * bow + rng.normal(0, 2))
            draw.line([pa, mid, pb], fill=int(rng.uniform(150, 230)), width=int(rng.integers(1, 3)))
    # The chipped core: small splinters and a crushed spot.
    core = BIG * rng.uniform(0.025, 0.045)
    for _ in range(int(rng.integers(60, 120))):
        a = rng.uniform(0, 2 * math.pi)
        r0 = core * rng.random() ** 0.7
        r1 = r0 + rng.uniform(3, 14)
        draw.line([(cx + math.cos(a) * r0, cy + math.sin(a) * r0),
                   (cx + math.cos(a + rng.normal(0, 0.15)) * r1, cy + math.sin(a + rng.normal(0, 0.15)) * r1)],
                  fill=int(rng.uniform(170, 255)), width=int(rng.integers(1, 3)))
    spot = Image.new("L", (BIG, BIG), 0)
    ImageDraw.Draw(spot).ellipse([cx - core * 0.35, cy - core * 0.3, cx + core * 0.35, cy + core * 0.3], fill=230)
    image = Image.fromarray(np.maximum(np.asarray(image), np.asarray(spot.filter(ImageFilter.GaussianBlur(4)))))
    tile = np.asarray(image.resize((TILE, TILE), Image.LANCZOS), float)
    yy, xx = np.mgrid[0:TILE, 0:TILE]
    d = np.hypot(xx - (TILE - 1) / 2, yy - (TILE - 1) / 2) / (TILE / 2)
    tile *= np.clip((0.98 - d) / 0.06, 0, 1)
    return np.clip(tile, 0, 255).astype(np.uint8)


def main(path):
    rng = np.random.default_rng(577)
    sheet = np.zeros((TILE * ROWS, TILE * COLS), np.uint8)
    for k in range(COLS * ROWS):
        sheet[(k // COLS) * TILE:(k // COLS + 1) * TILE, (k % COLS) * TILE:(k % COLS + 1) * TILE] = impact(rng)
    Image.fromarray(sheet).convert("RGB").save(path, optimize=True)
    print(path)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
