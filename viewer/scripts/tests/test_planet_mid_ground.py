"""Planet mid-detail coordinates at cube and mesh edges."""

import math
from pathlib import Path
import re
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from planet_mid_ground import CLIFF_BANDS, MID_GROUND


def smoothstep(start, end, value):
    t = min(1.0, max(0.0, (value - start) / (end - start)))
    return t * t * (3 - 2 * t)


class MidGroundTests(unittest.TestCase):
    def test_only_dry_sand_gets_wind_ripples(self):
        graph = (Path(__file__).resolve().parents[1] / "create_materials.py").read_text(encoding="utf-8")
        ground = graph.split("def ground_master():", 1)[1].split("def sea_foam_texture", 1)[0]
        self.assertEqual(ground.count("SCShoreWetBeach("), 1)
        self.assertTrue('out_role_w, part(g, shore_film, "r")' in ground)
        self.assertIn("Wet=shore_film", ground)
        self.assertIn("if (ShoreOn <= 0.0", ground)
        weight = re.search(r"float windWeight = Weights\.w \* windFade \* \(1\.0 - ShoreWet\);", MID_GROUND)
        self.assertIsNotNone(weight)
        self.assertIn("lerp(yGradient, xGradient, xMix) * windWeight", MID_GROUND)
        self.assertIn("lerp(yWind, xWind, xMix) * windWeight", MID_GROUND)

    def test_dune_phase_uses_ground_distance_on_both_x_faces(self):
        blend = re.search(r"float xMix = smoothstep\(([\d.]+), ([\d.]+), 1\.0 - surface\.x \* surface\.x\)", MID_GROUND)
        self.assertIsNotNone(blend)
        self.assertIn("tangent = axis - surface * dot(axis, surface)", MID_GROUND)
        self.assertIn("max(abs(dot(dx, tangent)), abs(dot(dy, tangent)))", MID_GROUND)
        self.assertIn("float3(1, 0, 0), fineUV.z", MID_GROUND)
        self.assertIn("float3(0, 1, 0), fineUV.x", MID_GROUND)
        start, end = map(float, blend.groups())
        for latitude in (0, math.radians(25)):
            for step in range(72):
                longitude = math.tau * step / 72
                surface = (math.cos(latitude) * math.cos(longitude),
                           math.cos(latitude) * math.sin(longitude), math.sin(latitude))
                x_mix = smoothstep(start, end, 1 - surface[0] ** 2)
                for axis, weight in enumerate((x_mix, 1 - x_mix)):
                    if not weight:
                        continue
                    tangent = tuple(float(i == axis) - component * surface[axis]
                                    for i, component in enumerate(surface))
                    self.assertAlmostEqual(sum(a * b for a, b in zip(surface, tangent)), 0)
                    self.assertGreater(math.hypot(*tangent), .5)

    def test_cliff_weights_change_continuously_around_the_normal_circle(self):
        limits = re.search(r"float3 projection = smoothstep\(([\d.]+), ([\d.]+), faces /", MID_GROUND)
        self.assertIsNotNone(limits)
        self.assertIn("projection -= min(projection.x, min(projection.y, projection.z))", MID_GROUND)
        self.assertIn("projection /= max(1.0, dot(projection, 1.0))", MID_GROUND)
        start, end = map(float, limits.groups())
        largest_step = 0.0
        for radius in (.85, 1.19, 1.40):
            previous = None
            for step in range(4097):
                angle = math.tau * step / 4096
                faces = (1.0, radius * abs(math.cos(angle)), radius * abs(math.sin(angle)))
                raw = [smoothstep(start, end, face / max(faces)) for face in faces]
                weights = [value - min(raw) for value in raw]
                weights = [value / max(1.0, sum(weights)) for value in weights]
                self.assertEqual(min(weights), 0)
                if previous is not None:
                    largest_step = max(largest_step, *(abs(a - b) for a, b in zip(previous, weights)))
                previous = weights
        self.assertLess(largest_step, .025)

    def test_cliff_normal_vanishes_by_100m_and_respects_the_terminator(self):
        fade = re.search(r"float normalFade = 1\.0 - smoothstep\(([\d.]+), ([\d.]+), Distance\)", MID_GROUND)
        self.assertIsNotNone(fade)
        self.assertLess(float(fade[1]), float(fade[2]))
        self.assertLessEqual(float(fade[2]), 10000)
        limit = re.search(r"float limit = ([\d.]+) \* saturate\(dot\(surface, Sun\)\)", MID_GROUND)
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
