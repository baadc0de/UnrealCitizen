"""Compare 16-bit RGB stills and measure the anchor checker's edge motion."""

import argparse
from array import array
from contextlib import redirect_stdout
from hashlib import file_digest
from io import StringIO
from itertools import combinations, product
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zlib


SITES = ("origin", "pole", "equator", "south45")
FAR_ROTATIONS = {"pole": 0, "equator": 90, "south45": 135}
DIAGONAL_M = 1_000_000 / math.sqrt(2)
SITE_CENTERS = {"pole": (0, 0, 1_000_000), "equator": (0, 1_000_000, 0),
                "south45": (0, DIAGONAL_M, -DIAGONAL_M)}
CHANNELS = ("red", "green", "blue")
PNG_HEADER = b"\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDR"


def decode(path, ffmpeg, *, sixteen):
    with path.open("rb") as file:
        header = file.read(26)
    if len(header) != 26 or header[:16] != PNG_HEADER:
        raise ValueError(f"{path} is not a PNG")
    width, height, depth, colour = struct.unpack(">IIBB", header[16:])
    if colour not in (2, 6) or depth != (16 if sixteen else 8):
        raise ValueError(f"{path} is not an {'RGB16' if sixteen else 'RGB8'} PNG")
    raw = subprocess.check_output([
        ffmpeg, "-loglevel", "error", "-nostdin", "-i", str(path),
        "-frames:v", "1", "-threads", "1", "-f", "rawvideo",
        "-pix_fmt", "rgb48le" if sixteen else "rgb24", "-",
    ])
    if sixteen:
        pixels = array("H", raw)
        if sys.byteorder == "big":
            pixels.byteswap()
    else:
        pixels = raw
    if len(pixels) != width * height * 3:
        raise ValueError(f"incomplete RGB frame at {path}")
    return (width, height), pixels


def differences(first, second, scale=1):
    shape, a = first
    size = shape[0] * shape[1]
    if shape != second[0] or size == 0:
        raise ValueError("the two stills need the same nonzero dimensions")
    b = second[1]
    rank = (999 * size + 999) // 1000
    stats = {}
    for channel, name in enumerate(CHANNELS):
        histogram = [0] * ((65535 * scale) + 1)
        total = 0
        for x, y in zip(a[channel::3], b[channel::3], strict=True):
            delta = abs(x - y)
            histogram[delta] += 1
            total += delta
        seen = 0
        for delta, count in enumerate(histogram):
            seen += count
            if seen >= rank:
                stats[name] = {"mean": total / (size * scale), "p99_9": delta if scale == 1 else delta / scale}
                break
    return stats


def line_edges(samples, start):
    dark, light = min(samples), max(samples)
    if light - dark < 60:  # an average of 20 levels per 8-bit channel
        raise ValueError("insufficient checker contrast")
    middle = (dark + light) / 2
    return [
        start + index + (middle - before) / (after - before)
        for index, (before, after) in enumerate(zip(samples, samples[1:]))
        if (before >= middle) != (after >= middle)
    ]


