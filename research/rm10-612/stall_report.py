"""Correlate early HEVC sender and macOS socket timestamps, using frame IDs only."""

import argparse
from pathlib import Path
import json
from native_stats import numbers, verify, udp_times
from net_report import packet_times


def pauses(sent, tails, client, first, *, warm_us=2_000_000, end_us=1_000_000):
    final = udp_times(sent, tails)
    arrivals = {r[0]: r[1] for r in sent}
    verify(len(client) > 1 and min(warm_us, end_us) >= 0, "Bad sample")
    start = client[0][1] + warm_us
    end = client[-1][1] - end_us
    verify(start < end, "Short sample")
    events = []
    prev = None
    gaps = []
    for fid, received, begin, done, _, size in client:
        if not start <= received <= end:
            continue
        verify(fid in arrivals and fid in final and fid in first, "Missing frame stamp")
        kernel = first[fid]
        verify(0 < kernel <= received <= begin <= done, "Inconsistent decode timeline")
        sof = arrivals[fid]
        send = sof + final[fid]
        if prev is not None:
            i, s0, s1, k, d = prev
            verify(
                i < fid and sof > s0 and send >= s1 and done >= d, "Out-of-order timing"
            )
            gaps.append(done - d)
            if done - d > 40_000:
                # Differences of timestamps on the same host. A stream of
                # equal one-way delays does not require synchronized clocks.
                events.append(
                    dict(
                        frame=fid,
                        previous=i,
                        skipped=fid - i - 1,
                        bytes=size,
                        sof_gap_ms=(sof - s0) / 1000,
                        final_send_gap_ms=(send - s1) / 1000,
                        first_packet_gap_ms=(kernel - k) / 1000,
                        kernel_to_submit_ms=(begin - kernel) / 1000,
                        decoder_ms=(done - begin) / 1000,
                        decoded_gap_ms=(done - d) / 1000,
                    )
                )
        prev = fid, sof, send, kernel, done
    verify(gaps, "No frames")
    return dict(
        observations=len(gaps), max_decoded_gap_ms=max(gaps) / 1000, pauses=events
    )


def report(root, label):
    first, _ = packet_times(root / (label + ".dat"))
    client = list(numbers(root / "build" / (label + "-0-live.client"), 6, True))
    sent = list(numbers(root / (label + ".socket"), 5))
    tails = list(numbers(root / (label + ".tail"), 5))
    return pauses(sent, tails, client, first)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("root", type=Path)
    p.add_argument("labels", nargs="+")
    a = p.parse_args()
    print(json.dumps({n: report(a.root, n) for n in a.labels}, indent=2))
