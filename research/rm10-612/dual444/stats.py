"""Local decode/render latency. Never subtract the two machines' clocks."""

import collections
import sys
import statistics
from pathlib import Path

for name in sys.argv[1:]:
    table = collections.defaultdict(dict)
    for row in Path(name).read_text().splitlines():
        k, num, ts, v = row.removeprefix("RM10 ").split()
        table[k][int(num)] = (int(ts), int(v))
    print(Path(name).name)
    for k in "RDG":
        times = sorted(t for t, v in table[k].values())
        if len(times) > 1:
            print(
                k,
                len(times),
                round((len(times) - 1) * 1e6 / (times[-1] - times[0]), 3),
                "fps",
            )
    print(
        "applied",
        sum(v == 1 for t, v in table["G"].values()),
        "mixed",
        sum(0 < v < 1020 for t, v in table["B"].values()),
    )
    for k in "DG":
        d = [
            (t - table["R"][i][0]) / 1e3
            for i, (t, v) in table[k].items()
            if i in table["R"] and i > 10
        ]
        if len(d) > 2:
            print(
                "R->" + k,
                "n",
                len(d),
                "median/p95 ms",
                round(statistics.median(d), 3),
                round(statistics.quantiles(d, n=100, method="inclusive")[94], 3),
            )
