"""Builds the sun lens flare atlas (#612) procedurally: a 1024 x 1024 RGB
image on black, drawn additively by LibBgfxBackend::draw_sun_flare. The look
is a warm, soft sun: a golden bloom, broad light beams fanning out of it and
faint pastel/iridescent haze, no hard rings. It keeps the stock Flares.ptx
layout so the same sprite rectangles apply:

- top-left quarter (512 px): the glow, a hot core inside a wide golden bloom;
- top-right quarter: four 512 x 128 beams, one per row, wider away from the
  centre (golden, white, iridescent, pale amber);
- bottom half: eight 256 px ghosts in two rows of four, all soft (pastel
  discs, a faint dot, broad iridescent halos).

Usage: python scripts/build_flare_atlas.py <output.png>
The shipped file is patch/maps/skydome/lensflare/openslrr_flares.png.
"""
import sys

import numpy as np
from PIL import Image

SIZE = 1024
GOLD = np.array([1.0, 0.78, 0.42])
WARM_WHITE = np.array([1.0, 0.93, 0.8])


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def grid(w, h):
    y, x = np.mgrid[0:h, 0:w].astype(np.float64)
    return (x + 0.5 - w / 2) / (w / 2), (y + 0.5 - h / 2) / (h / 2)


def spectrum(t):
    """Soft hue ramp for t in [0, 1], as RGB in [0, 1]."""
    t = np.clip(t, 0.0, 1.0)[..., None]
    k = np.array([0.0, 0.33, 0.67])
    return np.clip(np.abs(((t * 0.85 + k) % 1.0) * 6.0 - 3.0) - 1.0, 0.0, 1.0)


def pastel(t, amount=0.55):
    """A washed-out rainbow: mostly white with a hint of hue."""
    return (1.0 - amount) + amount * spectrum(t)


def glow():
    x, y = grid(512, 512)
    r = np.hypot(x, y)
    core = np.exp(-(r / 0.05) ** 2)
    inner = 0.6 * np.exp(-r / 0.1)
    bloom = 0.35 * np.exp(-(r / 0.45) ** 2)
    fade = 1.0 - smoothstep(0.8, 1.0, r)
    colour = GOLD + (WARM_WHITE - GOLD) * np.clip(core + inner, 0, 1)[..., None]
    i = (core + inner + bloom) * fade
    return np.clip(i[..., None] * colour, 0, 1)


def beam(kind):
    x, y = grid(512, 128)
    ax = np.abs(x)
    fade = 1.0 - smoothstep(0.75, 1.0, ax)
    # Each beam widens with distance, like a shaft of light seen from inside.
    if kind == 0:
        width, reach, gain, colour = 0.1 + 0.22 * ax, 0.7, 0.75, GOLD
    elif kind == 1:
        width, reach, gain, colour = 0.05 + 0.12 * ax, 0.8, 0.65, WARM_WHITE
    elif kind == 2:
        width, reach, gain = 0.12 + 0.24 * ax, 0.6, 0.45
        colour = pastel(ax * 1.2 + 0.1 * y, 0.7)
    else:
        width, reach, gain, colour = 0.07 + 0.18 * ax, 0.9, 0.4, np.array([1.0, 0.86, 0.62])
    # The beam is gone well before the top and bottom of its 128 px row, so
    # the sprite's rectangle never shows (and filtering does not pick up the
    # next row).
    edge = 1.0 - smoothstep(0.55, 0.85, np.abs(y))
    i = gain * np.exp(-ax / reach) * np.exp(-(y / width) ** 2) * fade * edge
    return np.clip(i[..., None] * colour, 0, 1)


def ghost(kind):
    x, y = grid(256, 256)
    r = np.hypot(x, y)

    def disc(radius, softness, tint, strength):
        body = 1.0 - smoothstep(radius - softness, radius, r)
        return (body * strength)[..., None] * np.asarray(tint)

    if kind == 0:
        img = disc(0.7, 0.45, [0.75, 0.88, 1.0], 0.35)
    elif kind == 1:
        img = (0.45 * np.exp(-(r / 0.12) ** 2) + 0.15 * np.exp(-(r / 0.4) ** 2))[..., None] \
            * WARM_WHITE
    elif kind == 2:
        img = disc(0.8, 0.55, [1.0, 0.82, 0.55], 0.35)
    elif kind == 3:
        img = disc(0.65, 0.5, [0.8, 1.0, 0.82], 0.3)
    elif kind == 4:
        img = (0.35 * np.exp(-(r / 0.25) ** 2))[..., None] * np.array([0.95, 0.85, 1.0])
    elif kind == 5:
        img = disc(0.9, 0.6, [1.0, 0.75, 0.8], 0.25)
    elif kind == 6:  # broad iridescent halo
        band = np.exp(-((r - 0.62) / 0.2) ** 2)
        img = (band * 0.4)[..., None] * pastel((r - 0.35) / 0.55, 0.8)
    else:  # wide rainbow haze, like light scattered on the lens coating
        band = np.exp(-((r - 0.55) / 0.3) ** 2)
        img = (band * 0.3)[..., None] * pastel((r - 0.2) / 0.75, 0.9)
    img = img * (1.0 - smoothstep(0.85, 1.0, r))[..., None]
    return np.clip(img, 0, 1)


def main(target):
    atlas = np.zeros((SIZE, SIZE, 3))
    atlas[0:512, 0:512] = glow()
    for k in range(4):
        atlas[k * 128:(k + 1) * 128, 512:1024] = beam(k)
    for i in range(8):
        u, v = (i % 4) * 256, 512 + (i // 4) * 256
        atlas[v:v + 256, u:u + 256] = ghost(i)
    # A gentle gamma so the faint tails survive 8-bit storage.
    out = (np.clip(atlas, 0, 1) ** (1 / 1.4) * 255 + 0.5).astype(np.uint8)
    Image.fromarray(out, "RGB").save(target, optimize=True)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
