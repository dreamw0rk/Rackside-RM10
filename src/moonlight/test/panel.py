"""Generate the same NV12 benchmark surface for MPP and the offline scorer."""

import argparse
import hashlib
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont


def make(font, *, nv16=False):
    w, h = 1200, 780
    bg = Image.new("RGB", (w, h), "#f8fafc")
    draw = ImageDraw.Draw(bg)
    fonts = [ImageFont.truetype(str(font), size) for size in (12, 14, 16)]
    for row in range(30):
        y = row * 26
        dark = row % 10 >= 5
        draw.rectangle((0, y, 749, y + 25), fill=("#192537" if dark else "#f8fafc"))
        draw.line((0, y + 25, 749, y + 25), fill=("#34445d" if dark else "#d2dce5"))
        face = fonts[row % 3]
        draw.text(
            (10, y + 3),
            f"{row + 1:02}    Подключение  •  Режим экрана   2560 × 1440   /   60 Гц",
            fill=("#eff2ff" if dark else "#141e32"),
            font=face,
        )
        draw.text(
            (448, y + 3),
            "Сеть   0O1Il   Тест  АБВ  012345",
            fill=("#76caff" if dark else "#184fc5"),
            font=face,
        )
        draw.text(
            (683, y + 3), "12.48", fill=("#ff8759" if dark else "#c43120"), font=face
        )
    rgb = np.array(bg)
    rng = np.random.default_rng(873)
    y, x = np.mgrid[:h, :450]
    detail = (
        126
        + 31 * np.sin((x + y) / 23)
        + 36 * np.sin(x / 19) * np.cos(y / 33)
        + rng.integers(-37, 38, (h, 450))
    )
    rgb[:, 750:] = np.clip(
        np.stack([detail + 18, detail, detail - 32], axis=-1), 0, 255
    )
    r, g, b = rgb.astype(np.float64).transpose(2, 0, 1)
    luma = 0.2126 * r + 0.7152 * g + 0.0722 * b
    yy = 16 + 219 * luma / 255
    uv = np.stack(
        (
            128 + 112 * (b - luma) / (0.9278 * 255),
            128 + 112 * (r - luma) / (0.7874 * 255),
        ),
        axis=-1,
    )
    rows = 1 if nv16 else 2
    uv = uv.reshape(h // rows, rows, w // 2, 2, 2).mean(axis=(1, 3))
    return np.rint(yy).astype("u1").tobytes() + np.rint(uv).astype("u1").tobytes()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--font",
        type=Path,
        default=Path("/System/Library/Fonts/Supplemental/Arial.ttf"),
    )
    data = make(parser.parse_args().font)
    Path("build").mkdir(exist_ok=True)
    Path("build/qhd.nv12").write_bytes(data)
    print(len(data), hashlib.sha256(data).hexdigest())
