"""Numerical checks of the reworked M_SC_Ground shader (WP-W10 PR 1): wrap, periodic triangle grid, and gradients."""

import ast
import math
from pathlib import Path
import re
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import planet_ground
from planet_ground import GROUND_SAMPLE, PALETTE, PERIOD_M, TRI_SX, TRI_SY, WRAP


def tri_cells(uv_x, uv_y, wrap=0.0, max_cells=3):
    """CPU model of GROUND_SAMPLE's alternating-row periodic triangle grid."""
    gy = uv_y / TRI_SY
    ry = math.floor(gy)
    fy = gy - ry
    top_shift = ry & 1
    gx = uv_x / TRI_SX - 0.5 * top_shift
    rx = math.floor(gx)
    fx = gx - rx

    if fx < 0.5 * fy:
        cells = ((rx, ry), (rx - 1 + top_shift, ry + 1), (rx + top_shift, ry + 1))
        bary = (1.0 - fy, 0.5 * fy - fx, fx + 0.5 * fy)
    elif fx > 1.0 - 0.5 * fy:
        cells = ((rx + 1, ry), (rx + top_shift, ry + 1), (rx + 1 + top_shift, ry + 1))
        bary = (1.0 - fy, 1.0 - fx + 0.5 * fy, fx - 1.0 + 0.5 * fy)
    else:
        cells = ((rx, ry), (rx + 1, ry), (rx + top_shift, ry + 1))
        bary = (1.0 - fx - 0.5 * fy, fx - 0.5 * fy, fy)

    nx = max(1, round(wrap / TRI_SX)) if wrap > 0 else 0
    ny = max(2, 2 * round(wrap / (2 * TRI_SY))) if wrap > 0 else 0
    out = []
    raw_w = []
    for (cx, cy), b in zip(cells, bary):
        ox = (cx + 0.5 * (cy & 1)) * TRI_SX
        oy = cy * TRI_SY
        local = (uv_x - ox, uv_y - oy)
        wx = cx % nx if nx > 0 else cx
        wy = cy % ny if ny > 0 else cy
        h = ((wx * 1597334677) ^ (wy * 3812015801)) & 0xFFFFFFFF
        h = ((h ^ (h >> 16)) * 0x7FEB352D) & 0xFFFFFFFF
        h = (h ^ (h >> 15)) & 0xFFFFFFFF
        sb = max(b - 0.28, 0.0)
        sw = sb ** 3
        out.append((h, local, b))
        raw_w.append(sw)
    w_sum = sum(raw_w)
    weights = [w / w_sum for w in raw_w] if w_sum > 1e-6 else list(bary)
    ordered = sorted(((w, h, loc) for w, (h, loc, _) in zip(weights, out)), reverse=True)
    if max_cells == 2:
        drop = ordered[2][0]
        w0 = max(ordered[0][0] - drop, 0.0)
        w1 = max(ordered[1][0] - drop, 0.0)
        s2 = w0 + w1
        if s2 > 1e-6:
            w0, w1 = w0 / s2, w1 / s2
        else:
            w0, w1 = 1.0, 0.0
        return [(w0, ordered[0][1], ordered[0][2]),
                (w1, ordered[1][1], ordered[1][2]),
                (0.0, ordered[2][1], ordered[2][2])]
    return ordered


