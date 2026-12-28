# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare client reconstruction on two public fixtures. No live inputs."""

import argparse
import hashlib
import json
import re
import subprocess as sp
import tempfile
from collections import defaultdict
from pathlib import Path

import numpy as np
from rgb444 import pop_frame
from sdr import ROOT, chart, compile_probe, read_pixels

W, H = 1920, 1080


def edge_mask(rgb):
    # Take both sides of horizontal and vertical RGB transitions in the
    # reference, never a gradient computed on one of the competing outputs.
    edge = np.zeros(rgb.shape[:2], dtype=bool)
    for dim in (0, 1):
        diff = np.abs(np.diff(rgb.astype(np.int16), axis=dim)).max(axis=-1) > 48
        if dim == 0:
            edge[:-1] |= diff
            edge[1:] |= diff
        else:
            edge[:, :-1] |= diff
            edge[:, 1:] |= diff
    return edge


def letters(top=0):
    # motion.html uses 40px rows, text starting at x=20 and x=78,
    # bars from x=449, saturated line pairs at x=664..751.
    row, col = np.ogrid[:288, :448]
    y = (top + row) % 40
    return (col >= 8) & (col < 432) & (y >= 4) & (y < 36)


def scroll(probe, motion, lut):
    """Decode a synthetic --bench-chart stream, keeping no frame history in the shader."""
    source = np.fromfile(motion / "public-motion.rgb", np.uint8)
    page = source[1920 * 1080 * 3 :].reshape(1024, 768, 3)[:960, :448]
    assert np.array_equal(
        page[:288], source[: 1920 * 1080 * 3].reshape(1080, 1920, 3)[416:704, 576:1024]
    )
    page = lut[page].astype(np.int16)
    names = ["base", "edges", "guided", "glyph", "adaptive444", "hybrid"]
    line = 288 * 448 * 4
    groups = defaultdict(list)
    counts = defaultdict(int)
    totals = defaultdict(int)
    checked = 0
    prev = prev_mask = prior_top = prior_ref = None
    source_file = motion / "fast-01.public"
    with (
        source_file.open("rb") as stream,
        sp.Popen(
            [probe, "1920", "1080", "--scroll"], cwd=ROOT, stdin=stream, stdout=sp.PIPE
        ) as proc,
    ):
        for i in range(1800):
            tick = min(i % 600, 360)
            top = tick * 960 // 360
            mask = np.frombuffer(proc.stdout.read(63), np.uint8).reshape(9, 7)
            frames = np.frombuffer(
                proc.stdout.read(len(names) * line), np.uint8
            ).reshape(len(names), 288, 448, 4)
            assert (frames[:, :, :, 3] == 255).all()
            detail = mask.repeat(32, 0).repeat(64, 1)
            # Validate all 63 tiles in the viewport, including their edges.
            assert np.array_equal(
                frames[5], np.where(detail[:, :, None], frames[4], frames[3])
            ), i
            checked += detail.size
            full = bool(mask.all())
            kind = "scroll" if tick < 360 else "restored" if full else "settling"
            totals["full" if full else "partial" if mask.any() else "base_only"] += 1
            ref = page[(top + np.arange(288)) % 960]
            region = letters(top) & edge_mask(ref)
            region[[0, -1]] = False  # Only pixels with both vertical neighbours.
            roi = frames[:, :, :, 2::-1]
            error = np.abs(roi[:, region] - ref[region])
            assert error.size
            # Fail on a frame/offset mismatch before scoring the reconstruction.
            assert error[0].mean() < 22, (i, error[0].mean())
            groups[kind].append(error.mean(axis=(1, 2)))
            counts[kind] += error.shape[1]
            if 0 < tick < 360:
                assert prev is not None and prior_top is not None
                dy = top - prior_top
                same = region[:-dy] & prev_mask[dy:]
                assert np.array_equal(ref[:-dy][same], prior_ref[dy:][same])
                change = np.abs(
                    roi[:, :-dy][:, same].astype(np.int16) - prev[:, dy:][:, same]
                )
                groups["aligned_change"].append(change.mean(axis=(1, 2)))
                counts["aligned_change"] += change.shape[1]
            prev, prev_mask, prior_top, prior_ref = roi, region, top, ref
        assert not proc.stdout.read(1) and proc.wait(timeout=5) == 0
    assert len(groups["scroll"]) == 1080 and len(groups["aligned_change"]) == 1077
    result = {
        "wire_sha256": hashlib.sha256(source_file.read_bytes()).hexdigest(),
        "mask_pixels_checked": checked,
        "coverage": dict(totals),
    }
    for key, values in groups.items():
        results = np.array(values)
        result[key] = {
            "frames": len(values),
            "edge_pixels": counts[key],
            "mae_frame_mean": dict(zip(names, results.mean(axis=0).round(4).tolist())),
            "mae_frame_p95": dict(
                zip(names, np.percentile(results, 95, axis=0).round(4).tolist())
            ),
            "improved_vs_base": int((results[:, 3] < results[:, 0]).sum()),
        }
    assert (
        result["scroll"]["mae_frame_mean"]["glyph"]
        < result["scroll"]["mae_frame_mean"]["base"]
    )
    assert (
        result["aligned_change"]["mae_frame_mean"]["glyph"]
        < result["aligned_change"]["mae_frame_mean"]["base"]
    )
    return result


