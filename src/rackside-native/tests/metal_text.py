# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthetic glyphs through HEVC, the Prizma 422 worker, VideoToolbox and Metal."""

import argparse
import hashlib
import json
import subprocess as sp
import tempfile
from pathlib import Path

import numpy as np
from metal_edges import H, W, edge_mask
from sdr import ROOT, attach422, compile_probe, encode, read_pixels, samples

# Coverage is independent of chroma. The nearly isoluminant pairs and
# neutral control are included in the aggregate, even if they do not gain.
COLORS = {
    "dark": ((18, 28, 42), (116, 230, 180)),
    "light": ((243, 246, 249), (17, 97, 214)),
    "accent": ((18, 18, 18), (240, 80, 52)),
    "warning": ((255, 255, 255), (208, 38, 51)),
    "blue": ((0, 0, 0), (0, 0, 255)),
    "vivid": ((240, 244, 228), (160, 44, 235)),
    "mono": ((248, 248, 248), (30, 30, 30)),
    "tinted": ((12, 45, 120), (246, 219, 93)),
    "subtle": ((105, 106, 119), (103, 125, 151)),
    "redblue": ((19, 77, 220), (225, 20, 99)),
    "isoluma": ((182, 0, 0), (0, 54, 0)),
    "green": ((0, 0, 0), (0, 255, 0)),
}


def fixture(ink):
    assert ink.shape == (192, 512)
    assert ink.reshape(6, -1).max(axis=1).min() > 128
    source = np.full((H, W, 3), 30, np.uint8)
    boxes = {}
    for n, (key, (bg, fg)) in enumerate(COLORS.items()):
        x, y = 96 + n % 3 * 576, 96 + n // 3 * 224
        source[y : y + 192, x : x + 512] = np.rint(
            bg + ink[:, :, None] / 255 * (np.array(fg) - bg)
        )
        mask = np.zeros((H, W), bool)
        mask[y + 3 : y + 189, x + 4 : x + 508] = True
        boxes[key] = mask
    area = np.logical_or.reduce(list(boxes.values()))
    edges = edge_mask(source)
    masks = {key: sel & edges for key, sel in boxes.items() if key != "subtle"}
    masks["all_edges"] = area & edges
    # This low-contrast pair has no 48-level edges. Report its full area.
    masks["subtle_area"] = boxes["subtle"]
    masks["all_area"] = area
    return source, masks


def measure(frames, ref, mask):
    assert mask.any()
    target = ref[mask].astype(np.int16)
    mae, p95, chroma = {}, {}, {}
    for key, frame in frames.items():
        err = frame[mask] - target
        rgb = np.abs(err).mean(axis=1)
        mae[key] = round(float(rgb.mean()), 4)
        p95[key] = round(float(np.percentile(rgb, 95)), 4)
        # Opponent-channel errors remove any common RGB brightness error.
        chroma[key] = round(float(np.abs(err[:, [0, 2]] - err[:, 1:2]).mean()), 4)
    return {
        "pixels": int(mask.sum()),
        "rgb_mae": mae,
        "rgb_p95": p95,
        "rg_bg_mae": chroma,
    }


