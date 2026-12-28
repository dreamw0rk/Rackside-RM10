# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the production decode and Metal queues without a screen, socket or HID."""

import argparse
import bisect
import gzip
import itertools
import json
import re
import struct
import subprocess as sp
from collections import defaultdict
from pathlib import Path


def clip(path):
    raw = sp.check_output(
        [
            "ffmpeg",
            "-nostdin",
            "-loglevel",
            "error",
            "-f",
            "lavfi",
            "-i",
            "testsrc2=s=640x368:r=120,pad=1920:1080:640:356:color=0x253349,drawgrid=w=128:h=64:t=1:c=white@0.12",
            "-frames:v",
            "180",
            "-c:v",
            "hevc_videotoolbox",
            "-realtime",
            "1",
            "-bf",
            "0",
            "-g",
            "180",
            "-b:v",
            "12M",
            "-bsf:v",
            "hevc_metadata=aud=insert",
            "-f",
            "hevc",
            "pipe:1",
        ]
    )
    pack_clip(raw, path, 180)


def pack_clip(raw, path, count):
    """Pack synthetic HEVC with one access unit per AUD, no B pictures."""
    frames, configs = [], {}
    prefix = b"\0\0\0\1"
    for nal in re.split(b"\0\0\0?\1", raw):
        if not nal:
            continue
        kind = (nal[0] >> 1) & 63
        if kind == 35:
            frames.append(bytearray())
        elif kind in (32, 33, 34):
            configs[kind] = prefix + nal
        elif kind < 32:
            frames[-1] += prefix + nal
    assert len(configs) == 3 and len(frames) == count
    with path.open("wb") as out:
        out.write(struct.pack("<4sI", b"RNB1", len(frames)))
        for idx, frame in enumerate(frames):
            key = 16 <= (frame[4] >> 1) <= 23
            assert key or idx
            if key:
                frame = b"".join(configs[k] for k in sorted(configs)) + frame
            out.write(struct.pack("<II", len(frame), key) + frame)


def quantiles(sample):
    values = sorted(sample)
    return (
        [values[round((len(values) - 1) * p)] for p in (0.5, 0.95, 1)] if values else []
    )


def stats(path):
    times = defaultdict(dict)
    winners = {}
    for row in path.read_text().splitlines():
        phase, n, t, k = row.split()
        times[phase][int(n)] = int(t)
        if phase == "b":
            winners[int(n)] = int(k)
    r, d, g = (times[k] for k in "RDG")
    assert len(r) == len(d) == len(times["I"]) and len(g) > 120
    ids = sorted(i for i in r if i > 120 and i <= len(r) - 12)
    bursts = [i for i in ids if times["I"][i] - times["I"][i - 1] >= 20000]
    packets = []
    catchup = []
    gpu_ids = sorted(g)
    for i in bursts:
        j = i
        while j + 1 <= len(r) and times["I"][j + 1] - times["I"][j] <= 1000:
            j += 1
        if j == i:
            continue
        # If the last picture is coalesced, time the first GPU completion
        # for that picture or a more recent one. Include both outcomes.
        pos = bisect.bisect_left(gpu_ids, j)
        if pos < len(gpu_ids):
            catchup.append(g[gpu_ids[pos]] - r[i])
        completed = [x for x in range(i, j + 1) if x in g]
        if completed:
            packets.append(
                (
                    completed[0] - i,
                    g[completed[-1]] - r[i],
                    j - completed[-1],
                    g[completed[0]] - r[i],
                )
            )
    waited = [i for i in winners if i in ids]
    return {
        "received": len(ids),
        "decoded": sum(i in d for i in ids),
        "gpu_jobs": sum(i in g for i in ids),
        "schedule_error_us": quantiles([abs(r[i] - times["I"][i]) for i in ids]),
        "interval_error_us": quantiles(
            [abs(r[i] - r[i - 1] - (times["I"][i] - times["I"][i - 1])) for i in ids]
        ),
        "decoder_us": quantiles([d[i] - r[i] for i in ids]),
        "drawable_us": quantiles(
            [times["a"][i] - times["A"][i] for i in ids if i in times["a"]]
        ),
        "known_bursts": len(bursts),
        "first_gpu_newer": sum(k[0] > 0 for k in packets),
        "last_frame_completed": sum(k[2] == 0 for k in packets),
        "gpu_first_us": quantiles([k[3] for k in packets]),
        "gpu_current_us": quantiles(catchup),
        "current_within_5ms": sum(t <= 5000 for t in catchup),
        "observed_catchups": len(catchup),
        "gpu_final_us": quantiles([k[1] for k in packets if k[2] == 0]),
        "receive_to_gpu_us": quantiles([g[i] - r[i] for i in ids if i in g]),
        "waits": len(waited),
        "wins": sum(winners[i] != i for i in waited),
        "wait_us": quantiles([times["b"][i] - times["a"][winners[i]] for i in waited]),
    }


