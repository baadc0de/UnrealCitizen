"""Numerical checks of the material's shared wrap and palette inputs."""

import ast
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

    def test_face_gradients_stay_local_across_an_edge_and_corner(self):
        code = planet_ground.FACE_GRADIENT.removeprefix("return ").removesuffix(";")

        def unit(p):
            return tuple(x / math.hypot(*p) for x in p)

        def face(p):
            axis = max(range(3), key=lambda i: abs(p[i]))
            return axis, 1 if p[axis] >= 0 else -1

        def frame(p, chart):
            axis, sign = chart
            return p[(axis + 1) % 3], sign * p[(axis + 2) % 3], sign * p[axis]

        def project(p, chart):
            u, v, major = frame(p, chart)
            return tuple(math.atan(x / major) * (2 / math.pi) + 0.5 for x in (u, v))

        def gradient(p, dq, chart):
            u, v, major = frame(p, chart)
            du, dv, dmajor = frame(dq, chart)
            return tuple(eval(code, {"__builtins__": {}},
                              {"UV": uv / major, "Duv": delta, "Major": major, "Dmajor": dmajor})
                         for uv, delta in ((u, du), (v, dv)))

        epsilon = 0.0002
        interior_a, interior_b = map(unit, ((1, 0.2, -0.1 - epsilon), (1, 0.2, -0.1 + epsilon)))
        interior = math.dist(project(interior_a, face(interior_a)), project(interior_b, face(interior_b)))
        pairs = (
            ((1 + epsilon, 1 - epsilon, 0.125), (1 - epsilon, 1 + epsilon, 0.125)),
            ((1 + epsilon, -1, 1 - epsilon), (1 - epsilon, -1, 1 + epsilon)),
        )
        for a, b in pairs + tuple((tuple(-x for x in a), tuple(-x for x in b)) for a, b in pairs):
            p, q = map(unit, (a, b))
            self.assertNotEqual(face(p), face(q))
            self.assertGreater(math.dist(project(p, face(p)), project(q, face(q))), 20 * interior)
            dp = tuple(y - x for x, y in zip(p, q))
            for sample in (p, q):
                chart = face(sample)
                analytic = gradient(sample, dp, chart)
                finite = tuple(y - x for x, y in zip(project(p, chart), project(q, chart)))
                self.assertLess(math.dist(analytic, finite), interior * 0.005)
                self.assertGreater(math.hypot(*analytic), interior / 2.5)
                self.assertLess(math.hypot(*analytic), interior * 2.5)

    def test_face_gradients_receive_material_derivatives(self):
        script = Path(planet_ground.__file__).with_name("create_materials.py")
        graph = next(node for node in ast.parse(script.read_text(encoding="utf-8")).body
                     if isinstance(node, ast.FunctionDef) and node.name == "planet_face_function")

        def calls(name):
            return (node for node in ast.walk(graph) if isinstance(node, ast.Call) and
                    isinstance(node.func, ast.Name) and node.func.id == name)

        self.assertNotRegex(planet_ground.FACE_GRADIENTS, r"\bdd[xy]\w*\s*\(")
        projection = next(call for call in calls("custom") if ast.unparse(call.args[0]) == "FACE_GRADIENTS")
        inputs = {pin.arg: ast.unparse(pin.value) for pin in projection.keywords}
        connections = [tuple(map(ast.unparse, call.args)) for call in calls("connect")]
        for pin in ("DX", "DY"):
            source = inputs[pin]
            expression = next(node.value for node in graph.body if isinstance(node, ast.Assign) and
                              any(ast.unparse(target) == source for target in node.targets))
            self.assertEqual(ast.unparse(expression.func), "create")
            self.assertEqual(ast.unparse(expression.args[0]), f"unreal.MaterialExpressionD{pin}")
            self.assertIn(("direction", source), connections)


if __name__ == "__main__":
    unittest.main()
