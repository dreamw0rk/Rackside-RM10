# SPDX-License-Identifier: GPL-3.0-or-later
"""Analyze numeric evidence from the synthetic presentation harness."""

import argparse
import gzip
import json
import statistics as st
import struct
import subprocess as sp
import sys
from collections import Counter, defaultdict
from pathlib import Path

import numpy as np


def parse_events(path):
    times, codes = defaultdict(dict), defaultdict(dict)
    for line in path.read_text().splitlines():
        kind, index, stamp, value = line.split()
        number = int(index)
        times[kind][number] = int(stamp)
        codes[kind][number] = int(value)
    return times, codes


def summary(rows):
    shown = [r for r in rows if "P" in r]
    measured = [r for r in shown if "C" in r]
    moved = sum(r["moved"] for r in measured)
    assert measured and len(measured) <= len(shown)
    result = {
        "received": len(rows),
        "rendered": sum("G" in r for r in rows),
        "shown": len(shown),
        "checked": len(measured),
        "moved": moved,
        "percent": round(100 * moved / len(measured), 3),
        "per_received_percent": round(100 * moved / len(rows), 3),
    }
    for name, pair, source in (
        ("receive_to_present", "RP", shown),
        ("receive_to_gpu", "RG", rows),
        ("decode", "RD", rows),
        ("gpu", "KG", rows),
        ("after_gpu", "GP", shown),
    ):
        a, b = pair
        samples = [(r[b] - r[a]) / 1000 for r in source if b in r and a in r]
        assert len(samples) >= 0.8 * len(source) or name in ("gpu", "receive_to_gpu")
        result[name] = {
            "n": len(samples),
            "median": round(st.median(samples), 3),
            "p95": round(st.quantiles(samples, n=100, method="inclusive")[94], 3),
            "mean": round(st.mean(samples), 3),
        }
    return result