def replay(check, trace):
    with gzip.open(trace, "rt") as f:
        rows = [tuple(map(int, line.split())) for line in f]
    entries = sorted(
        (row[col], phase, row[0]) for row in rows for phase, col in (("R", 2), ("D", 3))
    )
    feed = "".join(f"{phase} {n} {time}\n" for time, phase, n in entries)
    output = sp.check_output([check, "--replay"], input=feed, text=True)
    ready = {row[0]: row[3] for row in rows}
    waits, advances = [], []
    for line in output.splitlines():
        first, goal, budget = map(int, line.split())
        candidates = [
            n for n in range(first, goal + 1) if ready[n] <= ready[first] + budget
        ]
        advances.append(max(candidates) - first)
        waits.append(min(budget, ready[goal] - ready[first]))
    return {
        "decode_candidates": len(rows),
        "decisions": len(waits),
        "newer_ready": sum(a > 0 for a in advances),
        "win_frames": quantiles([a for a in advances if a > 0]),
        "modeled_wait_us": quantiles(waits),
    }


def run(opts):
    root = opts.output.resolve()
    output = {"percentiles": ["median", "p95", "max"]}
    if opts.trace:
        output["replay"] = replay(root / "Burst", opts.trace)
    if opts.replay_only:
        return output
    scene = root / "scene.rnb"
    clip(scene)
    modes = [
        ("steady", [8333] * opts.regular),
        ("bursts", [24300, 320, 380, 8333, 8333, 8334] * opts.groups),
    ]
    if opts.trace:
        with gzip.open(opts.trace, "rt") as f:
            ts = [int(line.split()[2]) for line in f]
        # Include the busiest window from the previously captured 10 min.
        relative = [(a - ts[0], b - a) for a, b in itertools.pairwise(ts)]
        section = [d for t, d in relative if 448000000 <= t < 468000000]
        if section:
            modes.append(("recorded_448_468_s", section))
    for mode, gaps in modes:
        timing = root / (mode + ".us")
        timing.write_text("".join(f"{k}\n" for k in [8333] * 120 + gaps + [8333] * 12))
        output[mode] = {}
        for n, policy in enumerate(
            ["reserve", "catch", "catch", "reserve"][: opts.runs]
        ):
            path = root / f"{mode}-{n}-{policy}.events"
            with path.open("w") as f:
                sp.run(
                    [root / "Burst120", policy, scene, timing],
                    stdout=f,
                    check=True,
                    timeout=100,
                )
            res = stats(path)
            assert not res["waits"] or policy == "catch"
            assert res["received"] == len(gaps)
            output[mode][f"{n}-{policy}"] = res
    return output


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", type=Path)
    parser.add_argument("--trace", type=Path)
    parser.add_argument("--groups", type=int, default=120)
    parser.add_argument("--regular", type=int, default=240)
    parser.add_argument("--runs", type=int, choices=[2, 4], default=4)
    parser.add_argument("--replay-only", action="store_true")
    args = parser.parse_args()
    assert 1 <= args.groups <= 1400 and 120 <= args.regular <= 8400
    print(json.dumps(run(args), indent=2))
