#!/usr/bin/env python3
"""Bake a TTF/OTF font into an MSDF atlas the engine can draw text with.

    python3 tools/bake_font.py <font.ttf> <output-prefix> [--size 48] [--pxrange 6]

Writes <output-prefix>.png (the atlas) and <output-prefix>.font (metrics as
plain text, read by ae::Font). Needs Pillow (pip install pillow) and builds
msdf-atlas-gen from tools/font-baker the first time (CMake + a C++ compiler;
it fetches FreeType and msdf-atlas-gen at pinned versions).

What MSDF is: instead of storing each glyph's pixels, the atlas stores the
distance from each texel to the glyph's edge, split over the R, G and B
channels so sharp corners survive. The shader takes the median of the three
and turns distance into coverage, so text stays crisp at any size from one
small texture. `pxrange` is how many atlas pixels the distance spans; larger
values allow bigger outlines and glows but need a bigger atlas.
"""

import argparse
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BAKER_SRC = ROOT / "tools" / "font-baker"
BAKER_BUILD = ROOT / "build" / "font-baker"


def find_or_build_baker() -> Path:
    exe = "msdf-atlas-gen.exe" if sys.platform == "win32" else "msdf-atlas-gen"
    for candidate in BAKER_BUILD.rglob(exe):
        if candidate.is_file():
            return candidate
    print("Building msdf-atlas-gen (first run only)...")
    subprocess.run(["cmake", "-S", str(BAKER_SRC), "-B", str(BAKER_BUILD), "-DCMAKE_BUILD_TYPE=Release"], check=True)
    subprocess.run(["cmake", "--build", str(BAKER_BUILD), "--config", "Release"], check=True)
    for candidate in BAKER_BUILD.rglob(exe):
        if candidate.is_file():
            return candidate
    sys.exit("msdf-atlas-gen was built but not found under " + str(BAKER_BUILD))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("font", type=Path)
    parser.add_argument("output", type=Path, help="output prefix, e.g. assets/fonts/MyFont")
    parser.add_argument("--size", type=float, default=48, help="glyph size in atlas pixels per em")
    parser.add_argument("--pxrange", type=float, default=6, help="distance range in atlas pixels")
    args = parser.parse_args()

    try:
        from PIL import Image
    except ImportError:
        sys.exit("Pillow is required: pip install pillow")

    baker = find_or_build_baker()
    with tempfile.TemporaryDirectory() as tmp:
        bmp = Path(tmp) / "atlas.bmp"
        meta = Path(tmp) / "atlas.json"
        # ASCII 32..126 is msdf-atlas-gen's default character set.
        # -yorigin top: y grows downward, like screen coordinates.
        subprocess.run([str(baker), "-font", str(args.font), "-type", "msdf", "-format", "bmp",
                        "-imageout", str(bmp), "-json", str(meta), "-size", str(args.size),
                        "-pxrange", str(args.pxrange), "-yorigin", "top"], check=True)
        data = json.loads(meta.read_text())
        png = args.output.with_suffix(".png")
        png.parent.mkdir(parents=True, exist_ok=True)
        Image.open(bmp).convert("RGB").save(png, optimize=True)

    atlas = data["atlas"]
    metrics = data["metrics"]
    lines = [
        "# MSDF font baked by tools/bake_font.py from " + args.font.name,
        "# Units: plane bounds and advances are in ems (multiply by the font size in",
        "# pixels); atlas bounds are in atlas pixels. y grows downward, so top < bottom",
        "# and the ascender is negative (above the baseline).",
        f"atlas {png.name} {atlas['width']} {atlas['height']} {atlas['distanceRange']}",
        f"metrics {metrics['lineHeight']} {metrics['ascender']} {metrics['descender']}",
        "# glyph <codepoint> <advance> <plane left top right bottom> <atlas left top right bottom>",
    ]
    for g in data["glyphs"]:
        p = g.get("planeBounds")
        a = g.get("atlasBounds")
        if p is None or a is None:  # no visible shape, e.g. space
            lines.append(f"glyph {g['unicode']} {g['advance']:.6g}")
            continue
        lines.append(f"glyph {g['unicode']} {g['advance']:.6g} "
                     f"{p['left']:.6g} {p['top']:.6g} {p['right']:.6g} {p['bottom']:.6g} "
                     f"{a['left']:.6g} {a['top']:.6g} {a['right']:.6g} {a['bottom']:.6g}")
    for k in data.get("kerning", []):
        lines.append(f"kern {k['unicode1']} {k['unicode2']} {k['advance']:.6g}")
    font_file = args.output.with_suffix(".font")
    font_file.write_text("\n".join(lines) + "\n")
    print(f"Wrote {png} ({atlas['width']}x{atlas['height']}) and {font_file} ({len(data['glyphs'])} glyphs)")


if __name__ == "__main__":
    main()
