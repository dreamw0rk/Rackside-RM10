# SPDX-License-Identifier: GPL-3.0-or-later
"""Trace validation tests, including missing displays and clipped runs."""
import sys
import json
from pathlib import Path
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parent))
import benchmark as b


class Offline(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path=Path(tmp.name)/'trace'
        self.rows=['V 0 1 9','O 0 1 66','W 0 1 120','C 0 1 15000']
        for i in range(121, 222):
            t = (i-120)*16683
            for k, offset, value in [('I',0,int(i<=220)),('R',10,200),('D',1000,1),('M',11,15),
                ('Q',1200,1), ('K',1550,0), ('G',2000,1), ('B',2000,1111),
                ('L',1110,(2304<<16)+1440),('P',6000,1),('A',1020,0),('U',1130,0)]:
                self.rows.append(f'{k} {i} {t+offset} {value}')

    def stats(self):
        self.path.write_text('\n'.join(self.rows)+'\n')
        return b.summarize([b.read(self.path,100)])

    def test_window(self):
        self.assertEqual(self.stats()['display_ms'],[5.99]*4)
        self.assertEqual(self.stats()['wait_ms'],[4.0]*4)
        self.assertEqual(self.stats()['written'],100)

    def test_one_missing(self):
        self.rows=[r for r in self.rows if not r.startswith("P 124 ")]
        self.assertEqual(self.stats()['dropped'],1)

    def test_no_display(self):
        self.rows=[r for r in self.rows if not r.startswith("P ")]
        with self.assertRaises(ValueError): self.stats()

    def test_duplicate(self):
        self.rows.append(self.rows[-1])
        with self.assertRaises(ValueError): self.stats()

    def test_partial(self):
        self.rows=[r for r in self.rows if not r.startswith("I 220 ")]
        with self.assertRaises(ValueError): self.stats()

    def test_different_gpu_size(self):
        self.rows=[r if not r.startswith("L 135 ") else "L 135 251400 0" for r in self.rows]
        with self.assertRaises(ValueError): self.stats()

    def test_ranges(self):
        b.verify_policy('fixed',dict(display_max_hz=120,range_hint=120120,options=114))
        b.verify_policy('tuned',dict(display_max_hz=120,range_hint=80120,options=114))
        b.verify_policy('fixed',dict(display_max_hz=60,range_hint=60060,options=50))
        with self.assertRaises(ValueError):
            b.verify_policy('stock',dict(display_max_hz=120,range_hint=120120,options=114))

    def test_scheduling(self):
        profile = dict(display_max_hz=120,range_hint=120120,options=114,pacer=1)
        b.verify_policy('adaptive',profile)
        with self.assertRaises(ValueError):
            b.verify_policy('fixed',profile)
        with self.assertRaises(ValueError):
            b.verify_policy('adaptive',dict(profile,pacer=0))
        self.rows.append('Z 0 1 1')
        for i in range(121,221):
            t=(i-120)*16683
            self.rows.extend([f'J {i} {t+1300} {33 if i==140 else 0}',f'E {i} {t+1302} 425'])
        s=self.stats()
        self.assertEqual((s['decisions'],s['paced'],s['early']),(100,1,1))
        self.assertEqual(s['pacer_cost_ms'],[.002]*4)
        self.assertEqual(s['estimated_jitter_ms'],[.425]*4)
        self.assertEqual(s['target_display_ms'],[6]*4)
        self.assertEqual((s['over_frame'],s['gaps_25ms'],s['short_9ms']),(0,0,0))
        self.assertAlmostEqual(s['observed_fps'],1e6/16683,places=3)
        self.rows=[r for r in self.rows if not r.startswith('J 155 ')]
        with self.assertRaisesRegex(ValueError,'missing decision'): self.stats()

    def test_reordered_presentation(self):
        self.rows=[r if not r.startswith('P 130 ') else 'P 130 201000 1' for r in self.rows]
        with self.assertRaisesRegex(ValueError,'presentedTime'): self.stats()

    def test_bad_control_excludes_both_sides(self):
        tmp=self.path.parent
        (tmp/'good').write_text('\n'.join(self.rows)+'\n')
        self.rows=[r if not r.startswith('P 130 ') else 'P 130 201000 1' for r in self.rows]
        (tmp/'bad').write_text('\n'.join(self.rows)+'\n')
        def plan(timing):
            (tmp/'plan.json').write_text(json.dumps(dict(frames=100,size="space",
                runs=[("good",timing,"fixed",0),("bad",timing,"reserve",0)])))
            return b.report(tmp)
        r=plan("hold")
        self.assertIn('hold',r['excluded'])
        self.assertFalse(r['runs'] or r['combined'])
        with self.assertRaises(b.NonMonotonicPresentation):
            plan("cachea23")

    def test_gaps_and_rate(self):
        self.rows=[r for r in self.rows if not r.startswith('P 130 ')]
        s=self.stats()
        self.assertEqual((s['gaps_25ms'],s['dropped']),(1,1))
        self.assertAlmostEqual(s['observed_fps'],98e6/(99*16683),places=3)

    def test_link_modes(self):
        profile=dict(display_max_hz=120,range_hint=120120,options=114,frame_latency=1)
        b.verify_policy('link',profile)
        b.verify_policy('link_sync',dict(profile,options=242))
        with self.assertRaisesRegex(ValueError,'render path'):
            b.verify_policy('link_sync',profile)
        with self.assertRaisesRegex(ValueError,'incorrect display link'):
            b.verify_policy('fixed',profile)
        with self.assertRaisesRegex(ValueError,'incorrect display link'):
            b.verify_policy('link',dict(profile,frame_latency=0))

    def link_data(self):
        self.rows=[row for row in self.rows if not row.startswith('A ')]
        self.rows.append('Y 0 1 1')
        for i in range(121,221):
            t=(i-120)*16683
            self.rows.extend([f'H {i} {t+20} 0',f'A {i} {t+1050} {i}',
                              f'T {i} {t+1500} 0',f'N {i} {t+5500} 0',
                              f'S {i} {t+(1600 if i==127 else 1300)} 0'])

    def test_deadlines(self):
        self.link_data()
        s=self.stats()
        self.assertEqual(s['deadline_miss'],1)
        self.assertEqual(s['fresh'],100)
        self.assertEqual(s['within_1ms'],100)
        self.assertEqual(s['prediction_error_ms'],[.5]*4)
        self.assertEqual(s['deadline_margin_ms'],[.2]*4)
        self.rows=[r for r in self.rows if not r.startswith('T 139 ')]
        with self.assertRaisesRegex(ValueError,'link timing'): self.stats()

    def test_reused_tick(self):
        self.link_data()
        self.rows=[r[:-3]+'139' if r.startswith('A 140 ') else r for r in self.rows]
        with self.assertRaisesRegex(ValueError,'reordered update'): self.stats()

    def test_gpu_without_display(self):
        self.link_data()
        self.rows=[r for r in self.rows if not r.startswith('P 124 ')]
        self.rows.append('z 124 72000 0')
        s=self.stats()
        self.assertEqual((s['unseen'],s['replaced'],s['zero_time'],s['dropped']),(1,0,1,1))
        self.rows.append('P 124 74000 1')
        with self.assertRaisesRegex(ValueError,'visibility marker'): self.stats()

    def test_space_layout(self):
        self.rows += ["s 0 10 191","s 1 1990000 191","w 0 10 117965930","w 1 11 117965930"]
        self.stats()
        profile=b.read(self.path,100)[3]
        profile.update(range_hint=120120,options=114)
        b.verify_policy('surface',profile)
        with self.assertRaisesRegex(ValueError,'root view'):
            b.verify_policy('fixed',profile)
        with self.assertRaisesRegex(ValueError,'opaque'):
            b.verify_policy('surface',dict(profile,options=50))
        with self.assertRaisesRegex(ValueError,'fill content'):
            b.verify_policy('surface',dict(profile,video_points=[1800,1125]))
        self.rows[-3]="s 1 1990000 255"
        with self.assertRaisesRegex(ValueError,'lost focus'):
            self.stats()

    def test_space_stream(self):
        runs=[('A',),('B',)]
        b.split_space(b'BEGIN 0\nabc\nEND 0\nBEGIN 1\ndef\nEND 1\n', self.path.parent,runs)
        self.assertEqual((self.path.parent/'A').read_bytes(), b'abc\n')
        self.assertEqual((self.path.parent/'B').read_bytes(), b'def\n')
        with self.assertRaisesRegex(ValueError,'incomplete'):
            b.split_space(b'BEGIN 0\nabc\n',self.path.parent,[('C',)])

    def acquisition_rows(self):
        for i in range(121,221):
            t=(i-120)*16683
            self.rows.extend([f'a {i} {t+1080} 1', f'd {i} {t+1020} 2', f'p {i} {t+6700} 1'])

    def test_precise_wait(self):
        self.acquisition_rows()
        s=self.stats()
        self.assertEqual(s['acquire_ms'],[.06]*4)
        self.assertEqual(s['exposed_ms'],[.06]*4)
        self.assertEqual(s['drawable_ms'],[.09]*4)
        self.assertEqual(s['post_callback_ms'],[.7]*4)
        self.assertEqual(s['stalls_1ms'],0)
        self.assertEqual(s['depth3'],0)
        self.rows=[v for v in self.rows if not v.startswith('a 140 ')]
        with self.assertRaisesRegex(ValueError,'missing drawable'): self.stats()

    def test_newer_surface_wins(self):
        self.acquisition_rows()
        self.rows=[f'{v[0]} 140 {20*16683-12000} {v.split()[-1]}'
                   if v.startswith(('A 140 ', 'd 140 ')) else v for v in self.rows]
        s=self.stats()
        self.assertEqual(s['acquire_ms'][-1],13.08)
        self.assertEqual(s['exposed_ms'][-1],.08)
        self.assertEqual((s['stalls_5ms'],s['prior_pending']),(1,1))
        self.assertEqual(s['after_previous_ms'][0],11.763)

    def test_reserve_and_pressure(self):
        self.acquisition_rows()
        for i in range(121,221):
            self.rows.append(f'r {i} {(i-120)*16683+1220} {3 if i==134 else 2 if i==138 else 0}')
        self.rows=[v[:-1]+'3' if v.startswith('d ') and 135<=int(v.split()[1])<=138 else v for v in self.rows]
        self.rows+=['h 130 167900 12','e 130 174000 1']
        s=self.stats()
        self.assertEqual((s['expands'],s['shrinks'],s['depth3'],s['holds']),(1,1,4,1))
        self.rows.pop()
        with self.assertRaisesRegex(ValueError,'stress buffer'): self.stats()

    def test_policy_depth(self):
        profile=dict(display_max_hz=120,range_hint=120120,options=114)
        b.verify_policy('reserve',profile)
        b.verify_policy('spare',dict(profile,options=115))
        with self.assertRaisesRegex(ValueError,'render path'): b.verify_policy('reserve',dict(profile,options=115))

    def test_quantiles(self):
        self.assertEqual(b.dist(range(1000,101000,1000)), [50.5,95,99,100])


if __name__=='__main__':
    unittest.main()
