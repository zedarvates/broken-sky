import json,unittest
from unittest.mock import patch, Mock
from uo_stone import WebAdmin,LinkedRealm

class Access(unittest.TestCase):
    def setUp(self):
        self.api=WebAdmin('https://example.invalid',[12])
        self.api.call=Mock()
        self.user=dict(id=12,role='admin')
        self.api.call.return_value=self.user
        self.r=LinkedRealm(self.api,(12,'admin','fixture'))
        self.addCleanup(self.r.history.close)
        self.key=self.r.call('join')['key']

    def test_denial(self):
        for role in ['player','viewer','gm','mfa_pending']:
            self.api.call.return_value=dict(user=dict(id=12,role=role),token='fixture')
            with self.assertRaises(ValueError):
                self.api.login('x','y',None)
        for reply in [dict(user=self.user,token='fixture',password_change_required=True),
                      dict(user=dict(id=13,role='moderator'),token='fixture')]:
            self.api.call.return_value=reply
            with self.assertRaises(ValueError):
                self.api.login('x','y',None)

    def test_mfa(self):
        self.api.call.side_effect=[dict(mfa_required=True,token='temporary'),
                                   dict(success=True,token='final',user=self.user)]
        self.assertEqual(self.api.login('x','y',lambda:'123456'),(12,'admin','final'))
        self.api.call.assert_called_with('2fa/verify',dict(code='123456'),'temporary')

    def test_pairing(self):
        r=self.r
        for token in [r.admin,r.gm,'wrong']:
            with self.assertRaises(ValueError):
                r.call('unlock',self.key,password=token)
        pair=r.pair
        result=r.call('unlock',self.key,password=pair)
        self.assertTrue(result['admin'])
        self.assertNotIn('fixture',json.dumps(result))
        with self.assertRaises(ValueError):
            r.call('unlock',r.call('join')['key'],password=pair)
        self.api.call.return_value=dict(id=12,role='viewer')
        with self.assertRaises(ValueError):
            r.call('configure',self.key,plan=r.plan,cap=1,version=1)
        self.assertEqual(r.version,1)
        self.assertFalse(r.call('poll',self.key)['admin'])

    def test_gm(self):
        self.api.call.return_value=dict(id=12,role='moderator')
        r=self.r
        r.identity=(12,'moderator','fixture')
        self.assertEqual(r.call('unlock',self.key,password=r.pair)['role'],'gm')
        r.call('publish_profiles',self.key,version=1,profiles=r.profiles)
        with self.assertRaises(ValueError):
            r.call('configure',self.key,version=2,cap=3,plan=r.plan)
        self.api.call.side_effect=ValueError('offline')
        with self.assertRaises(ValueError):
            r.call('publish_profiles',self.key,version=2,profiles=r.profiles)
        self.assertNotIn(self.key,r.rights)

    def test_expiry(self):
        with patch('uo_stone.time.monotonic',return_value=self.r.until):
            with self.assertRaises(ValueError):
                self.r.call('unlock',self.key,password=self.r.pair)

    def test_transport(self):
        for origin in ['http://example.invalid','https://example.invalid/another']:
            with self.assertRaises(ValueError):
                WebAdmin(origin)
        with patch('uo_stone.http.client.HTTPSConnection') as conn:
            api=WebAdmin('https://example.invalid')
            client=conn.return_value
            response=client.getresponse.return_value
            response.status=200
            response.headers.get_content_type.return_value='application/json'
            response.read.return_value=json.dumps(self.user).encode()
            self.assertEqual(api.verify((12,'admin','fixture')),'admin')
            self.assertEqual(client.request.call_args.args[0:2],('GET','/api/auth/get_user'))
            response.status=302
            with self.assertRaises(ValueError):
                api.verify((12,'admin','fixture'))
