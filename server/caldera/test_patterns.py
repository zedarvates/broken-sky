import unittest
from copy import deepcopy
from unittest.mock import patch
from caldera import Realm
from combat import validate_profiles,area

class Patterns(unittest.TestCase):
    def setUp(self):
        r=self.r=Realm()
        self.addCleanup(r.history.close)
        self.admin,self.gm,self.player=[r.call('join')['key'] for _ in range(3)]
        r.call('unlock',self.admin,password=r.admin)
        r.call('unlock',self.gm,password=r.gm)
        self.profiles=deepcopy(r.profiles)
        self.zone=dict(cells=[144],delay=1500,interval=500,count=3)
        self.profiles[0]['phases'][1]['patterns']=[self.zone,None]

    def test_bounds(self):
        for k,bad in [('delay',999),('delay',True),('interval',249),('count',7),
                      ('cells',[144,144]),('cells',[]),('cells',[289]),('cells',[False])]:
            with self.subTest(k=k,bad=bad):
                p=deepcopy(self.profiles)
                p[0]['phases'][1]['patterns'][0][k]=bad
                with self.assertRaises(ValueError):
                    validate_profiles(p)
        self.profiles[0]['phases'][1]['patterns'].pop()
        with self.assertRaises(ValueError):
            validate_profiles(self.profiles)

    def test_areas(self):
        graph={(0,0):[],(1,0):[]}
        self.assertEqual(area((0,0),dict(cells=[143,144,145]),graph),set(graph))
        self.assertEqual(area((1,0),self.zone,graph),{(1,0)})
        self.zone['cells']=[0]
        with self.assertRaises(ValueError):
            self.r.call('publish_profiles',self.gm,profiles=self.profiles,version=1)

    @patch('caldera.time.monotonic')
    def test_impacts_dodge_and_restore(self,clock):
        clock.return_value=100
        r=self.r
        with self.assertRaises(ValueError):
            r.call('publish_profiles',self.player,profiles=self.profiles,version=1)
        r.call('publish_profiles',self.gm,profiles=self.profiles,version=1)
        code=r.call('create',self.gm)['group']
        r.call('invite',self.player,code=code)
        r.call('start',self.gm)
        g=r.groups[code]
        pos=min(g['fights'])
        adjacent=g['graph'][pos][0]
        g['pos'].update({self.gm:pos,self.player:adjacent})
        s=r.call('step',self.player,to=pos)
        self.assertEqual(s['warnings'],[dict(cells=[pos],ms=1500,skill='charge',count=3)])
        r.call('restore',self.admin,version=2,target=1)
        self.assertNotIn('patterns',r.profiles[0]['phases'][1])
        clock.return_value=101.49
        self.assertEqual(r.call('poll',self.player)['penalty'],0)
        clock.return_value=101.5
        s=r.call('step',self.player,to=adjacent)
        self.assertEqual((s['revision'],s['version'],s['penalty']),(2,3,.8))
        clock.return_value=102.01
        self.assertEqual(r.call('step',self.gm,to=adjacent)['penalty'],1.2)
        clock.return_value=103
        s=r.call('poll',self.player)
        self.assertEqual((s['penalty'],s['warnings']),(1.2,[]))
        self.assertIn('esquive',s['report'])
        r.call('restore',self.admin,version=3,target=2)
        self.assertEqual(r.profiles,self.profiles)
