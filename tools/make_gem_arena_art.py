#!/usr/bin/env python3
"""Draws the Gem Arena sample's pixel art and packs it into an atlas.

    python3 tools/make_gem_arena_art.py [output-dir]

Writes gem_arena.png and gem_arena.atlas (default: samples/GemArena/assets/
textures). Every sprite is drawn here in code, 16x16 pixels, so the game has
no outside art. Needs Pillow.

Each sprite sits in an 18x18 cell: the 16x16 image plus a 1-pixel border
copied from its own edge pixels ("extrusion"). When the GPU samples right at
a sprite's edge, rounding can land on the next texel over; with the border,
that texel is a copy of the edge instead of a piece of the neighbouring
sprite, so no seams or bleeding appear between tiles.
"""

import random
import sys
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
SIZE = 16
CELL = SIZE + 2
COLUMNS = 8

# Palette (RGBA).
CLEAR = (0, 0, 0, 0)
OUTLINE = (24, 20, 37, 255)
STONE_DARK = (58, 56, 77, 255)
STONE = (74, 73, 96, 255)
STONE_LIGHT = (92, 92, 118, 255)
WALL_TOP = (125, 112, 150, 255)
WALL_FACE = (84, 70, 110, 255)
WALL_SHADE = (60, 48, 82, 255)
SKIN = (240, 194, 150, 255)
TUNIC = (64, 140, 210, 255)
TUNIC_DARK = (40, 96, 160, 255)
HAIR = (110, 64, 40, 255)
BOOTS = (70, 46, 34, 255)
SLIME = (120, 210, 90, 255)
SLIME_DARK = (66, 150, 60, 255)
SLIME_LIGHT = (196, 245, 160, 255)
GEM = (255, 70, 140, 255)
GEM_DARK = (180, 30, 100, 255)
GEM_LIGHT = (255, 170, 210, 255)
WHITE = (255, 255, 255, 255)
HEART = (235, 60, 70, 255)
HEART_DARK = (150, 30, 50, 255)
HEART_EMPTY = (70, 60, 80, 255)


def new():
    return Image.new("RGBA", (SIZE, SIZE), CLEAR)


def floor(seed):
    rng = random.Random(seed)
    img = Image.new("RGBA", (SIZE, SIZE), STONE)
    d = ImageDraw.Draw(img)
    # Four slabs with darker grout lines between them.
    d.line([(0, 7), (15, 7)], fill=STONE_DARK)
    d.line([(0, 15), (15, 15)], fill=STONE_DARK)
    offset = 4 if seed % 2 else 10
    d.line([(offset, 0), (offset, 6)], fill=STONE_DARK)
    d.line([((offset + 7) % 16, 8), ((offset + 7) % 16, 14)], fill=STONE_DARK)
    for _ in range(6):  # speckles
        x, y = rng.randrange(16), rng.randrange(16)
        if img.getpixel((x, y)) == STONE:
            img.putpixel((x, y), STONE_LIGHT if rng.random() < 0.6 else STONE_DARK)
    return img


def wall():
    img = Image.new("RGBA", (SIZE, SIZE), WALL_FACE)
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, 15, 5], fill=WALL_TOP)       # top face, lit
    d.line([(0, 6), (15, 6)], fill=OUTLINE)
    d.line([(0, 11), (15, 11)], fill=WALL_SHADE)    # brick rows on the front face
    d.line([(5, 7), (5, 10)], fill=WALL_SHADE)
    d.line([(11, 12), (11, 15)], fill=WALL_SHADE)
    d.line([(0, 15), (15, 15)], fill=OUTLINE)
    return img


def player(facing, frame):
    img = new()
    d = ImageDraw.Draw(img)
    step = 1 if frame else 0
    # Legs and boots, alternating for the walk cycle.
    if facing == "side":
        d.rectangle([5 + step, 12, 7 + step, 14], fill=BOOTS)
        d.rectangle([8 - step, 12, 10 - step, 14], fill=BOOTS)
    else:
        d.rectangle([5, 12 - step, 7, 14 - step], fill=BOOTS)
        d.rectangle([8, 12 - (1 - step), 10, 14 - (1 - step)], fill=BOOTS)
    d.rectangle([4, 7, 11, 12], fill=TUNIC, outline=OUTLINE)   # body
    d.line([(4, 12), (11, 12)], fill=TUNIC_DARK)
    d.rectangle([4, 1, 11, 7], fill=SKIN, outline=OUTLINE)     # head
    if facing == "down":
        d.rectangle([5, 1, 10, 2], fill=HAIR)
        img.putpixel((6, 4), OUTLINE)
        img.putpixel((9, 4), OUTLINE)
    elif facing == "up":
        d.rectangle([5, 1, 10, 6], fill=HAIR)
    else:  # facing right; the game mirrors it for left
        d.rectangle([5, 1, 10, 3], fill=HAIR)
        d.rectangle([5, 3, 6, 5], fill=HAIR)
        img.putpixel((9, 4), OUTLINE)
    return img


def slime(frame):
    img = new()
    d = ImageDraw.Draw(img)
    # Frame 1 is squashed: wider and lower.
    top, left, right = (5, 2, 13) if frame == 0 else (7, 1, 14)
    d.ellipse([left, top, right, 15], fill=SLIME, outline=OUTLINE)
    d.line([(left + 2, 13), (right - 2, 13)], fill=SLIME_DARK)
    d.point([(left + 3, top + 2), (left + 4, top + 2), (left + 3, top + 3)], fill=SLIME_LIGHT)
    eye_y = top + 4
    d.rectangle([6, eye_y, 6, eye_y + 1], fill=OUTLINE)
    d.rectangle([9, eye_y, 9, eye_y + 1], fill=OUTLINE)
    return img


