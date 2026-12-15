"""Compare whole and split HEVC paths using monotonic timestamps, never video."""

import argparse
import json
from pathlib import Path

from live_report import numbers, offset
from net_report import summary


def unique(rows, index=0):
    result = {}
    for row in rows:
        key = row[index]
        if key in result:
            raise ValueError("Duplicate timestamp or frame number")
        result[key] = row
    return result


def sample(folder, label, clocks, seconds=8):
    def rows(ext, count):
        return list(numbers(folder / (label + "." + ext), count))

    ready = rows("ready", 6)
    sent = rows("socket", 5)
    ingress = unique(rows("ingress", 2))
    client = unique(numbers(folder / "build" / (label + "-0-live.client"), 6, True))
    tails = unique(rows("tail", 5)) if (folder / (label + ".tail")).exists() else {}
    by_id = unique(sent)
    for fid, stamp, last, marker, failed in tails.values():
        head = by_id.get(fid)
        if (
            not head
            or head[1] != stamp
            or head[3] != 1
            or marker != 2
            or last < head[2]
        ):
            raise ValueError("Unmatched HEVC tail")
    unique(ready)
    sockets = unique(sent, 1)
    if (
        not sent
        or not ready
        or not client
        or len(clocks) < 2
        or clocks != sorted(clocks)
    ):
        raise ValueError("Incomplete traces")
    lo = sent[0][1] + 3_000_000
    hi = lo + seconds * 1_000_000
    if (
        seconds <= 0
        or sent[-1][1] < hi
        or not all(a[0] < b[0] for a, b in zip(ready, ready[1:]))
    ):
        raise ValueError("Incomplete or unordered measurement window")
    result = dict(
        first_udp=[], encode=[], handoff=[], udp=[], decode=[], end_to_end=[], gap=[]
    )
    counts = dict(
        produced=0,
        imported=0,
        mirrored=0,
        received=0,
        sent=0,
        decoded=0,
        failed_chunks=0,
        split=0,
        missing_tail=0,
        bytes=0,
        pauses_40ms=0,
    )
    used = set()
    direct = None
    prev = None
    for stamp, done, dma, native, mirror, size in ready:
        if not lo <= stamp < hi:
            continue
        if direct is None:
            direct = native
        if (
            direct != native
            or dma not in (0, 1)
            or native not in (0, 1)
            or mirror not in (0, 1)
            or done < stamp
            or size <= 0
        ):
            raise ValueError("Bad capture trace or backend changed")
        counts["produced"] += 1
        counts["imported"] += dma
        counts["mirrored"] += mirror
        counts["bytes"] += size
        result["encode"].append(done - stamp)
        # The legacy memsink converts a floating point time to microseconds
        # separately in C and Python. Require a unique, one-to-one match.
        candidates = [stamp] if native else [stamp - 1, stamp, stamp + 1]
        matches = [t for t in candidates if t in ingress]
        if not matches:
            continue
        if len(matches) != 1 or matches[0] in used:
            raise ValueError("Ambiguous source timestamp")
        source = matches[0]
        used.add(source)
        arrived = ingress[source][1]
        if arrived < done:
            raise ValueError("Ingress precedes MPP")
        counts["received"] += 1
        result["handoff"].append(arrived - done)
        if source not in sockets:
            continue
        fid, _, elapsed, split, failed = sockets[source]
        if split not in (0, 1) or elapsed < 0:
            raise ValueError("Bad HEVC timing")
        result["first_udp"].append(elapsed)
        counts["failed_chunks"] += failed
        if split:
            counts["split"] += 1
            if fid not in tails:
                counts["missing_tail"] += 1
                continue
            elapsed = tails[fid][2]
            counts["failed_chunks"] += tails[fid][4]
        counts["sent"] += 1
        result["udp"].append(elapsed)
        if fid not in client:
            continue
        _, received, begin, finish, _, _ = client[fid]
        if (
            not received <= begin <= finish
            or not clocks[0][0] <= finish <= clocks[-1][0]
        ):
            raise ValueError("Unbracketed client or decoder timestamp")
        latency = finish + offset(clocks, finish) - stamp
        if latency < 0 or (prev is not None and finish < prev):
            raise ValueError("Inconsistent timing")
        counts["decoded"] += 1
        result["decode"].append(finish - begin)
        result["end_to_end"].append(latency)
        if prev is not None:
            result["gap"].append(finish - prev)
            counts["pauses_40ms"] += int(finish - prev > 40000)
        prev = finish
    if not result["gap"]:
        raise ValueError("No matched frames")
    return ("direct" if direct else "python"), counts, result


def summarize(batches, seconds):
    counts = {k: sum(c[k] for c, _ in batches) for k in batches[0][0]}
    spans = {k: [v for _, s in batches for v in s[k]] for k in batches[0][1]}
    return dict(
        **counts,
        fps=round(len(spans["gap"]) * 1e6 / sum(spans["gap"]), 3),
        hevc_mbps=round(8 * counts["bytes"] / 1e6 / len(batches) / seconds, 4),
        ms={k: summary(v) for k, v in spans.items()},
    )


def report(folder, clock, labels, seconds):
    clocks = [json.loads(s) for s in clock.read_text().splitlines()]
    runs = {}
    groups = {}
    if len(set(labels)) != len(labels):
        raise ValueError("Repeated session label")
    for label in labels:
        path, counts, spans = sample(folder, label, clocks, seconds)
        groups.setdefault(path, []).append((counts, spans))
        runs[label] = dict(backend=path, **summarize([(counts, spans)], seconds))
    return dict(
        window_seconds=seconds,
        clock_rtt_ms=summary([x[2] for x in clocks]),
        offset_range_ms=round(
            (max(x[1] for x in clocks) - min(x[1] for x in clocks)) / 1000, 3
        ),
        paths={k: summarize(v, seconds) for k, v in groups.items()},
        runs=runs,
    )


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--folder", type=Path, default=Path("."))
    p.add_argument("--clock", type=Path, required=True)
    p.add_argument("--seconds", type=int, default=8)
    p.add_argument("labels", nargs="+")
    a = p.parse_args()
    print(json.dumps(report(a.folder, a.clock, a.labels, a.seconds), indent=2))
