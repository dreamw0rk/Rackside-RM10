"""Read synthetic traces after the receiver exits. No hardware access."""

import base64
import hashlib
import json
from pathlib import Path
import numpy as np
from run import CROP, HEADER, check_header

GROUPS = {
    "dma_single": ["ring0", "ring0b"],
    "dma_dual": ["ring2", "ring2b"],
    "dma_serial": ["ring1"],
    "dma_max_single": ["max0"],
    "dma_max_dual": ["max2"],
    "dma_max_serial": ["max1"],
    "scene_single": ["soloA", "soloB"],
    "scene_dual": ["parallelA", "parallelB"],
    "scene_serial": ["serialA", "serialB"],
    "scene_max_single": ["fastSolo"],
    "scene_max_dual": ["fastParallel"],
    "scene_max_serial": ["fastSerial"],
}


def read_trace(name):
    data = json.loads(Path(name + ".json").read_text())
    x = np.asarray(data["rows"], dtype=np.float64).T
    if x.shape[0] != (13 if data["stream"] else 9) or x.shape[1] <= 61:
        raise ValueError("wrong number of timestamps")
    for i, row in enumerate(data["rows"]):
        check_header(HEADER.pack(*row[:9]), i, data["mode"])
    if np.any(np.diff(x[6]) <= 0):
        raise ValueError("nonmonotonic MPP completion")
    if (len(x) == 13) != bool(data["stream"]) or not np.all(np.isfinite(x)):
        raise ValueError("invalid receiver data")
    return x[:, 60:], np.asarray(data["clocks"]), data["mode"]


def quantiles(us):
    return dict(
        zip(
            ("median", "p95", "p99", "max"),
            np.round(np.percentile(us, [50, 95, 99, 100]) / 1000, 4).tolist(),
        )
    )


def performance(traces):
    # Never count time between separate processes as a frame interval.
    stamps = [a for a, c, m in traces]
    x = np.concatenate(stamps, axis=1)

    def rate(k):
        return (
            sum(len(a[k]) - 1 for a in stamps)
            * 1e6
            / sum(a[k, -1] - a[k, 0] for a in stamps)
        )

    def intervals(k):
        return np.concatenate([np.diff(a[k]) for a in stamps])

    result = dict(
        frames=len(x[0]),
        producer_fps=round(rate(6), 3),
        main_mbps_at_60=round(float(x[7].mean() * 8 * 60e-6), 4),
        detail_mbps_at_60=round(float(x[8].mean() * 8 * 60e-6), 4),
        payload_mbps=round(float(x[7:9].sum(axis=0).mean() * 8e-6 * rate(6)), 4),
        vs_frame_budget_pct=round(float(100 * np.mean((x[6] - x[3]) > 1e6 / 60)), 3),
        prepare_ms=quantiles(x[3] - x[2]),
        mpp_ms=quantiles(x[6] - x[3]),
        frame_interval_ms=quantiles(intervals(6)),
    )
    if len(x) == 13:
        offsets = np.concatenate(
            [np.interp(a[2], c[:, 2], c[:, 1]) for a, c, m in traces]
        )
        if np.any(intervals(12) <= 0) or np.any(np.diff(x[9:13], axis=0) < 0):
            raise ValueError("nonmonotonic decoder")
        lat = x[12] - x[2] - offsets
        if np.any(lat < 0):
            raise ValueError("bad clock sync")
        result.update(
            mac_fps=round(rate(12), 3),
            mac_intervals_ms=quantiles(intervals(12)),
            clock_rtt_ms=[float(t / 1000) for _, c, _ in traces for t in c[:, 0]],
            receive_ms=quantiles(x[9] - x[6] - offsets),
            decode_main_ms=quantiles(x[10] - x[9]),
            decode_aux_ms=quantiles(x[11] - x[10]),
            join_ms=quantiles(x[12] - x[11]),
            ready_ms=quantiles(lat),
            over_50ms=int(np.sum(lat > 50000)),
        )
    return result


def reference():
    return (
        np.fromfile("panel.nv16", dtype=np.uint8)
        .reshape(2, 780, 1200)[:, :, 448:744]
        .astype(np.float32)
    )