def compare(tmp, codec, source, masks, qp):
    y, uv = samples(source)
    base = ((uv[::2] + uv[1::2]) // 2).astype(np.uint8)
    primary = tmp / f"glyph-{qp}.hevc"
    encode(y.tobytes() + base.tobytes(), primary, W, H, "120", qp=qp)
    args = [tmp / "metal", str(W), str(H), primary]
    paths = {
        "base": primary,
        "smooth": str(primary) + ".text420",
        "guided": str(primary) + ".guided420",
        "glyph": str(primary) + ".glyph",
    }
    report = {"base_sha256": hashlib.sha256(primary.read_bytes()).hexdigest()}
    if codec:

        def side(field):
            encoded = sp.run(
                [codec, "--stdin", str(W)], input=field, stdout=sp.PIPE, check=True
            ).stdout
            assert 0 < len(encoded) <= 65536
            report.update(
                side_bytes=len(encoded), side_sha256=hashlib.sha256(encoded).hexdigest()
            )
            return encoded

        pair, refresh = attach422(tmp / "grid", primary, y, uv, side)
        args += [pair, refresh]
        paths.update(
            adaptive422=pair,
            smooth422=str(pair) + ".text422",
            glyph422=str(pair) + ".glyph",
        )
    sp.run(args + ["--edges"], cwd=ROOT, check=True, stdout=sp.DEVNULL)
    frames = {k: read_pixels(p, W, H) for k, p in paths.items()}
    if codec:
        mask = np.fromfile(str(pair) + ".tiles", np.uint8)
        valid = np.unpackbits(mask, bitorder="little", count=1020).reshape(34, 30)
        assert 0 < valid.sum() < valid.size
        report["valid_tiles"] = int(valid.sum())
        invalid = ~valid.repeat(32, 0).repeat(64, 1)[:H].astype(bool)
        assert np.array_equal(frames["base"][invalid], frames["adaptive422"][invalid])
        assert np.array_equal(frames["glyph"][invalid], frames["glyph422"][invalid])
        # Same decoded frame before and after attaching the side. This is
        # a change in the rendered sample, not error relative to the source.
        jump = {}
        for before, after in (
            ("base", "adaptive422"),
            ("smooth", "smooth422"),
            ("glyph", "glyph422"),
        ):
            diff = np.abs(frames[after] - frames[before]).mean(axis=-1)
            jump[before] = {
                key: round(float(diff[mask].mean()), 4) for key, mask in masks.items()
            }
        assert jump["glyph"]["all_edges"] < jump["base"]["all_edges"]
        report["attach_422_rgb_change"] = jump
    report["samples"] = {k: measure(frames, source, m) for k, m in masks.items()}
    for before, after in [("base", "glyph"), ("adaptive422", "glyph422")]:
        if after not in frames:
            continue
        assert np.array_equal(
            frames[before][masks["mono"]], frames[after][masks["mono"]]
        )
        assert np.array_equal(
            frames[before][masks["isoluma"]], frames[after][masks["isoluma"]]
        )
        for metric in ("rgb_mae", "rg_bg_mae"):
            values = report["samples"]["all_edges"][metric]
            assert values[after] < values[before], (qp, metric, values)
    return report


def stress(tmp, ink):
    """Probe alternative horizontal sampling and synthetic subpixel fringes."""
    results = {}
    for scene in ("palette", "syntax", "fringe"):
        rng = np.random.default_rng(
            {"palette": 501, "syntax": 502, "fringe": 503}[scene]
        )
        rgb = np.full((H, W, 3), 128, np.uint8)
        area = np.zeros((H, W), bool)
        for j in range(4):
            for i in range(3):
                x, y = 96 + i * 576, 96 + j * 224
                for k in range(6):
                    sl = np.s_[y + k * 32 : y + (k + 1) * 32, x : x + 512]
                    a = ink[k * 32 : (k + 1) * 32, :].astype(np.float32) / 255
                    bg = rng.uniform(0, 255, size=(1, 1, 3))
                    fg = rng.uniform(0, 255, size=(1, 1, 3))
                    if scene == "syntax":
                        bg = np.full((1, 1, 3), 22 if (i + k) % 2 else 239)
                        fg = rng.uniform(0, 255, size=(32, 3)).repeat(16, axis=0)[
                            None, :, :
                        ]
                    if scene == "fringe":
                        bg = np.full((1, 1, 3), 26 if (k + i) % 2 else 235)
                        fg = 255 - bg
                        a = np.stack(
                            (
                                a * 0.67 + np.roll(a, -1, 1) * 0.33,
                                a,
                                a * 0.67 + np.roll(a, 1, 1) * 0.33,
                            ),
                            axis=-1,
                        )
                    if a.ndim == 2:
                        a = a[:, :, None]
                    rgb[sl] = np.clip(np.rint(bg + a * (fg - bg)), 0, 255)
                area[y + 2 : y + 190, x + 4 : x + 508] = True
        sel = area & edge_mask(rgb)
        y, centre = samples(rgb)
        phases = {"centred": centre}
        if scene == "palette":
            # Duplicating the left or right input sample implements the
            # two limiting cases without changing the measured luma.
            for side, start in (("left", 0), ("right", 1)):
                _, phases[side] = samples(rgb[:, start::2].repeat(2, 1))
        for phase, uv in phases.items():
            base = ((uv[::2] + uv[1::2]) // 2).astype(np.uint8)
            name = f"{scene}_{phase}"
            primary = tmp / (name + ".hevc")
            encode(y.tobytes() + base.tobytes(), primary, W, H, "120", qp=23)
            sp.run(
                [tmp / "metal", str(W), str(H), primary, "--edges"],
                cwd=ROOT,
                check=True,
                stdout=sp.DEVNULL,
            )
            frames = {
                key: read_pixels(str(primary) + ext, W, H)
                for key, ext in (
                    ("base", ""),
                    ("smooth", ".text420"),
                    ("guided", ".guided420"),
                    ("glyph", ".glyph"),
                )
            }
            result = measure(frames, rgb, sel)
            values = result["rgb_mae"]
            if scene == "fringe":
                assert values["glyph"] <= values["base"] + 0.05
            else:
                assert values["glyph"] < values["base"]
            results[name] = result
    return results


def run(tmp, stream, codec, with_stress=False):
    compile_probe(tmp / "metal")
    sp.run(
        [
            "clang",
            "-fobjc-arc",
            "-Wall",
            "-Wextra",
            "-Werror",
            ROOT / "tests/Glyphs.m",
            "-framework",
            "CoreText",
            "-framework",
            "Foundation",
            "-framework",
            "CoreGraphics",
            "-o",
            tmp / "glyphs",
        ],
        check=True,
    )
    if codec:
        sp.run(
            [
                "rustc",
                "--edition=2024",
                "-O",
                stream / "tests/fixtures/grid422.rs",
                "-o",
                tmp / "grid",
            ],
            check=True,
        )
    ink = np.frombuffer(sp.check_output([tmp / "glyphs"]), np.uint8).reshape(192, 512)
    source, masks = fixture(ink)
    result = {
        "chart_sha256": hashlib.sha256(source.tobytes()).hexdigest(),
        "qp": {str(q): compare(tmp, codec, source, masks, q) for q in (16, 23, 32)},
    }
    if with_stress:
        result["stress"] = stress(tmp, ink)
    if codec:
        assert len({r["side_sha256"] for r in result["qp"].values()}) == 1
    return result


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Metal checks require Python assertions")
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--stream", type=Path, default=ROOT.parents[2] / "Prizma-Stream")
    cli.add_argument(
        "--codec",
        type=Path,
        help="optional executable from Prizma-Stream/tests/build-detail-mac.sh",
    )
    cli.add_argument(
        "--stress",
        action="store_true",
        help="also test random colours, coloured runs and fringes",
    )
    args = cli.parse_args()
    with tempfile.TemporaryDirectory() as td:
        print(
            json.dumps(
                run(
                    Path(td),
                    args.stream,
                    args.codec and args.codec.resolve(),
                    args.stress,
                ),
                indent=2,
            )
        )
