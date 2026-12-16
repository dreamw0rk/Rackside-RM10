# SPDX-License-Identifier: GPL-3.0-or-later
import sys
import unittest
from collections import defaultdict
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from benchmark import predictive_events, trials, verify_policy

class Prediction(unittest.TestCase):
    def setUp(self):
        self.r=defaultdict(dict)
        for i in range(1,5):
            shown=100000+i*16667
            for k,t in dict(Q=shown-2690,v=shown,j=shown-2690,
                            i=shown-16667 if i==4 else 0,
                            f=shown if i==4 else 0,t=shown-2400 if i==4 else 0).items():
                self.r[k][i]=(t,0)
        self.r['y'][4]=(shown-2380,0)

    def metrics(self):
        d,s={},{}
        predictive_events(self.r,[3,4],d,s)
        return d,s

    def test_calls(self):
        d,s=self.metrics()
        self.assertEqual((d['plans'],d['forecasts'],d['manual'],d['call_hits']),(2,1,1,1))
        self.assertEqual((s['selected_abs'],s['call_slip']),([0],[20]))

    def test_lost(self):
        del self.r['v'][4]
        d,s=self.metrics()
        self.assertEqual((d['manual_dropped'],s['selected_abs']),(1,[]))

    def test_stale(self):
        self.r['i'][4]=self.r['v'][2]
        with self.assertRaisesRegex(ValueError,'stale'): self.metrics()

    def test_missing(self):
        self.r['y'].clear()
        with self.assertRaisesRegex(ValueError,'present call'): self.metrics()

    def test_late(self):
        self.r['t'][4]=(166668-1000,0)
        with self.assertRaisesRegex(ValueError,'budget'): self.metrics()

    def test_sampling(self):
        self.r['l'][1]=(1234,0)
        with self.assertRaisesRegex(ValueError,'sampling'): self.metrics()

    def test_order(self):
        plan=trials(['fixed','predict','predict','fixed'],['cachea23','basec23'])
        self.assertEqual([p[2] for p in plan], 'fixed predict predict fixed predict fixed fixed predict'.split())
        self.assertEqual([p[3] for p in plan],[0,0,4167,4167]*2)

    def test_policy(self):
        cfg=dict(display_max_hz=120,range_hint=120120,options=114,predictor=True)
        verify_policy('predict',cfg)
        with self.assertRaisesRegex(ValueError,'prediction'): verify_policy('fixed',cfg)
        with self.assertRaisesRegex(ValueError,'sampler'):
            verify_policy('predict',dict(cfg,framebuffer=dict(probe=True)))

if __name__=='__main__':
    unittest.main()
