"""Join synthetic-only RM10 MPP, Moonlight send and VideoToolbox timestamps."""

import argparse
from collections import defaultdict
import json
from pathlib import Path

import compare_paths
import report


def numbers(path):
    return [list(map(int, line.split())) for line in path.read_text().splitlines()]


def read_run(path):
    positions = {}
    pool = dict(seconds=0, matches=[], sizes=0, decoded=0, gaps=[])
    result = report.process(path, pool=pool, indices=positions)
    if not positions or result["matched"] != result["decoded_frames"]:
        raise ValueError(f"Unmatched HEVC frames in {path}")
    stages = compare_paths.ingress_rows(path, positions)
    client = numbers_id(path)
    parts = {p[0]: p for p in numbers(path.with_suffix(".parts"))}
    net = numbers(path.with_suffix(".socket"))
    sockets = {j: (when, errors) for j, when, errors in net}
    if len(net) != len(sockets):
        raise ValueError("Duplicate send event")
    rows = {}
    for (seq, idx), ingress, match in zip(
        positions.items(), stages, pool["matches"], strict=True
    ):
        _, start, first, end, prefix, size, sent = parts[seq]
        length, entered, cost, _, handed, initial, earlier = ingress
        socket_end, failed = sockets[client[idx]]
        if not (
            start <= first <= end
            and size == length
            and 0 <= earlier <= sent <= prefix <= size
            and initial <= handed
            and seq == match[4]
        ):
            raise ValueError("Inconsistent slice timestamps or sizes")
        rows[seq] = dict(
            mpp_first=(first - start) / 1000,
            mpp_full=(end - start) / 1000,
            first_handoff=initial / 1000,
            last_handoff=handed / 1000,
            first_batch_sent=socket_end / 1000,
            packetize=cost / 1000,
            first_bytes=earlier,
            frame_bytes=length,
            send_fallbacks=failed,
            mac_decode=match[3],
            early_before_eoi=bool(earlier and socket_end < end - start),
            first_block=bool(earlier),
        )
    slowest = result["source_slowest_index"]
    _, start, first, end, _, _, _ = parts[slowest]
    if not start <= first <= end or (end - start) / 1000 != result["source_slowest_ms"]:
        raise ValueError("Inconsistent slowest source event")
    result.update(
        source_slowest_first_ms=(first - start) / 1000,
        source_slowest_matched=slowest in rows,
    )
    result.update(compare_paths.hardware(path, result["seconds"], positions))
    return result, rows


def numbers_id(path):
    return [int(line.split()[0]) for line in path.read_text().splitlines()]


def pooled(rows):
    return dict(
        count=len(rows),
        first_block=sum(r["first_block"] for r in rows),
        early_before_eoi=sum(r["early_before_eoi"] for r in rows),
        gso_fallbacks=sum(r["send_fallbacks"] for r in rows),
        **{
            key + "_ms": report.desc([r[key] for r in rows])
            for key in (
                "mpp_first",
                "mpp_full",
                "first_handoff",
                "last_handoff",
                "first_batch_sent",
                "packetize",
                "mac_decode",
            )
        },
    )


def analyze(labels):
    groups = defaultdict(list)
    common = None
    for label in labels:
        mode, file = label.split("=", 1)
        result, rows = read_run(Path(file))
        groups[mode].append((result, rows))
        common = set(rows) if common is None else common.intersection(rows)
    if not common:
        raise ValueError("No common animation positions")
    output = {}
    for mode, runs in groups.items():
        duration = sum(r["seconds"] for r, _ in runs)
        output[mode] = dict(
            runs=[dict(**r, stages=pooled(list(rows.values()))) for r, rows in runs],
            decoded_fps=round(sum(len(rows) for _, rows in runs) / duration, 2),
            source_fps=round(
                sum(r["source_fps"] * r["seconds"] for r, _ in runs) / duration, 2
            ),
            eth0_mbps=round(sum(r["eth0_tx_mbps"] for r, _ in runs) / len(runs), 2),
            cpu_pct=round(sum(r["board_cpu_pct"] for r, _ in runs) / len(runs), 2),
            all_frames=pooled([row for _, rows in runs for row in rows.values()]),
            common_frames=pooled([rows[seq] for _, rows in runs for seq in common]),
        )
    return dict(common_positions=len(common), groups=output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("labels", nargs="+", metavar="GROUP=FILE.client")
    parser.add_argument("--out", type=Path, default=Path("build/slices.json"))
    args = parser.parse_args()
    data = analyze(args.labels)
    args.out.write_text(json.dumps(data, indent=2) + "\n")
    print("Common positions", data["common_positions"])
    for name, stats in data["groups"].items():
        print(name, stats["decoded_fps"], stats["all_frames"])
