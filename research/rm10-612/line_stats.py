"""Read numeric line-probe sessions. No image files required."""

import argparse
from collections import Counter
import json
import math
from pathlib import Path
import statistics


def triple(samples):
    v = sorted(samples)
    if not v:
        return None
    return [
        round(t / 1_000_000, 3)
        for t in (statistics.median(v), v[math.ceil(len(v) * 0.95) - 1], v[-1])
    ]


def parse(path):
    header = None
    for row in path.read_text().splitlines():
        token, *values = row.split()
        v = list(map(int, values))
        if token == "begin" and header is None and len(v) == 6:
            header = v
            frames = []
            worker = {}
        elif header and token == "f" and len(v) == 12:
            frames.append(v)
        elif header and token == "b" and len(v) == 2 and v[0] not in worker:
            worker[v[0]] = v[1]
        elif header and token == "end" and v == [0] and len(frames) == header[0]:
            yield header, frames, worker
            header = None
        else:
            raise ValueError("Malformed or failed trial")
    if header is not None:
        raise ValueError("Missing end marker")


def stats(group, trim=8):
    data = []
    gaps = 0
    seen = 0
    step = []
    config = None
    for header, rows, worker in group:
        _, line, top, mode, *_ = header
        if config and config != (line, top, mode):
            raise ValueError("Different capture modes")
        config = line, top, mode
        if trim < 0 or len(rows) < trim + 2:
            raise ValueError("Invalid window")
        if set(worker) != ({r[0] for r in rows} if mode in (5, 7) else set()):
            raise ValueError("Mismatched worker completion")
        prev = None
        for i, r in enumerate(rows):
            seq, idx, fs, dq, copy, enc, fe, verified, final, ready, stale, changed = r
            seen += 1
            if stale or changed or not 0 < fs <= dq <= verified:
                raise ValueError("Stale buffer or invalid timestamps")
            if line and not fs < fe <= verified:
                raise ValueError("Invalid DMA completion")
            if top and not dq <= copy <= verified:
                raise ValueError("Invalid copy")
            if top and mode >= 2 and not copy <= enc <= verified:
                raise ValueError("Invalid upper completion")
            if prev:
                if prev[0] >= seq or prev[2] >= fs:
                    raise ValueError("Reordered input")
                gaps += seq - prev[0] - 1
                if i > trim:
                    step.append(fs - prev[2])
            prev = r
            if mode in (5, 7):
                final = worker[seq]
            if mode in (3, 4, 5, 6, 7) and final < max(fe, dq, enc):
                raise ValueError("Invalid full completion")
            if i >= trim:
                data.append((fs, dq, copy, enc, fe, final, ready))
    if not data:
        raise ValueError("No data")
    return dict(
        mode=mode,
        line=line,
        top=top,
        frames=seen,
        measured=len(data),
        gaps=gaps,
        fps=round(1e9 * len(step) / sum(step), 3),
        dequeue_ms=triple(r[1] - r[0] for r in data),
        frame_end_ms=triple(r[4] - r[0] for r in data if r[4]),
        copy_ms=triple(r[2] - r[1] for r in data if r[2]),
        upper_ms=triple(r[3] - r[0] for r in data if r[3]),
        lead_ms=triple(r[4] - r[3] for r in data if r[3]),
        before_end=sum(bool(r[3] and r[3] < r[4]) for r in data),
        complete_ms=triple(r[5] - r[0] for r in data if r[5]),
        already_signaled=sum(r[6] for r in data),
    )


def csi(text):
    sessions = {}
    for row in text.splitlines():
        if "rm10-csi " not in row:
            continue
        irq, start, sof, first, last, pre, bits, post, late = row.split("rm10-csi ")[
            1
        ].split()
        irq, start, sof, first, last, pre, post = map(
            int, (irq, start, sof, first, last, pre, post)
        )
        entry = sessions.setdefault(start, {})
        if irq not in (1, 2) or irq in entry or not start < sof:
            raise ValueError("Bad CSI session")
        if (
            (pre and first >= sof)
            or (post and last < sof)
            or (not post and last >= sof)
        ):
            raise ValueError("Invalid SOF boundary")
        entry[irq] = (
            pre,
            post,
            bits,
            late,
            first - start if first else None,
            sof - last if last else None,
        )
    if not sessions or any(set(s) != {1, 2} for s in sessions.values()):
        raise ValueError("Missing paired status records")
    return dict(
        starts=len(sessions),
        any_pre=sum(any(row[0] for row in s.values()) for s in sessions.values()),
        any_post=sum(any(row[1] for row in s.values()) for s in sessions.values()),
        channels=[
            dict(
                irq=k,
                pre_events=sum(s[k][0] for s in sessions.values()),
                post_events=sum(s[k][1] for s in sessions.values()),
                pre_masks=dict(Counter(s[k][2] for s in sessions.values())),
                post_masks=dict(Counter(s[k][3] for s in sessions.values())),
                first_ms=triple(
                    s[k][4] for s in sessions.values() if s[k][4] is not None
                ),
            )
            for k in (1, 2)
        ],
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="*")
    parser.add_argument("--trim", type=int, default=8)
    parser.add_argument("--journal", type=Path)
    args = parser.parse_args()
    result = {}
    if args.files:
        result["video"] = stats((g for p in args.files for g in parse(p)), args.trim)
    if args.journal:
        result["csi"] = csi(args.journal.read_text())
    if not result:
        parser.error("Need numeric traces or a kernel journal")
    print(json.dumps(result, indent=2))