def linear420(uv):
    """Reference centred 3:1 vertical interpolation of repeated NV12 rows."""
    y = uv[::2]
    out = uv.copy()
    out[2::2] = (3 * y[1:] + y[:-1]) * 0.25
    out[1:-1:2] = (3 * y[:-1] + y[1:]) * 0.25
    return out


def quality(name, trace):
    data = Path(name + ".raw").read_bytes()
    ids = [int(i) for i in trace[0][0] if i % 3 == 0]
    if len(data) != len(ids) * CROP:
        raise ValueError("truncated crop series")
    src = reference()
    mask = (np.max(np.abs(src[1].reshape(780, 148, 2) - 128), axis=2) > 22).repeat(
        2, axis=1
    )
    if not mask.any():
        raise ValueError("no colored glyphs")
    samples = {"moving": [], "static": []}
    examples = {}
    for i, pic in zip(ids, np.frombuffer(data, "u1").reshape(-1, 2, 780, 296)):
        n = min(i % 180, 119)
        group = "moving" if i % 180 < 120 else "static"
        y, uv = pic.astype(np.float32)
        bilinear = uv if trace[2] else linear420(uv)
        restored = np.roll(np.stack((y, uv, bilinear)), 3 * n, axis=1)
        delta = restored - src[[0, 1, 1]]
        samples[group].append(
            np.mean(np.square(delta[:, mask], dtype=np.float64), axis=1)
        )
        if i in (81, 165):
            examples[group] = restored
    result = {
        "sha256": hashlib.sha256(data).hexdigest(),
        "selected_y_pixels": int(mask.sum()),
    }
    samples["all"] = samples["moving"] + samples["static"]
    for k, s in samples.items():
        result[k] = dict(
            count=len(s),
            **dict(
                zip(
                    ["luma", "chroma_repeat", "chroma_linear"],
                    np.sqrt(np.mean(s, axis=0)).round(5).tolist(),
                )
            ),
        )
    return result, examples


def display_planes(planes):
    return base64.b64encode(np.rint(planes[:, 26:286]).astype("u1").tobytes()).decode()


def main():
    traces = {n: read_trace(n) for names in GROUPS.values() for n in names}
    result = {"group": {}, "runs": {}, "quality": {}}
    examples = {}
    for k, names in GROUPS.items():
        for n in names:
            x, c, mode = traces[n]
            if mode != {"single": 0, "serial": 1, "dual": 2}[k.rsplit("_", 1)[1]]:
                raise ValueError("wrong mode")
            result["runs"][n] = performance([traces[n]])
            if k.startswith("scene_") and "max" not in k:
                result["quality"][n], examples[n] = quality(n, traces[n])
        result["group"][k] = performance([traces[n] for n in names])
    result["panel_sha256"] = hashlib.sha256(Path("panel.nv16").read_bytes()).hexdigest()
    vis = {
        "reference": display_planes(reference()),
        "cases": {},
        "times": {},
        "score": {},
    }
    for g in ("moving", "static"):
        q = result["quality"]
        vis["score"][g] = [
            q["soloA"][g]["chroma_repeat"],
            q["soloA"][g]["chroma_linear"],
            q["parallelA"][g]["chroma_repeat"],
        ]
        base = examples["soloA"][g]
        dual = examples["parallelA"][g]
        if not np.array_equal(base[0], dual[0]):
            raise ValueError("luma mismatch in preview")
        vis["cases"][g] = [display_planes(base), display_planes(dual[:2])]
    for n in ["ring0", "ring2", "ring0b", "ring2b"]:
        x, c, _ = traces[n]
        vis["times"][n] = (
            ((x[12] - x[2] - np.interp(x[2], c[:, 2], c[:, 1])) / 1000)
            .round(2)
            .tolist()
        )
    Path("results.json").write_text(
        json.dumps(result, indent=2, allow_nan=False) + "\n"
    )
    template = Path(__file__).with_name("viewer.html").read_text()
    Path("compare.html").write_text(
        template.replace("/*DATA*/null", json.dumps(vis, separators=(",", ":")))
    )


if __name__ == "__main__":
    main()
