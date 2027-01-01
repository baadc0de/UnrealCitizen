"""Planet mid-detail coordinates at cube and mesh edges."""

import math
from pathlib import Path
import re
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from planet_mid_ground import MID_GROUND


class MidGroundTests(unittest.TestCase):
    def test_body_fixed_lookup_at_tile_edges(self):
        periods = [float(p) for p in re.findall(r"WSFracDemote\(WSMultiply\(LWCPosition, 1\.0 / ([0-9.]+)\)\)", MID_GROUND)]
        self.assertEqual(len(periods), 2)

        def f32(value):
            return struct.unpack("f", struct.pack("f", value))[0]

        radius_cm = 100_000_000.0
        c = math.sqrt(0.5)
        frames = (
            ((1, 0, 0), (0, 1, 0), (0, 0, 1)),
            ((c, c, 0), (-c, c, 0), (0, 0, 1)),
        )
        # Two different tile origins, including unrelated cube-face frames at a face edge.
        for direction in ((1.0, 0.95, 0.125), (1.0, 1.0, 0.125), (1.0, -1.0, 1.0)):
            scale = radius_cm / math.hypot(*direction)
            edge = [component * scale for component in direction]
            worlds = []
            for frame, offset in zip(frames, ((-1937.17, 1031.11, 12.35), (3615.49, -32.38, 63.18))):
                origin = [p + d for p, d in zip(edge, offset)]
                local = [f32(sum(-d * v for d, v in zip(offset, axis))) for axis in frame]
                worlds.append([p + sum(v * d for v, d in zip(axis, local)) for p, axis in zip(origin, zip(*frame))])

            for component, a, b in zip(edge, *worlds):
                for period in periods:
                    reciprocal = f32(1.0 / period)

                    def lookup(position):
                        cycles = position * reciprocal
                        return f32(cycles - math.floor(cycles))

                    # The shader reduces the full position before demoting to binary32.
                    uv = lookup(a)
                    self.assertLess(abs(math.remainder(uv - lookup(b), 1.0)) * period, 0.01)
                    moved = lookup(component + 2.0)
                    delta = (moved - uv) * period
                    self.assertAlmostEqual(math.remainder(delta, period), 2.0, delta=0.01)


if __name__ == "__main__":
    unittest.main()
