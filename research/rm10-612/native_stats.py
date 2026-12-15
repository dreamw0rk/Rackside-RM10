"""Replay the bounded 6.12 native picture trials. Input is numeric metadata only."""

import bisect
import json
import re
import sys
from pathlib import Path

from inter_stats import GATE, check_gate
from statistics import median
from picture_stats import describe, numbers, offset, verify

GATED = {15, 16, 17, 20}
PAIR = GATED | {18, 22}
MONITOR = {21, 22}


def read_probe(path, mode, hardware=None):
    records = {"t": {}, "u": {}, "v": {}}
    lines = path.read_text().splitlines()
    verify(lines and lines.pop() == "done", "Incomplete capture")
    if mode == 21:
        for hold in (17, 22):
            verify(lines and lines.pop(0).startswith("hold "), "Missing pause")
            f = lines.pop(0).split()
            verify(f[0] == "proof" and len(f) == 17 and f[1] == "2", "Missing proof")
            verify(f[3:7] == ["1", "1", "1", "0"] and f[-1] == "1" and
                   int(f[7]) + hold * 1000000 <= int(f[8]) < int(f[9]), "Unsafe gate")
    w = {}
    if mode in PAIR:
        verify(lines and lines.pop(0) == "crop 448 5 OK", "DMA crop test")
    refresh = lines[0:1] == ["refresh 704 18"]
    if refresh:
        lines.pop(0)
    for line in lines:
        name, *fields = line.split()
        seq, *data = map(int, fields)
        if name == "w":
            verify(len(data) == 7 and seq not in w, "Meter record")
            w[seq] = data
            continue
        table = records[name]
        verify(seq not in table and len(data) == (4 if name == "v" else 5), "Record")
        table[seq] = data
    t, u, v = records.values()
    verify(t and sorted(t) == list(t) and set(u) <= set(t), "Frame IDs")
    verify(list(u) in (list(t), list(t)[:-1]), "Missing interior access unit")
    verify(set(w) == (set(t) if mode in MONITOR else set()), "Missing hardware timing")
    if hardware is not None:
        hardware.update(w)
    verify(set(v) == (set(t) if mode in PAIR else set()), "Missing validation")
    for i, (sof, dq, start, top, fence) in t.items():
        verify(0 < sof <= dq <= start, "Capture timeline")
        verify((fence > sof if mode in GATED | MONITOR else not fence), "Unexpected FE")
        if i in w:
            hw, release, finished, held, irq, errors, starts = w[i]
            verify(start <= hw < finished and starts == 1 and irq & 1 and not errors,
                   "Invalid hardware timing")
            if mode == 22:
                verify(not held and not release and finished <= top, "Invalid DMA band")
            else:
                verify(hw <= release < finished and finished >= fence, "Early full read")
        if mode in PAIR:
            copy, check, valid, prefix = v[i]
            verify(start <= top, "Band timeline")
            verify((copy == check == 0) if mode == 22 else (copy > 0 and check > 0),
                   "Invalid copy profile")
            verify(valid - check >= max(top, fence), "Premature verification")
            verify(not prefix or mode in (16, 17, 18, 20, 22), "Unexpected prefix")
        else:
            verify(not top, "Unexpected band")
            valid = prefix = 0
        if i in u:
            end, packed, wrote, size, key = u[i]
            verify(max(start, top, fence) <= end <= packed <= wrote, "HEVC timeline")
            verify(valid <= packed and size > prefix >= 0, "Publication order")
            verify(key in (0, 1) and not (prefix and key), "Invalid IDR")
    return t, u, v, refresh


def udp_times(sent, tails):
    first = {s[0]: s for s in sent}
    verify(first and len(first) == len(sent), "Duplicate or absent batch")
    final = {p[0]: p[2] for p in sent if p[3] == 0}
    for fid, stamp, elapsed, flag, _ in tails:
        verify(fid in first and fid not in final and flag == 2, "Unexpected tail")
        head = first[fid]
        verify(head[1] == stamp and head[3] == 1 and head[2] <= elapsed, "Bad tail")
        final[fid] = elapsed
    return final


