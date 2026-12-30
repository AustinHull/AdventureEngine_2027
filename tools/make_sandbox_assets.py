#!/usr/bin/env python3
"""Generates the Sandbox project's sample model and sound.

    python3 tools/make_sandbox_assets.py

Writes models/rocket.glb and audio/chime.wav. The rocket is built to exercise
the importer: several nodes, a mirrored one, two-sided fins, a texture inside
the file, and plain colored materials. Needs Pillow.
"""

import io
import json
import math
import struct
import wave
from pathlib import Path

from PIL import Image, ImageDraw

ASSETS = Path(__file__).resolve().parent.parent / "samples" / "Sandbox" / "assets"


def lathe(profile, sides=24):
    """Spins (radius, y) points around the y axis. Returns positions, normals, uvs, indices."""
    pos, nrm, uv, idx = [], [], [], []
    height = profile[-1][1] - profile[0][1]
    for i, (r, y) in enumerate(profile):
        a, b = profile[max(0, i - 1)], profile[min(len(profile) - 1, i + 1)]
        nr, ny = b[1] - a[1], a[0] - b[0]
        length = math.hypot(nr, ny) or 1.0
        for s in range(sides + 1):
            t = 2 * math.pi * s / sides
            pos.append((r * math.cos(t), y, -r * math.sin(t)))
            nrm.append((nr / length * math.cos(t), ny / length, -nr / length * math.sin(t)))
            uv.append((s / sides, 1 - (y - profile[0][1]) / height))
    for i in range(len(profile) - 1):
        for s in range(sides):
            a = i * (sides + 1) + s
            b = a + sides + 1
            idx += [a, a + 1, b + 1, a, b + 1, b]
    return pos, nrm, uv, idx


def paint():
    img = Image.new("RGB", (128, 128), (235, 235, 240))
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, 127, 34], fill=(214, 56, 56))       # nose
    d.rectangle([0, 100, 127, 108], fill=(214, 56, 56))    # band
    for x in (32, 96):                                     # portholes, front and back
        d.ellipse([x - 9, 50, x + 9, 74], fill=(90, 96, 110))
        d.ellipse([x - 6, 54, x + 6, 70], fill=(120, 200, 235))
    data = io.BytesIO()
    img.save(data, "PNG", optimize=True)
    return data.getvalue()


def rocket():
    blob, views, accessors = bytearray(), [], []

    def view(data):
        while len(blob) % 4:
            blob.append(0)
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)})
        blob.extend(data)
        return len(views) - 1

    def accessor(rows, kind):
        if kind == "SCALAR":
            v = view(struct.pack(f"<{len(rows)}H", *rows))
            accessors.append({"bufferView": v, "componentType": 5123, "count": len(rows), "type": kind})
        else:
            flat = [round(x, 6) for row in rows for x in row]
            v = view(struct.pack(f"<{len(flat)}f", *flat))
            accessors.append({"bufferView": v, "componentType": 5126, "count": len(rows), "type": kind,
                              "min": [min(c) for c in zip(*rows)], "max": [max(c) for c in zip(*rows)]})
        return len(accessors) - 1

    def primitive(geometry, material):
        pos, nrm, uv, idx = geometry
        attributes = {"POSITION": accessor(pos, "VEC3")}
        if nrm:
            attributes["NORMAL"] = accessor(nrm, "VEC3")
        if uv:
            attributes["TEXCOORD_0"] = accessor(uv, "VEC2")
        return {"attributes": attributes, "indices": accessor(idx, "SCALAR"), "material": material}

    body = lathe([(0.26, 0.0), (0.36, 0.35), (0.38, 0.8), (0.34, 1.2), (0.22, 1.6), (0.10, 1.85), (0.0, 1.98)])
    nozzle = lathe([(0.20, -0.16), (0.14, 0.0)])
    fin = ([(0.30, 0.45, 0), (0.30, 0.02, 0), (0.72, -0.22, 0), (0.70, 0.06, 0)], None, None, [0, 1, 2, 0, 2, 3])
    image = view(paint())
    quarter = math.sqrt(0.5)
    gltf = {
        "asset": {"version": "2.0", "generator": "AdventureEngine make_sandbox_assets.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [
            {"name": "Rocket", "mesh": 0, "children": [1, 2, 3, 4]},
            {"name": "Fin right", "mesh": 1},
            {"name": "Fin left", "mesh": 1, "scale": [-1, 1, 1]},
            {"name": "Fin front", "mesh": 1, "rotation": [0, -quarter, 0, quarter]},
            {"name": "Fin back", "mesh": 1, "rotation": [0, quarter, 0, quarter]},
        ],
        "meshes": [{"primitives": [primitive(body, 0), primitive(nozzle, 1)]}, {"primitives": [primitive(fin, 2)]}],
        "materials": [
            {"name": "Paint", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}},
            {"name": "Metal", "doubleSided": True, "pbrMetallicRoughness": {"baseColorFactor": [0.1, 0.1, 0.12, 1]}},
            {"name": "Fins", "doubleSided": True, "pbrMetallicRoughness": {"baseColorFactor": [0.65, 0.04, 0.04, 1]}},
        ],
        "textures": [{"source": 0}],
        "images": [{"bufferView": image, "mimeType": "image/png"}],
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"byteLength": len(blob)}],
    }
    text = json.dumps(gltf, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    blob.extend(b"\0" * (-len(blob) % 4))
    chunks = struct.pack("<I4s", len(text), b"JSON") + text + struct.pack("<I4s", len(blob), b"BIN\0") + bytes(blob)
    return struct.pack("<4sII", b"glTF", 2, 12 + len(chunks)) + chunks


def chime(path, rate=22050):
    samples = []
    for i in range(int(rate * 0.9)):
        t = i / rate
        v = sum(math.sin(2 * math.pi * f * (t - s)) * math.exp(-6 * (t - s)) for f, s in
                ((659.25, 0.0), (987.77, 0.12), (1318.5, 0.24)) if t >= s)
        samples.append(int(max(-1, min(1, v * 0.3)) * 32767))
    with wave.open(str(path), "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(rate)
        f.writeframes(struct.pack(f"<{len(samples)}h", *samples))


if __name__ == "__main__":
    (ASSETS / "models").mkdir(parents=True, exist_ok=True)
    (ASSETS / "audio").mkdir(parents=True, exist_ok=True)
    (ASSETS / "models" / "rocket.glb").write_bytes(rocket())
    chime(ASSETS / "audio" / "chime.wav")
    print("Wrote models/rocket.glb and audio/chime.wav")
