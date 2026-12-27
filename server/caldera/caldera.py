"""Local-only gameplay sandbox. No production accounts or rewards."""
import combat, sqlite3
import json, os, re, secrets, socket, time
from pathlib import Path
from http.server import BaseHTTPRequestHandler, HTTPServer

ROOT = Path(__file__).parent
PLAN = ROOT / 'bs_caldeira_xl.json'
GUIDE_MEDIA = frozenset({
    'gatea.png', 'gateb.png', 'gate.webp',
    'instance1-instance.png', 'instance2-instance.png', 'instance.webp',
    'boss2-boss.png', 'boss3-boss.png', 'boss.webp',
    'instance2-retour.png', 'instance4-retour.png', 'retour.webp',
})


def workshop_port():
    """Use the same loopback port as the Unreal stone and the addon registry."""
    setting = os.environ.get('BS_CALDEIRA_ADDON', '').strip()
    if not setting:
        return 8766
    fields = setting.split(':')
    if (len(fields) != 6 or fields[:2] != ['1', '1']
            or not re.fullmatch('[0-9]{4,5}', fields[2])
            or not 1024 <= int(fields[2]) <= 65535):
        raise SystemExit('Caldeira addon disabled or invalid port in BS_CALDEIRA_ADDON')
    return int(fields[2])


def require(ok, message='Plan incompatible'):
    if not ok:
        raise ValueError(message)

def number(n, low, high):
    require(type(n) is int and low <= n <= high)
    return n

def validate(b):
    require(b['dungeon_id']=='bs_caldeira_xl' and b['theme']=='cave')
    require(b['reward_schema_version']==1 and b['rewards']==[])
    number(b['max_level'], number(b['min_level'],1,100),100)
    number(b['time_limit_minutes'],1,120)
    require(b['base_difficulty'] in ('easy','normal','hard','nightmare'))
    require(b['lot']==dict(width=48,depth=48,cell_size=1,floor_height=3))
    level, = b['levels']
    require(level['depth']==0)
    floor, blocks, marks = set(), set(), {}
    def xy(t,limit=47):
        return number(t['x'],0,limit),number(t['z'],0,limit)
    for t in level['tiles']:
        require(t['part_id'] in ('sol_marbre_sombre','sol_dalle','sol_terre') and xy(t) not in floor)
        floor.add(xy(t))
    for w in level['walls']:
        x,z=xy(w,48)
        require(w['edge'] in ('N','W') and w['part_id']=='mur_pierre_brute')
        q=(x,z-1) if w['edge']=='N' else (x-1,z)
        blocks.add(frozenset(((x,z),q)))
    for m in level['markers']:
        p=xy(m)
        require(p in floor and p not in marks and m.get('rotation',0) in (0,90,180,270))
        marks[p]=m['part_id']
        if marks[p] in ('boss','spawner'):
            require(m.get('ref') in ('goblin','custom_beast_01'))
    require(sorted(marks.values())==['boss','entree','sortie','spawner','spawner','spawner'])
    start=next(p for p in marks if marks[p]=='entree')
    graph={(x,z):[q for q in ((x+1,z),(x-1,z),(x,z+1),(x,z-1))
                  if q in floor and frozenset(((x,z),q)) not in blocks] for x,z in floor}
    seen, todo={start},[start]
    while todo:
        for q in graph[todo.pop()]:
            if q not in seen:
                seen.add(q)
                todo.append(q)
    require(seen==floor,'Zone inaccessible')
    return graph, marks, start

