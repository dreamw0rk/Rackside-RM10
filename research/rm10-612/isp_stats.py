"""Audit the physical ISP line test. No result from here can enable a live job."""
from collections import Counter
import json
from pathlib import Path
import sys


def require(condition, why):
    if not condition:
        raise ValueError(why)


def marker_row(first, last, proof, mark):
    target, before, after, committed = mark
    path, variant, starts, held, irq, errors, start, release, finish = proof[:9]
    peak, changes, _, polls, _, samples, same = proof[9:]
    require((path, variant) in [(5, 0)] + [(1, n) for n in range(4)], "unknown path")
    require(starts == 1 and not (held or release or errors) and irq & 1, "bad hardware job")
    require(0 < start < committed < finish and polls >= 4 and samples >= polls, "bad timing")
    require(changes > 2 and 0 < peak <= 1440 and same in (0, 1), "no ISP progression")
    require(target in (64, 608, 640), "unknown control phase")
    lines = [r & 0x3fff for r in (first, before, after, last)]
    ids = [(r >> 16) & 255 for r in (first, before, after, last)]
    # The submit may straddle vertical blank. The marker itself may not.
    require(ids[1] == ids[2] == ids[3], "marker crossed a frame boundary")
    require((ids[1] - ids[0]) % 256 <= 1, "unexpected source frame")
    require(target <= lines[1] <= lines[2] < 768, "late or ambiguous marker")
    require(lines[2] <= lines[3] <= 1440, "bad final sample")
    require(target != 64 or same, "early control differs from reference")
    return dict(path=path, variant=variant, target=target, lines=lines, ids=ids,
                equal=bool(same), encode_ms=round((finish-start) / 1e6, 4))


def parse(path, rollover=False):
    it = iter(path.read_text().splitlines())

    def get(key, n):
        fields = next(it, "").split()
        require(len(fields) == n + 1 and fields[0] == key, "missing " + key)
        return [int(v, 0) for v in fields[1:]]

    def source():
        start, end, match, route = get("source", 4)
        require(end >= 3 and abs(start-end) <= 2 and match == end, "ISP DMA mismatch")
        require(route & 0x22 == 0x20, "wrong ISP path")

    source()
    rows = []
    for v in ((2, 3) if rollover else (-1, 0, 1, 2, 3)):
        for target in ((608,) if rollover else (64, 608, 640, 608, 640)):
            hold = get("hold", 10)
            first, last, _, _, _ = get("input", 5)
            proof = get("proof", 16)
            mark = get("marker", 4)
            require(hold[0] == mark[1] and mark[0] == target, "marker mismatch")
            require(proof[:2] == ([5, 0] if v == -1 else [1, v]), "wrong variant")
            row = marker_row(first, last, proof, mark)
            if rollover:
                require(row["ids"][1] == 0, "missed ID zero, retry")
            rows.append(row)
        source()
    require(next(it, None) is None, "trailing records")
    return rows


def audit(paths, rollover):
    require(len(paths) == 2 and len({p.read_bytes() for p in paths}) == 2, "need two sweeps")
    rows = [row for path in paths for row in parse(path)]
    zero = parse(rollover, True)
    late = [r for r in rows if r["target"] != 64]
    failed = [r for r in late if not r["equal"]]
    return dict(controls=len(rows)-len(late), late=len(late), mismatches=len(failed),
                mismatches_by_job=Counter(f'{r["path"]}/{r["variant"]}' for r in failed),
                id_zero=zero, trials=rows,
                verdict="rejected" if failed or not all(r["equal"] for r in zero)
                else "inconclusive")


if __name__ == "__main__":
    require(len(sys.argv) == 4, "supply two marker sweeps and one wrapid test")
    print(json.dumps(audit([Path(a) for a in sys.argv[1:3]], Path(sys.argv[3])), indent=2))
