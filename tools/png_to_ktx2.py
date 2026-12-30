#!/usr/bin/env python3
"""Convert an image to a KTX2 texture with a full mip chain.

    python3 tools/png_to_ktx2.py input.png output.ktx2 [--format rgba8|bc1] [--linear]

  rgba8  uncompressed, 4 bytes per pixel (default)
  bc1    BC1 block compression, 0.5 bytes per pixel (8x smaller); no alpha.
         Good for opaque color textures on desktop GPUs.
  --linear  store as UNORM instead of sRGB (for normal maps, masks, data)

Needs Pillow (pip install pillow). The engine's KTX2 reader (engine/src/render/
Ktx2.cpp) loads these files. Khronos' `toktx` tool works too,
including its Basis (--encode) and zstd (--zcmp) options.

You rarely need this: the editor imports PNG files to KTX2 by itself. It's for
making a .ktx2 by hand, which the engine then uses exactly as it is.

The BC1 encoder here is deliberately simple (bounding-box endpoints per 4x4
block). It's fine for learning and prototypes; use a production encoder
(toktx, compressonator, bc7enc) for shipping assets.
"""

import argparse
import struct
import sys

from PIL import Image

KTX2_IDENTIFIER = bytes([0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A])

# VkFormat values
VK_FORMAT_R8G8B8A8_UNORM = 37
VK_FORMAT_R8G8B8A8_SRGB = 43
VK_FORMAT_BC1_RGB_UNORM_BLOCK = 131
VK_FORMAT_BC1_RGB_SRGB_BLOCK = 132

# Khronos Data Format Descriptor constants
KHR_DF_MODEL_RGBSDA = 1
KHR_DF_MODEL_BC1A = 128
KHR_DF_PRIMARIES_BT709 = 1
KHR_DF_TRANSFER_LINEAR = 1
KHR_DF_TRANSFER_SRGB = 2
KHR_DF_SAMPLE_LINEAR = 0x10  # channel qualifier: this channel is linear even in an sRGB format


