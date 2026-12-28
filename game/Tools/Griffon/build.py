"""Build the West Field mount from an unmodified Xeno GLB. Offline tooling only."""
from pathlib import Path
import hashlib, json, struct, sys, subprocess, math
import numpy as np
import atlas
from scipy.spatial.transform import Rotation
import trimesh
import fast_simplification as qem
from plumage import PALETTE as colors, finish, primary

SOURCE = "21e7ce5c2c2cc773df54fd086da4c4a46b2f39d0eeb5779cdb3b89300bc28285"
def pieces(path):
    raw = Path(path).read_bytes()
    if hashlib.sha256(raw).hexdigest() != SOURCE:
        raise ValueError("Check Xeno revision before using this joint map")
    length = struct.unpack_from("<I",raw,12)[0]
    doc = json.loads(raw[20:20+length])
    def get(i):
        a = doc["accessors"][i]
        buf = doc["bufferViews"][a["bufferView"]]
        dtype = {5126:"<f4",5125:"<u4",5121:"u1",5123:"<u2"}[a["componentType"]]
        return np.frombuffer(raw, dtype, buf["byteLength"]//np.dtype(dtype).itemsize,
                             28+length+buf.get("byteOffset",0)).reshape(a["count"], -1)
    def walk(i, parent, index):
        node = doc["nodes"][i]
        mat = parent @ np.array(node.get("matrix",np.eye(4))).reshape(4,4).T
        if "mesh" in node:
            p = doc["meshes"][node["mesh"]]["primitives"][0]
            a = p["attributes"]
            v = get(a["POSITION"]) @ mat[:3,:3].T + mat[:3,3]
            yield index, v, get(p["indices"]).reshape(-1,3), get(a["COLOR_0"])[:,:3].mean(axis=0)
        for k,child in enumerate(node.get("children",[])):
            yield from walk(child, mat, k if node.get("name")=="world" else index)
    for name,i in zip(("body","head","fore.R","fore.L","hind.R","hind.L","wing.R","wing.L","tail"),doc["nodes"][-1]["children"]):
        for part in walk(i,np.eye(4),0):
            yield name,*part

# Y up, nose along -Z. Joint pivots are in bind space, in metres.
SCALE = 1.22
FPS = 24
SEAT = (0,1.296,.174)
bones = {}
def bone(name, parent, p):
    bones[name]=(parent,np.array(p)*SCALE)
bone("Back",None,(0,.95,.1))
bone("RiderSocket","Back",SEAT)
bone("Neck","Back",(0,1.065,-.54))
bone("Tail","Back",(0,.96,.9))
bone("Tuft","Tail",(0,.43,1.52))
for suffix,side in ((".R",1),(".L",-1)):
    bone("Wing"+suffix,"Back",(.23*side,1.10,-.43))
    bone("Elbow"+suffix,"Wing"+suffix,(.96*side,1.19,-.46))
    bone("Wrist"+suffix,"Elbow"+suffix,(1.86*side,1.23,-.46))
    for leg,x,z,hock in (("fore",.28,-.43,-.41),("hind",.24,.70,.83)):
        bone(leg+suffix,"Back",(x*side,.88,z))
        bone(leg+"Paw"+suffix,leg+suffix,(x*side,.42,hock))

# Append the secondary motion joints. Existing rider and leg indices stay fixed.
bone("Breast","Back",(0,.94,-.103))
for suffix,side in ((".R",1),(".L",-1)):
    bone("Ruff"+suffix,"Neck",(.12*side,1.396,-.793))
    for i in range(6):
        a,b,arc = primary(side,i)
        bone(f"Tip{i}"+suffix,"Wrist"+suffix,a+.59*(b-a)+.968*arc)


def smooth(x):
    t = np.clip(x,0.,1.)
    return t*t*(3-2*t)