def checker_edges(shape, pixels):
    width, height = shape
    cx, cy = width // 2, height // 2
    reach = round(height / 3)
    lines = []
    for offset in (-height // 16, height // 16):
        row, col = cy + offset, cx + offset
        lines += [
            line_edges([sum(pixels[i:i+3]) for i in
                        range(3 * (row * width + cx - reach), 3 * (row * width + cx + reach), 3)], cx - reach),
            line_edges([sum(pixels[i:i+3]) for i in
                        range(3 * ((cy - reach) * width + col), 3 * ((cy + reach) * width + col), 3 * width)], cy - reach),
        ]
    if any(len(line) < 3 for line in lines):
        raise ValueError("did not find the checker edges")
    return lines


def residual(reference, measured, center, scale):
    if any(len(a) != len(b) for a, b in zip(reference, measured, strict=True)):
        raise ValueError("the checker edge count changed")
    return max(
        abs(b - (axis + scale * (a - axis)))
        for before, after, axis in zip(reference, measured, center, strict=True)
        for a, b in zip(before, after, strict=True)
    )


def jitter(root, ffmpeg):
    result = {}
    reference = None
    for site in SITES:
        result[site] = {}
        for mode in ("still", "creep"):
            directory = root / "card" / site / mode
            record = json.loads((directory / "render.json").read_text(encoding="utf-8-sig"))
            paths = sorted((directory / "png8").glob("*.png"))
            if len(paths) != 100 or len(record["frames"]) != 100:
                raise ValueError(f"{directory} needs exactly 100 frames")
            if record["cvars"]["r.AntiAliasingMethod"] != "0":
                raise ValueError(f"{directory} ran with anti-aliasing")
            worst = (-1.0, 0)
            for path, frame in zip(paths, record["frames"], strict=True):
                shape, pixels = decode(path, ffmpeg, sixteen=False)
                if shape != (1920, 1080) or frame["fov"] != 20:
                    raise ValueError(f"{path} needs 1920x1080 and 20-degree FOV")
                width, height = shape
                distance = 2.0 - (0.01 * frame["t"] if mode == "creep" else 0)
                center = [(width - 1) / 2, (height - 1) / 2] * 2
                pixel_mm = 2000 * distance * math.tan(math.radians(10)) / width
                try:
                    edges = checker_edges(shape, pixels)
                    if reference is None and (site, mode, frame["index"]) == ("origin", "still", 0):
                        reference = edges
                    if reference is None:
                        raise ValueError("the origin reference is missing")
                    mm = residual(reference, edges, center, 2 / distance) * pixel_mm
                except ValueError as error:
                    result[site][mode] = {"pass": False, "frame": frame["index"], "error": str(error)}
                    break
                worst = max(worst, (mm, frame["index"]))
            else:
                result[site][mode] = {"max_mm": worst[0], "frame": worst[1], "pass": worst[0] < 1}
    return result


def camera_quaternion(angles):
    pitch, yaw, roll = (math.radians(angle) / 2 for angle in angles)
    # Positive yaw turns about +Z, pitch about -Y and roll about -X.
    cy, sy = math.cos(yaw), math.sin(yaw)
    cp, sp = math.cos(pitch), -math.sin(pitch)
    cr, sr = math.cos(roll), -math.sin(roll)
    return (cr * cp * cy + sr * sp * sy, sr * cp * cy - cr * sp * sy,
            cr * sp * cy + sr * cp * sy, cr * cp * sy - sr * sp * cy)


def interior_stills(entries, ffmpeg):
    seen = set()
    aim = None
    for directory, site, near in entries:
        record = json.loads((directory / "render.json").read_text(encoding="utf-8-sig"))
        frames = record.get("frames", [])
        if len(frames) != 1:
            raise ValueError(f"{directory} needs exactly one frame in render.json")
        frame = frames[0]
        center = (0, 0, 0) if near else SITE_CENTERS[site]
        if not math.dist(frame["at"], center) <= 2000:
            raise ValueError(f"{directory} has a position outside its 2 km radius")
        cvars = record["cvars"]
        if cvars.get("r.HDR.EnableHDROutput") != "0":
            raise ValueError(f"{directory} needs HDR off")
        if cvars.get("r.Lumen.DiffuseIndirect.Allow") != "1" or cvars.get("r.DynamicGlobalIlluminationMethod") != "1":
            raise ValueError(f"{directory} needs Lumen on")

        orientation = camera_quaternion(frame["rot"])
        if aim is None:
            aim = orientation  # Both judgements start at zero ship roll with the chosen cabin aim.
        w, x, y, z = aim
        half_roll = -math.radians(FAR_ROTATIONS.get(site, 0)) / 2
        c, s = math.cos(half_roll), math.sin(half_roll)
        expected = (c * w - s * x, c * x + s * w, c * y - s * z, c * z + s * y)
        if not abs(sum(a * b for a, b in zip(orientation, expected))) >= math.cos(math.radians(0.05) / 2):
            raise ValueError(f"{directory} has the wrong site rotation")

        path = directory / "png16" / "000000.png"
        with path.open("rb") as still:
            digest = file_digest(still, "sha256").digest()
        if digest in seen:
            raise ValueError(f"{path} is a duplicate still")
        seen.add(digest)
        yield decode(path, ffmpeg, sixteen=True)


def require_noise(limits):
    if not any(channel["mean"] > 0 for channel in limits.values()):
        raise ValueError("the stills hold no noise")


def interior(root, ffmpeg):
    folder = root / "interior"
    entries = [(folder / f"origin-{i}", "origin", True) for i in range(4)]
    entries.extend((folder / site, site, False) for site in SITES[1:])
    stills = interior_stills(entries, ffmpeg)
    origin = next(stills)
    repeats = [differences(origin, next(stills)) for _ in range(3)]
    limits = {
        channel: {metric: 1.2 * max(pair[channel][metric] for pair in repeats) for metric in ("mean", "p99_9")}
        for channel in CHANNELS
    }
    require_noise(limits)
    sites = {}
    for site, shot in zip(SITES[1:], stills, strict=True):
        stats = differences(origin, shot)
        sites[site] = {
            "difference": stats,
            "pass": all(value <= limits[channel][metric]
                        for channel, values in stats.items() for metric, value in values.items()),
        }
    return {"origin_pairs": repeats, "limits": limits, "sites": sites}


def pair_means(pairs):
    stats = [differences(a, b) for a, b in pairs]
    return {"pairs": len(stats), "rgb": {
        channel: {metric: math.fsum(pair[channel][metric] for pair in stats) / len(stats)
                  for metric in ("mean", "p99_9")}
        for channel in CHANNELS
    }}


def picture_sum(shots):
    shape = shots[0][0]
    return shape, array("I", map(sum, zip(*(rgb for _, rgb in shots), strict=True)))


def compare_rotation(near, far):
    if len(near) != 8 or len(far) != 8:
        raise ValueError("the control needs eight near stills and eight far stills per rotation")
    near_near = pair_means(combinations(near, 2))
    far_far = pair_means(combinations(far, 2))
    far_near = pair_means(product(far, near))
    limits = {
        channel: {metric: 1.2 * max(near_near["rgb"][channel][metric], far_far["rgb"][channel][metric])
                  for metric in ("mean", "p99_9")}
        for channel in CHANNELS
    }
    require_noise(limits)
    pictures = picture_sum(near), picture_sum(far)
    return {
        "near_near": near_near, "far_far": far_far, "far_near": far_near, "limits": limits,
        "systematic": differences(*pictures, scale=8),
        "pass": all(value <= limits[channel][metric]
                    for channel, values in far_near["rgb"].items() for metric, value in values.items()),
    }, pictures


def write_rgb16(path, ffmpeg, shape, samples):
    width, height = shape
    rgb = array("H", samples)
    if sys.byteorder == "big":
        rgb.byteswap()
    subprocess.run([
        ffmpeg, "-loglevel", "error", "-nostdin", "-y", "-f", "rawvideo", "-pixel_format", "rgb48le",
        "-video_size", f"{width}x{height}", "-i", "-", "-frames:v", "1", "-threads", "1",
        "-pix_fmt", "rgb48be", str(path),
    ], input=rgb.tobytes(), check=True)


def control(root, ffmpeg):
    entries = ((root / "control" / site / f"{distance}-{i}", site, distance == "near")
               for site in FAR_ROTATIONS for distance in ("near", "far") for i in range(1, 9))
    stills = interior_stills(entries, ffmpeg)
    sites = {}
    for site, roll in FAR_ROTATIONS.items():
        result, ((shape, near), (_, far)) = compare_rotation(
            [next(stills) for _ in range(8)], [next(stills) for _ in range(8)]
        )
        output = root / "averages" / site
        output.mkdir(parents=True, exist_ok=True)
        write_rgb16(output / "near.png", ffmpeg, shape, ((x + 4) // 8 for x in near))
        write_rgb16(output / "far.png", ffmpeg, shape, ((x + 4) // 8 for x in far))
        # The sums are already eight times the averages.
        write_rgb16(output / "difference-x8.png", ffmpeg, shape, (min(65535, abs(a - b)) for a, b in zip(near, far, strict=True)))
        sites[site] = result
        print(f"{roll} degrees: {'pass' if result['pass'] else 'fail'}", flush=True)
    return {"sites": sites, "pass": all(site["pass"] for site in sites.values())}


class StillTests(unittest.TestCase):
    def stand_ins(self):
        scratch = Path(__file__).resolve().parents[3] / "out" / "codex"
        scratch.mkdir(parents=True, exist_ok=True)
        directory = tempfile.TemporaryDirectory(dir=scratch)
        self.addCleanup(directory.cleanup)
        module = sys.modules[__name__]
        for stub in (
            patch.object(module, "decode", side_effect=lambda path, *_args, **_kw: ((1, 1), [path.read_bytes()[0], 0, 0])),
            patch.object(module, "write_rgb16"),
        ):
            stub.start()
            self.addCleanup(stub.stop)
        return Path(directory.name)

    def still(self, folder, at, roll, red):
        path = folder / "png16" / "000000.png"
        path.parent.mkdir(parents=True)
        path.write_bytes(bytes([red]) + folder.parent.name.encode() + b"/" + folder.name.encode())
        (folder / "render.json").write_text(json.dumps({
            "cvars": {"r.HDR.EnableHDROutput": "0", "r.Lumen.DiffuseIndirect.Allow": "1",
                      "r.DynamicGlobalIlluminationMethod": "1"},
            "frames": [{"at": at, "rot": [0, 0, roll]}],
        }), encoding="utf-8")
        return path

    def test_control_cli_returns_failure_for_a_failed_judgement(self):
        root = self.stand_ins()
        diagonal = 1_000_000 / math.sqrt(2)
        for site, roll, at in (("pole", 0, [0, 0, 1_000_000]), ("equator", 90, [0, 1_000_000, 0]),
                               ("south45", 135, [0, diagonal, -diagonal])):
            for i in range(1, 9):
                self.still(root / "control" / site / f"near-{i}", [i, 0, 0], roll + 12, i)
                self.still(root / "control" / site / f"far-{i}", at, roll + 12, i + 32)
        with patch.object(sys, "argv", ["anchor-stills.py", "control", str(root)]), redirect_stdout(StringIO()):
            self.assertEqual(main(), 1)
        self.assertFalse(json.loads((root / "control-summary.json").read_text())["pass"])
        near = root / "control" / "pole" / "near-1" / "render.json"
        record = json.loads(near.read_text())
        record["frames"][0]["at"] = [2100, 0, 0]
        near.write_text(json.dumps(record))
        with self.assertRaisesRegex(ValueError, "position"):
            control(root, "")

    def test_interior_refuses_wrong_sidecars_and_duplicate_stills(self):
        root = self.stand_ins()
        for i in range(4):
            self.still(root / "interior" / f"origin-{i}", [0, 0, 0], 0, i)
        diagonal = 1_000_000 / math.sqrt(2)
        far = self.still(root / "interior" / "pole", [0, 0, 1_000_000], 0, 9)
        self.still(root / "interior" / "equator", [0, 1_000_000, 0], 90, 8)
        self.still(root / "interior" / "south45", [0, diagonal, -diagonal], 135, 7)
        sidecar = far.parent.parent / "render.json"
        original = sidecar.read_text()
        for key, value, message in (("at", [0, 0, 0], "position"), ("rot", [0, 0, 90], "rotation"),
                                    ("r.HDR.EnableHDROutput", "1", "HDR"),
                                    ("r.Lumen.DiffuseIndirect.Allow", "0", "Lumen"),
                                    ("r.DynamicGlobalIlluminationMethod", "0", "Lumen")):
            with self.subTest(key=key):
                record = json.loads(original)
                target = record["frames"][0] if key in ("at", "rot") else record["cvars"]
                target[key] = value
                sidecar.write_text(json.dumps(record))
                with self.assertRaisesRegex(ValueError, message):
                    interior(root, "")
        sidecar.write_text(original)
        far.write_bytes((root / "interior" / "origin-0" / "png16" / "000000.png").read_bytes())
        with self.assertRaisesRegex(ValueError, "duplicate still"):
            interior(root, "")

    def test_interior_refuses_zero_noise_with_distinct_files(self):
        root = self.stand_ins()
        for i in range(4):
            self.still(root / "interior" / f"origin-{i}", [0, 0, 0], 0, 0)
        with self.assertRaisesRegex(ValueError, "the stills hold no noise"):
            interior(root, "")

    def test_control_averages_all_pairs_and_uses_the_larger_baseline(self):
        dark = ((1, 1), [0, 0, 0])
        light = ((1, 1), [1, 0, 0])
        result, _ = compare_rotation([dark] * 8, [dark] * 7 + [light])
        self.assertEqual([result[key]["pairs"] for key in ("near_near", "far_far", "far_near")], [28, 28, 64])
        self.assertEqual(result["near_near"]["rgb"]["red"], {"mean": 0, "p99_9": 0})
        self.assertEqual(result["far_far"]["rgb"]["red"], {"mean": 0.25, "p99_9": 0.25})
        self.assertEqual(result["far_near"]["rgb"]["red"], {"mean": 0.125, "p99_9": 0.125})
        self.assertEqual(result["systematic"]["red"], {"mean": 0.125, "p99_9": 0.125})
        self.assertTrue(result["pass"])
        self.assertFalse(compare_rotation([dark] * 7 + [light], [light] * 8)[0]["pass"])
        with self.assertRaisesRegex(ValueError, "the stills hold no noise"):
            compare_rotation([dark] * 8, [light] * 8)

    def test_identity_and_single_code_difference(self):
        a = ((1, 1), [12345, 505, 65535])
        self.assertEqual(differences(a, a), dict.fromkeys(CHANNELS, {"mean": 0, "p99_9": 0}))
        self.assertEqual(differences(a, ((1, 1), [12346, 505, 65535]))["red"], {"mean": 1, "p99_9": 1})

    def test_nearest_rank_p99_9(self):
        a = ((1000, 1), [0] * 3000)
        b = ((1000, 1), [0] * 2994 + [4, 0, 0, 65535, 0, 0])
        self.assertEqual(differences(a, b)["red"], {"mean": 65.539, "p99_9": 4})

    def test_creep_removes_only_the_expected_motion(self):
        self.assertEqual(line_edges([0, 0, 100, 100, 0], 10), [11.5, 13.5])
        self.assertAlmostEqual(residual([[9, 11]], [[8, 12.25]], [10], 2), 0.25)

    def test_compare_a_png_with_itself(self):
        def chunk(name, data):
            return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

        scratch = Path(__file__).resolve().parents[3] / "out" / "codex"
        scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=scratch) as directory:
            path = Path(directory) / "still.png"
            sample = (12345, 505, 65535)
            path.write_bytes(PNG_HEADER[:8] + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 16, 2, 0, 0, 0))
                             + chunk(b"IDAT", zlib.compress(struct.pack(">BHHH", 0, *sample))) + chunk(b"IEND", b""))
            first = decode(path, self.ffmpeg, sixteen=True)
            self.assertEqual(tuple(first[1]), sample)
            self.assertEqual(differences(first, decode(path, self.ffmpeg, sixteen=True)),
                             dict.fromkeys(CHANNELS, {"mean": 0, "p99_9": 0}))
            average = Path(directory) / "average.png"
            write_rgb16(average, self.ffmpeg, first[0], first[1])
            self.assertEqual(decode(average, self.ffmpeg, sixteen=True), first)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    sub = parser.add_subparsers(dest="command", required=True)
    compare = sub.add_parser("compare")
    compare.add_argument("first", type=Path)
    compare.add_argument("second", type=Path)
    m1 = sub.add_parser("m1")
    m1.add_argument("root", type=Path)
    control_run = sub.add_parser("control")
    control_run.add_argument("root", type=Path)
    sub.add_parser("test")
    args = parser.parse_args()
    if args.command == "test":
        StillTests.ffmpeg = args.ffmpeg
        return not unittest.TextTestRunner().run(unittest.defaultTestLoader.loadTestsFromTestCase(StillTests)).wasSuccessful()
    if args.command == "compare":
        stats = differences(*(decode(path, args.ffmpeg, sixteen=True) for path in (args.first, args.second)))
        print(json.dumps(stats, indent=2))
        return 0
    if args.command == "control":
        results = control(args.root, args.ffmpeg)
        output = args.root / "control-summary.json"
        output.write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
        print(output)
        return not results["pass"]
    card = jitter(args.root, args.ffmpeg)
    cabin = interior(args.root, args.ffmpeg)
    passed = all(run["pass"] for site in card.values() for run in site.values()) and all(
        site["pass"] for site in cabin["sites"].values())
    output = args.root / "m1-summary.json"
    output.write_text(json.dumps({"pass": passed, "jitter": card, "interior": cabin}, indent=2) + "\n", encoding="utf-8")
    print(f"M1 {'passed' if passed else 'failed'}: {output}")
    return not passed


if __name__ == "__main__":
    sys.exit(main())
