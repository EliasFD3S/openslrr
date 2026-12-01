"""Builds the backfire flame atlas (#528) from Kenney's Particle Pack (CC0,
https://kenney.nl/assets/particle-pack): a 1024 x 512 grey mask in 256 px
tiles, row 0 muzzle_01-04, row 1 muzzle_05, fire_01, fire_02, flame_05.
Each tile has its flame's base at the bottom and its tip at the top.

Usage: python scripts/build_flame_atlas.py "<pack>/PNG (Black background)" <output.png>
"""
import sys

from PIL import Image

TILES = ["muzzle_01", "muzzle_02", "muzzle_03", "muzzle_04",
         "muzzle_05", "fire_01", "fire_02", "flame_05"]


def main(source, target):
    atlas = Image.new("L", (1024, 512), 0)
    for i, name in enumerate(TILES):
        tile = Image.open(f"{source}/{name}.png").convert("L").resize((256, 256), Image.LANCZOS)
        atlas.paste(tile, ((i % 4) * 256, (i // 4) * 256))
    atlas.convert("RGB").save(target, optimize=True)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