def flight(t):
    # Fast beats at take-off, spread primaries in cruise, braking beats on approach.
    a = min(t,14-t)
    air = smooth(a/.92)
    strength = 1-.95*smooth((a-3.85)/1.44)
    phi = math.tau*(1.12*t + .42*math.sin(math.tau*t/14)) + .57
    beat = math.cos(phi)
    bob = air*(.019-.067*strength*math.sin(phi-.35))
    pitch = air*(1.8*math.cos(phi-.5)*strength+10*math.exp(-t/2)-5*math.exp((t-14)/1.8))
    turn = air*math.sin(math.tau*t/14)
    # The torso absorbs a beat before the tips recover. Slow crosswind
    # continues through the glide. All offsets fade to zero at both stops.
    gust = air*(math.sin(3.1*t)+.43*math.sin(5.3*t-.6))
    bob += .013*gust
    pitch += .76*gust
    out={"Breast":(air*2.7*strength*math.sin(phi-.9)+1.4*gust, .8*gust,0),
         "Back":(pitch,1.1*gust,4*turn+.86*gust),"Neck":(-.72*pitch-6*air,2*turn,0),
         "Tail":(-35*air + 6*math.sin(phi*.5)*air,12*turn+4*gust,0),
         "Tuft":(-9*air,12*math.sin(phi*.5)*air+6*gust,0)}
    for side,sign in ((".R",1),(".L",-1)):
        out["Ruff"+side]=(air*(4+4*math.sin(10.2*t+sign*.8))+2*gust,sign*gust*3,0)
        for i in range(6):
            # A travelling wave from the leading feather to the inside.
            # Bending axis is perpendicular to each shaft in the wing plane.
            a0,b0,_ = primary(sign,i)
            dx,_,dz = b0-a0
            length = math.hypot(dx,dz)
            lag = .38*i-.15*sign
            flex = air*(9.6*strength*math.sin(phi-1.5-lag)
                        +3.8*math.sin(9.4*t-lag)+1.9*math.sin(17.3*t-1.8*lag)) + 2.8*gust
            spread = sign*air*(1.9*math.sin(phi-lag)+.86*math.sin(7*t-lag))
            out[f"Tip{i}"+side]=(-dz*flex/length,spread,dx*flex/length)
        raise_angle = 51*(1-air)+air*(10+29*strength*beat)
        out["Wing"+side]=(air*(3+strength*4*math.sin(phi)),sign*(-16*(1-air)-6*air),sign*raise_angle)
        out["Elbow"+side]=(0,sign*(-16*(1-air)-4*strength*(1-beat)),sign*air*(8*strength*math.cos(phi-.92)-2))
        out["Wrist"+side]=(air*strength*6*math.sin(phi),sign*(-19*(1-air)-8*strength*(1-beat)),sign*air*(-4+13*strength*math.cos(phi-1.42)))
        out["fore"+side]=((-21-sign*6-14*smooth((a-.9)/.7))*air,0,sign*air*8)
        out["forePaw"+side]=((4-sign*4-37*smooth((a-.9)/.7))*air,0,0)
        out["hind"+side]=(-48*air,0,sign*air*5)
        out["hindPaw"+side]=(-29*air,0,0)
    return out, np.array([0,bob*SCALE,0])
def pose(t):
    angles,heave=flight(t)
    world={}
    local=[]
    palette=[]
    for name,(parent,p) in bones.items():
        rot=Rotation.from_euler("xyz",angles.get(name,(0,0,0)),degrees=True)
        delta=p-bones[parent][1] if parent else p+heave
        local.append((rot.as_quat(),delta))
        q0,p0=world.get(parent,(Rotation.identity(),np.zeros(3)))
        q=q0*rot
        center=p0+q0.apply(delta)
        world[name]=(q,center)
        palette.append(np.r_[q.as_quat(),center-q.apply(p)])
    return local, np.array(palette)

def bind(name,v,metadata):
    # Smooth two-bone transition zones preserve secondary-feather overlap.
    x,y,z=v.T
    side=name[-2:]
    if name.startswith("wing"):
        span=abs(x)
        chain = ("Wing"+side,"Elbow"+side,"Wrist"+side)
        t = smooth((span-.63)/.72)+smooth((span-1.52)/.74)
        if "primary" in metadata:
            i = metadata["primary"]
            a,b,_ = primary(1 if side==".R" else -1,i)
            d = b-a
            # Shaft and both faces sample the very same spanwise weight.
            fraction = (v-a)@d/(d@d)
            t += smooth((fraction-.54)/.38)*smooth((span-2.26)/.13)
            chain += (f"Tip{i}"+side,)
        return chain,t
    if name=="body":
        # Keep the spine under the saddle rigid, taper down the rib cage.
        return ("Back","Breast"),smooth((.04-z)/.51)*smooth((1.22-y)/.32)
    if "ruff" in metadata:
        fraction = np.asarray(metadata["feather"])[:,1]
        return ("Back","Neck","Ruff"+metadata["ruff"]),1+smooth((fraction-.18)/.77)
    if name.startswith(("fore","hind")):
        return ("Back",name,name[:-2]+"Paw"+side),smooth((1.02-y)/.32)+smooth((.54-y)/.23)
    if name=="rein":
        return ("Back","Neck"),smooth((-z-.15)/.68)
    if name=="tail":
        return ("Back","Tail","Tuft"),smooth((z-.88)/.32)+smooth((z-1.38)/.3)
    if name=="head" or name=="neck":
        return ("Back","Neck"),smooth((y-1.02)/.30)
    return ("Back","Back"),np.zeros(len(v))

