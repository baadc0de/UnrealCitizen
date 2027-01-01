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
        periods = [float(p) for p in re.findall(r"WSFmodDemote\(LWCPosition, ([0-9.]+)\)", MID_GROUND)]
        self.assertEqual(len(periods), 2)

        def f32(value):
            return struct.unpack("f", struct.pack("f", value))[0]

        radius_cm = 100_000_000.0
        # Two different tile origins, including unrelated cube-face frames at a face edge.
        for direction in ((1.0, 0.95, 0.125), (1.0, 1.0, 0.125), (1.0, -1.0, 1.0)):
            edge = [c * radius_cm / math.hypot(*direction) for c in direction]
            for component in edge:
                for period in periods:
                    uvs = []
                    for origin in (component - 1937.17, component + 3615.49):
                        world = origin + f32(component - origin)
                        # The shader reduces the full position before demoting to binary32.
                        uvs.append(f32(math.fmod(world, period)) / period)
                    self.assertLess(abs(uvs[0] - uvs[1]) * period, 0.01)
                    moved = f32(math.fmod(component + 2.0, period)) / period
                    delta = (moved - uvs[0]) * period
                    self.assertAlmostEqual(math.remainder(delta, period), 2.0, delta=0.01)


if __name__ == "__main__":
    unittest.main()