def mip_chain(img):
    """Yield (width, height, RGBA image) for every level down to 1x1."""
    level = img
    while True:
        yield level
        if level.width == 1 and level.height == 1:
            return
        level = level.resize((max(1, level.width // 2), max(1, level.height // 2)), Image.Resampling.BOX)


def to565(r, g, b):
    return ((r * 31 + 127) // 255) << 11 | ((g * 63 + 127) // 255) << 5 | ((b * 31 + 127) // 255)


def from565(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return (r * 255 + 15) // 31, (g * 255 + 31) // 63, (b * 255 + 15) // 31


def encode_bc1(img):
    """BC1 (DXT1) in 4-color mode: two 565 endpoints + 2-bit indices per texel."""
    w, h = img.size
    px = img.load()
    out = bytearray()
    for by in range(0, max(h, 1), 4):
        for bx in range(0, max(w, 1), 4):
            block = [px[min(bx + x, w - 1), min(by + y, h - 1)][:3] for y in range(4) for x in range(4)]
            lo = tuple(min(p[i] for p in block) for i in range(3))
            hi = tuple(max(p[i] for p in block) for i in range(3))
            c0, c1 = to565(*hi), to565(*lo)
            if c0 < c1:
                c0, c1 = c1, c0
            if c0 == c1:
                out += struct.pack("<HHI", c0, c1, 0)
                continue
            e0, e1 = from565(c0), from565(c1)
            palette = [
                e0,
                e1,
                tuple((2 * a + b) // 3 for a, b in zip(e0, e1)),
                tuple((a + 2 * b) // 3 for a, b in zip(e0, e1)),
            ]
            indices = 0
            for i, p in enumerate(block):
                best = min(range(4), key=lambda k: sum((p[c] - palette[k][c]) ** 2 for c in range(3)))
                indices |= best << (2 * i)
            out += struct.pack("<HHI", c0, c1, indices)
    return bytes(out)


def build_dfd(fmt, srgb):
    """Basic Data Format Descriptor (Khronos Data Format spec, section 5)."""
    transfer = KHR_DF_TRANSFER_SRGB if srgb else KHR_DF_TRANSFER_LINEAR
    if fmt == "bc1":
        model, dims, bytes_plane0 = KHR_DF_MODEL_BC1A, (3, 3, 0, 0), 8
        samples = [(0, 63, 0, 0, 0xFFFFFFFF)]  # (bitOffset, bitLength-1, channel, lower, upper)
    else:
        model, dims, bytes_plane0 = KHR_DF_MODEL_RGBSDA, (0, 0, 0, 0), 4
        alpha = 15 | (KHR_DF_SAMPLE_LINEAR if srgb else 0)
        samples = [(0, 7, 0, 0, 255), (8, 7, 1, 0, 255), (16, 7, 2, 0, 255), (24, 7, alpha, 0, 255)]

    block_size = 24 + 16 * len(samples)
    block = struct.pack("<II", 0, 2 | (block_size << 16))  # vendor 0 / type 0; version 2 + block size
    block += struct.pack("<BBBB", model, KHR_DF_PRIMARIES_BT709, transfer, 0)
    block += struct.pack("<BBBB", *dims)
    block += struct.pack("<8B", bytes_plane0, 0, 0, 0, 0, 0, 0, 0)
    for offset, length, channel, lower, upper in samples:
        block += struct.pack("<HBB", offset, length, channel)
        block += struct.pack("<BBBB", 0, 0, 0, 0)  # sample position
        block += struct.pack("<II", lower, upper)
    return struct.pack("<I", 4 + len(block)) + block


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("input")
    parser.add_argument("output")
    parser.add_argument("--format", choices=["rgba8", "bc1"], default="rgba8")
    parser.add_argument("--linear", action="store_true", help="UNORM instead of sRGB")
    args = parser.parse_args()

    img = Image.open(args.input).convert("RGBA")
    srgb = not args.linear
    if args.format == "bc1":
        vk_format = VK_FORMAT_BC1_RGB_SRGB_BLOCK if srgb else VK_FORMAT_BC1_RGB_UNORM_BLOCK
        encode, alignment = encode_bc1, 8
    else:
        vk_format = VK_FORMAT_R8G8B8A8_SRGB if srgb else VK_FORMAT_R8G8B8A8_UNORM
        encode, alignment = (lambda im: im.tobytes()), 4

    levels = [encode(level) for level in mip_chain(img)]
    dfd = build_dfd(args.format, srgb)

    level_count = len(levels)
    header_size = 12 + 68 + 24 * level_count
    dfd_offset = header_size
    data_start = dfd_offset + len(dfd)

    # Level data goes smallest mip first; each level is aligned to the block size.
    offsets = [0] * level_count
    payload = bytearray()
    cursor = data_start
    for i in reversed(range(level_count)):
        pad = (-cursor) % alignment
        payload += b"\0" * pad
        cursor += pad
        offsets[i] = cursor
        payload += levels[i]
        cursor += len(levels[i])

    out = bytearray(KTX2_IDENTIFIER)
    out += struct.pack("<9I", vk_format, 1, img.width, img.height, 0, 0, 1, level_count, 0)
    out += struct.pack("<4I2Q", dfd_offset, len(dfd), 0, 0, 0, 0)
    for i in range(level_count):
        out += struct.pack("<3Q", offsets[i], len(levels[i]), len(levels[i]))
    out += dfd
    out += payload

    with open(args.output, "wb") as f:
        f.write(out)
    print(f"Wrote {args.output}: {img.width}x{img.height}, {level_count} mips, {args.format}"
          f"{' sRGB' if srgb else ''}, {len(out) / 1024:.0f} KiB")


if __name__ == "__main__":
    sys.exit(main())
