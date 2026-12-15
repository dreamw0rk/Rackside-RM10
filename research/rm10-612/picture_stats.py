"""Score one boot of picture-probe from numeric traces, never video files."""

import argparse
import bisect
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/moonlight/test"))
from live_report import describe, numbers, offset


def verify(condition, what):
    if not condition:
        raise ValueError(what)


def load_rows(path):
    t, u, c = {}, {}, {}
    rows = path.read_text().splitlines()
    verify(rows and rows.pop() == "done", "Incomplete capture")
    for line in rows:
        if line == "crop 448 5 OK":
            continue
        name, *fields = line.split()
        target, count = {"t": (t, 6), "u": (u, 6), "c": (c, 4)}[name]
        seq, *row = map(int, fields)
        verify(len(fields) == count and seq not in target, "Invalid probe record")
        target[seq] = row
    verify(t and sorted(t) == list(t) and set(u) <= set(t), "Bad frame sequence")
    verify(not c or set(t) <= set(c), "Missing reuse trace")
    for seq, (sof, dq, start, top, fence) in t.items():
        hi, lo, skip = c.get(seq, (0, 0, 0))
        verify(sof > 0 and dq >= sof and (not fence or sof < fence), "SOF or FE")
        verify(not skip or (hi and lo and seq not in u), "Invalid skipped frame")
        verify(
            (not start and not top)
            if hi
            else (start >= dq and (not top or top >= start)),
            "Upper slice",
        )
        if seq in u:
            end, packed, wrote, size, key = u[seq]
            verify(
                max(start, top, fence, dq) <= end <= packed <= wrote, "Invalid timing"
            )
            verify(0 < size <= 4976640 and key in (0, 1), "Invalid AU")
    return t, u, c


def score(root, label):
    verify(re.fullmatch(r"[a-z]+[0-9]+", label), "Unsafe label")
    t, u, c = load_rows(root / (label + ".rows"))
    sent = list(numbers(root / (label + ".socket"), 5))
    client = list(numbers(root / "build" / (label + "-0-live.client"), 6, True))
    logs = (root / (label + ".log")).read_text()
    verify(
        "Native decoded pixels 2304x1440" in logs and "live complete" in logs,
        "Not Mac HEVC",
    )
    match = re.search(
        r"VT decoded=(\d+) errors=(\d+) video=(\d+) FEC=(\d+) repaired=(\d+) failures=(\d+)",
        logs,
    )
    verify(match and int(match[1]) == len(client), "Missing decoder statistics")
    verify(
        sent and client and all(not r[3] and not r[4] for r in sent),
        "Bad network trace",
    )
    clocks = [json.loads(s) for s in (root / "clock.txt").read_text().splitlines()]
    verify(clocks and clocks == sorted(clocks), "Unordered calibration")
    frames = {r[0] // 1000: seq for seq, r in t.items()}
    ids = {r[0]: r[1] for r in sent}
    verify(
        len(t) == len(frames) and len(ids) == len(sent) == len(set(ids.values())),
        "Duplicate SOF",
    )
    verify(
        all(s in frames and frames[s] in u for s in ids.values()),
        "Unknown server timestamp",
    )
    verify(all(v[0] in ids and v[1] <= v[2] <= v[3] for v in client), "Unknown decode")
    verify(len(set(v[0] for v in client)) == len(client), "Duplicate decode")
    verify(sorted(ids.values()) == list(ids.values()), "Server reordered frames")
    # Fixed SOF window, independent of delivery, backlog or duplicate suppression.
    lo = min(frames) + 1_500_000
    hi = min(frames) + 8_500_000
    verify(max(frames) >= hi, "Capture too short")
    secs = (hi - lo) / 1e6
    keep = [i for s, i in frames.items() if lo <= s < hi]
    packets = [r for r in sent if lo <= r[1] < hi]
    steady = [r for r in client if lo <= ids[r[0]] < hi]
    verify(secs > 0 and keep and packets and steady, "Empty steady interval")
    net, rtt = [], []
    for fid, arrived, start, done, host, size in steady:
        idx = bisect.bisect_right(clocks, [done, float("inf")])
        verify(
            0 < idx < len(clocks) and clocks[idx][0] - clocks[idx - 1][0] < 15e6,
            "Clock gap",
        )
        rtt.extend([clocks[idx - 1][2], clocks[idx][2]])
        net.append(done + offset(clocks, done) - ids[fid])
    verify(min(net) > 0, "Clock mismatch")
    verify(len(steady) >= 2 and steady[-1][3] > steady[0][3], "Insufficient decodes")
    verify([r[3] for r in steady] == sorted(r[3] for r in steady), "Reordered output")
    early = [t[i] for i in keep if t[i][3] and t[i][4]]
    allowed = [i for i in keep if i in u]
    mbps = sum(u[frames[p[1]]][3] for p in packets) * 8 / secs / 1e6

    def rate(n):
        return round(n / secs, 3)

    return dict(
        decoded_total=len(client),
        decoder_errors=int(match[2]),
        fec_repairs=int(match[5]),
        failures=int(match[6]),
        seconds=round(secs, 4),
        captures=len(keep),
        sequence_gaps=keep[-1] - keep[0] + 1 - len(keep),
        sent=len(packets),
        decoded=len(steady),
        capture_fps=rate(len(keep)),
        decoded_fps=rate(len(steady)),
        duration_fps=round((len(steady) - 1) * 1e6 / (steady[-1][3] - steady[0][3]), 3)
        if len(steady) > 1
        else None,
        hevc_mbps=round(mbps, 3),
        idrs=sum(u[i][4] for i in allowed),
        sof_to_dq_ms=describe((t[i][1] - t[i][0]) / 1000 for i in keep),
        sof_to_fe_ms=describe((t[i][4] - t[i][0]) / 1000 for i in keep if t[i][4]),
        upper_encoded=len(early),
        upper_submitted_before_fe=sum(r[2] < r[4] for r in early),
        upper_before_fe=sum(r[3] < r[4] for r in early),
        top_lead_ms=describe((r[4] - r[3]) / 1000 for r in early),
        reused_top=sum(c[i][0] for i in keep if i in c),
        reused_bottom=sum(c[i][1] for i in keep if i in c),
        suppressed=sum(c[i][2] for i in keep if i in c),
        sof_to_result_ms=describe((u[i][0] - t[i][0]) / 1000 for i in allowed),
        result_to_pipe_ms=describe((u[i][2] - u[i][0]) / 1000 for i in allowed),
        sof_to_socket_ms=describe(p[2] for p in packets),
        sof_to_vt_ms=describe(net),
        vt_ms=describe(r[3] - r[2] for r in steady),
        calibration_min_rtt_ms=describe(rtt),
    )


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", type=Path)
    p.add_argument("labels", nargs="+")
    args = p.parse_args()
    print(json.dumps({k: score(args.folder, k) for k in args.labels}, indent=2))
