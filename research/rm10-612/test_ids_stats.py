import tempfile
from pathlib import Path
import unittest

from ids_stats import audit, score


def trace(variant=7, target=608, same=0, fid=173, source=1):
    v = variant - 4
    cfg = 0x31 + 2 * bool(v & 16)
    enc = 0xc0000 + (v // 4 % 4) * 0x10000 + 0x2000 * bool(v & 2) + source * 0x1000 + (v % 2) * 0x100 + fid
    if variant == 68:
        cfg, enc = 0x11, 0
    frame = fid << 16
    isp = frame + 0x08000000
    slot = frame + 0x40000000 + (source << 24)
    ctrl = 0x700
    yield ["hold", isp+target, ctrl, slot+target, 0, 0, 0, target, 0, 0, 0]
    yield ["ids", 1, isp+22, slot+22, ctrl, enc, enc, cfg, 0, enc, cfg, 0]
    for i, n in enumerate([30, target, 730, 880]):
        yield ["sample", 100+i*2000, isp+n, ctrl, slot+n, n, 0, 0, 0, 0, 0, 0, i << 16, 0, 0, 0]
    yield ["input", isp+30, isp+880, 0, 0, 0]
    yield ["proof", 1, variant, 1, 0, 1, 0, 100, 0, 11000, 880, 4, 4, 4, 4, 6, same]
    yield ["marker", target, isp+target, isp+target+38, 4000]


class IdTests(unittest.TestCase):
    def test_all_modes(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "trace.test"
            with path.open("w") as out:
                print("source 7 7 7 0x40000038", file=out)
                for v in range(4,69):
                    for phase in (64,608,640):
                        print("test", v, phase, file=out)
                        for r in trace(v,phase,int(phase == 64),fid=0 if v % 2 else 255):
                            print(*r, file=out)
                    print("source 4 4 4 0x40000038", file=out)
            result = audit([path])
            self.assertTrue(result["complete"])
            self.assertFalse(result["qualified"])
            self.assertEqual(result["mismatches"], 128)
            self.assertEqual(result["matching_both"], [])
            with self.assertRaisesRegex(ValueError, "duplicated"):
                audit([path, path])

    def test_bad_signal(self):
        for row, col, mask, cause in [
            (1,3,1<<30,"active slot"), (1,1,1,"active slot"), (1,3,1<<16,"producer ID"), (1,5,1,"producer ID"),
            (1,6,1<<13,"readback"), (1,7,2,"readback"), (1,8,1<<26,"watermark"),
            (1,11,1<<24,"watermark"), (3,2,1,"marker sample"), (-2,8,1,"encoder"),
            (-1,3,1<<16,"rollover"), (-1,3,1024,"deadline"),
        ]:
            with self.subTest(cause=cause):
                t = list(trace())
                t[row][col] ^= mask
                with self.assertRaisesRegex(ValueError, cause):
                    score(7, 608, t)

    def test_reject_control(self):
        with self.assertRaisesRegex(ValueError, "control"):
            score(7, 64, list(trace(target=64)))

    def test_consumer_other_slot(self):
        t = list(trace())
        t[4][11] = 128 << 16
        row = score(7, 608, t)
        self.assertEqual(row["vpu_max"], 128)
        self.assertEqual(row["stages"]["vsp0"]["changes"], 3)
        self.assertEqual(row["selected_vpu_max"], 0)

    def test_insensitive_reference(self):
        with self.assertRaisesRegex(ValueError, "negative control"):
            score(68, 608, list(trace(variant=68, same=1)))

    def test_overrun(self):
        t = list(trace())
        t[4][5] |= 800 << 16
        row = score(7, 608, t)
        self.assertEqual(row["vpu_overrun_samples"], 1)
        self.assertEqual(row["vpu_transitions"], 2)


    def test_fourth_slot_echo(self):
        t = list(trace())
        t[1][4] |= 3
        for r in t[2:-3]:
            r[10:12], r[4:6] = r[4:6], [0, 0]
        t[0][3], t[0][6] = 0, t[0][3]
        t[0][7], t[0][10] = 0, t[0][7]
        self.assertEqual(score(7, 608, t)["active_samples"], 4)
        t[1][3] ^= 1 << 23
        with self.assertRaisesRegex(ValueError, "producer ID"):
            score(7, 608, t)


def end_trace(fid=42, source=0):
    """Three consecutive reads shaped like a physical RM10 end transition."""
    rows = list(trace(27, 608, 1, fid, source))
    isp = 0xaa000000 | (fid << 16)
    slot = 0xc0000000 | (source << 24) | (fid << 16)
    following = 0xa0008000 | (((fid + 1) & 255) << 16)
    end = []
    for stamp, pos, buf, src in (
        (15842000, isp | 1432, slot | 1431, (1407 << 16) | 1431),
        (15962000, isp | 0x7fff, slot | 1438, (1407 << 16) | 1438),
        (16083000, following, slot | 0x7fff, (1407 << 16) | 0x7fff),
    ):
        sample = rows[5].copy()
        sample[1:3] = [stamp, pos]
        sample[4:6] = [buf, src]
        end.append(sample)
    rows[-3:-3] = end
    rows[-3][2] = following
    rows[-2][9:16] = [17000000, 16383, 7, 7, 7, 7, 9]
    return rows


class TimingTests(unittest.TestCase):
    def test_confirmed_end_never_contributes_progress(self):
        for fid, source in [(42, 0), (255, 1)]:
            rows = end_trace(fid, source)
            result = score(27, 608, rows)
            self.assertTrue(result["verified_end"])
            self.assertEqual(result["active_samples"], 5)
            self.assertEqual(result["vpu_transitions"], 1)
            self.assertEqual(result["source_max"], 1431)
            self.assertEqual(result["selected_vpu_max"], 1407)
            rows[-5][4] = rows[-4][4]
            rows[-5][5] = rows[-4][5]
            self.assertTrue(score(27, 608, rows)["verified_end"])

    def test_same_slot_and_frame_must_confirm_end(self):
        from ids_stats import BoundarySample
        for row, col, mask in [(-5,4,1<<16), (-4,4,1<<24), (-4,5,1), (-4,4,1),
                               (-6,4,128), (-4,1,1<<20), (-5,5,128<<16),
                               (-4,2,1<<27)]:
            with self.subTest(row=row, col=col, mask=mask):
                rows = end_trace()
                rows[row][col] ^= mask
                rows[-3][2] = rows[-4][2]
                with self.assertRaises(BoundarySample):
                    score(27, 608, rows)

    def test_boundary_does_not_override_other_failures(self):
        for row, col, mask, error in [(1, 6, 1, "readback"), (-1, 3, 1024, "deadline"),
                                      (-2, 6, 1, "encoder"), (-5, 2, 1, "unexpected ISP")]:
            rows = end_trace()
            rows[row][col] ^= mask
            if row == -5:
                rows[-2][10] -= 1
            with self.assertRaisesRegex(ValueError, error):
                score(27, 608, rows)
        rows = end_trace()
        rows[4][5] |= 800 << 16
        self.assertEqual(score(27, 608, rows)["vpu_overrun_samples"], 1)

    def test_degraded_probe_never_qualifies_and_only_near_miss_is_retested(self):
        from ids_stats import undersampled
        trials = [dict(variant=27, same=True, selected_vpu_max=1407, vpu_transitions=n,
                       vpu_overrun_samples=0) for n in (29, 40, 43)]
        result = dict(complete=True, qualified=False, trials=trials)
        self.assertTrue(undersampled(result))
        for field, value in [("vpu_overrun_samples", 1), ("vpu_transitions", 0),
                             ("same", False), ("selected_vpu_max", 1100)]:
            original = trials[1][field]
            trials[1][field] = value
            self.assertFalse(undersampled(result))
            trials[1][field] = original
        self.assertFalse(undersampled(dict(result, complete=False)))

    def test_only_exact_boundary_can_schedule_new_proof(self):
        from ids_stats import BoundarySample
        rows = list(trace(27, 64, 1, fid=42))
        for row, value in zip(rows[3:6], (0xaa2a0594, 0xaa2a7fff, 0xa02b8000)):
            row[2] = value
        rows[-3][2] = rows[5][2]
        rows[-2][10] = 16383
        with self.assertRaises(BoundarySample):
            score(27, 64, rows)
        rows[5][2] = rows[-3][2] = 0xa02c8000
        with self.assertRaisesRegex(ValueError, "unexpected ISP line value"):
            score(27, 64, rows)
