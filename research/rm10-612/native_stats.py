"""Replay the bounded 6.12 native picture trials. Input is numeric metadata only."""

import argparse
import bisect
import json
import re
from pathlib import Path

from inter_stats import GATE, check_gate
from statistics import median
from picture_stats import describe, numbers, offset, verify

GATED = {15, 16, 17, 20}
PAIR = GATED | {18, 22}
MONITOR = {21, 22, 23}


def read_probe(path, mode, hardware=None, *, local=False, live=None, schedule=None):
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
    w, isp, jobs = {}, {}, {}
    if mode in PAIR:
        verify(lines and lines.pop(0) == "crop 448 5 OK", "DMA crop test")
    refresh = lines[0:1] == ["refresh 704 18"]
    if refresh:
        lines.pop(0)
    for line in lines:
        name, *fields = line.split()
        seq, *data = map(int, fields)
        if name == "a":
            verify(mode == 23 and len(data) == 13 and seq not in jobs, "Schedule record")
            variant, decision, bind, put, returned, first, callback, last, fid, line, slot, err, prefix = data
            verify(variant in (69, 70) and 0 < decision <= bind <= put <= returned
                   and put <= last and 0 <= fid < 256 and slot in range(4)
                   and 0 < line <= (112 if variant == 70 else 544)
                   and not err and prefix in (0, 1), "Invalid schedule")
            verify((first == callback == 0 and not prefix) or put <= first <= callback <= last,
                   "Slice callback timeline")
            jobs[seq] = data
            continue
        if name == "h":
            verify(mode == 23 and seq not in isp and len(data) in (5, 9), "Unknown ISP job")
            frame, line, actual, final, ctrl = data[:5]
            verify(0 <= frame < 256 and 0 < line <= 544 and
                   (actual & 0xffefff) == (0xd2100 | frame), "ISP channel mismatch")
            isp[seq] = data
            continue
        if name == "w":
            verify(len(data) == 7 and seq not in w, "Meter record")
            w[seq] = data
            continue
        table = records[name]
        verify(seq not in table and len(data) == (4 if name == "v" else 5), "Record")
        table[seq] = data
    t, u, v = records.values()
    verify(t and sorted(t) == list(t) and set(u) <= set(t), "Frame IDs")
    if local:
        verify(mode == 23 and not u, "Unexpected local transport")
    else:
        verify(list(u) in (list(t), list(t)[:-1]), "Missing interior access unit")
    verify(set(isp) == (set(t) if mode == 23 else set()), "Missing ISP launch")
    verify(set(w) == (set(t) if mode in MONITOR else set()), "Missing hardware timing")
    if jobs:
        # The disconnect can drain one last job without publishing an AU.
        verify(list(jobs)[:len(t)] == list(t) and len(jobs) <= len(t) + 1, "Job sequence")
        prior = None
        for seq, row in jobs.items():
            verify(prior is None or prior < seq, "Job ordering")
            verify(not row[-1] or (prior is not None and seq == prior + 1), "Unsafe prefix")
            if seq in t:
                verify(len(isp[seq]) == 9 and row[8:11] == isp[seq][:2] + [isp[seq][5]]
                       and row[3] <= w[seq][0] < w[seq][2] <= row[7], "Job identity")
            prior = seq
        if schedule is not None:
            schedule.update(jobs)
    if live is not None:
        live.update(isp)
    if hardware is not None:
        hardware.update(w)
    verify(set(v) == (set(t) if mode in PAIR else set()), "Missing validation")
    previous = None
    for i, (sof, dq, start, top, fence) in t.items():
        verify(0 < sof <= dq <= start, "Capture timeline")
        verify((fence > sof if mode in GATED | MONITOR else not fence), "Unexpected FE")
        if i in w:
            hw, release, finished, held, irq, errors, starts = w[i]
            verify(start <= hw < finished and starts == 1 and irq & 1 and not errors,
                   "Invalid hardware timing")
            if mode == 23:
                if len(isp[i]) == 9:
                    slot, mid, source, progress = isp[i][5:]
                    frame = isp[i][0]
                    if previous is not None:
                        prev, fid = previous
                        verify((frame - fid) % 256 == (i - prev) % 256, "ISP frame discontinuity")
                    previous = i, frame
                    verify(slot in range(4) and hw < mid < fence and mid <= finished,
                           "Invalid mid-frame IRQ")
                    verify(source & (1 << 27) and ((source >> 16) & 255) == frame,
                           "Stale slice frame")
                    # Both line positions are read in a single register transaction.
                    producer, consumer = progress & 16383, (progress >> 16) & 16383
                    verify(0 < consumer <= producer <= 1440, "Invalid line progress")
                verify(not held and not release and start == hw < fence and
                       (i not in u or finished <= u[i][0]), "Invalid physical overlap")
            elif mode == 22:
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
            verify(max(start, top, 0 if mode == 23 else fence) <= end <= packed <= wrote, "HEVC timeline")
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


