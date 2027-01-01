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
    """Rank torn walls from a periodic mixture of fine and large cells."""
    rng = random.Random(23184538)
    cells = 7
    sites = {}
    for cy in range(cells):
        for cx in range(cells):
            count = 1 if rng.random() < 0.39 else rng.randint(4, 5)
            wall_scale = 1.0 if count == 1 else 0.40
            sites[cx, cy] = [((sx + rng.uniform(0.08, 0.92)) / count,
                              (sy + rng.uniform(0.08, 0.92)) / count, wall_scale * rng.uniform(0.22, 2.4))
                             for sy in range(count) for sx in range(count)]
    neighbours = {
        (cx, cy): [(dx + sx, dy + sy, width)
                   for dy in (-1, 0, 1) for dx in (-1, 0, 1)
                   for sx, sy, width in sites[(cx + dx) % cells, (cy + dy) % cells]]
        for cy in range(cells) for cx in range(cells)
    }
    tear_side = 9
    tears = [rng.random() for _ in range(tear_side * tear_side)]

    def tear_post(x, y):
        return tears[(y % tear_side) * tear_side + x % tear_side]

    walls, crests = [], []
    for iy in range(side):
        y = (iy + 0.5) / side
        for ix in range(side):
            x = (ix + 0.5) / side
            u = cells * x + 0.15 * math.sin(math.tau * (4 * x + 5 * y)) + 0.045 * math.sin(math.tau * (13 * y - 9 * x))
            v = cells * y + 0.13 * math.sin(math.tau * (6 * x - 3 * y)) + 0.04 * math.sin(math.tau * (11 * x + 13 * y))
            ux, vy = math.floor(u), math.floor(v)
            x0, y0 = u - ux, v - vy
            near = [((sx - x0)**2 + (sy - y0)**2, sx, sy, w)
                    for sx, sy, w in neighbours[ux % cells, vy % cells]]
            d0, ax, ay, width = min(near)
            stop = (math.sqrt(d0) + 1.20)**2
            edge = min(((d - d0) / (math.hypot(ax - sx, ay - sy) * (width + w))
                       for d, sx, sy, w in near if d < stop and (sx, sy) != (ax, ay)), default=0.62)
            tx, ty = int(x * tear_side), int(y * tear_side)
            fx, fy = x * tear_side - tx, y * tear_side - ty
            fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
            a = (1 - fx) * tear_post(tx, ty) + fx * tear_post(tx + 1, ty)
            b = (1 - fx) * tear_post(tx, ty + 1) + fx * tear_post(tx + 1, ty + 1)
            tear = (1 - fy) * a + fy * b
            walls.append(math.exp(-16 * edge) * max(0.0, min(1.0, 1.8 * (tear - 0.18))))
            crests.append(math.exp(-10 * edge) * (0.78 + 0.22 * tear))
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
