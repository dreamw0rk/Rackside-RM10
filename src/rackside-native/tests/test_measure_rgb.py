# SPDX-License-Identifier: GPL-3.0-or-later
import unittest

from measure_rgb import summarize


class Counters(unittest.TestCase):
    def test_presented_intervals_include_skips_and_unordered_feedback(self):
        lines = [f"RM10 R {n} {400000*n} 42" for n in range(6)]
        self.assertIsNone(summarize(lines, 3)["present_over_50_ms"])
        lines += ["RM10 o 0 1 3", "RM10 l 3 2 9500", "RM10 l 5 4 0",
                  "RM10 P 5 100002 1", "RM10 P 1 1 1", "RM10 P 3 50001 1"]
        s = summarize(lines, 3)
        self.assertEqual(s["present_over_50_ms"], 1)
        self.assertEqual(s["present_over_40_ms"], 2)
        self.assertEqual(s["present_interval_ms"][-1], 50.001)
        self.assertEqual(s["hd_presentation"], 3)
        self.assertEqual(s["deadline_frames"], 2)
        self.assertEqual(s["deadline_lead_ms"][-1], 9.5)

    def test_coverage_requires_matching_metal_and_presentation(self):
        trace = []
        for i, (tag, tiles, detail) in enumerate([
                (1020, 1020, 1), (908, 908, 1), (1020, 1020, 0),
                (1020, 999, 1), (1020, None, 1), (0, 0, 1),
                (1021, 1021, 1), (None, 1020, 1)]):
            for event, value in (("R", 400), ("W", tag), ("B", tiles), ("P", detail)):
                if value is not None:
                    trace.append(f"RM10 {event} {i} {i*400000} {value}")
        result = summarize(trace, 4)
        self.assertEqual(result["confirmed_full"], 1)
        self.assertEqual(result["confirmed_partial"], 1)
        self.assertEqual(result["confirmed_v3"], 2)
        self.assertEqual(result["coverage_mismatch"], 2)
        self.assertEqual(result["coverage_missing"], 1)
        self.assertEqual(result["windows"][0]["confirmed_v3"], 2)
        self.assertEqual(result["windows"][0]["confirmed_full"], 1)

    def test_network_stall_and_decoder_backlog_are_separate(self):
        trace = [f"RM10 R {n} {400000*n} 100" for n in range(6)]
        trace += ["RM10 u 1 110000 10000", "RM10 u 2 187000 70000",
                  "RM10 u 3 190000 4294967295", "RM10 u 5 2020000 1",
                  "RM10 q 2 800000 1300", "RM10 Y 2 800020 17",
                  "RM10 D 2 803000 0"]
        d = summarize(trace, 3)
        self.assertEqual(d["kernel_timestamps"], 3)
        self.assertEqual(d["kernel_interval_ms"][-1], 17)
        self.assertEqual(d["socket_wait_ms"][-1], 70)
        self.assertEqual(d["reader_over_50_ms"], 1)
        self.assertEqual(d["kernel_over_50_ms"], 0)
        self.assertEqual(d["decoder_queue_ms"][-1], 1.3)
        self.assertEqual(d["assembly_ms"][-1], .017)
        self.assertEqual(d["ingress_to_decode_ms"][-1], 686)
        self.assertIsNone(summarize(trace[:6], 3)["kernel_over_50_ms"])

    def test_all_frames_are_not_all_details(self):
        trace = []
        for i in [0, 1, 2, 3, 5, 6]:
            t = 500000 * i
            trace.extend([f"RM10 R {i} {t} 900", f"RM10 D {i} {t+1100} 0"])
            if i >= 2:
                trace.append(f"RM10 W {i} {t+20} {1020 if i>=3 else 511}")
            if i != 3:
                trace.append(f"RM10 P {i} {t+7000} {int(i>=2)}")
        out = summarize(trace, 10)
        self.assertEqual(out["received"], 6)
        self.assertEqual(out["decoded"], 6)
        self.assertEqual(out["v3_parsed"], 4)
        self.assertEqual(out["v3_full"], 3)
        self.assertEqual(out["shown"], 5)
        self.assertEqual(out["shown_with_detail"], 3)
        self.assertEqual(out["presented_with_v3"], 3)
        self.assertEqual(out["presented_full"], 2)
        self.assertEqual(out["windows"][0]["presented_with_v3"], 3)
        self.assertEqual(out["steady_missing"], 1)
        self.assertEqual(out["receive_to_decode_ms"][0], 1.1)

    def test_v2_and_missing_drawable_are_not_444(self):
        trace = [f"RM10 {name} {i} {i*400000} 3" for name in ["R","M","D"] for i in range(6)]
        out=summarize(trace,10)
        self.assertEqual(out["v3_parsed"],0)
        self.assertEqual(out["shown_with_detail"],0)
        self.assertEqual(out["receive_to_show_ms"],[])

    def test_empty_or_short_trace(self):
        for trace in [[],["RM10 R 1 0 66"],["x"]]:
            with self.assertRaises(ValueError):
                summarize(trace,10)

    def test_mask_is_not_presentation(self):
        trace = [f"RM10 R {i} {i*400000} 42" for i in range(6)]
        trace.extend(["RM10 P 0 7000 1", "RM10 W 1 400100 1020",
                      "RM10 P 1 407000 0", "RM10 W 2 800100 0",
                      "RM10 P 2 807000 1", "RM10 W 3 1200100 900",
                      "RM10 P 3 1207000 1", "RM10 W 4 1600100 1020"])
        out = summarize(trace, 5)
        self.assertEqual(out["shown_with_detail"], 3)
        self.assertEqual(out["presented_with_v3"], 1)
        self.assertEqual(out["presented_full"], 0)


if __name__ == "__main__":
    unittest.main()
