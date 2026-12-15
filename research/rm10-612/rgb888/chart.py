"""Validate just the known test page. Output no unrelated pixels or samples."""

from itertools import permutations
from statistics import mean, median

W, H = 1920, 1080
GREY = (0, 255, 32, 224, 96, 160, 8, 16, 64, 128, 235, 247)
COLORS = [(v,) * 3 for v in GREY] + [
    (r, g, b)
    for hi, lo in [(255, 0), (200, 50)]
    for r, g, b in [
        (hi, lo, lo),
        (lo, hi, lo),
        (lo, lo, hi),
        (lo, hi, hi),
        (hi, lo, hi),
        (hi, hi, lo),
    ]
]


def sample(raw, x, y, n):
    off = (y * W + x) * n
    return raw[off : off + n]


def align(raw, shift, reverse):
    if reverse:
        tmp = bytearray(raw)
        tmp[::3], tmp[2::3] = raw[2::3], raw[::3]
        raw = bytes(tmp)
    if not shift:
        return raw
    stride = W * 3
    return b"".join(
        raw[o + shift : o + stride] + raw[o : o + shift]
        for o in range(0, len(raw), stride)
    )


def check(raw, rgb):
    try:
        return validate(raw, rgb)
    except ValueError as error:
        if not rgb or len(raw) != W * H * 3:
            raise
        reason = str(error)
    # Require all six edges on three lines of the first gray row to match the observed byte phase.
    for reverse in (False, True):
        valid = []
        for y in (130, 131, 215):
            line = align(raw[y * 5760 : (y + 1) * 5760], 0, reverse)
            edges = [i for i in range(1, 5760) if abs(line[i] - line[i - 1]) > 14]
            if (
                len(edges) != 6
                or not 1 <= edges[0] <= 240
                or edges != [edges[0] + 960 * k for k in range(6)]
            ):
                break
            valid.append(edges[0])
        if len(valid) != 3 or len(set(valid)) != 1:
            continue
        # Locate the black-to-white edge to pick the first of the six cells.
        starts = [valid[0] + k * 960 for k in range(6)]
        shift = min(starts, key=lambda i: line[i + 30])
        try:
            r = validate(align(raw, shift, reverse), True)
        except ValueError as e:
            reason = str(e)
            continue
        return dict(r, row_shift=shift, reverse_triplets=reverse)
    raise ValueError(reason)


