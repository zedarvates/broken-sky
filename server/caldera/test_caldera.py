import json, unittest, copy, os
from pathlib import Path
from unittest.mock import patch
from caldera import Realm, validate, ROOT

class Plan(unittest.TestCase):
    def test_catalog(self):
        realm=Realm()
        self.addCleanup(realm.history.close)
        plan=realm.plan
        graph,marks,start=validate(plan)
        self.assertEqual(len(graph),836)
        if not os.environ.get('UO_PARTS'):
            self.skipTest('Set UO_PARTS for the external catalogue')
        catalog=Path(os.environ['UO_PARTS'])
        ids={p['part_id'] for p in json.loads(catalog.read_text('utf8'))['parts']}
        level=plan['levels'][0]
        self.assertLess(sum(len(level[k]) for k in ('tiles','walls','markers')),4096)
        for k in ('tiles','walls','markers'):
            self.assertTrue(all(t['part_id'] in ids for t in level[k]))
        self.assertEqual(json.loads((ROOT/'index.html').read_text('utf8').split('state={plan:')[1].split(",name:'Solo")[0]),plan)
    def test_blocked(self):
        realm=Realm()
        self.addCleanup(realm.history.close)
        plan=realm.plan
        for x,z,e in [(23,44,'N'),(23,45,'N'),(23,44,'W'),(24,44,'W')]:
            plan['levels'][0]['walls'].append(dict(x=x,z=z,edge=e,part_id='mur_pierre_brute'))
        with self.assertRaisesRegex(ValueError,'inaccessible'):
            validate(plan)

class Stones(unittest.TestCase):
    def setUp(self):
        self.r=Realm()
        self.addCleanup(self.r.history.close)
        self.call=self.r.call
        self.a,self.b,self.c=[self.call('join')['key'] for i in range(3)]
        self.code=self.call('create',self.a)['group']
        self.call('invite',self.b,code=self.code)
    def test_admin(self):
        self.call('start',self.a)
        p=copy.deepcopy(self.r.plan)
        p['time_limit_minutes']=4
        args=dict(version=1,plan=p,cap=1)
        with self.assertRaises(ValueError):
            self.call('configure',self.b,**args)
        with self.assertRaises(ValueError):
            self.call('unlock',self.b,password='no')
        self.call('unlock',self.c,password=self.r.admin)
        self.call('configure',self.c,**args)
        with self.assertRaises(ValueError):
            self.call('configure',self.c,**args)
        self.assertEqual(self.call('poll',self.a)['active']['time_limit_minutes'],15)
        self.assertEqual(self.call('poll',self.c)['plan']['time_limit_minutes'],4)
        self.call('leave',self.b)
        code=self.call('create',self.c)['group']
        with self.assertRaises(ValueError):
            self.call('invite',self.b,code=code)
    @patch('caldera.time.monotonic')
    def test_run(self,clock):
        clock.return_value=0
        with self.assertRaises(ValueError):
            self.call('start',self.b)
        self.call('start',self.a)
        with self.assertRaises(ValueError):
            self.call('invite',self.c,code=self.code)
        self.call('create',self.c)
        self.call('start',self.c)
        with self.assertRaises(ValueError):
            self.call('step',self.a,to=[23,3])
        g=self.r.groups[self.code]
        def walk(key,goal):
            paths={g['pos'][key]:[]}
            todo=list(paths)
            for p in todo:
                for q in g['graph'][p]:
                    if q not in paths:
                        paths[q]=paths[p]+[q]
                        todo.append(q)
            for q in paths[goal]:
                clock.return_value+=.2
                self.call('step',key,to=q)
        walk(self.a,(23,3))
        self.assertFalse(g['boss'])
        for key,spot,back in [(self.a,(4,10),(8,10)),(self.b,(43,7),(39,7)),(self.a,(23,30),(19,30))]:
            for i in range(6):
                walk(key,spot)
                if spot in g['lit']: break
                walk(key,back)
        self.assertEqual(len(g['lit']),3)
        self.assertEqual(self.call('poll',self.c)['lit'],[])
        walk(self.b,(23,7))
        walk(self.b,(23,8))
        walk(self.b,(23,7))
        self.assertEqual(g['hits'],1)
        walk(self.a,(23,7))
        self.assertEqual(g['hits'],2)
        walk(self.b,(23,11))
        walk(self.b,(23,7))
        for i in range(3):
            walk(self.b,(23,11))
            walk(self.b,(23,7))
        self.assertGreater(g['penalty'],0)
        walk(self.b,(23,3))
        result=self.call('poll',self.a)
        self.assertEqual(result['state'],'done')
        self.assertEqual(result['scores'],[[result['elapsed'],result['team']]])
        with self.assertRaises(ValueError):
            self.call('step',self.b,to=[23,4])
        clock.return_value=901
        self.assertEqual(self.call('poll',self.c)['state'],'timeout')



class Http(unittest.TestCase):
    def test_api(self):
        import caldera, threading, http.client
        caldera.realm=Realm()
        self.addCleanup(caldera.realm.history.close)
        with caldera.HTTPServer(('127.0.0.1',0),caldera.Handler) as server:
            t=threading.Thread(target=server.serve_forever,daemon=True)
            t.start()
            try:
                con=http.client.HTTPConnection(*server.server_address,timeout=3)
                con.request('GET','/')
                self.assertIn(b'Caldeira',con.getresponse().read())
                def post(**body):
                    con.request('POST','/api',json.dumps(body),{'Content-Type':'application/json','Origin':f'http://127.0.0.1:{server.server_port}'})
                    return json.loads(con.getresponse().read())
                a=post(op='join')['key']
                b=post(op='join')['key']
                data=post(op='create',key=a)
                self.assertEqual(len(post(op='invite',key=b,code=data['group'])['team']),2)
                self.assertEqual(post(op='start',key=a)['state'],'run')
                self.assertEqual(post(op='poll',key=b)['state'],'run')
                self.assertIn('error',post(op='configure',key=b,admin=True))
                con.close()
            finally:
                server.shutdown()
                t.join()
