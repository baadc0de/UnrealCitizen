"""Compare 16-bit RGB stills and measure the anchor checker's edge motion."""

import argparse
from array import array
from itertools import combinations
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib


SITES = ("origin", "pole", "equator", "south45")
FAR_ROTATIONS = {"pole": 0, "equator": 90, "south45": 135}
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


def differences(first, second):
    shape, a = first
    size = shape[0] * shape[1]
    if shape != second[0] or size == 0:
        raise ValueError("the two stills need the same nonzero dimensions")
    b = second[1]
    rank = (999 * size + 999) // 1000
    stats = {}
    for channel, name in enumerate(CHANNELS):
        histogram = [0] * 65536
        total = 0
        for x, y in zip(a[channel::3], b[channel::3], strict=True):
            delta = abs(x - y)
            histogram[delta] += 1
            total += delta
        seen = 0
        for delta, count in enumerate(histogram):
            seen += count
            if seen >= rank:
                stats[name] = {"mean": total / size, "p99_9": delta}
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


def interior(root, ffmpeg):
    def still(label):
        return decode(root / "interior" / label / "png16" / "000000.png", ffmpeg, sixteen=True)

    origin = still("origin-0")
    repeats = [differences(origin, still(f"origin-{i}")) for i in range(1, 4)]
    limits = {
        channel: {metric: 1.2 * max(pair[channel][metric] for pair in repeats) for metric in ("mean", "p99_9")}
        for channel in CHANNELS
    }
    sites = {}
    for site in SITES[1:]:
        stats = differences(origin, still(site))
        sites[site] = {
            "difference": stats,
            "pass": all(value <= limits[channel][metric]
                        for channel, values in stats.items() for metric, value in values.items()),
        }
    return {"origin_pairs": repeats, "limits": limits, "sites": sites}


def channel_max(pairs):
    return {
        channel: {metric: max(pair[channel][metric] for pair in pairs) for metric in ("mean", "p99_9")}
        for channel in CHANNELS
    }


def compare_rotation(near, far):
    near_pairs = {f"{i + 1}-{j + 1}": differences(near[i], near[j]) for i, j in combinations(range(len(near)), 2)}
    far_pairs = {str(i + 1): differences(shot, far) for i, shot in enumerate(near)}
    near_max, far_max = channel_max(near_pairs.values()), channel_max(far_pairs.values())
    return {
        "near_pairs": near_pairs, "far_pairs": far_pairs, "near_max": near_max, "far_max": far_max,
        "pass": all(value <= 1.2 * near_max[channel][metric]
                    for channel, values in far_max.items() for metric, value in values.items()),
    }


def control(root, ffmpeg):
    def group(directory):
        def still(label):
            return decode(directory / label / "png16" / "000000.png", ffmpeg, sixteen=True)

        return [still(f"near-{i}") for i in range(1, 4)], still("far")

    shots = {site: group(root / "control" / site) for site in FAR_ROTATIONS}
    sites = {site: compare_rotation(*pair) for site, pair in shots.items()}
    turns = {
        site: {str(i): differences(a, b) for i, (a, b) in enumerate(zip(shots["pole"][0], shots[site][0], strict=True), 1)}
        for site in ("equator", "south45")
    }
    longer = {
        site: compare_rotation(*group(root / "control-512" / site))
        for site in FAR_ROTATIONS if (root / "control-512" / site).is_dir()
    }
    return {"sites": sites, "turns": turns, "warmup_512": longer}


class StillTests(unittest.TestCase):
    def test_control_uses_all_near_pairs_and_all_far_pairs(self):
        def pixel(red, green, blue):
            return (1, 1), [red, green, blue]

        near = [pixel(10, 4, 8), pixel(20, 2, 8), pixel(0, 0, 8)]
        passing = compare_rotation(near, pixel(24, 4, 8))
        self.assertEqual(passing["near_max"]["red"], {"mean": 20, "p99_9": 20})
        self.assertEqual(passing["far_max"]["red"], {"mean": 24, "p99_9": 24})
        self.assertEqual(len(passing["near_pairs"]), 3)
        self.assertEqual(len(passing["far_pairs"]), 3)
        self.assertTrue(passing["pass"])
        self.assertFalse(compare_rotation(near, pixel(25, 4, 8))["pass"])
        self.assertFalse(compare_rotation(near, pixel(24, 4, 9))["pass"])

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
        for site, result in results["sites"].items():
            print(f"{FAR_ROTATIONS[site]} degrees: {'pass' if result['pass'] else 'fail'}")
        print(output)
        return 0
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
