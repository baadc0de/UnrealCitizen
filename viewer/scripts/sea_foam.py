"""Generate the seamless three-channel sea-foam pattern from seeded bubbles."""

import math
import random
import struct
import zlib


def foam_png(side=256):
    rng = random.Random(23184509)
    large = [0.0] * (side * side)
    fine = [0.0] * (side * side)
    streak = [0.0] * (side * side)
    for field, count, minimum, maximum, aspect in (
        (large, 850, 1.5, 23.0, 1.0),
        (fine, 4300, 0.65, 4.1, 1.0),
        (streak, 490, 0.85, 8.6, 3.2),
    ):
        for _ in range(count):
            x, y = rng.uniform(0, side), rng.uniform(0, side)
            radius = minimum * (maximum / minimum) ** (rng.random() ** 2)
            opacity = rng.uniform(0.48, 1.0)
            width = max(0.75, radius * rng.uniform(0.08, 0.19))
            for iy in range(math.floor(y - radius - width), math.ceil(y + radius + width)):
                for ix in range(math.floor(x - aspect * (radius + width)), math.ceil(x + aspect * (radius + width))):
                    distance = math.hypot((ix + 0.5 - x) / aspect, iy + 0.5 - y)
                    film = max(0.0, 1.0 - abs(distance - radius) / width)
                    pixel = (iy % side) * side + ix % side
                    field[pixel] = max(field[pixel], opacity * film)

    channels = (
        [0.22 * a + 0.78 * b for a, b in zip(large, fine)],
        [max(a, 0.38 * b) for a, b in zip(large, fine)],
        [max(a, 0.18 * b) for a, b in zip(streak, fine)],
    )
    return _rank_png(side, channels, rng)


def shore_lace_png(side=512):
    """Make rounded, broken cell walls on a periodic two-metre patch."""
    rng = random.Random(23184538)
    cells = 14
    sites = [(rng.uniform(0.08, 0.92), rng.uniform(0.08, 0.92)) for _ in range(cells * cells)]
    walls, crests = [], []
    for iy in range(side):
        y = (iy + 0.5) / side
        for ix in range(side):
            x = (ix + 0.5) / side
            u = cells * x + 0.22 * math.sin(math.tau * (4 * x + 5 * y)) + 0.13 * math.sin(math.tau * (13 * y - 9 * x))
            v = cells * y + 0.24 * math.sin(math.tau * (6 * x - 3 * y)) + 0.10 * math.sin(math.tau * (11 * x + 13 * y))
            ux, vy = math.floor(u), math.floor(v)
            neighbours = []
            for gy in range(vy - 1, vy + 2):
                for gx in range(ux - 1, ux + 2):
                    sx, sy = sites[(gy % cells) * cells + gx % cells]
                    dx, dy = gx + sx - u, gy + sy - v
                    neighbours.append((dx * dx + dy * dy, dx, dy))
            nearest, ax, ay = min(neighbours)
            edge = min((d - nearest) / (2 * math.hypot(ax - dx, ay - dy))
                       for d, dx, dy in neighbours if (dx, dy) != (ax, ay))
            broken = math.sin(math.tau * (7 * x - 17 * y)) * math.sin(math.tau * (10 * x + 11 * y))
            walls.append(math.exp(-13 * edge) * (0.73 + 0.27 * broken))
            crests.append(math.exp(-9 * edge) * (0.84 + 0.16 * broken))
    return _rank_png(side, (walls, walls, crests), rng)


def _rank_png(side, channels, rng):
    pixels = side * side
    # Rank bubble walls by area. Shuffle ties so flat gaps do not all disappear together.
    order = list(range(pixels))
    rng.shuffle(order)
    quantiles = []
    for field in channels:
        rank = bytearray(pixels)
        for position, texel in enumerate(sorted(order, key=field.__getitem__)):
            rank[texel] = 256 * position // pixels
        quantiles.append(rank)

    raw = bytearray()
    for row in range(side):
        raw.append(0)
        for i in range(row * side, (row + 1) * side):
            raw.extend(field[i] for field in quantiles)

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    header = struct.pack(">IIBBBBB", side, side, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")
