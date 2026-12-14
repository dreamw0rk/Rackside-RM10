#!/usr/bin/env python3
"""Bundle local replay previews into a private, offline HTML comparison."""
import argparse
import base64
import json
from pathlib import Path

from bench import PICKS


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("live", "replay", "odd", "previews", "out"):
        p.add_argument(name, type=Path)
    args = p.parse_args()
    args.out.mkdir(mode=0o700)
    metrics = {k: json.loads(getattr(args,k).read_text()) for k in ("live","replay","odd")}
    (args.out/"metrics.json").write_text(json.dumps(metrics, indent=2))
    previews = {}
    for tag in ("d32", "v264-20000", "v265-20000"):
        for index in PICKS:
            name = f"{tag}-{index}"
            data = (args.previews / (name+".png")).read_bytes()
            previews[name] = "data:image/png;base64," + base64.b64encode(data).decode()
    template = Path(__file__).with_name("report-template.html").read_text()
    data = json.dumps(dict(metrics, images=previews), separators=(",", ":")).replace('<', r'\u003c')
    (args.out/"report.html").write_text(template.replace("/*DATA*/null", data))


if __name__ == "__main__":
    main()
