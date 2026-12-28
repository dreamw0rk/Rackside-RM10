# SPDX-License-Identifier: GPL-3.0-or-later
"""Validate fixed-pattern measurements from Prizma OS lab/rgb888/palette.h."""

import re

import numpy as np
from sdr import chart


def phase_table(text, w, h, *, exclude_panel=False):
    """Return the measured test colors and the evidence for uniformity.

    No arbitrary image data is accepted. Require all eight phase classes
    to represent exactly the expected samples of the same single pattern.
    """
    if (w, h) not in [(1920, 1080), (2304, 1440)]:
        raise ValueError("unsupported chart")
    top = 2 * (6 * h // 16)
    split = 2 * (7 * h // 16)
    expected = [w * (split - top) // 4] * 4 + [w * (h - split) // 4] * 4
    if exclude_panel:
        if (w, h) != (1920, 1080):
            raise ValueError("panel mask is defined only for HD")
        expected[4] -= 67 * 35
        expected[5] -= 67 * 35
    if "chart phase_bad=0,0,0,0,0,0,0,0 saturated=" + str(sum(expected)) + "\n" not in text:
        raise ValueError("missing phase verification")
    lines = re.findall(
        r"^chart phase=(\d+) n=(\d+) rgb=(\d+),(\d+),(\d+) span=(\d+),(\d+),(\d+)$",
        text,
        re.M,
    )
    if len(lines) != 8:
        raise ValueError("need exactly one full eight-phase table")
    phases, spans = [], []
    for i, line in enumerate(lines):
        idx, count, r, g, b, dr, dg, db = map(int, line)
        if i != idx or count != expected[i] or max(r, g, b, dr, dg, db) > 255:
            raise ValueError("invalid phase or sample count")
        colors = np.array([r, g, b])
        high = np.array([[1, 0, 0], [0, 0, 1], [0, 1, 0], [1, 0, 1]])[idx % 4]
        if np.any(np.where(high, colors < 180, colors > 60)):
            raise ValueError("wrong phase colors")
        phases.append(colors)
        spans.append(max(dr, dg, db))
    return np.array(phases, dtype=np.uint8), max(spans)


def from_measurement(text, w=1920, h=1080):
    """Rebuild only the known test pattern. Return the scope reproduced exactly."""
    exclude_panel = "ROI begin" in text
    if exclude_panel:
        areas = re.findall(r"^ROI begin exclude=12,1033,146,1068\n(.*?)^ROI end$", text, re.M | re.S)
        if len(areas) != 1 or "physical chart match=1" in text:
            raise ValueError("unexpected or ambiguous exclusion")
        text = areas[0]
    phases, spread = phase_table(text, w, h, exclude_panel=exclude_panel)
    rgb, edges = chart(w, h)
    scope = "phase_means" if spread else "stripes"
    palette = re.findall(r"^chart uniform palette=([0-9a-f]{1680})$", text, re.M)
    if palette and not spread:
        if len(palette) != 1:
            raise ValueError("ambiguous palette")
        colors = np.frombuffer(bytes.fromhex(palette[0]), "u1").reshape(280, 3)
        if np.max(np.abs(colors[24:].astype(int) - np.arange(256)[:, None])) > 36:
            raise ValueError("invalid grayscale response")
        for k in range(24):
            y, x = divmod(k, 8)
            rgb[edges[y] : edges[y + 1], x * w // 8 : (x + 1) * w // 8] = colors[k]
        codes = rgb[edges[3] : edges[6], :, 0].astype(int)
        rgb[edges[3] : edges[6]] = colors[24 + codes]
        scope = "whole_chart"
    for half in range(2):
        side = rgb[:, half * w // 2 : (half + 1) * w // 2]
        for parity in range(2):
            i = 2 * half + parity
            side[edges[6] + parity : edges[7] : 2] = phases[i]
            side[edges[7] :, parity::2] = phases[i + 4]
    if exclude_panel:
        # Unknown pixels must never be counted as a matching source.
        # Fill with neutral gray for the offline codec and mask the area
        # out of all reported image comparisons.
        rgb[1033:1068, 12:146] = 128
        scope = "visible_" + scope
    return rgb, scope


def stripe_errors(source, pictures, *, exclude_panel=False, omit_test_tile=False):
    """Aggregate errors for both colors in the two one-pixel test bands.

    The 422 fixture explicitly changes one 64-pixel tile during refresh.
    Omit the same left margin from all profiles only in that comparison.
    """
    h, w = source.shape[:2]
    if (w, h) not in ((1920, 1080), (2304, 1440)):
        raise ValueError("unknown resolution")
    if exclude_panel and w != 1920:
        raise ValueError("unknown panel geometry")
    if any(pic.shape != (h, w, 3) for pic in [source, *pictures]):
        raise ValueError("invalid RGB shape")
    valid = np.ones((h, w), dtype=bool)
    if exclude_panel:
        valid[1033:1068, 12:146] = False
    if omit_test_tile:
        valid[:, :64] = False
    original, edges = chart(w, h)
    result = {}
    for label, start, end in [("rows", edges[6], edges[7]), ("columns", edges[7], h)]:
        for hue, left, right in [("rb", 0, w // 2), ("gm", w // 2, w)]:
            area = np.s_[start:end, left:right]
            mask = valid[area]

            def signed_color(pic):
                r, g, b = pic[area][mask].astype(np.int16).T
                return r - b if hue == "rb" else 2 * g - r - b

            direction = np.sign(signed_color(original))
            reference = source[area][mask].astype(np.int16)
            result[label + "_" + hue] = {
                "pixels": int(mask.sum()),
                "rgb_mae": [
                    round(float(np.abs(pic[area][mask].astype(np.int16) - reference).mean()), 3)
                    for pic in pictures
                ],
                "phase_failures": [
                    int(np.count_nonzero(signed_color(pic) * direction < 100))
                    for pic in pictures
                ],
            }
    return result
