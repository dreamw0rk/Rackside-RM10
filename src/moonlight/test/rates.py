"""Compare matched synthetic QHD frames. Run from src/moonlight after the trials."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import subprocess

import numpy as np
import report


def ref(panel, i):
    # Identical to draw.c, in local moving-window coordinates. Wrap at 32 bits.
    y = np.roll(panel[:780], -4 * i, axis=0)
    uv = np.roll(panel[780:], -2 * i, axis=0)
    state = (127773 * (780 * i + np.arange(780, dtype=np.uint64) + 1)) & 0xFFFFFFFF
    for j in range(88):
        state = (state * 1664525 + 1013904223) & 0xFFFFFFFF
        y[:, 800 + j] = 60 + (state >> 25)
    return y, uv


def scores(y, uv, yy, uuv):
    def mse(a, b):
        return float(np.square(a.astype(np.float32) - b).mean(dtype=np.float64))

    def tiles(a):
        return (
            a[:776, :744]
            .astype(np.float64)
            .reshape(97, 8, 93, 8)
            .transpose(0, 2, 1, 3)
            .reshape(-1, 64)
        )

    # Non-overlapping 8x8 block SSIM on text with standard 8-bit stabilizers.
    a, b = tiles(y), tiles(yy)
    x, z = a.mean(axis=1), b.mean(axis=1)
    a -= x[:, None]
    b -= z[:, None]
    c1, c2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    ssim = (
        (2 * x * z + c1)
        / (x * x + z * z + c1)
        * (2 * (a * b).mean(axis=1) + c2)
        / ((a * a + b * b).mean(axis=1) + c2)
    )
    return dict(
        panel_y=mse(y, yy),
        text_y=mse(y[:, :744], yy[:, :744]),
        text_uv=mse(uv[:, :744], uuv[:, :744]),
        detail_y=mse(y[:, 750:], yy[:, 750:]),
        text_ssim=float(ssim.mean()),
    )


def aggregate(values):
    result = {}
    for k in values[0]:
        m = float(np.mean([v[k] for v in values]))
        if k.endswith("ssim"):
            result[k] = round(m, 6)
        else:
            result[k + "_psnr_db"] = round(10 * math.log10(255**2 / m), 3)
    result["text_y_frame_psnr_p05_median_db"] = [
        round(float(p), 3)
        for p in np.percentile(
            [10 * math.log10(255**2 / v["text_y"]) for v in values], [5, 50]
        )
    ]
    return result


def samples(f, indices, chosen, panel, export):
    table = sorted((indices[n], n) for n in chosen)
    # Each client row is one successfully decoded AU. MPP has no B frames.
    order = [n for _, n in table]
    if order != sorted(chosen):
        raise ValueError("Bad frame order")
    cmd = [
        "ffmpeg",
        "-nostdin",
        "-v",
        "error",
        "-xerror",
        "-threads",
        "4",
        "-i",
        str(f.with_suffix(".hevc")),
        "-vf",
        "crop=1800:780:40:130",
        "-fps_mode",
        "passthrough",
        "-pix_fmt",
        "nv12",
        "-f",
        "rawvideo",
        "pipe:1",
    ]
    values = []
    with subprocess.Popen(cmd, stdout=subprocess.PIPE) as ff:
        wanted = dict(table)
        for idx in range(len(f.read_text().splitlines())):
            data = ff.stdout.read(1170 * 1800)
            if len(data) != 1170 * 1800:
                raise ValueError("Truncated test stream")
            if idx not in wanted:
                continue
            n = wanted[idx]
            crop = np.frombuffer(data, dtype=np.uint8).reshape(1170, 1800)
            x = 10 * min(n % 120, 120 - n % 120)
            actual = crop[:, x : x + 1200]
            y, uv = ref(panel, n)
            score = scores(y, uv, actual[:780], actual[780:])
            if score["text_y"] > 1500:
                raise ValueError(f"Check alignment for {n} in {f}")
            values.append(score)
            if n == export:
                Path("build/ref-panel.nv12").write_bytes(np.vstack([y, uv]).tobytes())
                f.with_suffix(".panel").write_bytes(actual.tobytes())
        if ff.stdout.read(1) or ff.wait() != 0:
            raise ValueError("Decoder output did not match sample count")
    return values


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("files", type=Path, nargs="+")
    parser.add_argument("--count", type=int, default=48)
    parser.add_argument("--out", type=Path, default=Path("build/bitrates.json"))
    args = parser.parse_args()
    panel_file = Path("build/qhd.nv12")
    panel = np.fromfile(panel_file, dtype=np.uint8).reshape(1170, 1200)
    positions = {}
    grouped = {}
    for f in sorted(args.files):
        name, rate, _, mode = f.stem.split("-")
        if mode != "ml" or not f.with_suffix(".hevc").is_file():
            raise ValueError("Only synthetic Moonlight runs are accepted")
        mapping = positions[f] = {}
        r = report.process(f, indices=mapping)
        if r["matched"] != r["decoded_frames"] or r["nv12"]:
            raise ValueError(f"Ambiguous matches for {f}")
        grouped.setdefault(int(rate), []).append(f)
    common = sorted(set.intersection(*(set(v) for v in positions.values())))
    if len(common) < args.count:
        raise ValueError(f"Insufficient common indices: {len(common)}")
    chosen = [common[int(i)] for i in np.linspace(0, len(common) - 1, args.count)]
    export = chosen[len(chosen) // 2]
    print(
        "Common frames",
        len(common),
        "samples per run",
        len(chosen),
        "example",
        export,
        flush=True,
    )
    results = dict(
        panel_sha256=hashlib.sha256(panel.tobytes()).hexdigest(),
        common_indices=len(common),
        sample_indices=chosen,
        example_index=export,
        statistics="Synthetic 1440p60 HEVC over encrypted GameStream. ms = [median, p95], MPP input to Mac VideoToolbox decoded output, excluding HDMI, HID and screen. First 3 s and final 200 ms excluded. Mbps counts elementary stream bytes. PSNR with peak 255 from pooled MSE on matching frames. Text SSIM uses 8x8 blocks.",
        rates={},
    )
    for rate, files in sorted(grouped.items()):
        summary = report.summary(files)
        measurements = []
        for f, run in zip(files, summary["runs"]):
            values = samples(f, positions[f], chosen, panel, export)
            measurements.extend(values)
            run["quality"] = aggregate(values)
        pooled = summary["pooled"]["ml"]
        pooled["quality"] = aggregate(measurements)
        results["rates"][rate] = dict(**pooled, runs=summary["runs"])
        print(rate, pooled, flush=True)
    args.out.write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    main()
