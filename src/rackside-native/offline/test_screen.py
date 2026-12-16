# SPDX-License-Identifier: GPL-3.0-or-later
import unittest
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from screen import classify, describe
from benchmark import trials, verify_policy

class Samples(unittest.TestCase):
    def frame(self,*edges,g=14000,offset=0,remove=()):
        polls=[i for i in range(1000,65000,2000) if i not in remove]
        u=[next((x for x in reversed(edges) if x<=t),1000) for t in polls]
        return classify(g,edges[-1]+offset,polls,u,8333,41667,4167)

    def test_two_intermediate_updates(self):
        r=self.frame(10000,18333,26666,35000)
        self.assertEqual((r['category'],r['interior']),('passing_fast',2))

    def test_irregular(self):
        self.assertEqual(self.frame(10000,18333,20444,26666)['category'],'irregular')

    def test_long_single(self):
        self.assertEqual(self.frame(10000,26666)['category'],'single_long')

    def test_bad_poll(self):
        self.assertEqual(self.frame(10000,26666,remove=(17000,19000,21000))['category'],'poll_gap')

    def test_unmatched(self):
        self.assertEqual(self.frame(10000,26666,offset=300)['category'],'unmatched')

    def test_mixed(self):
        self.assertEqual(self.frame(10000,22500,30833)['category'],'passing_mixed')

    def test_boundary(self):
        self.assertEqual(self.frame(10000,18333,26666,g=17800)['category'],'boundary')

    def test_overlap(self):
        f=dict(self.frame(10000,18333,26666),wait=12666,prior=4333,total=15000)
        s=describe([f,dict(f,prior=50)])
        self.assertEqual(s['slow']['overlap'],1)
        self.assertEqual(s['slow']['passing_or_overlap'],2)
        self.assertEqual(s['late']['count'],0)

    def test_order(self):
        p=trials('fixed screen120 screen80 screen60 screen120 fixed'.split(),['cachea23','basec23'])
        self.assertEqual(len(p),12)
        for t in ('cachea23','basec23'):
            for phase in (0,4167):
                self.assertEqual(sorted(a for n,b,a,c in p if b==t and c==phase and a in ('screen120','fixed')),['fixed','screen120'])

    def test_sampler_settings(self):
        config=dict(display_max_hz=120,range_hint=60060,options=114,framebuffer=dict(probe=True,request_hz=60))
        verify_policy('screen60',config)
        with self.assertRaises(ValueError): verify_policy('fixed',config)
        with self.assertRaises(ValueError): verify_policy('screen80',config)

if __name__=='__main__':
    unittest.main()
