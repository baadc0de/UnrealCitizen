"""Numerical checks of the material's shared wrap and palette inputs."""

import math
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import planet_ground
from planet_ground import PALETTE, PERIOD_M, SINE_PERIODS, WRAP


class GroundMaterialTests(unittest.TestCase):
    def test_shader_coordinate_is_identical_across_a_wrap(self):
        expression = compile(WRAP.removeprefix("return ").removesuffix(";"), "<wrap expression>", "eval")
        for offset in (-17.25, -0.125, 0.0, 0.125, 17.25):
            coordinates = [
                eval(expression, {"__builtins__": {}, "floor": math.floor}, {"P": position, "Period": PERIOD_M})
                for position in (offset - PERIOD_M, offset, offset + PERIOD_M)
            ]
            self.assertTrue(0 <= coordinates[0] < PERIOD_M)
            self.assertEqual(coordinates, [coordinates[0]] * 3)
        for span in (13, 16, 96, 384, 208, 32, 3.2):
            self.assertAlmostEqual(PERIOD_M / span, round(PERIOD_M / span))
        for span in (16, 96, 384):
            for count in SINE_PERIODS:
                frequency = round(count * 16 / span) * math.tau / PERIOD_M
                self.assertAlmostEqual(math.sin(7 * frequency), math.sin((7 + PERIOD_M) * frequency))

    def test_ramp_has_the_painters_named_anchors(self):
        for name in ("soil", "scree", "rock", "sand", "dry_cover", "wet_cover", "litter", "snow"):
            self.assertEqual(len(PALETTE[name]), 3)
            self.assertTrue(all(isinstance(value, int) and 0 <= value <= 255 for value in PALETTE[name]))

    def test_patch_join_keeps_the_same_texture_from_both_cells(self):
        code = planet_ground.PATCH_JOIN.removeprefix("return ").removesuffix(";")
        for straight in (0.25, 0.75):
            for turned in (0.125, 0.875):
                def sample(weight):
                    return eval(code, {"__builtins__": {}}, {"Straight": straight, "Turned": turned, "Blend": weight})

                self.assertEqual(sample(0.0), straight)
                self.assertEqual(sample(0.5), (straight + turned) / 2)
                self.assertEqual(sample(1.0), turned)


if __name__ == "__main__":
    unittest.main()
