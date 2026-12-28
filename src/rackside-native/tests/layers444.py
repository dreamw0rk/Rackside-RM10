# SPDX-License-Identifier: GPL-3.0-or-later
"""Attribute 444 errors to base and auxiliary HEVC on the public, static HD fixture."""

import argparse
import json
import re
import subprocess as sp
import tempfile
from pathlib import Path

import numpy as np
from metal_edges import H, W, edge_mask, letters
from sdr import ADAPTER, ROOT

SIZE = W * H * 3 // 2


def decode(au):
    return sp.run(
        [
            "ffmpeg",
            "-v",
            "error",
            "-i",
            "pipe:0",
            "-frames:v",
            "1",
            "-pix_fmt",
            "nv12",
            "-f",
            "rawvideo",
            "pipe:1",
        ],
        input=au,
        stdout=sp.PIPE,
        check=True,
    ).stdout


def planes(data):
    assert len(data) == SIZE
    raw = np.frombuffer(data, np.uint8).astype(np.float32)
    return raw[: W * H].reshape(H, W), raw[W * H :].reshape(H // 2, W // 2, 2)


def join(base, side):
    """The same two saturating steps and video-range BT.709 as Video.metal."""
    y, uv = base
    horizontal, vertical = side
    delta = np.stack([horizontal[:, : W // 2], horizontal[:, W // 2 :]], axis=-1) - 128
    row = np.empty_like(delta)
    row[::2] = np.clip(uv + (vertical - 128), 0, 255)
    row[1::2] = np.clip(uv - (vertical - 128), 0, 255)
    restored = np.empty((H, W, 2), np.float32)
    restored[:, ::2] = np.clip(row + delta, 0, 255)
    restored[:, 1::2] = np.clip(row - delta, 0, 255)
    cb, cr = restored.transpose(2, 0, 1) - 128
    color = np.stack(
        [1.5748 * cr, -0.187324 * cb - 0.468124 * cr, 1.8556 * cb], axis=-1
    )
    rgb = (y[:, :, None] - 16) * (255 / 219) + color * (255 / 224)
    return np.rint(np.clip(rgb, 0, 255)).astype(np.int16)


def analyze(motion, lab):
    first = (motion / "still-base").read_bytes()
    paired = (motion / "still-pair").read_bytes()
    assert paired.startswith(first) and len(paired) > len(first)
    raw = np.fromfile(motion / "public-motion.rgb", np.uint8, count=W * H * 3).reshape(
        H, W, 3
    )
    codes = re.findall(r"\d+", (lab / "lut.h").read_text().split("{", 1)[1])
    assert len(codes) == 256
    source = np.array([int(v) for v in codes], np.uint8)[raw]
    with tempfile.TemporaryDirectory() as td:
        helper = Path(td) / "layers"
        sp.run(
            [
                "clang",
                "-O3",
                "-Wall",
                "-Werror",
                "-I",
                ADAPTER,
                "-I",
                ADAPTER.parent / "dual444",
                ROOT / "tests/Layer444.c",
                "-o",
                helper,
            ],
            check=True,
        )
        binary = sp.run(
            [helper],
            input=source.tobytes() + paired[len(first) :],
            stdout=sp.PIPE,
            check=True,
        ).stdout
    raw_base, raw_matched, raw_side = [
        planes(binary[i * SIZE : (i + 1) * SIZE]) for i in range(3)
    ]
    compressed_base = planes(decode(first))
    compressed_side = planes(decode(binary[3 * SIZE :]))
    area = np.zeros((H, W), bool)
    area[416:704, 576:1024] = letters()
    y, x = np.ogrid[:H, :W]
    lines = (
        (x >= 1240)
        & (x < 1328)
        & (y >= 416)
        & (y < 704)
        & ((y - 416) % 40 >= 6)
        & ((y - 416) % 40 < 34)
    )
    masks = {"letters": area & edge_mask(source), "stripes": lines, "text_area": area}
    runs = {
        "raw_matched": (raw_base, raw_matched),
        "raw_direct": (raw_base, raw_side),
        "only_y": ((compressed_base[0], raw_base[1]), raw_side),
        "only_uv": ((raw_base[0], compressed_base[1]), raw_side),
        "only_base": (compressed_base, raw_side),
        "only_residual": (raw_base, compressed_side),
        "both": (compressed_base, compressed_side),
    }
    results = {}
    for name, (base, side) in runs.items():
        error = np.abs(join(base, side) - source).mean(axis=-1)
        results[name] = {
            region: round(float(error[mask].mean()), 4)
            for region, mask in masks.items()
        }
    return results


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Layer checks require Python assertions")
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("motion", type=Path)
    cli.add_argument("lab", type=Path)
    args = cli.parse_args()
    print(json.dumps(analyze(args.motion, args.lab), indent=2))