def evaluate(tmp, name, primary, source, masks, side=None, full_update=None):
    pic = tmp / name
    pic.write_bytes(primary)
    args = [tmp / "metal", str(W), str(H), pic]
    if side:
        packet, refresh = tmp / "layer", tmp / "refresh"
        packet.write_bytes(side[0])
        refresh.write_bytes(side[1])
        args.extend([packet, refresh, "444"])
    sp.run(args + ["--edges"], cwd=ROOT, check=True, stdout=sp.DEVNULL)
    frames = {
        "base": read_pixels(pic, W, H),
        "edges": read_pixels(str(pic) + ".text420", W, H),
        "guided": read_pixels(str(pic) + ".guided420", W, H),
        "glyph": read_pixels(str(pic) + ".glyph", W, H),
    }
    if side:
        frames["v3"] = read_pixels(packet, W, H)
        hybrid = read_pixels(str(packet) + ".glyph", W, H)
        # Only tile (0, ceil(7H/8/32)) was revoked by grid444.rs.
        expected = frames["v3"].copy()
        y = (H * 7 // 8 + 31) // 32 * 32
        expected[y : y + 32, :64] = frames["glyph"][y : y + 32, :64]
        assert np.array_equal(hybrid, expected)
    if full_update:
        assert full_update.startswith(primary)
        framed = b"".join(
            len(au).to_bytes(4, "big") + au for au in (primary, full_update)
        )
        raw = sp.run(
            [tmp / "metal", str(W), str(H), "--pipe"],
            cwd=ROOT,
            input=framed,
            stdout=sp.PIPE,
            check=True,
        ).stdout
        bgra = np.frombuffer(raw, dtype=np.uint8).reshape(2, H, W, 4)
        base, frames["v3"] = bgra[:, :, :, 2::-1].astype(np.int16)
        assert np.array_equal(frames["base"], base)
    if "stripe_edges" in masks:
        # Deliberately ambiguous 1px stripes must not acquire guessed hues.
        for mask in (
            masks["stripe_edges"],
            np.s_[384:528, 64:512],
            np.s_[560:704, 64:512],
            np.s_[384:528, 1408:1856],
            np.s_[560:704, 1408:1856],
        ):
            assert np.array_equal(frames["base"][mask], frames["glyph"][mask])
    results = {"sha256": hashlib.sha256(primary).hexdigest()}
    for region, mask in masks.items():
        results[region] = {}
        ref = source[mask].astype(np.int32)
        assert ref.size
        for key, frame in frames.items():
            error = np.abs(frame[mask].astype(np.int32) - ref)
            results[region][key] = {
                "pixels": ref.size // 3,
                "rgb_mae": round(float(error.mean()), 4),
                "mae_p95": round(
                    float(np.percentile(error.reshape(-1, 3).mean(axis=1), 95)), 3
                ),
            }
    return results


def compare(static, motion, lab, replay=False):
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        compile_probe(tmp / "metal")
        source, bands = chart(W, H)
        assert source.tobytes() == (static / "1920.rgb").read_bytes()
        base = (static / "1920-rgb.hevc").read_bytes()
        pair = [
            (static / ("1920-rgb.wpp." + name)).read_bytes()
            for name in ("packet", "refresh")
        ]
        assert all(p.startswith(base) for p in pair)
        # The refresh fixture invalidates one tile at x=0. Skip that column.
        area = {
            "rows": np.s_[bands[6] + 4 : bands[7] - 4, 64 : W - 4],
            "columns": np.s_[bands[7] + 4 : H - 4, 64 : W - 4],
        }
        stripes = evaluate(tmp, "chart", base, source, area, side=pair)

        # Both --bench-chart at tick zero and --bench use the same viewport.
        rgb = np.frombuffer(
            (motion / "public-motion.rgb").read_bytes(), np.uint8, count=W * H * 3
        ).reshape(H, W, 3)
        values = re.findall(r"\d+", (lab / "lut.h").read_text().split("{", 1)[1])
        lut = np.array([int(v) for v in values], np.uint8)
        assert len(lut) == 256
        ref = lut[rgb].astype(np.int16)
        au, _ = pop_frame((motion / "fast-01.public").read_bytes(), True)
        edges = edge_mask(ref)
        roi = np.zeros_like(edges)
        roi[416:704, 576:1344] = True
        text = np.zeros_like(edges)
        text[416:704, 576:1024] = letters()
        y, x = np.ogrid[:H, :W]
        lines = (
            roi
            & (x >= 576 + 664)
            & (x < 576 + 752)
            & ((y - 416) % 40 >= 6)
            & ((y - 416) % 40 < 34)
        )
        bars = roi & (x >= 576 + 432) & (x < 576 + 652)
        assert not np.any(text & (lines | bars))
        # Keep the old, mixed-region numbers reproducible, but never use
        # them to characterize glyphs. The striped stress test dominates.
        masks = {
            "viewport": roi,
            "strong_edges": roi & edges,
            "text": text,
            "letter_edges": text & edges,
            "bar_edges": bars & edges,
            "stripe_edges": lines & edges,
            "other_edges": roi & edges & ~(text | lines | bars),
        }
        update = None
        if (motion / "still-pair").is_file():
            assert (motion / "still-base").read_bytes() == au
            update = (motion / "still-pair").read_bytes()
        still = evaluate(tmp, "motion", au, ref, masks, full_update=update)
        assert (
            still["letter_edges"]["glyph"]["rgb_mae"]
            < still["letter_edges"]["base"]["rgb_mae"]
        )
        result = {"sdr": stripes, "motion": still}
        if replay:
            result["replay"] = scroll(tmp / "metal", motion, lut)
        return result


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Metal checks require Python assertions")
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument(
        "--scroll",
        action="store_true",
        help="check all 1800 frames of the public motion fixture",
    )
    cli.add_argument("static", type=Path, help="SDR chart, MPP IDR and v3 WPP packets")
    cli.add_argument(
        "motion", type=Path, help="public RGB fixture and --bench-chart stream"
    )
    cli.add_argument("lab", type=Path, help="live-hdmi directory containing lut.h")
    args = cli.parse_args()
    print(
        json.dumps(compare(args.static, args.motion, args.lab, args.scroll), indent=2)
    )