def analyze(root, label, pooled=None, *, duration=8):
    mode = int(re.fullmatch(r"[a-z]+(1[4-9]|2[0-3])", label)[1])
    hardware, live = {}, {}
    t, u, v, refresh = read_probe(root / (label + ".rows"), mode, hardware, live=live)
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
    # Fixed window from capture, independent of client and network behavior.
    lo = min(frames) + 2_000_000
    verify(isinstance(duration, int) and duration > 0, "Bad window")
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
    physical = {}
    if mode == 23 and any(len(row) == 9 for row in live.values()):
        verify(all(len(row) == 9 for row in live.values()), "Mixed ISP telemetry")
        worst = mac.index(max(mac))
        fid, submitted, start, done, _, _ = decoded[worst]
        physical = dict(
            # Only the endpoints of this interval are observable. It
            # includes both the network and any client scheduling delay.
            worst_frame=dict(
                frame=fid, mac_ms=round(mac[worst] / 1000, 3),
                last_udp_ms=round(final[fid] / 1000, 3),
                after_send_to_submit_ms=round((mac[worst] - (done - submitted) - final[fid]) / 1000, 3),
                prepare_ms=round((start - submitted) / 1000, 3),
                decode_ms=round((done - start) / 1000, 3)),
            slots=[sum(live[i][5] == s for i in keep) for s in range(4)],
            max_launch=max(live[i][1] for i in keep),
            producer_line=median(live[i][8] & 16383 for i in keep),
            consumer_line=median((live[i][8] >> 16) & 16383 for i in keep),
            slice_lead=describe((t[i][4] - live[i][6]) / 1000 for i in keep),
            udp_before_fe=sum(s[1] + s[2] < t[frames[s[1]]][4] // 1000 for s in batches),
        )
    if pooled is not None:
        bank = pooled.setdefault(group, {})
        samples = dict(
            mac=mac, gap=gaps, hw_lead=hw_lead, hw_margin=hw_margin,
            first=[s[2] for s in batches],
            udp=[final[s[0]] for s in batches],
            result=[(u[i][0] - t[i][0]) / 1000 for i in allowed],
            lead=[(s[4] - s[2]) / 1000 for s in gated],
            margin=[(s[4] - s[3]) / 1000 for s in gated if s[3]],
            copy=[v[i][0] / 1000 for i in keep if i in v],
            check=[v[i][1] / 1000 for i in keep if i in v],
            rtt=rtt,
        )
        for name, values in samples.items():
            bank.setdefault(name, []).extend(values)
    return dict(
        mode=mode, refresh=refresh, total=len(t), all_decoded=len(client), **physical,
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
        dq=None if mode == 23 else describe((t[i][1] - t[i][0]) / 1000 for i in keep),
        fe=describe((s[4] - s[0]) / 1000 for s in gated),
        lead=describe((s[4] - s[2]) / 1000 for s in gated),
        upper_margin=describe((s[4] - s[3]) / 1000 for s in gated if s[3]),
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


def evaluate(root, labels, *, duration=8):
    verify(labels and len(set(labels)) == len(labels), "Need unique session labels")
    pooled = {}
    runs = {s: analyze(root, s, pooled, duration=duration) for s in labels}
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
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("labels", nargs="+")
    parser.add_argument("--seconds", type=int, default=8, help="Capture window after warmup")
    args = parser.parse_args()
    print(json.dumps(evaluate(args.root, args.labels, duration=args.seconds), indent=2))
