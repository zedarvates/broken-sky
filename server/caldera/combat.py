"""Caldeira turn rules. BossTemplate fields follow UO template_schemas.zig."""
from copy import deepcopy

IDS = ['bs_scories','bs_brasier','bs_fournaise','bs_coeur']
POWER = dict(griffure=1,charge=2,rugissement_sonore=3,charge_double=4,
             frenesie_sanguinaire=5,coup_de_fleau=3,malediction_mineure=2,
             malediction_majeure=4,colere_du_gardien=5)

def check(value, msg='Profil invalide'):
    if not value:
        raise ValueError(msg)

def validate_pattern(a):
    if a is None:
        return
    check(type(a) is dict and set(a)=={'cells','delay','interval','count'})
    for k,lo,hi in [('delay',1000,15000),('interval',250,10000),('count',1,6)]:
        check(type(a[k]) is int and lo<=a[k]<=hi,k)
    cells=a['cells']
    check(type(cells) is list and 1<=len(cells)<=289 and
          all(type(n) is int and 0<=n<289 for n in cells) and len(set(cells))==len(cells))

def area(pos,a,floor):
    # Row-major indices on a 17 x 17 stencil centred on the encounter.
    x,z=pos
    return {(x+n%17-8,z+n//17-8) for n in a['cells']} & floor.keys()

def validate_profiles(items):
    check(type(items) is list and len(items)==4)
    for ident,b in zip(IDS,items):
        check(type(b) is dict and set(b)==set('id name base_hp hp_per_level base_attack base_defense phases'.split()))
        check(b['id']==ident and type(b['name']) is str and 1<=len(b['name'].strip())<=48)
        for k,lo,hi in [('base_hp',1,20000),('hp_per_level',0,500),('base_attack',1,200),('base_defense',0,90)]:
            check(type(b[k]) is int and lo<=b[k]<=hi,k)
        check(type(b['phases']) is list and 1<=len(b['phases'])<=6)
        previous=101
        for i,p in enumerate(b['phases']):
            check(type(p) is dict and set(p)-{'patterns'}=={'phase','hp_threshold_pct','abilities','add_count','add_template'})
            t=p['hp_threshold_pct']
            check(type(t) is int and 1<=t<previous and (i or t==100),'Seuils décroissants depuis 100 %')
            previous=t
            check(p['phase'] in (f'phase_{i+1}','enraged') and (p['phase']!='enraged' or i==len(b['phases'])-1))
            seq=p['abilities']
            check(type(seq) is list and 1<=len(seq)<=8 and all(type(s) is str and s in POWER for s in seq))
            if 'patterns' in p:
                patterns=p['patterns']
                check(type(patterns) is list and len(patterns)==len(seq))
                for a in patterns:
                    validate_pattern(a)
            n=p['add_count']
            check(type(n) is int and 0<=n<=4 and p['add_template']==('custom_beast_01' if n else None))
    return deepcopy(items)

def encounters(plan,marks,profiles):
    spots=sorted(p for p,m in marks.items() if m=='spawner')+[next(p for p,m in marks.items() if m=='boss')]
    result={}
    for pos,b in zip(spots,profiles):
        hp=b['base_hp']+plan['min_level']*b['hp_per_level']
        result[pos]=dict(b=b,hp=hp,maximum=hp,phase=0,turn=0,guards=b['phases'][0]['add_count'],spent=set(),pending=[])
    return result

def strike(f):
    b=f['b']
    if f['guards']:
        f['guards']-=1
    else:
        f['hp']=max(0,f['hp']-(100-b['base_defense']))
    if not f['hp']:
        return 0,b['name']+' · vaincu'
    phases=b['phases']
    while f['phase']+1<len(phases) and f['hp']*100<=phases[f['phase']+1]['hp_threshold_pct']*f['maximum']:
        f['phase']+=1
        f['guards']+=phases[f['phase']]['add_count']
        f['turn']=0
    phase=phases[f['phase']]
    seq=phase['abilities']
    skill=seq[f['turn']%len(seq)]
    f['turn']+=1
    rage=phase['phase']=='enraged' or phase['hp_threshold_pct']<=25
    penalty=b['base_attack']*POWER[skill]*(1.5 if rage else 1)/100
    return penalty, (f"{b['name']} · {f['hp']} PV · phase {f['phase']+1} · {f['guards']} renfort(s) · "
                     f"{skill.replace('_',' ')} (+{penalty:g} s)")

def resolve(g,now):
    due=[]
    for f in g['fights'].values():
        while f['pending'] and f['pending'][0][0]<=now:
            due.append(f['pending'].pop(0))
    for at,cells,cost,skill in sorted(due,key=lambda item:item[0]):
        if at>=g['end']:
            break
        hits=sum(p in cells for p in g['pos'].values())
        total=cost*hits
        g['penalty']+=total
        g['end']-=total
        g['report']=f"{skill} · {hits} touché(s) · +{total:g} s" if hits else skill+' · esquive'

def warnings(g,now):
    return [dict(cells=sorted(f['pending'][0][1]),ms=round((f['pending'][0][0]-now)*1000),
                 skill=f['pending'][0][3],count=len(f['pending']))
            for f in g['fights'].values() if f['pending'] and g['state']=='run']

def move(g,key,pos,now):
    for (x,z),f in g['fights'].items():
        if abs(pos[0]-x)+abs(pos[1]-z)>=4:
            f['spent'].discard(key)
    f=g['fights'].get(pos)
    if not f or not f['hp']:
        return
    final=g['marks'][pos]=='boss'
    if final and len(g['lit'])<3:
        g['report']='Trois sceaux requis'
        return
    if f['pending']:
        g['report']='Esquivez la zone avant de frapper à nouveau.'
        return
    if key in f['spent']:
        g['report']='Reculez de quatre cases avant de revenir.'
        return
    if final:
        g['hits']+=1
    f['spent'].add(key)
    cost,g['report']=strike(f)
    phase=f['b']['phases'][f['phase']]
    if f['hp'] and 'patterns' in phase:
        idx=(f['turn']-1)%len(phase['abilities'])
        a=phase['patterns'][idx]
        if a:
            cells=area(pos,a,g['graph'])
            skill=phase['abilities'][idx].replace('_',' ')
            f['pending']=[(now+(a['delay']+i*a['interval'])/1000,cells,cost,skill)
                          for i in range(a['count'])]
            g['report']=f"{f['b']['name']} · {f['hp']} PV · Sortez de la zone !"
            return
    g['penalty']+=cost
    g['end']-=cost
    if now>=g['end']:
        g['state']='timeout'
    if not f['hp']:
        if final:
            g['boss']=True
        else:
            g['lit'].add(pos)
