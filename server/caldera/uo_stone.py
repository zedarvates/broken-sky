"""Local Caldeira with an operator-approved, single-use WebAdmin grant."""
import argparse
import getpass
import http.client
import json
import secrets
import sys
import time
from urllib.parse import urlsplit
import caldera
from caldera import require

DENIED = 'Autorisation WebAdmin indisponible ou refusée'


class WebAdmin:
    def __init__(self, origin, gm_ids=()):
        url = urlsplit(origin)
        require(url.scheme == 'https' and url.hostname and url.path in ('','/')
                and not (url.username or url.password or url.query or url.fragment), 'Origine HTTPS requise')
        self.host, self.port = url.hostname, url.port or 443
        self.gm_ids = frozenset(gm_ids)

    def call(self, path, body=None, token=None):
        client = http.client.HTTPSConnection(self.host, self.port, timeout=4)
        try:
            headers = {'Content-Type':'application/json','Cache-Control':'no-store'}
            if token:
                headers['Authorization'] = 'Bearer ' + token
            client.request('GET' if body is None else 'POST','/api/auth/'+path,
                           None if body is None else json.dumps(body).encode(),headers)
            response = client.getresponse()
            require(response.status == 200 and response.headers.get_content_type() == 'application/json', DENIED)
            raw = response.read(65537)
            require(len(raw)<=65536, DENIED)
            result = json.loads(raw)
            require(type(result) is dict, DENIED)
            return result
        except (OSError,ValueError,http.client.HTTPException):
            raise ValueError(DENIED) from None
        finally:
            client.close()

    def login(self, username, password, otp):
        result = self.call('login',dict(username=username,password=password))
        require(not result.get('password_change_required'), DENIED)
        if result.get('mfa_required'):
            temp = result.get('token')
            require(type(temp) is str and temp, DENIED)
            result = self.call('2fa/verify',dict(code=otp()),temp)
            require(result.get('success') is True, DENIED)
        user,token = result.get('user'),result.get('token')
        require(type(user) is dict and type(token) is str and token and not result.get('mfa_required')
                and not result.get('password_change_required'), DENIED)
        uid,role = user.get('id'),user.get('role')
        require(type(uid) is int and uid>0 and (role=='admin' or
                (role=='moderator' and uid in self.gm_ids)), DENIED)
        return uid,role,token

    def verify(self, identity):
        uid,role,token = identity
        info = self.call('get_user',token=token)
        require(type(info.get('id')) is int and info['id']==uid and info.get('role')==role, DENIED)
        if role=='admin':
            return 'admin'
        require(role=='moderator' and uid in self.gm_ids, DENIED)
        return 'gm'


class LinkedRealm(caldera.Realm):
    def __init__(self, api, identity, store=':memory:'):
        super().__init__(store)
        self.api = api
        self.identity = identity
        self.pair = secrets.token_urlsafe(16)
        self.until = time.monotonic()+180
        self.next_check = 0

    def call(self,op,key='',**a):
        now=time.monotonic()
        if op=='unlock':
            code=a.get('password')
            require(key in self.users and self.pair and now<self.until and
                    type(code) is str and code.isascii() and secrets.compare_digest(code,self.pair), DENIED)
            self.pair=None
            role=self.api.verify(self.identity)
            self.rights[key]=(role,now+900)
            self.next_check=now+30
            op='poll'
        elif key in self.rights:
            role,end=self.rights[key]
            if op=='lock' or now>=end:
                self.rights.pop(key,None)
                self.identity=None
            elif now>=self.next_check or op in ('profiles','publish_profiles','configure','restore'):
                try:
                    require(self.api.verify(self.identity)==role,DENIED)
                except ValueError:
                    self.rights.pop(key,None)
                    self.identity=None
                    raise
                self.next_check=now+30
        return super().call(op,key,**a)


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('origin',help='Origine HTTPS vérifiée de WebAdmin')
    parser.add_argument('--gm-id',type=int,action='append',default=[])
    args=parser.parse_args()
    require(sys.stdin.isatty(),'Terminal interactif requis')
    api=WebAdmin(args.origin,args.gm_id)
    with caldera.open_workshop() as httpd:
        print(f'http://127.0.0.1:{httpd.server_port}/#rank')
        identity=api.login(input('Compte WebAdmin : '),getpass.getpass('Mot de passe : '),
                           lambda:getpass.getpass('Code MFA : '))
        api.verify(identity)
        realm=LinkedRealm(api,identity,caldera.ROOT/'uo-revisions.sqlite3')
        del identity
        caldera.realm=realm
        print('Pierre des scores · code unique valable 3 minutes',realm.pair)
        try:
            httpd.serve_forever()
        finally:
            realm.history.close()

if __name__=='__main__':
    try:
        main()
    except (ValueError,OSError) as exc:
        sys.exit(str(exc) if isinstance(exc,ValueError) else 'Service local indisponible')
