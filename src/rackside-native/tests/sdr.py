# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthetic SDR chart through actual VideoToolbox and Prizma Metal on Apple Silicon."""

import argparse
import json
import subprocess as sp
import tempfile
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
ADAPTER = ROOT.parents[1] / "research/rm10-612/dual422"
PROFILES = {
    "fhd120": (1920, 1080, "120"),
    "qft60": (2304, 1440, "60"),
    "online5994": (2304, 1440, "60000/1001"),
}


def chart(w, h):
    # Blocks and gray steps start on even coordinates. Only the last two
    # bands deliberately contain frequencies above the 4:2:0 chroma limit.
    rgb = np.zeros((h, w, 3), dtype=np.uint8)
    colors = [
        (0, 0, 0),
        (255, 255, 255),
        (255, 0, 0),
        (0, 255, 0),
        (0, 0, 255),
        (0, 255, 255),
        (255, 0, 255),
        (255, 255, 0),
        (180, 55, 95),
        (20, 155, 128),
        (100, 85, 210),
        (210, 145, 90),
        (0, 116, 180),
        (192, 78, 29),
        (117, 147, 59),
        (112, 68, 154),
        (108, 172, 196),
        (204, 182, 122),
        (16, 16, 16),
        (32, 32, 32),
        (64, 64, 64),
        (128, 128, 128),
        (192, 192, 192),
        (235, 235, 235),
    ]
    edges = np.arange(9) * h // 16 * 2
    for i, pixel in enumerate(colors):
        y, x = divmod(i, 8)
        rgb[edges[y] : edges[y + 1], x * w // 8 : (x + 1) * w // 8] = pixel
    for i, codes in enumerate((range(256), range(17), range(235, 256)), 3):
        stops = np.arange(len(codes) + 1) * (w // 2) // len(codes) * 2
        for value, x0, x1 in zip(codes, stops, stops[1:]):
            rgb[edges[i] : edges[i + 1], x0:x1] = value
    for x, pair in enumerate(
        ([[255, 0, 0], [0, 0, 255]], [[0, 255, 0], [255, 0, 255]])
    ):
        block = rgb[:, x * w // 2 : (x + 1) * w // 2]
        block[edges[6] : edges[7]] = np.array(pair)[
            np.arange(edges[6], edges[7]) % 2, None
        ]
        block[edges[7] :] = np.array(pair)[np.arange(w // 2) % 2]
    return rgb, edges


def samples(rgb):
    r, g, b = rgb.astype(np.float64).transpose(2, 0, 1) / 255
    y = 0.2126 * r + 0.7152 * g + 0.0722 * b
    chroma = np.stack(
        ((b - y) / (2 * (1 - 0.0722)), (r - y) / (2 * (1 - 0.2126))), axis=2
    )
    uv = np.rint(128 + 112 * (chroma[:, ::2] + chroma[:, 1::2])).astype(np.int16)
    return np.rint(16 + 219 * y).astype(np.uint8), uv.reshape(y.shape)


def encode(raw, dest, w, h, fps, qp=None):
    quality = "lossless=1" if qp is None else f"qp={qp}"
    opts = (
        f"pools=1:frame-threads=1:no-info=1:log-level=error:keyint=1:{quality}:"
        "range=limited:colorprim=bt709:transfer=bt709:colormatrix=bt709"
    )
    sp.run(
        [
            "ffmpeg",
            "-v",
            "error",
            "-f",
            "rawvideo",
            "-pix_fmt",
            "nv12",
            "-s",
            f"{w}x{h}",
            "-r",
            fps,
            "-i",
            "pipe:0",
            "-frames:v",
            "1",
            "-c:v",
            "libx265",
            "-preset",
            "ultrafast",
            "-x265-params",
            opts,
            "-f",
            "hevc",
            dest,
        ],
        input=raw,
        check=True,
    )
    fields = (
        "width,height,pix_fmt,color_range,color_space,color_transfer,color_primaries"
    )
    info = json.loads(
        sp.check_output(
            [
                "ffprobe",
                "-v",
                "error",
                "-show_entries",
                "stream=" + fields,
                "-of",
                "json",
                dest,
            ]
        )
    )["streams"][0]
    assert [info[k] for k in fields.split(",")] == [
        w,
        h,
        "yuv420p",
        "tv",
        "bt709",
        "bt709",
        "bt709",
    ], info


def read_pixels(path, w, h):
    bgra = np.fromfile(str(path) + ".bgra", dtype=np.uint8).reshape((h, w, 4))
    assert np.all(bgra[:, :, 3] == 255)
    return bgra[:, :, 2::-1].astype(np.int16)


def compile_probe(out):
    sp.run(
        [
            "clang",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-Wno-unused-function",
            "-fobjc-arc",
            "-fblocks",
            "-I",
            ADAPTER,
            "-I",
            ADAPTER / "enhanced",
            ROOT / "tests/SDR.m",
            ROOT / "Chroma444.m",
            "-framework",
            "Metal",
            "-framework",
            "Foundation",
            "-framework",
            "CoreVideo",
            "-framework",
            "CoreMedia",
            "-framework",
            "VideoToolbox",
            "-o",
            out,
        ],
        check=True,
    )


def attach422(adapter, primary, y, uv, encode_detail):
    """Feed the server worker and return its IDR and revalidated mask."""
    h, w = y.shape
    pair, refresh = (primary.with_suffix(suffix) for suffix in (".pair", ".refresh"))
    uyvy = np.empty((h, w, 2), dtype=np.uint8)
    uyvy[:, :, 0], uyvy[:, :, 1] = uv, y
    # Use stdin for the owned snapshot and the independent IDR. Only
    # the background thread waits for the codec. EOF ends the response.
    with sp.Popen(
        [adapter, "attach", str(w), str(h), primary, pair, refresh],
        stdin=sp.PIPE,
        stdout=sp.PIPE,
    ) as worker:
        worker.stdin.write(uyvy.tobytes())
        worker.stdin.flush()
        residual = worker.stdout.read(w * h // 2)
        assert len(residual) == w * h // 2
        worker.stdin.write(encode_detail(residual))
        worker.stdin.close()
        if worker.wait(timeout=3):
            raise RuntimeError("4:2:2 worker rejected the test frame")
    return pair, refresh


def check(name, root, charts, adapter):
    w, h, fps = PROFILES[name]
    rgb, edges = chart(w, h)
    if charts:
        dest = charts / f"Prizma-SDR-{w}x{h}.png"
        if name != "online5994":
            sp.run(
                [
                    "ffmpeg",
                    "-v",
                    "error",
                    "-f",
                    "rawvideo",
                    "-pix_fmt",
                    "rgb24",
                    "-s",
                    f"{w}x{h}",
                    "-i",
                    "pipe:0",
                    "-frames:v",
                    "1",
                    "-y",
                    dest,
                ],
                input=rgb.tobytes(),
                check=True,
            )
    y, uv = samples(rgb)
    # Direct UYVY on VEPU511 floors the vertical average, including odd sums.
    base = ((uv[::2] + uv[1::2]) // 2).astype(np.uint8)
    primary = root / (name + ".hevc")
    encode(y.tobytes() + base.tobytes(), primary, w, h, fps)
    args = [root / "sdr", str(w), str(h), primary]
    if adapter:

        def encode_detail(residual):
            aux = root / (name + ".aux")
            encode(residual, aux, w, h // 3, fps)
            return aux.read_bytes()

        pair, refresh = attach422(adapter, primary, y, uv, encode_detail)
        args += [pair, refresh]
    sp.run(args, cwd=ROOT, check=True)
    out = read_pixels(primary, w, h)
    fields = int(np.abs(out[: edges[3]] - rgb[: edges[3]]).max())
    gray = int(np.abs(out[edges[3] : edges[6]] - rgb[edges[3] : edges[6]]).max())
    assert fields <= 2 and gray <= 1, (name, fields, gray)
    assert (out[0, 0] == 0).all() and (out[0, w // 8] == 255).all()
    print(
        f"{name}: 24 patches max error {fields}, gray 0..255 + 0..16 + 235..255 max {gray}, black 0 white 255"
    )
    if adapter:
        restored = read_pixels(pair, w, h)
        row = (h * 3 // 4 + 31) // 32 * 32
        excluded = np.s_[row : row + 32, :64]
        assert np.array_equal(out[excluded], restored[excluded])
        assert np.abs(out[excluded] - rgb[excluded]).mean() > 40
        for x in (0, w // 2):
            area = np.s_[edges[6] : edges[7], max(64, x) : x + w // 2]
            before = np.abs(out[area] - rgb[area]).mean()
            after = np.abs(restored[area] - rgb[area]).mean()
            assert before > 40 and after < 3, (before, after)
            print(f"  horizontal 1px RGB MAE {before:.3f} -> {after:.3f}")
        # Vertical stripes cannot be reconstructed from 4:2:2 samples.
        assert np.array_equal(out[edges[7] :], restored[edges[7] :])
        assert np.abs(restored[edges[7] :] - rgb[edges[7] :]).mean() > 40
        if charts:
            # Two adjacent pixels fully describe each repeating test pattern.
            # Export only these synthetic samples, never a desktop image.
            stripes = {}
            for axis, top in (("rows", edges[6]), ("columns", edges[7])):
                stripes[axis] = {}
                for label, left in (("rb", 128), ("gm", w // 2 + 128)):
                    region = np.s_[top : top + 2, left : left + 2]

                    stripes[axis][label] = {
                        "source": rgb[region].tolist(),
                        "base": out[region].tolist(),
                        "detail": restored[region].tolist(),
                    }
            report = {
                "profile": name,
                "max_field_error": fields,
                "max_gray_error": gray,
                "stripes": stripes,
            }
            (charts / f"{name}.json").write_text(json.dumps(report, indent=2) + "\n")


def main():
    if not __debug__:
        raise RuntimeError("SDR checks require Python assertions")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--charts", type=Path, help="export the two source PNGs for a 1:1 HDMI test"
    )
    parser.add_argument(
        "--stream", type=Path, help="Prizma-Stream checkout for the optional 4:2:2 test"
    )
    a = parser.parse_args()
    if a.charts:
        a.charts.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        compile_probe(root / "sdr")
        adapter = None
        if a.stream:
            adapter = root / "grid"
            sp.run(
                [
                    "rustc",
                    "--edition=2024",
                    "-O",
                    a.stream / "tests/fixtures/grid422.rs",
                    "-o",
                    adapter,
                ],
                check=True,
            )
        for name in PROFILES:
            check(name, root, a.charts, adapter)


if __name__ == "__main__":
    main()
