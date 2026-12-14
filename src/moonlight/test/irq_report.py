"""Report numerical HDMI timestamps and encrypted Moonlight IRQ A/B trials."""

import argparse
import json
from pathlib import Path
import re

import crypto_report
import irq_affinity
import report


def board(first, last, mode, live):
    expected = irq_affinity.expected(mode)
    if first["affinity"] != expected or last["affinity"] != expected:
        raise ValueError("IRQ affinity drift")
    interrupts = {}
    for name, (_, cpu) in expected.items():
        delta = [
            y - x for x, y in zip(first["irq"][name], last["irq"][name], strict=True)
        ]
        if min(delta) < 0 or sum(delta) != delta[int(cpu)]:
            raise ValueError("IRQ routed to unexpected CPU")
        if not sum(delta) and (live or name != "rkcifhw"):
            raise ValueError("Missing active interrupts")
        interrupts[name] = delta
    busy = []
    for before, after in zip(first["cpu"], last["cpu"], strict=True):
        ticks = [y - x for x, y in zip(before, after, strict=True)]
        busy.append(round(100 * (1 - (ticks[3] + ticks[4]) / sum(ticks)), 2))
    duration = last["time"] - first["time"]
    return dict(
        irq_by_cpu=interrupts,
        cpu_busy_pct=busy,
        seconds=round(duration, 4),
        eth0_tx_mbps=round((last["tx"] - first["tx"]) * 8 / 1e6 / duration, 3),
        start_end_c=[first["temperature"], last["temperature"]],
    )


def timing(rows):
    # The V4L2 timestamp is truncated to milliseconds by the producer.
    return dict(
        frames=len(rows),
        v4l2_to_ready_ms=report.desc([(e - a) / 1000 for a, b, c, e in rows]),
        v4l2_to_dequeue_ms=report.desc([(b - a) / 1000 for a, b, c, e in rows]),
        encode_ms=report.desc([(e - c) / 1000 for a, b, c, e in rows]),
    )


def hdmi(path):
    trials = [json.loads(line) for line in path.read_text().splitlines()]
    if tuple(t["mode"] for t in trials) != irq_affinity.ORDER:
        raise ValueError("Expected balanced HDMI trials")
    runs = []
    for t in trials:
        measurements = board(t["first"], t["last"], t["mode"], True)
        ids = [r[3] for r in t["us"]]
        gaps = [(b - a) / 1000 for a, b in zip(ids, ids[1:])]
        runs.append(
            dict(
                mode=t["mode"],
                **measurements,
                **timing(t["us"]),
                fps=round((len(ids) - 1) * 1e6 / (ids[-1] - ids[0]), 3),
                completion_gap_ms=report.desc(gaps),
                gaps_over_25ms=sum(g > 25 for g in gaps),
            )
        )
    groups = {}
    for k in ("stock", "split"):
        records = [r for r in runs if r["mode"] == k]
        groups[k] = dict(
            **timing([row for t in trials if t["mode"] == k for row in t["us"]]),
            runs=records,
            mean_fps=round(sum(r["fps"] for r in records) / len(records), 3),
        )
    return groups


def label(f):
    m = re.fullmatch(r"irq([1-9][0-9]*)(stock|split)-([1-9][0-9]*)-0-ml", f.stem)
    if not m:
        raise ValueError(f"Bad IRQ file label {f.stem}")
    return int(m[1]), m[2], int(m[3])


def analyze(logs, files):
    live = hdmi(logs / "irq-live.jsonl")
    result = crypto_report.compare_groups(files, label, {"stock", "split"})
    order = tuple((row["trial"], row["variant"]) for row in result["order"])
    if order != tuple(enumerate(irq_affinity.ORDER, 1)):
        raise ValueError("Incomplete or mislabelled synthetic test")
    for f in files:
        trial, mode, _ = label(f)
        a, b = [
            json.loads((logs / f"irq{trial}-{mode}-{suffix}.json").read_text())
            for suffix in ("start", "end")
        ]
        if not a["guard"] or not b["guard"]:
            raise ValueError("Guard expired during experiment")
        run = next(x for x in result["groups"][mode]["runs"] if x["name"] == f.stem)
        run["trial_window"] = board(a, b, mode, False)
    restored = json.loads((logs / "irq-restored.json").read_text())
    if restored["affinity"] != irq_affinity.expected("stock") or restored["guard"]:
        raise ValueError("Missing confirmed restoration")
    return dict(
        affinity={k: irq_affinity.expected(k) for k in live},
        hdmi=live,
        synthetic=result,
    )


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("logs", type=Path)
    p.add_argument("files", type=Path, nargs="+")
    p.add_argument("--out", type=Path, default=Path("build/irq.json"))
    args = p.parse_args()
    data = analyze(args.logs, args.files)
    args.out.write_text(json.dumps(data, indent=2) + "\n")
    for mode, stats in data["synthetic"]["groups"].items():
        print(mode, {k: v for k, v in stats.items() if k != "runs"})