class Realm:
    def __init__(self,store=":memory:"):
        self.plan=json.loads(PLAN.read_text('utf8'))
        validate(self.plan)
        self.admin=secrets.token_urlsafe()
        self.gm=secrets.token_urlsafe()
        self.users={}
        self.rights={}
        self.groups={}
        self.cap=5
        self.profiles=combat.validate_profiles(json.loads((ROOT/'bosses.json').read_text('utf8')))
        self.version=1
        self.scores=[]
        self.history=sqlite3.connect(store)
        self.history.execute("CREATE TABLE IF NOT EXISTS versions (v INTEGER PRIMARY KEY, label TEXT, data TEXT)")
        self.rules=dict(weight=100,bonus=50,limit=10)
        row=self.history.execute("SELECT v,data FROM versions ORDER BY v DESC LIMIT 1").fetchone()
        if row:
            self.version=row[0]
            self.install(json.loads(row[1]))
        else:
            self.version=0
            self.commit("Origine")

    def snapshot(self):
        return dict(plan=self.plan,profiles=self.profiles,cap=self.cap,rules=self.rules)

    def checked(self,data):
        graph,marks,_=validate(data['plan'])
        number(data['cap'],1,5)
        combat.validate_profiles(data['profiles'])
        for pos,f in combat.encounters(data['plan'],marks,data['profiles']).items():
            for phase in f['b']['phases']:
                for a in phase.get('patterns',[]):
                    if a:
                        require(combat.area(pos,a,graph),'Zone hors du sol · '+f['b']['name'])
        rules=data['rules']
        require(type(rules) is dict and set(rules)=={'weight','bonus','limit'})
        number(rules['weight'],0,300)
        number(rules['bonus'],0,10000)
        number(rules['limit'],1,50)
        return data

    def install(self,data):
        self.checked(data)
        self.plan,self.profiles,self.cap,self.rules=(data[k] for k in ('plan','profiles','cap','rules'))

    def commit(self,label,**updates):
        data=self.checked({**self.snapshot(),**updates})
        payload=json.dumps(data,allow_nan=False)
        with self.history:
            self.history.execute("INSERT INTO versions VALUES (?,?,?)",(self.version+1,label,payload))
        self.install(json.loads(payload))
        self.version+=1
        self.scores=[]

    def call(self,op,key='',**a):
        now=time.monotonic()
        if op=='join':
            key=secrets.token_urlsafe()
            self.users[key]=dict(name='Veilleur '+str(len(self.users)+1),group='',admin=False)
            return dict(key=key)
        require(key in self.users,'Session expirée')
        user=self.users[key]
        if op=='unlock':
            token=a['password']
            require(isinstance(token,str) and token.isascii(),'Accès refusé')
            role='admin' if secrets.compare_digest(token,self.admin) else 'gm' if secrets.compare_digest(token,self.gm) else ''
            require(role,'Accès refusé')
            self.rights[key]=(role,now+900)
        if op=='lock':
            self.rights.pop(key,None)
        role,expiry=self.rights.get(key,('',0))
        if now>=expiry:
            role=''
        user.update(admin=role=='admin',role=role)
        if op in ('configure','restore','profiles','publish_profiles'):
            require(role=='admin' or (role=='gm' and op in ('profiles','publish_profiles')),'Accès refusé')
            if op!='profiles':
                require(type(a['version']) is int and a['version']==self.version,'Révision périmée, rechargez')
        if op in ('profiles','publish_profiles'):
            if op=='publish_profiles':
                self.commit('Boss · '+role,profiles=a['profiles'])
            return dict(version=self.version,profiles=self.profiles,level=self.plan['min_level'],plan=self.plan)
        if op=='configure':
            self.commit('Instance',plan=a['plan'],cap=a['cap'],rules=a.get('rules',self.rules))
        if op=='restore':
            v=number(a['target'],1,self.version-1)
            row=self.history.execute('SELECT data FROM versions WHERE v=?',(v,)).fetchone()
            require(row is not None)
            self.commit('Restauration V'+str(v),**json.loads(row[0]))
        code=user['group']
        if op in ('create','invite'):
            require(not code,'Quittez votre groupe')
            if op=='create':
                code=secrets.token_hex(4)
                self.groups[code]=dict(team=[],state='waiting')
            else:
                code=a['code']
            require(code in self.groups,'Code inconnu')
            g=self.groups[code]
            require(g['state']=='waiting' and len(g['team'])<self.cap,'Groupe fermé')
            g['team'].append(key)
            user['group']=code
        g=self.groups.get(code)
        if g and g['state']=='run':
            combat.resolve(g,now)
        if op=='leave' and g:
            g['team'].remove(key)
            g.get('pos',{}).pop(key,None)
            if not g['team']:
                del self.groups[code]
            user['group']=''
            g=None
        if op=='start':
            require(g and g['team'][0]==key and g['state']=='waiting' and len(g['team'])<=self.cap,'Départ impossible')
            graph,marks,start=validate(self.plan)
            g.update(state='run',rules=self.rules,plan=self.plan,version=self.version,graph=graph,marks=marks,
                     pos={k:start for k in g['team']},next={},lit=set(),boss=False,hits=0,fights=combat.encounters(self.plan,marks,self.profiles),report="",penalty=0,
                     begin=now,end=now+self.plan['time_limit_minutes']*60)
        if g and g['state']=='run' and now>=g['end']:
            g['state']='timeout'
        if op=='step':
            require(g and g['state']=='run','Instance fermée')
            p=tuple(a['to'])
            require(p in g['graph'][g['pos'][key]] and now>=g['next'].get(key,0),'Pas impossible')
            g['next'][key]=now+.09
            g['pos'][key]=p
            mark=g['marks'].get(p)
            combat.move(g,key,p,now)
            if mark=='sortie' and g['boss']:
                g['state']='done'
                g['elapsed']=round(now-g['begin']+g['penalty']*g['rules']['weight']/100,2)
                if self.version==g['version']:
                    self.scores.append([g['elapsed'],[self.users[k]['name'] for k in g['team']]])
                    self.scores.sort()
                    self.scores=self.scores[:self.rules['limit']]
        names=lambda k:self.users[k]['name']
        result=dict(**user,plan=self.plan,cap=self.cap,version=self.version,scores=self.scores,state='solo')
        if user['admin']:
            result.update(rules=self.rules,history=self.history.execute('SELECT v,label FROM versions WHERE v<? ORDER BY v DESC LIMIT 30',(self.version,)).fetchall())
        if g and g['state']=='done':
            result['bonus']=g['rules']['bonus']
        if g:
            result.update(team=list(map(names,g['team'])),leader=g['team'][0]==key,state=g['state'])
            if 'pos' in g:
                result.update(active=g['plan'],revision=g['version'],warnings=combat.warnings(g,now),pos={names(k):p for k,p in g['pos'].items()},
                    hits=g['hits'],report=g['report'],penalty=round(g['penalty'],2),lit=list(g['lit']),boss=g['boss'],remaining=max(0,int(g['end']-now)),elapsed=g.get('elapsed'))
        return result

