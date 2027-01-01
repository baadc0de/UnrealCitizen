"""Generate the pane-space lens and run atlases for the glass master."""

import math
import random
import struct
import zlib


def _png(size, rgba):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    stride = 4 * size
    rows = b"".join(b"\x00" + rgba[i:i + stride] for i in range(0, len(rgba), stride))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def beads_png():
    size, tile_mm = 512, 480
    mm = tile_mm / size
    rng = random.Random(6283)
    rgba = bytearray(4 * size**2)
    groups = []
    area = 0
    while area < size**2 * 0.146:
        # Sample diameters from a distribution with a long tail, then merge smaller lenses into each drop.
        radius = (2.1 + 4.7 * rng.random()**2.5) / mm
        x, y = rng.uniform(0, size), rng.uniform(0, size)
        angle = rng.uniform(0, math.tau)
        count = rng.choices((1, 2, 3), (0.32, 0.53, 0.15))[0]
        lobes = [(0.0, 0.0, radius)]
        for i in range(1, count):
            a = angle + i * 2.4
            lobes.append((math.cos(a) * radius * 0.64, math.sin(a) * radius * 0.64,
                          radius * rng.uniform(0.39, 0.62)))
        extent = radius * 1.27 + 1
        pixels = []
        for iy in range(math.floor(y - extent), math.ceil(y + extent)):
            for ix in range(math.floor(x - extent), math.ceil(x + extent)):
                dx, dy = ix + 0.5 - x, iy + 0.5 - y
                d = -extent
                for lx, ly, r in lobes:
                    lobe = r - math.hypot(dx - lx, dy - ly)
                    join = max(0, 0.66 - abs(d - lobe)) / 0.66
                    d = max(d, lobe) + 0.165 * join**2
                height = min(1, max(0, (d + 0.30) * mm / 1.45))
                if height > 0:
                    offset = 4 * ((iy % size) * size + ix % size)
                    pixels.append((offset, dx, dy, height))
        if any(rgba[i + 2] for i, *_ in pixels):
            continue
        for i, dx, dy, height in pixels:
            rgba[i:i + 3] = bytes((round(height * (127.5 + 127.5 * max(-1, min(1, dx / radius)))),
                                    round(height * (127.5 + 127.5 * max(-1, min(1, dy / radius)))), round(255 * height)))
        weight = sum(pixel[3] for pixel in pixels)
        groups.append((pixels, weight))
        area += weight
    rng.shuffle(groups)
    rank = 0
    for pixels, weight in groups:
        phase = round(254 * (rank + 0.5 * weight) / area)
        for i, _, _, height in pixels:
            rgba[i + 3] = round(phase * height)
        rank += weight
    return _png(size, rgba)


def runs_png():
    rng = random.Random(467)
    return _png(32, rng.randbytes(32 * 32 * 4))