def hlsl_smoothstep(lo, hi, x):
    t = max(0.0, min(1.0, (x - lo) / (hi - lo)))
    return t * t * (3.0 - 2.0 * t)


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
        # Triangle spans divide PERIOD_M into even cell counts so alternating rows wrap seamlessly.
        nx = PERIOD_M / TRI_SX
        ny = PERIOD_M / TRI_SY
        self.assertAlmostEqual(nx, round(nx))
        self.assertAlmostEqual(ny, round(ny))
        self.assertEqual(round(nx) % 2, 0)
        self.assertEqual(round(ny) % 2, 0)
        for span in (208, 32, 3.2):
            self.assertAlmostEqual(PERIOD_M / span, round(PERIOD_M / span))

    def test_triangle_grid_periodic_continuous_and_non_repeating(self):
        # Exact periodicity of wrapped hash and local vector across +/- PERIOD_M on both axes.
        for x, y in ((0.03, 5.1), (11.97, 10.38), (47.2, 123.7), (9983.95, 9983.95)):
            base = tri_cells(x % PERIOD_M, y % PERIOD_M, PERIOD_M)
            for dx, dy in ((PERIOD_M, 0), (0, PERIOD_M), (-PERIOD_M, PERIOD_M)):
                other = tri_cells((x + dx) % PERIOD_M, (y + dy) % PERIOD_M, PERIOD_M)
                for (wb, hb, lb), (wo, ho, lo) in zip(base, other):
                    self.assertAlmostEqual(wb, wo, places=6)
                    self.assertEqual(hb, ho)
                    self.assertAlmostEqual(lb[0], lo[0], places=6)
                    self.assertAlmostEqual(lb[1], lo[1], places=6)

        # Continuity across internal diagonal and row boundaries (no jump in weighted contribution).
        eps = 1e-4
        def field(x, y):
            return sum(w * ((h & 1023) / 1023.0 + 0.01 * (loc[0] + loc[1])) for w, h, loc in tri_cells(x, y, PERIOD_M))

        for y in (0.0, 5.2, 10.4, 20.8):
            for x in (0.0, 3.0, 6.0, 9.0, 12.0, 18.0):
                self.assertLess(abs(field(x - eps, y) - field(x + eps, y)), 1e-3)
                self.assertLess(abs(field(x, y - eps) - field(x, y + eps)), 1e-3)

        # Sparsity and non-repetition: >55% of pixels take 1 cell, hashes stay distinct across a 200 m patch.
        one_cell = 0
        two_or_fewer = 0
        total = 0
        seen_hashes = set()
        for j in range(40):
            for i in range(40):
                cells = tri_cells(i * 4.7 + 0.3, j * 4.3 + 0.7, PERIOD_M)
                active = sum(1 for w, _, _ in cells if w > 1e-3)
                one_cell += active == 1
                two_or_fewer += active <= 2
                total += 1
                seen_hashes.add(cells[0][1])
        self.assertGreater(one_cell / total, 0.50)
        self.assertGreater(two_or_fewer / total, 0.90)
        self.assertGreater(len(seen_hashes), 120)

    def test_two_layer_triangle_joins_stay_continuous_across_centroid(self):
        # Verify the shader subtracts cellW[2] before renormalizing the 2-cell path.
        self.assertIn("float drop = cellW[2];", GROUND_SAMPLE)
        self.assertIn("max(cellW[0] - drop, 0.0)", GROUND_SAMPLE)
        self.assertIn("max(cellW[1] - drop, 0.0)", GROUND_SAMPLE)

        # Triangle (0,0)-(6,0)-(3,5.2) has centroid (3.0, 5.2 / 3). Assign maximally distinct cell values
        # (0.0, 0.5, 1.0) so any jump when 2nd and 3rd cells swap rank shows up directly.
        cx, cy = TRI_SX * 0.5, TRI_SY / 3.0
        corner_hashes = [tri_cells(x, y, PERIOD_M, max_cells=2)[0][1]
                         for x, y in ((0.01, 0.01), (TRI_SX - 0.01, 0.01), (cx, TRI_SY - 0.01))]
        palette = {corner_hashes[0]: 0.0, corner_hashes[1]: 0.5, corner_hashes[2]: 1.0}

        def field2(x, y):
            cells = tri_cells(x, y, PERIOD_M, max_cells=2)
            self.assertEqual(cells[2][0], 0.0)
            self.assertAlmostEqual(cells[0][0] + cells[1][0], 1.0, places=6)
            return sum(w * palette.get(h, (h & 1023) / 1023.0) for w, h, _ in cells[:2])

        # Walks passing across the centroid zone cross the rank-swap lines where cellW[1] == cellW[2].
        # Without subtracting cellW[2], the neighbouring-sample step exceeds 0.15 even for 5 mm steps.
        for dy in (-0.25, -0.12, 0.12, 0.25):
            samples = [field2(cx - 1.5 + i * 0.005, cy + dy) for i in range(601)]
            max_step = max(abs(b - a) for a, b in zip(samples, samples[1:]))
            self.assertLess(max_step, 0.04, f"2-layer jump across centroid walk dy={dy}: {max_step}")

        # Circular walk around the centroid crosses all three rank-swap rays and all three 0/1 equal rays.
        radius = 0.15
        ring = [field2(cx + radius * math.cos(2 * math.pi * i / 720),
                       cy + radius * math.sin(2 * math.pi * i / 720)) for i in range(721)]
        ring_step = max(abs(b - a) for a, b in zip(ring, ring[1:]))
        self.assertLess(ring_step, 0.02, f"2-layer jump on ring around centroid: {ring_step}")

        # Exact centroid hits the s2 <= 1e-6 guard cleanly without NaN and with weights summing to 1.
        exact = tri_cells(cx, cy, PERIOD_M, max_cells=2)
        self.assertAlmostEqual(exact[0][0] + exact[1][0], 1.0, places=6)
        self.assertEqual(exact[2][0], 0.0)

    def test_rock_biplanar_blend_band(self):
        self.assertNotIn("slope > 0.13", GROUND_SAMPLE)
        match = re.search(r"biplanarBlend\s*=\s*\(layerRock\[li\]\s*>\s*0\.5\)\s*\?\s*smoothstep\(([^,]+),\s*([^,]+),\s*slope\)\s*:\s*0\.0;", GROUND_SAMPLE)
        self.assertIsNotNone(match, "GROUND_SAMPLE must blend rock biplanar with smoothstep across a slope band")
        lo, hi = float(match.group(1)), float(match.group(2))
        self.assertLess(lo, 0.13)
        self.assertGreater(hi, 0.13)
        self.assertIn("if (biplanarBlend > 0.0)", GROUND_SAMPLE)
        self.assertIn("if (biplanarBlend < 1.0)", GROUND_SAMPLE)

        # Outside the band only one projection is read; inside it weights move smoothly across 30 deg (~0.134).
        slopes = [i * 0.002 for i in range(151)]
        weights = [hlsl_smoothstep(lo, hi, s) for s in slopes]
        for s, w in zip(slopes, weights):
            if s <= lo:
                self.assertEqual(w, 0.0)
            elif s >= hi:
                self.assertEqual(w, 1.0)
            else:
                self.assertGreater(w, 0.0)
                self.assertLess(w, 1.0)
        self.assertAlmostEqual(hlsl_smoothstep(lo, hi, 0.5 * (lo + hi)), 0.5, places=6)
        for a, b in zip(weights, weights[1:]):
            self.assertGreaterEqual(b, a)
        max_step = max(b - a for a, b in zip(weights, weights[1:]))
        self.assertLess(max_step, 0.06)

    def test_no_13m_squares_and_explicit_derivatives(self):
        script = (Path(planet_ground.__file__).with_name("create_materials.py")).read_text(encoding="utf-8")
        self.assertNotIn("GROUND_TURN", script)
        self.assertNotIn("floor(UV / 13)", script)
        self.assertNotIn("floor(UV / 13)", GROUND_SAMPLE)
        self.assertIn("[branch]", GROUND_SAMPLE)
        self.assertIn("SampleGrad", GROUND_SAMPLE)
        self.assertNotRegex(GROUND_SAMPLE, r"\bdd[xy]\w*\s*\(")
        # Hard read budget structure: maxCells capped at 2 for multi-layer pixels, biplanar capped at 2 planes.
        self.assertIn("int maxCells = nActiveLayers <= 1 ? 3 : 2;", GROUND_SAMPLE)
        self.assertIn("for (int p = 0; p < 2; ++p)", GROUND_SAMPLE)

    def test_ramp_has_the_painters_named_anchors(self):
        for name in ("soil", "scree", "rock", "sand", "dry_cover", "wet_cover", "litter", "snow"):
            self.assertEqual(len(PALETTE[name]), 3)
            self.assertTrue(all(isinstance(value, int) and 0 <= value <= 255 for value in PALETTE[name]))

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
