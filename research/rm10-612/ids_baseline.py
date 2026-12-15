"""Revisit single snapshots from the original, non-prearmed ISP probe."""
import json
from pathlib import Path
import sys
from zipfile import ZipFile

from ids_stats import fields
from isp_stats import marker_row, require


def snapshots(lines):
    rows = []
    it = iter(lines)
    for line in it:
        if line.startswith("source "):
            starts, ends, hits, config = fields(line.split(), "source", 4)
            require(ends >= 3 and ends == hits and abs(starts-ends) <= 2
                    and config & 0x22 == 0x20, "wrong route")
            continue
        hold = fields(line.split(), "hold", 10)
        first, last, *_ = fields(next(it).split(), "input", 5)
        job = fields(next(it).split(), "proof", 16)
        mark = fields(next(it).split(), "marker", 4)
        test = marker_row(first, last, job, mark)
        require(hold[0] == mark[1], "different marker")
        isp, ctrl = hold[:2]
        slot = ctrl & 3
        buf, src = hold[2+slot], hold[6+slot]
        test.update(
            isp_work=bool(isp & 1 << 27), frame_match=((buf ^ isp) & 0xff0000) == 0,
            slot_write=bool(buf & 1 << 30), source_id=(buf >> 24) & 1,
            isp_line=isp & 16383, src_line=src & 16383,
            max_vpu_line=max((v >> 16) & 16383 for v in hold[6:]),
            vpu_empty=bool(ctrl & 1 << 11), consumer_ptr=(ctrl >> 8) & 7,
            producer_ptr=ctrl & 7, ready=bool(ctrl & 1 << 13))
        test["active"] = (slot != 3 and test["isp_work"] and test["frame_match"] and test["slot_write"]
                          and abs(test["src_line"] - test["isp_line"]) <= 8)
        rows.append(test)
    return rows


def analyze(archive):
    with ZipFile(archive) as z:
        def read(name):
            return snapshots(z.read(name).decode("ascii").splitlines())
        sweep = read("finalD.test") + read("finalE.test")
        zero = read("zeroA.test")
    require(len(sweep) == 50 and len(zero) == 2, "unexpected archive")
    require(all(row["ids"][1] == 0 for row in zero), "not ID zero")
    late = [r for r in sweep if r["path"] == 1 and r["target"] != 64]
    require(len(late) == 32, "missing test")
    def group(rows):
        live = [r for r in rows if r["active"]]
        return dict(count=len(rows), active=len(live), matched=sum(r["equal"] for r in live),
                    max_vpu_line=max((r["max_vpu_line"] for r in live), default=None),
                    source_ids=sorted({r["source_id"] for r in live}),
                    consumer_pointers=sorted({r["consumer_ptr"] for r in live}),
                    ready=sum(r["ready"] for r in live))
    return dict(active_late=group(late), requests_only=group([r for r in late if r["variant"] >= 2]),
                zero=group(zero), by_variant=[group([r for r in late if r["variant"] == v])
                                             for v in range(4)], rows=sweep+zero)


if __name__ == "__main__":
    print(json.dumps(analyze(Path(sys.argv[1])), indent=2))
