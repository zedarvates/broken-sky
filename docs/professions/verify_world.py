from pathlib import Path
import tempfile,sys,os,json,subprocess as sp,hashlib,socket,threading,struct
v=Path(__file__).parent
root=v.resolve().parents[1]
uo=Path(os.environ["BS_ZIG_ROOT"]).resolve()
src=uo/"src"
h=src/"networking/handlers"
grid=Path(os.environ["BS_GRID_DIR"]).resolve()
sys.path[:0]=[str(root/"server/accounts"),str(root/"server")]
from accounts.service import AccountGateway
from odycer.gateway import Link
from odycer.world import WEST_FIELD
job=sys.argv[1]
if (v/"sources.json").exists():
 for f,d in json.loads((v/"sources.json").read_text()).items():
    assert hashlib.sha256(Path(f).read_bytes()).hexdigest()==d,f
assert hashlib.sha256((grid/"broken_sky_zone.json").read_bytes()).hexdigest()==WEST_FIELD
opts=["-j1","-fllvm","-flld","--cache-dir",Path(os.environ["LOCALAPPDATA"])/"zig"]
if job=="map":
 import re
 grid_data=json.loads((grid/"broken_sky_zone.json").read_text())
 low_x,low_z=grid_data["low"]
 floors=grid_data["floors"]
 def floor(x,z): return floors[(z*2-low_z)*grid_data["width"]+x*2-low_x]
 cpp=(root/"game/Source/BrokenSky/Net/BSOdycerMode.cpp").read_text(encoding="utf8")
 points=re.findall(r"\{FVector\((-?\d+),(-?\d+),(-?\d+)\),(\d+),TEXT",cpp)
 assert len(points)==8,points
 zig=(h/"broken_sky_workshop.zig").read_text()
 sites=re.findall(r"\.\{ (-?\d+), (-?\d+) \}",zig.split("pub const sites =")[1].split(";")[0])
 assert len(sites)==8
 for (z,x,y,item),(sx,sz),id in zip(points,sites,[0,1,2,3,8,9,10,11]):
    assert (int(x),int(z),int(item))==(int(sx)*100,int(sz)*100,id)
    assert int(y)==floor(int(sx),int(sz))-floor(0,0)
 print("8 resource anchors match West Field")

 assert 'broken_sky_professions.zig").live(' in (h/"broken_sky.zig").read_text(encoding="utf8")
 sp.check_call(["zig","ast-check",h/"broken_sky.zig"])
 sp.check_call(["zig","test",h/"broken_sky_professions.zig",*opts])
 sp.check_call([sys.executable,"-I","-B",root/"server/plugins/test_professions.py"])
 print("MRV_PASS map")
 sys.exit()
class Peer:
 zone=WEST_FIELD
 def __init__(self,port,i):
    self.runtime=i+1
    self.nonce=30+i
    self.sock=socket.create_connection(("127.0.0.1",port),timeout=5)
 def send(self,op,b):
    assert op==50
    self.sock.sendall(b)
 def receive(self,op):
    assert op==51
    data=b""
    while len(data)<39:
        part=self.sock.recv(39-len(data))
        assert part
        data+=part
    return data
with tempfile.TemporaryDirectory() as work:
 exe=Path(work)/"duo.exe"
 args=["zig","build-exe",*opts,"-femit-bin="+str(exe)]
 for key,file,deps in [
 ("root","sky_professions_duo","types database item_document"),
 ("database","sky_professions_fixture",""),
 ("types","core/types","math fixed creature_material"),
 ("math","core/math",""),("fixed","core/fixed",""),("creature_material","core/creature_material",""),
 ("item_document","core/item_document","types item_semantics"),
 ("item_semantics","ai/item_semantics","fixed awareness_types"),
 ("awareness_types","ai/awareness_types","types fixed")]:
    for dep in deps.split(): args+=["--dep",dep]
    args+=["-M"+key+"="+str(src/(file+".zig"))]
 sp.check_call(args)
 env=dict(os.environ,BS_TEST_ITEMS=str(uo/"templates/item"),UO_BROKEN_SKY_ZONE_SHA256=WEST_FIELD,BS_PROFESSIONS_DIR=work)
 proc=sp.Popen([exe],cwd=grid,env=env,stdout=sp.PIPE)
 try:
    port=struct.unpack("!H",proc.stdout.read(2))[0]
    gate=AccountGateway.__new__(AccountGateway)
    gate.lock=threading.Lock()
    gate.links={k*43:Link(Peer(port,i)) for i,k in enumerate("AB")}
    for seq,(k,item,rev,want) in enumerate([
     ("A",0,0,"distant"),("A",0,0,"ok"),("B",0,0,"depleted"),("B",0,0,"unavailable"),
     ("A",4,1,"ok"),("B",4,0,"missing"),("A",8,2,"ok"),("B",8,0,"depleted"),
     ("A",12,3,"ok"),("A",12,3,"stale"),("B",0,0,"ok"),("B",4,1,"ok"),
     ("A",255,0,"ok"),("B",255,0,"ok"),
     ('A', 1, 4, 'full'),('A', 1, 4, 'ok'),('A', 0, 5, 'ok'),('A', 2, 6, 'ok'),('A', 2, 7, 'ok'),('A', 3, 8, 'ok'),('A', 5, 9, 'ok'),('A', 6, 10, 'ok'),('A', 4, 11, 'ok'),('A', 5, 12, 'ok'),('A', 7, 13, 'ok'),('A', 9, 14, 'ok'),('A', 8, 15, 'ok'),('A', 10, 16, 'ok'),('A', 8, 17, 'ok'),('A', 11, 18, 'ok'),('A', 13, 19, 'ok'),('A', 12, 20, 'ok'),('A', 14, 21, 'ok'),('A', 12, 22, 'ok'),('A', 12, 23, 'ok'),('A', 15, 24, 'ok')],1):
        r=gate.call("/uo/professions",dict(session=k*43,recipe=item,revision=rev,sequence=seq),lambda _:None)
        print(k,item,r["result"],r["stock"][::4],r["rank"])
        assert r["result"]==want
        if seq==4: assert r["stock"]==[0]*16 and r["revision"]==0
        if seq==13: assert r["stock"][::4]==[1,1,1,1] and r["rank"]==[2]*4
        if seq==14: assert r["stock"][::4]==[1,1,0,0] and r["rank"]==[2,2,1,1]
        if seq==15: assert r["revision"]==4 and r["stock"][1]==0
    assert r["revision"]==25 and all(r["stock"][j]==1 for j in (6,7,13,14,15))
    assert proc.wait(timeout=5)==0
 finally:
    if proc.poll() is None: proc.kill();proc.wait()
print("MRV_PASS bag")
