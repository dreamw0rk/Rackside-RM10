"""Score private VEPU511 probes using launch readback and physical line telemetry."""
import json
from pathlib import Path
import sys

from isp_stats import require

HEIGHT = 1440

def poison():
    return 448 if HEIGHT in (1080, 1200) else 768


def phases():
    return (64, poison()-160, poison()-128)



class BoundarySample(ValueError):
    """A possible frame boundary lacked independent confirmation."""


def verified_end(rows, fid, source):
    """Check a single end-of-frame word against the same physical VEPU slot.

    ISP and VEPU are read successively. On RM10 the input can already say
    0x7fff while the buffer still reports its last line. At the following
    ISP frame the old buffer must independently report end of frame.
    """
    prev, edge, nxt = rows
    if (edge[1] != (0xaa000000 | fid << 16 | 0x7fff)
            or nxt[1] != (0xa0000000 | ((fid + 1) & 255) << 16 | 0x8000)):
        return False
    # Two short sample intervals, never bridge a gap in the trace.
    if not 0 < nxt[0] - prev[0] <= 500_000:
        return False
    tag = 0xc0000000 | source << 24 | fid << 16
    def tail(value):
        return HEIGHT - 40 <= value <= HEIGHT or value == 0x7fff

    for j in range(3, 11, 2):
        if not all((r[j] & 0xffff0000) == tag for r in rows):
            continue
        last = prev[j] & 0xffff
        if not HEIGHT - 40 <= last <= HEIGHT or abs(last - (prev[1] & 0x3fff)) > 8:
            continue
        if not (last <= (edge[j] & 0xffff) and tail(edge[j] & 0xffff)
                and nxt[j] & 0xffff == 0x7fff):
            continue
        if not tail(edge[j+1] & 0xffff) or nxt[j+1] & 0xffff != 0x7fff:
            continue
        # Require independent producer/consumer progress before the sentinel.
        if not HEIGHT - 160 <= ((prev[j+1] >> 16) & 0x3fff) <= (prev[j+1] & 0x3fff) <= HEIGHT:
            continue
        if (edge[j+1] & 0xffff) <= HEIGHT and ((edge[j+1] >> 16) & 0x3fff) > (edge[j+1] & 0x3fff):
            continue
        return True
    return False


def undersampled(report):
    """Allow another *test*, never accept a partial progress trace."""
    trials = [r for r in report["trials"] if r["variant"] == 27]
    return (report["complete"] and not report["qualified"] and len(trials) == 3
            and all(r["same"] and not r["vpu_overrun_samples"]
                    and r["selected_vpu_max"] >= HEIGHT - 160 and r["vpu_transitions"] >= 24
                    for r in trials) and any(r["vpu_transitions"] < 30 for r in trials))


def fields(record, key, width):
    require(len(record) == width+1 and record[0] == key, "expected " + key)
    return [int(str(x), 0) for x in record[1:]]