def pigment(name,i,c):
    if name=="head":
        return {0:"linen",1:"cream",2:"brass",3:"honey",8:"umber",18:"umber"}[i]
    if name=="tail":return "copper" if i==3 else "ink" if i==1 else "umber"
    if name=="body":return "cream" if i==0 else "copper"
    if i>=6:return "ink"
    return "copper" if i==0 else "honey"

def reduce_closed(v,f,limit):
    source=trimesh.Trimesh(v,f,process=False)
    if source.volume<0:source.invert()
    for n in (limit,int(limit*1.6),len(f)):
        if len(f)<=n:
            mesh=source
        else:
            p,tri=qem.simplify(np.array(source.vertices),np.array(source.faces,dtype=np.int32),
                               target_count=n,agg=5)
            mesh=trimesh.Trimesh(p,tri,process=False)
        if mesh.is_volume and mesh.euler_number==2 and mesh.area_faces.min()>1e-10:
            return mesh
    raise ValueError(f"Unclosed source: {len(v)} vertices")

def shape(source):
    for name,i,v,f,c in pieces(source):
        limit=48
        if name=="body":limit=720
        if name.startswith("wing"):
            continue  # Sculpted fan on the original shoulder pivots.
        if name=="head":
            if i not in (0,1,2,3,8,18):
                continue
            v=(v-[0,1.48,-.79])*[1.32,1.29,1.20]+[0,1.48,-.79]
            if i==3:
                v[:,1]+=.035
            if i in (8,18):
                v[:,0]*=1.045
            limit=420 if i<4 else 80
        if name=="body" and i==0:
            v[:,0]*=1.19
        if name.startswith(("fore","hind")):
            limit=440 if i==0 else 86
            if name.startswith("fore"):
                low=smooth((.47-v[:,1])/.27)
                x=.28 if name.endswith("R") else -.28
                v[:,0]+=(v[:,0]-x)*low*.26
                v[:,2]+=(v[:,2]+.45)*low*.16-.041*low
                v[:,1]*=1+.22*low
                if i>=6:
                    v[:,2]=(v[:,2]+.74)*1.30-.743
        if name=="tail":
            limit=300 if i==3 else 82
        mesh=reduce_closed(v,f,limit)
        if name=="tail" and i!=3:
            mesh.vertices=(mesh.vertices-[.16,.33,1.68])*[1.16,1.15,1.29]+[.16,.33,1.68]
        yield "neck" if name=="body" and i==0 else name,pigment(name,i,c),mesh
    yield from tack()
    yield from finish()

def tack():
    def oval(p,r,angle=0):
        m=trimesh.creation.icosphere(subdivisions=2)
        m.vertices=Rotation.from_euler("x",angle,degrees=True).apply(m.vertices*r)+p
        return m
    def rod(p,q,r):
        return trimesh.creation.cylinder(radius=r,segment=[p,q],sections=10)
    # Padded saddle, cantle, pommel and piped cloth panels.
    yield "tack","pine",oval([0,1.144,.20],[.35,.098,.425])
    yield "tack","leather",oval([0,1.216,.185],[.263,.08,.314])
    yield "tack","umber",oval([0,1.278,.43],[.225,.133,.079],-24)
    yield "tack","umber",oval([0,1.283,-.072],[.219,.106,.066],18)
    for s in (-1,1):
        for slot,x,y,w,h in (("brass",.283,.985,.071,.265),("pine",.295,.998,.066,.247)):
            yield "tack",slot,oval([s*x,y,.237],[w,h,.338 if slot=="brass" else .322],12)
        for z in (-.02,.405):
            yield "tack","leather",rod((s*.19,1.265,z),(s*.356,.889,z+.038),.029)
            yield "tack","brass",oval([s*.358,.924,z+.032],[.019,.05,.05])
        yield "tack","brass",oval([s*.365,.997,.227],[.014,.098,.092])
        yield "tack","lagoon",oval([s*.378,.997,.227],[.011,.077,.071])
        gem=trimesh.creation.icosphere(subdivisions=0)
        gem.vertices=gem.vertices*[.021,.067,.041]+[s*.392,.997,.227]
        yield "tack","jade",gem
        # Leather breastband passes outside the neck ruff.
        yield "tack","leather",rod((s*.321,1.156,-.311),(s*.302,.939,-.746),.052)
        yield "tack","leather",rod((s*.301,.94,-.744),(s*.049,.84,-.93),.049)
        yield "tack","brass",oval([s*.31,.94,-.751],[.048,.063,.056])
        yield "tack","brass",oval([s*.211,.898,-.873],[.026,.028,.021])
    yield "tack","brass",oval([0,.854,-.934],[.125,.136,.052])
    yield "tack","lagoon",oval([0,.854,-.976],[.091,.102,.033])
    yield "tack","jade",oval([0,.854,-.991],[.068,.081,.028])