def load(path, swap, warm=720):
    t, v = parse_events(path)
    n = len(t["R"])
    assert n > warm and n % 720 == 0 and len(t["D"]) == n
    for begin in range(1, n + 1, 120):
        confirmed = sum(i in t["P"] for i in range(begin, begin + 120))
        if confirmed < 60:
            raise ValueError(
                f"Incomplete display feedback at frame {begin}. Discard this run."
            )
    groups = [[], []]
    for i in range(1 + warm, n + 1):
        j = int((((i - 1) // 60) % 4 in (1, 2)) != swap)
        if i in v["W"]:
            assert v["W"][i] == j
        data = {k: d[i] for k, d in t.items() if i in d}
        data["moved"] = bool(v["C"].get(i, 0) & 16)
        data["index"] = (i - 1) % 360
        groups[j].append(data)
    assert Counter(r["index"] for r in groups[0]) == Counter(
        r["index"] for r in groups[1]
    )
    return groups


def report(d, profiles):
    table = {}
    total = [[], []]
    for profile in profiles:
        both = [[], []]
        for order in ["ABBA", "BAAB"]:
            path = d / f"display-{profile}-{order}.ev"
            groups = load(path, order == "BAAB")
            for i, g in enumerate(groups):
                both[i].extend(g)
                total[i].extend(g)
        table[profile] = [summary(r) for r in both]
    table["combined"] = [summary(r) for r in total]
    return table


def tri(i, n):
    return n - abs(i % (2 * n) - n)


def point(i):
    return 1110 + tri((i % 360) * 6, 540), 320 + tri((i % 360) * 5, 450)


def generate(d, mixed):
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from burst120 import pack_clip

    cmd = [
        "ffmpeg",
        "-nostdin",
        "-v",
        "error",
        "-f",
        "rawvideo",
        "-pixel_format",
        "nv12",
        "-video_size",
        "1920x1080",
        "-framerate",
        "120",
        "-i",
        "pipe:0",
        "-c:v",
        "hevc_videotoolbox",
        "-realtime",
        "1",
        "-bf",
        "0",
        "-g",
        "180",
        "-b:v",
        "18M",
        "-bsf:v",
        "hevc_metadata=aud=insert",
        "-f",
        "hevc",
        "-y",
    ]
    proc = sp.Popen(cmd + [str(d / "desktop.hevc")], stdin=sp.PIPE)
    a = np.full((1080 + 540, 1920), 128, np.uint8)
    a[:1080, :960] = 187
    for y in range(64, 1020, 38):
        for i in range(15):
            u = i * 59 + 37
            a[y : y + 11, u : u + 22 : 3] = 72 + (y + i) % 32
            a[y + 3 : y + 14, u + 23 : u + 48 : 4] = 68
            a[y + 15, u : u + 43] = 100
    a[:1080:128, 960:] = 127
    a[:36, :] = 58
    if mixed:
        # A second scene crosses text-like strokes as well as open space.
        # The glyphs do not move or track the synthetic cursor.
        for top in range(256, 928, 96):
            for left in range(1024, 1850, 55):
                for i in range(6):
                    x = left + i * 7
                    length = 8 + (i + top + left) % 5
                    a[top : top + length, x : x + 2] = 44
                    a[top + 2 : top + 4, x : x + 5] = 64
                    a[top + 4 : top + length, x + 4 : x + 5] = 54
                    if i % 2:
                        a[top + length - 2 : top + length, x : x + 4] = 52
            a[top + 17, 1024:1874] = 100
    arrow = [
        "#",
        "##",
        "#.#",
        "#..#",
        "#...#",
        "#....#",
        "#.....#",
        "#......#",
        "#.......#",
        "#........#",
        "#.........#",
        "#..........#",
        "#.....######",
        "#..#..#",
        "#.# #..#",
        "##  #..#",
        "#    #..#",
        "     #..#",
        "      ##",
    ]
    a0 = np.array(
        [
            (j, i, 16 if c == "#" else 235)
            for j, row in enumerate(arrow)
            for i, c in enumerate(row)
            if c != " "
        ]
    ).T
    a1 = np.array(
        [
            (j, i, 225 if i == 0 or j == 0 or i * 5 > 4 * j - 6 else 32)
            for j in range(23)
            for i in range(19)
            if (j <= 16 and i * 5 <= 4 * j)
            or (j > 12 and i >= j // 3 and i <= j // 3 + 3)
        ]
    ).T
    with (d / "path.dat").open("wb") as f:
        for k in range(360):
            img = a.copy()
            mx = tri(k * 7, 420)
            my = tri(k * 4, 360)
            img[my + 64 : my + 384, mx + 72 : mx + 456] = 99
            img[my + 82 : my + 382 : 21, mx + 83 : mx + 443] = 182
            img[1080 + my // 2 + 32 : 1080 + my // 2 + 192, mx + 72 : mx + 456 : 2] = (
                164
            )
            x, y = point(k)
            dy, dx, shade = a0 if k < 180 else a1
            img[y + dy, x + dx] = shade
            f.write(struct.pack("<ii", x, y))
            proc.stdin.write(img.tobytes())
    proc.stdin.close()
    assert proc.wait() == 0
    pack_clip((d / "desktop.hevc").read_bytes(), d / "desktop.rnb", 360)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument(
        "--trace",
        type=Path,
        help="Optional gzipped, seven-column frame time trace (microseconds)",
    )
    parser.add_argument(
        "--mixed",
        action="store_true",
        help="Cross stationary strokes during twelve different parts of --trace",
    )
    parser.add_argument("--report-only", action="store_true")
    args = parser.parse_args()
    d = args.folder.resolve()
    if args.mixed and not args.trace:
        parser.error("--mixed requires --trace")
    profiles = {"steady": [8333, 8333, 8334] * 960}
    if args.trace:
        with gzip.open(args.trace, "rt") as trace:
            times = np.loadtxt(trace, usecols=2, dtype=np.int64)

        def segment(seconds):
            index = np.searchsorted(times, times[0] + seconds * 1000000)
            intervals = np.diff(times[index : index + 361])
            if len(intervals) != 360 or min(intervals) < 0 or max(intervals) > 500000:
                raise ValueError("Invalid or incomplete timing trace")
            return intervals

        if args.mixed:
            warmup = profiles["steady"][:720]
            profiles = {
                "mixed": np.concatenate(
                    [warmup] + [segment(k) for k in range(15, 600, 50)]
                )
            }
        else:
            profiles["wifi"] = np.tile(segment(120), 8)
            profiles["busy"] = np.tile(segment(448), 8)
    if not args.report_only:
        generate(d, args.mixed)
        for key, gaps in profiles.items():
            np.savetxt(d / (key + ".us"), gaps, fmt="%d")
            for order in ("ABBA", "BAAB"):
                with (d / f"display-{key}-{order}.ev").open("wb") as f:
                    sp.run(
                        [str(d / "PresentedCursor"), order, "desktop.rnb", key + ".us"],
                        cwd=d,
                        check=True,
                        timeout=75,
                        stdout=f,
                    )
    result = report(d, profiles)
    (d / "display-summary.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