def score(variant, target, trace):
    require(4 <= variant <= 68 and target in phases(), "invalid mode")
    require(len(trace) >= 9, "short trace")
    hold = fields(trace[0], "hold", 10)
    armed, isp, slot, ctrl, want, actual, cfg, wm, end_id, end_cfg, end_wm = fields(trace[1], "ids", 11)
    samples = [fields(r, "sample", 15) for r in trace[2:-3]]
    first, last, seen, flips, state = fields(trace[-3], "input", 5)
    proof = fields(trace[-2], "proof", 16)
    phase, before, after, stamp = fields(trace[-1], "marker", 4)
    path, mode, jobs, held, irq, errors, start, release, finish = proof[:9]
    peak, changes, work, reads, _, total, equal = proof[9:]
    require([path, mode, jobs, held] == [1, variant, 1, 0] and not (errors or release)
            and irq & 1 and equal in (0, 1), "encoder error or software release")
    require(len(samples) == reads and 4 <= reads <= total and changes >= 3, "incomplete samples")
    require(samples[0][1] == first and samples[-1][1] == last
            and max(r[1] & 16383 for r in samples) == peak, "inconsistent counters")
    bad = [i for i, r in enumerate(samples)
           if (r[1] & 16383) > HEIGHT and (r[1] & 65535) != 65535]
    boundary = False
    if bad:
        i = bad[0]
        if len(bad) == 1 and 0 < i < len(samples)-1:
            prev, word, nxt = (row[1] for row in samples[i-1:i+2])
            if (word & 65535 == 0x7fff and HEIGHT - 40 <= prev & 16383 <= HEIGHT
                    and prev >> 16 == word >> 16 and nxt & 65535 == 0x8000
                    and ((nxt >> 16) - (word >> 16)) % 256 == 1):
                if variant != 27 or not verified_end(samples[i-1:i+2], (isp >> 16) & 255, (slot >> 24) & 1):
                    raise BoundarySample("ISP boundary read")
                boundary = True
        require(boundary, "unexpected ISP line value")
    require(0 < samples[0][0] and all(a[0] < b[0] for a, b in zip(samples, samples[1:])),
            "unordered trace")
    require(phase == target and before == hold[0] and start < stamp < finish, "bad marker")
    require(not (wm or end_wm), "software watermark")
    require(armed == 1 and isp & (1 << 27) and slot & (1 << 30)
            and not (slot & (3 << 14)) and 0 < (isp & 16383) <= 112, "missing active slot")
    # The physical RM10 echoes all eight frame bits in the raw word
    # even for slot 3. Demand a match to the ISP counter for every slot.
    fid = (isp >> 16) & 255
    source = (slot >> 24) & 1
    v = variant - 4
    expected = (3 << 18) | (((v >> 2) & 3) << 16) | ((v & 2) << 12) | (source << 12) | ((v & 1) << 8) | fid
    expected_cfg = 0x31 | ((v & 16) >> 3)
    if variant == 68:
        expected, expected_cfg = 0, 0x11
    require(want == expected and ((slot >> 16) & 255) == fid, "incorrect producer ID")
    require(actual == want and cfg == expected_cfg, "configuration readback")
    require(all(((word >> 16) & 255) == fid for word in [first, before, after]),
            "unexpected frame rollover")
    lo, hi = before & 16383, after & 16383
    require(target <= lo <= hi < (256 if target == 64 else poison()), "missed repair deadline")
    require(hold[1:] in [[r[2], *r[3:11:2], *r[4:11:2]] for r in samples if r[1] == before],
            "missing marker sample")
    require(target != 64 or equal, "early control failed")
    require(variant != 68 or target == 64 or not equal, "insensitive negative control")
    # Report position changes without assuming Y units or block size.
    stages = {}
    for idx, stage in enumerate(("vsp0", "vsp1", "vsp2", "entropy"), 11):
        y = [r[idx] >> 16 for r in samples]
        stages[stage] = dict(changes=sum(a != b for a, b in zip(y, y[1:])),
                             at_marker=next(r[idx] >> 16 for r in samples if r[1] == before),
                             y_min=min(y), y_max=max(y))
    # A consumer can still be finishing when the next frame begins.
    # Only count samples tagged by the selected producer's frame and source.
    # End markers exceed HEIGHT and never count as active lines or progress.
    active = []
    maximum = [0, 0, 0, 0]
    for row in samples:
        for k in range(4):
            value = (row[4+2*k] >> 16) & 16383
            if value == 16383 and row[4+2*k] & (1 << 30):
                continue
            require(value <= HEIGHT, "invalid consumer line")
            maximum[k] = max(maximum[k], value)
    for row in samples:
        elapsed, pos, c = row[:3]
        if (pos >> 16) & 255 != fid or not pos & (1 << 27) or (pos & 16383) > HEIGHT:
            continue
        for k in range(4):
            b, src = row[3+2*k:5+2*k]
            if ((b >> 16) & 511) != (fid | (source << 8)) or not b & (1 << 30):
                continue
            if src & (1 << 14) or ((src >> 16) & 16383) == 16383:
                continue
            active.append((pos & 16383, src & 16383, (src >> 16) & 16383, c, b))
    require(len(active) >= 4 and any(lo == r[0] for r in active), "no active producer at repair")
    require(any(abs(r[1] - lo) <= 8 for r in active if r[0] == lo), "source did not advance")
    return dict(variant=variant, phase=phase, channel=(v >> 2) & 3, match_frame=bool(v & 1),
                match_source=bool(v & 2), address_select=bool(v & 16), attach_after_id=bool(v & 32),
                frame=fid, source=source, stages=stages, launch_line=isp & 16383, at_completion=[end_id, end_cfg, end_wm],
                enc_id=actual, cfg=cfg, repair_lines=[lo, hi], same=bool(equal),
                duration_ms=round((finish-start)/1e6, 4), active_samples=len(active),
                verified_end=boundary,
                source_max=max(r[1] for r in active), vpu_max=max(maximum), vpu_all_slots=maximum,
                selected_vpu_max=max(r[2] for r in active),
                consumer_ptrs=sorted({(r[3] >> 8) & 7 for r in active}),
                vpu_transitions=sum(a[2] != b[2] for a, b in zip(active, active[1:])),
                vpu_line_ready=sum(bool(r[3] & 0x2000) for r in active),
                vpu_frame_ready=sum(bool(r[3] & 0x8000) for r in active),
                vpu_overrun_samples=sum(r[2] > r[1] for r in active))


def parse(path):
    records = [line.split() for line in Path(path).read_text().splitlines()]
    out = []
    def producer(row):
        starts, ends, matches, route = fields(row, "source", 4)
        require(min(starts, ends) >= 3 and abs(starts-ends) <= 2 and ends == matches and
                route & 0x22 == 0x20, "bad ISP stream")
    require(len(records) > 1, "empty file")
    producer(records[0])
    i = 1
    while i < len(records):
        mode = None
        for target in phases():
            require(i < len(records), "truncated test")
            v, phase = fields(records[i], "test", 2)
            require(phase == target and mode in (None, v), "incomplete triplet")
            mode = v
            i += 1
            begin = i
            while i < len(records) and records[i][0] != "marker":
                i += 1
            out.append(score(v, phase, records[begin:i+1]))
            i += 1
        require(i < len(records), "missing producer proof")
        producer(records[i])
        i += 1
    return out


def audit(paths):
    rows = [row for path in paths for row in parse(path)]
    modes = [r["variant"] for r in rows if r["phase"] == 64]
    require(modes and len(modes) == len(set(modes)), "duplicated variant")
    negative = 68 in modes
    modes = [v for v in modes if v != 68]
    late = [r for r in rows if r["phase"] != 64 and r["variant"] != 68]
    # The other encodings are for offline reconstruction only. In particular
    # the channel-1 ISP base address path must never be tried on the board.
    live = [r for r in rows if r["variant"] == 27]
    complete = negative and len(live) == 3
    qualified = complete and all(
        r["same"] and r["vpu_transitions"] >= 30 and r["selected_vpu_max"] >= HEIGHT - 160
        and not r["vpu_overrun_samples"] for r in live)
    return dict(variants=len(modes), complete=complete, qualified=qualified,
                negative_control=negative, controls=len(modes),
                late=len(late), mismatches=sum(not r["same"] for r in late),
                matching_both=[v for v in modes if negative and all(r["same"] for r in late if r["variant"] == v)],
                max_vpu_line=max(r["vpu_max"] for r in rows), trials=rows)


if __name__ == "__main__":
    print(json.dumps(audit(sys.argv[1:]), indent=2))
