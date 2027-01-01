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