def analyze(root, label, pooled=None):
    mode = int(re.fullmatch(r"[a-z]+(1[4-9]|2[0-2])", label)[1])
    hardware = {}
    t, u, v, refresh = read_probe(root / (label + ".rows"), mode, hardware)
    sent = list(numbers(root / (label + ".socket"), 5))
    tails = list(numbers(root / (label + ".tail"), 5))
    final = udp_times(sent, tails)
    client = list(numbers(root / "build" / (label + "-0-live.client"), 6, True))
    clocks = [json.loads(s) for s in (root / "clock.txt").read_text().splitlines()]
    verify(clocks and clocks == sorted(clocks), "Clock order")
    frames = {x[0] // 1000: i for i, x in t.items()}
    ids = {s[0]: s[1] for s in sent}
    verify(list(frames) == sorted(frames) and len(t) == len(frames), "SOF order")
    verify(list(ids.values()) == sorted(set(ids.values())), "UDP order")
    for fid, stamp, elapsed, split, failed in sent:
        verify(stamp in frames and frames[stamp] in u, "SOF mismatch")
        verify(elapsed > 0 and split in (0, 1) and failed >= 0, "UDP timing")
        if split and mode in PAIR:
            verify(v[frames[stamp]][3] > 0, "Unverified prefix")
    verify(all(c[0] in ids and c[1] <= c[2] <= c[3] for c in client), "Decode order")
    verify(len(set(c[0] for c in client)) == len(client), "Duplicate decode")
    # Exactly 8 s from capture, independent of client and network behavior.
    lo = min(frames) + 2_000_000
    duration = 8
    hi = lo + duration * 1_000_000
    verify(max(frames) >= hi, "Short trial")
    keep = [i for s, i in frames.items() if lo <= s < hi]
    batches = [s for s in sent if lo <= s[1] < hi]
    tail = [s for s in tails if lo <= s[1] < hi]
    decoded = [c for c in client if lo <= ids[c[0]] < hi]
    verify(keep and batches and len(decoded) > 1, "Empty trial")
    verify(all(s[0] in final for s in batches), "Missing last batch")
    mac, rtt = [], []
    for fid, arrived, start, done, host, size in decoded:
        k = bisect.bisect_right(clocks, [done, float("inf")])
        verify(0 < k < len(clocks) and clocks[k][0] - clocks[k - 1][0] < 15e6, "Clock gap")
        rtt.append(max(clocks[k][2], clocks[k - 1][2]))
        mac.append(done + offset(clocks, done) - ids[fid])
    gaps = [b[3] - a[3] for a, b in zip(decoded, decoded[1:])]
    verify(min(mac) > 0 and min(gaps) >= 0 and sum(gaps) > 0, "Bad Mac timing")
    gated = [t[i] for i in keep if t[i][4]]
    hw_lead = [(t[i][4] - hardware[i][0]) / 1000 for i in keep if i in hardware]
    hw_margin = [(t[i][4] - hardware[i][2]) / 1000 for i in keep if i in hardware]
    allowed = [i for i in keep if i in u]
    before = [s for s in batches if s[3]]
    sizes = [u[frames[s[1]]][3] for s in batches]
    group = ("refresh" if refresh else "hdmi") + str(mode)
    if pooled is not None:
        bank = pooled.setdefault(group, {})
        samples = dict(
            mac=mac, gap=gaps, hw_lead=hw_lead, hw_margin=hw_margin,
            first=[s[2] for s in batches],
            udp=[final[s[0]] for s in batches],
            result=[(u[i][0] - t[i][0]) / 1000 for i in allowed],
            lead=[(s[4] - s[2]) / 1000 for s in gated],
            margin=[(s[4] - s[3]) / 1000 for s in gated],
            copy=[v[i][0] / 1000 for i in keep if i in v],
            check=[v[i][1] / 1000 for i in keep if i in v],
            rtt=rtt,
        )
        for name, values in samples.items():
            bank.setdefault(name, []).extend(values)
    return dict(
        mode=mode, refresh=refresh, total=len(t), all_decoded=len(client),
        group=group,
        captures=len(keep), sent=len(batches), decoded=len(decoded),
        sequence_gaps=keep[-1] - keep[0] + 1 - len(keep),
        fps=round((len(decoded) - 1) * 1e6 / sum(gaps), 3),
        split=len(before), udp_fallbacks=sum(s[4] for s in batches + tail),
        mbps=round(sum(sizes) * 8 / duration / 1e6, 4),
        hw_lead=describe(hw_lead), hw_margin=describe(hw_margin),
        hw_started_early=sum(x > 0 for x in hw_lead),
        hw_finished_early=sum(x > 0 for x in hw_margin),
        started_early=sum(s[2] < s[4] for s in gated),
        finished_early=sum(0 < s[3] < s[4] for s in gated),
        dq=describe((t[i][1] - t[i][0]) / 1000 for i in keep),
        fe=describe((s[4] - s[0]) / 1000 for s in gated),
        lead=describe((s[4] - s[2]) / 1000 for s in gated),
        upper_margin=describe((s[4] - s[3]) / 1000 for s in gated),
        copy=describe(v[i][0] / 1000 for i in keep if i in v),
        check=describe(v[i][1] / 1000 for i in keep if i in v),
        result=describe((u[i][0] - t[i][0]) / 1000 for i in allowed),
        first=describe(s[2] for s in batches),
        prefix=describe(s[2] for s in before),
        overlap=describe(final[s[0]] - s[2] for s in before),
        udp=describe(final[s[0]] for s in batches),
        mac=describe(mac), gap=describe(gaps), calibration_rtt=describe(rtt),
    )


def packet_cost(root):
    def load(variant):
        rows = []
        for line in (root / (variant + ".cost")).read_text().splitlines():
            i, n, crypto, fec, ns, digest = line.split()
            rows.append((int(i), int(n), int(crypto), int(fec), int(ns), int(digest, 16)))
        return rows

    scalar, vector = load("scalar"), load("vector")
    verify(len(scalar) == len(vector) and scalar, "Missing benchmark results")
    verify(all(a[:4] == b[:4] and a[-1] == b[-1] for a, b in zip(scalar, vector)),
           "FEC output or benchmark inputs differ")
    results = {}
    for enc, fec in ((1, 10), (0, 10), (1, 0), (0, 0)):
        times = [[r[4] for r in rows if r[2:4] == (enc, fec)] for rows in (scalar, vector)]
        verify(all(times), "Incomplete FEC comparison")
        results[f"crypto{enc}_fec{fec}"] = dict(
            matched=len(times[0]), scalar_ms=round(median(times[0]) / 1e6, 6),
            vector_ms=round(median(times[1]) / 1e6, 6))
    return results


def evaluate(root, labels):
    verify(labels and len(set(labels)) == len(labels), "Need unique session labels")
    pooled = {}
    runs = {s: analyze(root, s, pooled) for s in labels}
    journal = root / "journal.log"
    if journal.exists():
        gates = re.findall(GATE, journal.read_text())
        # Standalone probes and single-job online modes have no band permits.
        gates = [g for g in gates if any(map(int, g))]
        early = [r for r in runs.values() if r["mode"] in GATED | {22}]
        verify(len(gates) == len(early), "Need all kernel releases in trial order")
        for gate, run in zip(gates, early):
            if run["mode"] == 22:
                upper, lower, before, rejected = map(int, gate)
                verify(not (upper or before or rejected) and lower == run["total"],
                       "Unexpected direct DMA gate count")
                run["gate"] = dict(lower=lower, rejected=rejected)
            else:
                run["gate"] = check_gate(gate, run["total"])
    summary = {}
    for group, samples in pooled.items():
        trials = [v for v in runs.values() if v["group"] == group]
        info = {k: describe(v) for k, v in samples.items()}
        for k in ("captures", "sent", "decoded", "split", "started_early",
                  "finished_early", "udp_fallbacks", "sequence_gaps",
                  "hw_started_early", "hw_finished_early"):
            info[k] = sum(r[k] for r in trials)
        info["mbps"] = round(sum(r["mbps"] for r in trials) / len(trials), 4)
        summary[group] = info
    result = dict(runs=runs, summary=summary)
    if (root / "vector.cost").exists() or (root / "scalar.cost").exists():
        result["packet_cost"] = packet_cost(root)
    return result


if __name__ == "__main__":
    print(json.dumps(evaluate(Path(sys.argv[1]), sys.argv[2:]), indent=2))