def groups(source):
    batches={}
    for name,color,mesh in shape(source):
        v=np.array(mesh.vertices)
        chain,t=bind(name,v,mesh.metadata)
        step=np.minimum(t.astype(int),len(chain)-2)
        ids=np.array([list(bones).index(j) for j in chain])
        data=np.column_stack([v*SCALE, mesh.vertex_normals, ids[step], ids[step+1], t-step,
                              atlas.coordinates(name,color,mesh)])
        batches.setdefault(color,[]).append((data,np.array(mesh.faces)))
    for color,parts in batches.items():
        starts=np.cumsum([0]+[len(v) for v,_ in parts])
        yield color, np.vstack([v for v,_ in parts]), np.vstack([f+s for (_,f),s in zip(parts,starts)])

def strict(batches,sculta,tmp):
    # Preflight the exact surfaces before serializing either target.
    mesh=trimesh.util.concatenate([trimesh.Trimesh(d[:,:3],f,process=False) for _,d,f in batches])
    assert mesh.is_volume
    lines=[]
    for i,part in enumerate(mesh.split(only_watertight=False)):
        assert part.is_volume
        name=f"part_{i:03d}"
        (tmp/(name+".obj")).write_text(trimesh.exchange.obj.export_obj(part,digits=9))
        lines.append(f'{name} = load("{name}.obj")')
    (tmp/"bind.pipe").write_text("\n".join(lines)+"\n")
    process=subprocess.run([sculta,"eval","--strict","--scene","--fs-root",str(tmp),"bind.pipe"],
                           cwd=tmp,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    print(process.stdout[:220],process.stdout[-155:],flush=True)
    if process.returncode or process.stdout.count("WT=ok")!=len(lines) or process.stdout.count("NM=0")!=len(lines):
        raise ValueError("Check mount surface")
    return len(mesh.faces)

def runtime(batches,poses):
    import base64
    def encode(data):
        return base64.b64encode(data.tobytes()).decode("ascii")
    # Compact little-endian arrays in staged text. One row per skinned vertex.
    sections=[]
    for color,d,f in batches:
        vert=np.rint(d[:,:9]*np.array([1000]*3+[32767]*3+[1,1,32767]))
        assert abs(vert).max()<=32767 and f.max()<65535
        sections.append(dict(rgb=colors[color],vertices=encode(vert.astype("<i2")),
                             uv=encode(np.rint(d[:,9:11]*65535).astype("<u2")),triangles=encode(f.astype("<u2"))))
    colour,orm=atlas.maps()
    return dict(schema=1,colour=atlas.packed(colour),orm=atlas.packed(orm),source=SOURCE,fps=FPS,seconds=14,bones=list(bones),seat=list(bones["RiderSocket"][1]),
                frames=encode(np.array([p for _,p in poses],dtype="<f4")),sections=sections)

def glb(batches,poses,output):
    # Skin space and animations are shared with the UE bake. Keep the rider socket as a named joint.
    blob=bytearray()
    doc=dict(asset=dict(version="2.0",generator="Broken Sky / Xeno West Field"),
             scene=0,scenes=[dict(nodes=[0,len(bones)])],nodes=[],bufferViews=[],accessors=[],
             meshes=[dict(primitives=[])],animations=[],skins=[],materials=[])
    def accessor(arr,typ,component=5126):
        while len(blob)%4:blob.append(0)
        a=np.array(arr,dtype={5126:"<f4",5123:"<u2",5121:"u1"}[component])
        r=dict(bufferView=len(doc["bufferViews"]),count=len(a),type=typ,componentType=component)
        if typ in ("VEC3","SCALAR"):
            r.update(min=a.reshape(len(a),-1).min(0).tolist(),max=a.reshape(len(a),-1).max(0).tolist())
        doc["bufferViews"].append(dict(buffer=0,byteOffset=len(blob),byteLength=a.nbytes))
        doc["accessors"].append(r)
        blob.extend(a.tobytes())
        return len(doc["accessors"])-1
    doc.update(images=[],textures=[],samplers=[dict(magFilter=9729,minFilter=9987,wrapS=33071,wrapT=33071)])
    for index,image in enumerate(atlas.maps()):
        while len(blob)%4:blob.append(0)
        data=atlas.png(image)
        doc["images"].append(dict(bufferView=len(doc["bufferViews"]),mimeType="image/png"))
        doc["bufferViews"].append(dict(buffer=0,byteOffset=len(blob),byteLength=len(data)))
        doc["textures"].append(dict(source=index,sampler=0))
        blob.extend(data)
    inv=[]
    for name,(parent,p) in bones.items():
        record=dict(name=name,translation=(p-bones[parent][1] if parent else p).tolist())
        kids=[i for i,(par,_) in enumerate(bones.values()) if par==name]
        if kids:record["children"]=kids
        doc["nodes"].append(record)
        m=np.eye(4)
        m[:3,3]=-p
        inv.append(m.T)
    doc["nodes"].append(dict(name="Griffon",mesh=0,skin=0))
    doc["skins"].append(dict(skeleton=0,joints=list(range(len(bones))),inverseBindMatrices=accessor(inv,"MAT4")))
    for name,d,f in batches:
        rgb=np.array(list(bytes.fromhex(colors[name])))/255.
        material=dict(name=name,pbrMetallicRoughness=dict(baseColorFactor=[*np.power(rgb,2.2),1],
                      metallicFactor=.48 if name=="brass" else 0,roughnessFactor=.5 if name=="brass" else .78))
        if d.shape[1]==11:
            material.update(pbrMetallicRoughness=dict(baseColorTexture=dict(index=0),
                            metallicRoughnessTexture=dict(index=1)),occlusionTexture=dict(index=1))
        doc["materials"].append(material)
        zero=np.zeros((len(d),2))
        attrib=dict(POSITION=accessor(d[:,:3],"VEC3"), NORMAL=accessor(d[:,3:6],"VEC3"),
                    JOINTS_0=accessor(np.c_[d[:,6:8],zero],"VEC4",5121),
                    WEIGHTS_0=accessor(np.c_[1-d[:,8],d[:,8],zero],"VEC4"))
        if d.shape[1]==11:
            attrib["TEXCOORD_0"]=accessor(np.rint(d[:,9:11]*65535)/65535,"VEC2")
        doc["meshes"][0]["primitives"].append(dict(attributes=attrib,indices=accessor(f.ravel(),"SCALAR",5123),
                                                 material=len(doc["materials"])-1))
    for label,lo,hi in (("WestField_Flight",0,14),("TakeOff",0,2),("Glide",5,9),("Landing",12,14)):
        keys=[k for k,_ in poses[lo*FPS:hi*FPS+1]]
        clock=accessor(np.arange(len(keys))/FPS,"SCALAR")
        anim=dict(name=label,samplers=[],channels=[])
        for i,name in enumerate(bones):
            if name=="RiderSocket":continue
            for channel,slot,typ in (("rotation",0,"VEC4"),("translation",1,"VEC3")):
                if i and slot:continue
                dst=accessor([k[i][slot] for k in keys],typ)
                anim["channels"].append(dict(sampler=len(anim["samplers"]),target=dict(node=i,path=channel)))
                anim["samplers"].append(dict(input=clock,output=dst,interpolation="LINEAR"))
        doc["animations"].append(anim)
    while len(blob)%4:blob.append(0)
    doc["buffers"]=[dict(byteLength=len(blob))]
    header=json.dumps(doc,separators=(",",":")).encode()
    header+=b" "*(-len(header)%4)
    output.write_bytes(struct.pack("<4sIII4s",b"glTF",2,28+len(header)+len(blob),len(header),b"JSON")+
                       header+struct.pack("<I4s",len(blob),b"BIN\0")+blob)

if __name__=="__main__":
    source,sculta,tmp,out,target=map(Path,sys.argv[1:])
    batches=list(groups(source))
    print(strict(batches,sculta,tmp),"triangles")
    poses=[pose(frame/FPS) for frame in range(14*FPS+1)]
    for label,image in zip(("Colour","ORM"),atlas.maps()):
        (out/(label+".png")).write_bytes(atlas.png(image))
    glb(batches,poses,out/"Griffon.glb")
    target.write_text(json.dumps(runtime(batches,poses),separators=(",",":"))+"\n",encoding="ascii")
    print("Flight",len(poses),"frames",len(bones),"joints",target.stat().st_size,"bytes")