class Handler(BaseHTTPRequestHandler):
    @property
    def authority(self):
        return f'127.0.0.1:{self.server.server_port}'

    def send(self,data,kind):
        self.send_response(200)
        self.send_header('Content-Type',kind if kind.startswith('image/') else kind+'; charset=utf-8')
        self.send_header('Cache-Control','no-store')
        self.end_headers()
        self.wfile.write(data)
    def do_GET(self):
        if self.headers.get('Host') != self.authority:
            return self.send_error(403)
        if self.path in ('/language.js', '/guide.js', '/guide.css'):
            kind = 'text/css' if self.path.endswith('.css') else 'text/javascript'
            return self.send((ROOT/self.path[1:]).read_bytes(), kind)
        if self.path.startswith('/guide-media/'):
            name = self.path.removeprefix('/guide-media/')
            if name not in GUIDE_MEDIA:
                return self.send_error(404)
            path = ROOT/'guide-media'/name
            if path.resolve() != ROOT.resolve()/'guide-media'/name or not path.is_file():
                return self.send_error(404)
            return self.send(path.read_bytes(), 'image/'+path.suffix[1:])
        if self.path not in ('/','/bosses'):
            return self.send_error(404)
        self.send((ROOT/('index.html' if self.path=='/' else 'bosses.html')).read_bytes(),'text/html')
    def do_POST(self):
        if (self.path!='/api' or self.headers.get('Host') != self.authority
                or self.headers.get('Origin') != 'http://'+self.authority
                or self.headers.get('Content-Type')!='application/json'):
            return self.send_error(403)
        try:
            n=int(self.headers['Content-Length'])
            require(0<n<=1048576)
            data=realm.call(**json.loads(self.rfile.read(n)))
        except sqlite3.Error:
            data={'error':'Révision non enregistrée'}
        except (ValueError,TypeError,KeyError,AttributeError,RecursionError,OverflowError) as e:
            data={'error':str(e) if type(e)==ValueError else 'Requête invalide'}
        self.send(json.dumps(data).encode(),'application/json')
    def log_message(self,*args):
        pass

class WorkshopServer(HTTPServer):
    # Windows permits two listeners on the same address with SO_REUSEADDR.
    allow_reuse_address = False
    allow_reuse_port = False

    def server_bind(self):
        if hasattr(socket, 'SO_EXCLUSIVEADDRUSE'):
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()


def open_workshop():
    port = workshop_port()
    try:
        return WorkshopServer(('127.0.0.1', port), Handler)
    except OSError as exc:
        raise SystemExit(f'Caldeira cannot listen on 127.0.0.1:{port}. '
                         'Choose a free port for both the workshop and client.') from exc


if __name__=='__main__':
    with open_workshop() as server:
        realm=Realm(ROOT/"revisions.sqlite3")
        print(f'http://127.0.0.1:{server.server_port}   |   Code admin local',realm.admin)
        print('Code GM local',realm.gm)
        try:
            server.serve_forever()
        finally:
            realm.history.close()

