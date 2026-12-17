import unittest
from copy import deepcopy
from caldera import Realm
from combat import encounters, strike,validate_profiles

class Boss(unittest.TestCase):
    def setUp(self):
        self.r=Realm()
        self.addCleanup(self.r.history.close)
        self.a=self.r.call('join')['key']
        self.b=self.r.call('join')['key']
        self.r.call('unlock',self.a,password=self.r.admin)
    def test_rights_and_snapshot(self):
        r=self.r
        p=deepcopy(r.profiles)
        p[-1]['base_hp']=900
        for op in ('profiles','publish_profiles'):
            with self.assertRaises(ValueError):
                r.call(op,self.b,version=1,profiles=p,admin=True)
        def start(k):
            code=r.call('create',k)['group']
            r.call('start',k)
            return r.groups[code]['fights'][(23,7)]
        old=start(self.b)
        r.call('publish_profiles',self.a,version=1,profiles=p)
        self.assertEqual(old['hp'],500)
        self.assertEqual(start(self.a)['hp'],900)
        with self.assertRaises(ValueError):
            r.call('publish_profiles',self.a,version=1,profiles=p)
    def test_invalid(self):
        for key,value in [('hp_threshold_pct',101),('abilities',[]),('abilities',['unknown']),('add_count',5),('add_count',True)]:
            p=deepcopy(self.r.profiles)
            p[0]['phases'][1][key]=value
            with self.assertRaises(ValueError):
                self.r.call('publish_profiles',self.a,version=1,profiles=p)
            self.assertEqual(self.r.version,1)
    def test_turns(self):
        b=self.r.profiles[-1]
        b['phases'][1].update(add_count=1,add_template='custom_beast_01')
        f=encounters(self.r.plan,{(1,1):'spawner',(2,1):'spawner',(3,1):'spawner',(4,1):'boss'},validate_profiles(self.r.profiles))[4,1]
        self.assertEqual(strike(f)[0],1.5)
        self.assertEqual(strike(f)[0],1)
        self.assertEqual(f['guards'],1)
        self.assertEqual(strike(f)[0],2.5)
        self.assertEqual(f['hp'],320)
        strike(f);strike(f)
        self.assertEqual(strike(f)[0],3.75)
        self.assertEqual(strike(f)[0],0)
        self.assertEqual(f['hp'],0)
