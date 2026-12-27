import unittest, tempfile, json
from pathlib import Path
from unittest.mock import patch
from caldera import Realm, ROOT, Handler, HTTPServer, workshop_port
from copy import deepcopy

class Stone(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.file=Path(self.temp.name)/'test.sqlite3'
        self.r=Realm(self.file)
        self.addCleanup(self.r.history.close)
        self.a=self.r.call('join')['key']
        self.g=self.r.call('join')['key']
        self.r.call('unlock',self.a,password=self.r.admin)
        self.r.call('unlock',self.g,password=self.r.gm)

    def test_rights(self):
        r=self.r
        self.assertNotIn('history',r.call('poll',self.g))
        for op in ('configure','restore'):
            with self.assertRaisesRegex(ValueError,'refusé'):
                r.call(op,self.g,admin=True,version=1)
        p=r.call('profiles',self.g)['profiles']
        p=deepcopy(p)
        p[0]['name']='Écho'
        r.call('publish_profiles',self.g,profiles=p,version=1)
        self.assertEqual(r.version,2)
        r.call('lock',self.g)
        with self.assertRaises(ValueError):
            r.call('profiles',self.g)
        with patch('caldera.time.monotonic',return_value=r.rights[self.a][1]):
            with self.assertRaises(ValueError):
                r.call('restore',self.a,target=1,version=2)

    def test_restart_restore(self):
        r=self.r
        code=r.call('create',self.a)['group']
        r.call('start',self.a)
        plan=deepcopy(r.plan)
        plan['levels'][0]['markers'][0]['z']=43
        rules=dict(limit=4,bonus=250,weight=80)
        r.call('configure',self.a,version=1,plan=plan,rules=rules,cap=3)
        self.assertEqual(r.groups[code]['rules']['bonus'],50)
        self.assertEqual(r.groups[code]['plan']['levels'][0]['markers'][0]['z'],44)
        r.history.close()
        s=Realm(self.file)
        self.addCleanup(s.history.close)
        self.assertEqual((s.version,s.cap,s.rules,s.plan),(2,3,rules,plan))
        with self.assertRaises(ValueError):
            s.call('restore',self.a,version=2,target=1)
        a=s.call('join')['key']
        s.call('unlock',a,password=s.admin)
        s.call('restore',a,version=2,target=1)
        self.assertEqual((s.version,s.cap,s.rules['bonus']),(3,5,50))
        self.assertEqual(s.plan['levels'][0]['markers'][0]['z'],44)
        for v in (1,2,True):
            with self.assertRaises(ValueError):
                s.call('restore',a,version=v,target=1)
        with self.assertRaises(ValueError):
            s.call('configure',a,version=3,cap=3,plan=plan,rules=dict(rules,bonus=-1))
        self.assertEqual(s.version,3)

    def test_addon_port(self):
        manifest=json.loads((ROOT.parent/'plugins/caldeira.json').read_text('utf8'))
        port=manifest['settings']['service_port']
        with patch.dict('os.environ',{'BS_CALDEIRA_ADDON':''}):
            self.assertEqual(workshop_port(),8766)
        with patch.dict('os.environ',{'BS_CALDEIRA_ADDON':f'1:1:{port}:normal:45:1'}):
            self.assertEqual(workshop_port(),port)
        for value in ('0:1:8765:easy:15:1','1:0:8765:easy:15:1','1:1:1023:easy:15:1',
                      '1:1:65536:easy:15:1','1:1:x:easy:15:1','1:1:8765'):
            with self.subTest(value=value),patch.dict('os.environ',{'BS_CALDEIRA_ADDON':value}):
                with self.assertRaises(SystemExit):
                    workshop_port()

    def test_busy_port_does_not_fall_back(self):
        import caldera
        with caldera.WorkshopServer(('127.0.0.1',0),Handler) as busy:
            with patch('caldera.workshop_port',return_value=busy.server_port):
                with self.assertRaisesRegex(SystemExit,str(busy.server_port)):
                    with caldera.open_workshop():
                        self.fail('Opened a second listener')

    def test_panel_http(self):
        import caldera, threading,http.client
        caldera.realm=self.r
        server=HTTPServer(('127.0.0.1',0),Handler)
        self.addCleanup(server.server_close)
        with patch.object(caldera,'realm',self.r):
            t=threading.Thread(target=server.serve_forever,daemon=True)
            t.start()
            self.addCleanup(t.join)
            self.addCleanup(server.shutdown)
            con=http.client.HTTPConnection(*server.server_address,timeout=3)
            for url,needle in [('/',b'id="rollback"'),('/bosses',b'publish_profiles'),('/language.js',b'brokenSky.language'),
                               ('/guide.js',b'guide-open'),('/guide.css',b'#guide')]:
                con.request('GET',url)
                self.assertIn(needle,con.getresponse().read())
            for path in ('/guide-media/../caldera.py','/guide-media/revisions.sqlite3',
                         '/guide-media/%2e%2e/bosses.json','/guide-media/gatea.png?extra'):
                con.request('GET',path)
                self.assertEqual(con.getresponse().status,404)
            authority=f'127.0.0.1:{server.server_port}'
            con.request('GET','/guide.js',headers={'Host':'test.invalid'})
            self.assertEqual(con.getresponse().status,403)
            con.request('POST','/api','{}',{'Content-Type':'application/json','Host':'test.invalid','Origin':'http://'+authority})
            self.assertEqual(con.getresponse().status,403)
            for origin,status in [('http://'+authority,200),('null',403),('http://127.0.0.1:1',403)]:
                con.request('POST','/api',json.dumps(dict(op='profiles',key=self.g)),{'Content-Type':'application/json','Origin':origin})
                res=con.getresponse()
                self.assertEqual(res.status,status)
                data=res.read()
                if status==200:
                    self.assertEqual(len(json.loads(data)['profiles']),4)
            con.close()

    def test_http_publish_then_rollback(self):
        import caldera, threading,http.client,queue
        # The real HTTP server owns its SQLite connection on the serving thread.
        ready=queue.Queue()
        def worker():
            caldera.realm=Realm()
            try:
                with HTTPServer(('127.0.0.1',0),Handler) as server:
                    ready.put((server,caldera.realm.admin))
                    server.serve_forever(poll_interval=.05)
            finally:
                caldera.realm.history.close()
        thread=threading.Thread(target=worker,daemon=True)
        thread.start()
        server,password=ready.get(timeout=5)
        self.addCleanup(thread.join)
        self.addCleanup(server.shutdown)
        con=http.client.HTTPConnection(*server.server_address,timeout=3)
        self.addCleanup(con.close)
        def post(op,**kwargs):
            con.request('POST','/api',json.dumps(dict(op=op,**kwargs)),{'Content-Type':'application/json','Origin':f'http://127.0.0.1:{server.server_port}'})
            reply=con.getresponse()
            self.assertEqual(reply.status,200)
            return json.loads(reply.read())
        key=post('join')['key']
        self.assertIn('error',post('profiles',key=key))
        state=post('unlock',key=key,password=password)
        self.assertTrue(state['admin'])
        roster=post('profiles',key=key)['profiles']
        roster[3]['base_hp']=780
        self.assertEqual(post('publish_profiles',key=key,version=1,profiles=roster)['version'],2)
        self.assertEqual(post('poll',key=key)['history'][0][0],1)
        self.assertEqual(post('restore',key=key,version=2,target=1)['version'],3)
        self.assertEqual(post('profiles',key=key)['profiles'][3]['base_hp'],500)
        self.assertFalse(post('lock',key=key)['admin'])

