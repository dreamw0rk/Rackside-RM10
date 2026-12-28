# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthetic RGB3 fixture for the ARM64 MPP / NEON / x265 and Apple Metal path."""

import argparse
import json
import subprocess as sp
import tempfile
from pathlib import Path

import numpy as np
from sdr import ROOT, chart, compile_probe, read_pixels


def pop_frame(data, wire=False):
    length = int.from_bytes(data[:4], "big")
    offset = 5 if wire else 4
    if not 6 <= length <= 170000 or len(data) < length + offset:
        raise ValueError("invalid or partial test packet")
    if wire and data[4] != 1:
        raise ValueError("the MPP control must contain one IDR")
    return data[offset : offset + length], data[offset + length :]


def reference(w):
    h = {1920: 1080, 2304: 1440}[w]
    rgb, edges = chart(w, h)
    return h, rgb, edges


def prepare(w, packet):
    _h, rgb, _ = reference(w)
    primary, rest = pop_frame(packet, wire=True)
    assert not rest and len(primary) <= 100000
    return len(primary).to_bytes(4, "big") + primary + rgb.tobytes()


def analyze(w, primary, answer):
    h, rgb, edges = reference(w)
    pair, rest = pop_frame(answer)
    mask, end = pop_frame(rest)
    assert not end and pair.startswith(primary) and mask.startswith(primary)
    with tempfile.TemporaryDirectory() as scratch:
        tmp = Path(scratch)
        base, packet, refresh = (tmp / x for x in ("base", "packet", "refresh"))
        for path, data in [(base, primary), (packet, pair), (refresh, mask)]:
            path.write_bytes(data)
        compile_probe(tmp / "metal")
        sp.run(
            [tmp / "metal", str(w), str(h), base, packet, refresh, "444"],
            check=True,
            cwd=ROOT,
        )
        raw = read_pixels(base, w, h)
        enhanced = read_pixels(packet, w, h)
    # A channel swap, limited white interpreted as full or a broken row
    # stride must fail before treating improvements on stripes as evidence.
    errors = []
    for i in range(24):
        line, col = divmod(i, 8)
        field = np.s_[
            edges[line] + 12 : edges[line + 1] - 12,
            col * w // 8 + 12 : (col + 1) * w // 8 - 12,
        ]
        errors.append(
            float(np.abs(raw[field].mean(axis=(0, 1)) - rgb[field][0, 0]).max())
        )
    assert max(errors) < 8, ("unexpected RGB3 matrix/order", max(errors))
    row = (7 * h // 8 + 31) // 32 * 32
    excluded = np.s_[row : row + 32, :64]
    assert np.array_equal(raw[excluded], enhanced[excluded])
    assert np.abs(raw[excluded] - rgb[excluded]).mean() > 40
    stripes = {}
    for label, y0, y1 in [("rows", edges[6], edges[7]), ("columns", edges[7], h)]:
        stripes[label] = {}
        for tag, left, right in [("rb", 64, w // 2), ("gm", w // 2, w)]:
            area = np.s_[y0:y1, left:right]
            sample = np.s_[y0 + 32 : y0 + 40, left + 64 : left + 76]
            images = (rgb, raw, enhanced)
            err = [float(np.abs(pic[area] - rgb[area]).mean()) for pic in images]
            assert err[1] > 40 and err[2] < 3, (label, tag, err)
            stripes[label][tag] = {
                "mae": [round(e, 3) for e in err],
                "source": rgb[sample].tolist(),
                "base": raw[sample].tolist(),
                "detail": enhanced[sample].tolist(),
            }
    return {
        "size": [w, h],
        "primary_bytes": len(primary),
        "update_bytes": len(pair) - len(primary),
        "mask_bytes": len(mask) - len(primary),
        "max_field_mean_error": round(max(errors), 3),
        "changed_tile_max": 0,
        "stripes": stripes,
    }


def compare_snapshot(probe, rgb, primary, reply):
    """Replay a single consented RGB3 buffer. Return aggregate errors only.

    Both HEVC packets must represent the same picture. The --pipe probe
    rejects a missing v3 layer or any mask that omits a tile. No frame,
    encoded packet or decoded image is written to a path.
    """
    h, w, channels = rgb.shape
    if (w, h) not in ((1920, 1080), (2304, 1440)) or channels != 3 or rgb.dtype != np.uint8:
        raise ValueError("expected packed RGB3")
    pair, rest = pop_frame(reply)
    if rest or not pair.startswith(primary) or len(pair) <= len(primary):
        raise ValueError("expected one complete v3 packet")
    framed = len(primary).to_bytes(4, "big") + primary + reply
    output = sp.run(
        [Path(probe).resolve(), str(w), str(h), "--pipe"],
        input=framed,
        stdout=sp.PIPE,
        stderr=sp.PIPE,
        cwd=ROOT,
        check=True,
        timeout=15,
    ).stdout
    bgra = np.frombuffer(output, np.uint8).reshape(2, h, w, 4)
    if not np.all(bgra[:, :, :, 3] == 255):
        raise ValueError("invalid offscreen output")
    base, enhanced = bgra[:, :, :, 2::-1].astype(np.int16)
    source = rgb.astype(np.int16)

    def mae(array):
        return round(float(np.abs(array).mean()), 3)

    def chroma(image):
        return image[:, :, [0, 2]] - image[:, :, 1:2]

    ref = chroma(source)
    report = {
        "tiles": ((w + 63) // 64) * ((h + 31) // 32),
        "rgb_mae": [mae(img - source) for img in (base, enhanced)],
        "color_mae": [mae(chroma(img) - ref) for img in (base, enhanced)],
    }
    for axis, label in [(1, "x"), (0, "y")]:
        transitions = np.diff(ref, axis=axis)
        strong = np.abs(transitions).max(axis=2) > 48
        phase0 = strong.take(np.arange(0, strong.shape[axis], 2), axis=axis)
        stats = {"edges": int(strong.sum()), "phase0": int(phase0.sum())}
        if strong.any():
            delta = [np.diff(chroma(img), axis=axis)[strong] for img in (base, enhanced)]
            stats["delta_mae"] = [mae(d - transitions[strong]) for d in delta]
            stats["retained_pct"] = [
                round(float((np.abs(d).max(axis=1) > 24).mean() * 100), 2)
                for d in delta
            ]
        report[label] = stats
    return report


def main():
    if not __debug__:
        raise RuntimeError("assertions required")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["chart", "prepare", "check"])
    parser.add_argument("width", type=int, choices=[1920, 2304])
    parser.add_argument("directory", type=Path)
    a = parser.parse_args()
    folder = a.directory.resolve()
    folder.mkdir(parents=True, exist_ok=True)
    prefix = folder / str(a.width)
    if a.command == "chart":
        _, rgb, _ = reference(a.width)
        prefix.with_suffix(".rgb").write_bytes(rgb.tobytes())
        return
    wire = prefix.with_suffix(".wire").read_bytes()
    if a.command == "prepare":
        prefix.with_suffix(".in").write_bytes(prepare(a.width, wire))
        return
    primary, rest = pop_frame(wire, wire=True)
    assert not rest
    result = analyze(a.width, primary, prefix.with_suffix(".out").read_bytes())
    prefix.with_suffix(".json").write_text(json.dumps(result) + "\n")
    print("PASS full-range RGB fixture, both axes and changed tile")


if __name__ == "__main__":
    main()
