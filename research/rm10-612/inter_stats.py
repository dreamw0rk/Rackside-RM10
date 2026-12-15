"""Validate the fixed six-run HDMI test including its two kernel gate reports."""

import argparse
import json
from pathlib import Path
import re

from picture_stats import describe, load_rows, numbers, offset, score, verify

ORDER = ("base1", "post1", "inter1", "inter2", "post2", "base2")
GATE = r"rm10-dvbm upper=(\d+) lower=(\d+) before_fe=(\d+) rejected=(\d+)"


def check_gate(fields, n):
    upper, lower, before, rejected = map(int, fields)
    # On pipe close we can have one extra upper job in flight when drain()
    # handles EPIPE. Every logged t row must have an admitted lower job.
    verify(lower == n and n <= upper <= n + 1, "Unexpected gate count")
    verify(
        0 < before <= upper and rejected == 0,
        "Missing early admission or rejected task",
    )
    return dict(upper=upper, lower=lower, admitted_before_end=before, rejected=rejected)


def check_gop(t, u):
    keys = sorted(t)
    verify(sorted(u) in (keys, keys[:-1]), "Missing access unit")
    for i, k in enumerate(keys):
        if k in u:
            verify(u[k][-1] == int(i % 60 == 0), "Unexpected keyframe")


def evaluate(root):
    runs = {label: score(root, label) for label in ORDER}
    clocks = [json.loads(row) for row in (root / "clock.txt").read_text().splitlines()]
    reports = re.findall(GATE, (root / "journal.log").read_text())
    verify(len(reports) == 2, "Need exactly two gate releases")
    modes = {}
    for mode in ("base", "post", "inter"):
        values = {
            key: []
            for key in (
                "sof_to_result",
                "sof_to_socket",
                "socket_to_client",
                "client_to_decoder",
                "decoder",
                "sof_to_vt",
            )
        }
        size = 0
        for j in (1, 2):
            label = mode + str(j)
            run = runs[label]
            verify(
                run["captures"] == run["decoded"] == run["sent"]
                and not run["sequence_gaps"],
                "Frame loss",
            )
            t, u, c = load_rows(root / (label + ".rows"))
            verify(not c, "Unexpected IDR cache")
            check_gop(t, u)
            if mode == "inter":
                run["gate"] = check_gate(reports[j - 1], len(t))
            verify(
                all(
                    (bool(top), bool(fe)) == (mode != "base", mode == "inter")
                    for _, _, _, top, fe in t.values()
                ),
                "Incorrect timing mode",
            )
            by_time = {r[0] // 1000: k for k, r in t.items()}
            start = min(by_time) + 1500000
            sent = {
                f: (ts, wire)
                for f, ts, wire, _, _ in numbers(root / (label + ".socket"), 5)
            }
            for fid, arrived, decode, done, _, _ in numbers(
                root / "build" / (label + "-0-live.client"), 6, True
            ):
                ts, wire = sent[fid]
                if not start <= ts < start + 7000000:
                    continue
                k = by_time[ts]
                size += u[k][3]
                values["sof_to_result"].append((u[k][0] - t[k][0]) / 1000)
                values["sof_to_socket"].append(wire)
                values["socket_to_client"].append(
                    arrived + offset(clocks, done) - ts - wire
                )
                values["client_to_decoder"].append(decode - arrived)
                values["decoder"].append(done - decode)
                values["sof_to_vt"].append(done + offset(clocks, done) - ts)
        n = len(values["sof_to_vt"])
        verify(
            n == sum(runs[mode + str(j)]["decoded"] for j in (1, 2)),
            "Client counter mismatch",
        )
        modes[mode] = dict(
            frames=n,
            hevc_mbps=round(size * 8 / 14e6, 3),
            **{k + "_ms": describe(v) for k, v in values.items()},
        )
    return {"order": ORDER, "per_run": runs, "pooled": modes}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", type=Path)
    print(json.dumps(evaluate(p.parse_args().folder), indent=2))