def gem(frame):
    img = new()
    d = ImageDraw.Draw(img)
    diamond = [(8, 2), (13, 7), (8, 14), (3, 7)]
    d.polygon(diamond, fill=GEM, outline=OUTLINE)
    d.polygon([(8, 3), (12, 7), (8, 7)], fill=GEM_LIGHT)
    d.polygon([(8, 7), (12, 7), (8, 13)], fill=GEM_DARK)
    d.line([(4, 7), (12, 7)], fill=GEM_DARK)
    # A glint that travels across the gem over four frames.
    gx, gy = [(5, 5), (7, 4), (9, 5), (10, 8)][frame]
    d.point([(gx, gy), (gx + 1, gy), (gx, gy + 1)], fill=WHITE)
    return img


def heart(full):
    img = new()
    d = ImageDraw.Draw(img)
    color, dark = (HEART, HEART_DARK) if full else (HEART_EMPTY, OUTLINE)
    d.ellipse([2, 3, 8, 9], fill=color)
    d.ellipse([7, 3, 13, 9], fill=color)
    d.polygon([(2, 7), (13, 7), (8, 13)], fill=color)
    d.line([(4, 11), (8, 14), (12, 11)], fill=dark)
    if full:
        d.point([(4, 5), (5, 5), (4, 6)], fill=WHITE)
    return img


def spark():
    img = new()
    d = ImageDraw.Draw(img)
    d.line([(8, 3), (8, 13)], fill=WHITE)
    d.line([(3, 8), (13, 8)], fill=WHITE)
    d.rectangle([7, 7, 9, 9], fill=WHITE)
    return img


def shadow():
    img = new()
    d = ImageDraw.Draw(img)
    d.ellipse([2, 10, 13, 15], fill=(0, 0, 0, 90))
    return img


def white():
    return Image.new("RGBA", (SIZE, SIZE), WHITE)


SPRITES = [
    ("floor_0", floor(1)), ("floor_1", floor(2)), ("floor_2", floor(3)), ("wall", wall()),
    ("player_down_0", player("down", 0)), ("player_down_1", player("down", 1)),
    ("player_up_0", player("up", 0)), ("player_up_1", player("up", 1)),
    ("player_side_0", player("side", 0)), ("player_side_1", player("side", 1)),
    ("slime_0", slime(0)), ("slime_1", slime(1)),
    ("gem_0", gem(0)), ("gem_1", gem(1)), ("gem_2", gem(2)), ("gem_3", gem(3)),
    ("heart_full", heart(True)), ("heart_empty", heart(False)),
    ("spark", spark()), ("shadow", shadow()), ("white", white()),
]


def extrude(img):
    """Returns the image in an 18x18 cell with its edge pixels copied outward."""
    cell = Image.new("RGBA", (CELL, CELL), CLEAR)
    cell.paste(img, (1, 1))
    cell.paste(img.crop((0, 0, SIZE, 1)), (1, 0))            # top row
    cell.paste(img.crop((0, SIZE - 1, SIZE, SIZE)), (1, CELL - 1))
    cell.paste(img.crop((0, 0, 1, SIZE)), (0, 1))            # left column
    cell.paste(img.crop((SIZE - 1, 0, SIZE, SIZE)), (CELL - 1, 1))
    for (sx, sy), (dx, dy) in [((0, 0), (0, 0)), ((SIZE - 1, 0), (CELL - 1, 0)),
                               ((0, SIZE - 1), (0, CELL - 1)), ((SIZE - 1, SIZE - 1), (CELL - 1, CELL - 1))]:
        cell.putpixel((dx, dy), img.getpixel((sx, sy)))      # corners
    return cell


def main():
    out_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "samples" / "GemArena" / "assets" / "textures"
    out_dir.mkdir(parents=True, exist_ok=True)
    rows = (len(SPRITES) + COLUMNS - 1) // COLUMNS
    atlas = Image.new("RGBA", (COLUMNS * CELL, rows * CELL), CLEAR)
    lines = ["# Gem Arena sprites, drawn by tools/make_gem_arena_art.py",
             f"texture gem_arena.png {atlas.width} {atlas.height}"]
    for i, (name, img) in enumerate(SPRITES):
        cx, cy = (i % COLUMNS) * CELL, (i // COLUMNS) * CELL
        atlas.paste(extrude(img), (cx, cy))
        lines.append(f"sprite {name} {cx + 1} {cy + 1} {SIZE} {SIZE}")  # the 16x16 inside the border
    atlas.save(out_dir / "gem_arena.png", optimize=True)
    (out_dir / "gem_arena.atlas").write_text("\n".join(lines) + "\n")
    if len(sys.argv) <= 1:  # one loose sprite, for the Sandbox project's component sample
        gem(0).save(ROOT / "samples" / "Sandbox" / "assets" / "textures" / "gem.png")
    print(f"Wrote {out_dir / 'gem_arena.png'} ({atlas.width}x{atlas.height}, {len(SPRITES)} sprites)")


if __name__ == "__main__":
    main()