def validate(raw, rgb, *, rails=False):
    n = 3 if rgb else 2
    if len(raw) != W * H * n:
        raise ValueError("wrong byte count")
    # All interiors and samples near the border, not just a handful of centers.
    avg = []
    for i in range(24):
        x0, y0 = i % 6 * 320, i // 6 * 270
        count = 0
        sums = [0, 0, 0]
        samples = []
        for y in range(max(y0 + 8, 94), min(y0 + 270 - 8, H - 94), 14):
            for x in range(x0 + 8, x0 + 320 - 8, 16):
                if rails and (x < 24 or x >= W - 24):
                    continue
                a = (
                    sample(raw, x, y, n)
                    if rgb
                    else sample(raw, x, y, n)[:2] + sample(raw, x + 1, y, n)[:1]
                )
                samples.append(a)
                for j in range(3):
                    sums[j] += a[j]
                count += 1

        center = tuple(median(v) for v in zip(*samples))
        bad = sum(any(abs(m - v) > 12 for m, v in zip(center, px)) for px in samples)
        if bad > count * 0.015:
            raise ValueError("nonuniform cell %s %s/%s" % (i, bad, count))
        avg.append([round(s / count) for s in sums])
    if not rgb:
        for (u, l, v), grey in zip(avg, GREY):
            if (
                max(abs(u - 128), abs(v - 128)) > 8
                or min(abs(l - grey), abs(l - (16 + grey * 219 / 255))) > 9
            ):
                raise ValueError("luma ramp")
        for (u, l, v), (r, g, b) in zip(avg[12:], COLORS[12:]):
            targets = []
            for kr, kb in ((0.2126, 0.0722), (0.299, 0.114)):
                y = kr * r + (1 - kr - kb) * g + kb * b
                for scale in (True, False):
                    targets.append(
                        [
                            128
                            + (b - y) / (2 * (1 - kb)) * (224 / 255 if scale else 1),
                            16 + y * 219 / 255 if scale else y,
                            128
                            + (r - y) / (2 * (1 - kr)) * (224 / 255 if scale else 1),
                        ]
                    )
            if (
                min(
                    max(abs(a - b) for a, b in zip(target, (u, l, v)))
                    for target in targets
                )
                > 12
            ):
                raise ValueError("not the YUV color chart")
        return {"cells": 24, "format": "UYVY"}
    errors = []
    for order in permutations((0, 1, 2)):
        for scale, offset in ((1, 0), (219 / 255, 16)):
            errors.append(
                (
                    max(
                        abs(got[order[j]] - offset - expected[j] * scale)
                        for got, expected in zip(avg, COLORS)
                        for j in range(3)
                    ),
                    order,
                    scale,
                )
            )
    error, order, gain = min(errors)
    # Identification is distinct from accuracy. Bound each of the 72 channel
    # readings even when the signal spans the studio/full range difference.
    # Also require neutral grays and the correct ordering of the primaries.
    if error > 20 or any(max(v) - min(v) > 6 for v in avg[:12]):
        raise ValueError("RGB cell error %.2f" % error)
    r, g, b = order
    # Chroma must alternate on adjacent pixels with the correct periodicity.
    a = [sample(raw, x, H - 39, 3) for x in range(80, W - 80)]
    z = [sample(raw, x, 41, 3) for x in range(80, W - 80)]
    s1 = abs(mean(p[r] - p[b] for p in a[0::2]) - mean(p[r] - p[b] for p in a[1::2]))
    levels = [mean(p[g] - p[r] for p in z[k::4]) for k in range(4)]
    s2 = max(levels) - min(levels)
    # Both independent patterns must be periodic across the sampled width.
    if (
        s1 < 310
        or s2 < 310
        or sum(x != y for x, y in zip(a, a[2:])) > 8
        or sum(x != y for x, y in zip(z, z[4:])) > 8
        or sum(x == y for x, y in zip(z, z[2:])) > 8
    ):
        raise ValueError("stripe detail lost or scaled %.1f %.1f" % (s1, s2))
    return {
        "cells": 24,
        "rgb_indices": list(order),
        "nearest_levels": "full" if gain == 1 else "limited",
        "within_14_levels": error <= 14,
        "cell_abs_max": round(error, 3),
        "contrast1": round(s1, 2),
        "contrast2": round(s2, 2),
    }


def test():
    def panel(rgb, order=(0, 1, 2), mono=False):
        def px(c):
            if rgb:
                return bytes(c[j] for j in order)
            r, g, b = c
            y = 0.2126 * r + 0.7152 * g + 0.0722 * b
            l = round(16 + 219 * y / 255)
            return bytes(
                (
                    round(128 + (b - y) * 112 / (255 * 0.9278)),
                    l,
                    round(128 + (r - y) * 112 / (255 * 0.7874)),
                    l,
                )
            )

        cells = b"".join(
            b"".join(px(c) * (320 if rgb else 160) for c in COLORS[i : i + 6]) * 270
            for i in (0, 6, 12, 18)
        )
        if not rgb:
            return cells
        return (
            (px(COLORS[13]) * 2 + px(COLORS[16]) * 2) * (W * 86 // 4)
            + cells[W * 3 * 86 : -W * 3 * 86]
            + (px(COLORS[12]) + px(COLORS[12 if mono else 14])) * (W * 86 // 2)
        )

    for o in permutations(range(3)):
        assert list(check(panel(True, o), True)["rgb_indices"]) == [
            o.index(j) for j in range(3)
        ]
    assert check(panel(False), False)["cells"] == 24
    for reverse in (False, True):
        for n in (151, 152):
            shifted = align(align(panel(True), W * 3 - n, False), 0, reverse)
            report = check(shifted, True)
            assert report["row_shift"] == n and report["reverse_triplets"] == reverse
            assert align(shifted, n, reverse) == panel(True)
    for content in (
        bytes(W * H * 3),
        b"bad",
        panel(True, mono=True),
        bytes(reversed(panel(True))),
    ):
        try:
            check(content, True)
        except ValueError:
            continue
        raise AssertionError("accepted invalid frame")
    print("Chart checks OK")


if __name__ == "__main__":
    test()
