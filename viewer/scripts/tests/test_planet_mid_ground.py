"""Planet mid-detail coordinates at cube and mesh edges."""

import math
from pathlib import Path
import re
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from planet_mid_ground import CLIFF_BANDS, MID_GROUND


class MidGroundTests(unittest.TestCase):
    def test_cliff_normal_vanishes_by_100m_and_respects_the_terminator(self):
        fade = re.search(r"float normalFade = 1\.0 - smoothstep\(([\d.]+), ([\d.]+), Distance\)", MID_GROUND)
        self.assertIsNotNone(fade)
        self.assertLess(float(fade[1]), float(fade[2]))
        self.assertLessEqual(float(fade[2]), 10000)
        limit = re.search(r"float limit = ([\d.]+) \* saturate\(dot\(normalize\(Normal\), Sun\)\)", MID_GROUND)
        self.assertIsNotNone(limit)
        tilt = float(limit[1])
        self.assertLessEqual(math.degrees(math.atan(tilt)), 25)
        for sun in (.001, .01, .1, .5, 1.0):
            self.assertGreater(sun - tilt * sun * math.sqrt(1 - sun * sun), 0)

    def test_rotated_cliff_lookup_wraps_without_a_phase_jump(self):
        for metres, a, b, denominator in CLIFF_BANDS:
            self.assertEqual(a * a + b * b, denominator * denominator)
            period = metres * 100 * denominator
            edge = period * math.floor(100_000_000 / period)

            def lookup(x, y):
                u, v = (x % period) / period, (y % period) / period
                return a * u - b * v, b * u + a * v

            left = lookup(edge - 1, 25_621)
            right = lookup(edge + 1, 25_621)
            distance = math.hypot(*(math.remainder(y - x, 1) for x, y in zip(left, right)))
            self.assertAlmostEqual(distance * metres * 100, 2.0, delta=0.01)

    def test_body_fixed_lookup_at_tile_edges(self):
        periods = [float(p) for p in re.findall(r"WSFracDemote\(WSMultiply\(LWCPosition, 1\.0 / ([0-9.]+)\)\)", MID_GROUND)]
        self.assertEqual(periods, [22300, 4100] + [m * 100 * d for m, _, _, d in CLIFF_BANDS])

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
