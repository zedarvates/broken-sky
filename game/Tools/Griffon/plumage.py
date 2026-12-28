"""Amber saddle griffon. Sculpted feathers in the Xeno bind space, Y up, nose -Z."""
import math
import numpy as np
import trimesh
from scipy.spatial.transform import Rotation

PALETTE = {
    "umber":"703c2a", "copper":"b55f32", "honey":"e49a4e", "brass":"efaf3e",
    "linen":"fff2cd", "cream":"e4c28e", "sand":"b58357", "pine":"155661",
    "lagoon":"137e89", "ink":"192336", "slate":"314060", "steel":"536f8b",
    "leather":"492822", "jade":"27dbe6", "russet":"974424", "amber":"d97835",
    "gold":"ffd479", "pearl":"fffcf0", "rose":"b55640", "navy":"23304a",
}


def oval(center, radius, angles=(0,0,0), level=1):
    m = trimesh.creation.icosphere(subdivisions=level)
    m.vertices = Rotation.from_euler("xyz", angles, degrees=True).apply(m.vertices*radius) + center
    return m


def plume(p, q, width, thickness, normal, curve=(0,0,0), long=False):
    """Closed lenticular cross sections with a high rachis and swept tip."""
    p, q = np.array(p), np.array(q)
    lateral = np.cross(normal, q-p)
    lateral /= np.linalg.norm(lateral)
    up = np.cross(q-p, lateral)
    up /= np.linalg.norm(up)
    stations = ((.06,.40),(.31,.91),(.63,1.),(.83,.74),(.94,.38)) if long else (
                (.10,.49),(.41,1.),(.74,.82))
    vertices = [p]
    faces = []
    for k,(u,w) in enumerate(stations):
        center = p+(q-p)*u+np.array(curve)*(4*u*(1-u))
        for x,y in ((1,0),(.38,.72),(0,1.12),(-.58,.60),(-1,0),(0,-.78)):
            vertices.append(center+w*(lateral*width*x+up*thickness*y))
        for j in range(6):
            a, b = 1+6*k+j, 1+6*k+(j+1)%6
            if k:
                faces.extend([(a-6,b-6,b),(a-6,b,a)])
            else:
                faces.append((0,b,a))
            if k==len(stations)-1:
                faces.append((a,b,1+6*len(stations)))
    vertices.append(q)
    mesh = trimesh.Trimesh(vertices,faces,process=False)
    if mesh.volume < 0:
        mesh.invert()
    # Both sides of the vane share the painted pattern and meet at the edge.
    mesh.metadata["feather"] = [(.5,0)] + [
        (.5+.5*w*x,u) for u,w in stations for x in (1,.38,0,-.58,-1,0)
    ] + [(.5,1)]
    mesh.metadata["shaft"] = width<.03
    return mesh


def wing_point(s,x,y,z):
    return np.array([s*x, y+.13*math.sin(1.38*x), z])


def primary(s,i):
    tips = [(3.67,-.29),(3.59,.18),(3.38,.55),(3.10,.85),(2.81,1.03),
            (2.53,1.10),(2.27,1.13),(2.04,1.10),(1.83,1.07),(1.63,1.02),
            (1.43,.97),(1.25,.92),(1.06,.87),(.89,.82),(.72,.74),(.55,.65)]
    x,z = tips[i]
    u = i/15
    a = wing_point(s,1.92-1.64*u,1.095-.08*u,-.51+.16*u)
    b = wing_point(s,x,1.36-.4*math.sin(math.pi*u)-.35*u,z)
    return a,b,np.array([s*.092,.052,-.07])


def wings(s):
    name = "wing.R" if s>0 else "wing.L"
    def p(x,y,z):
        return wing_point(s,x,y,z)
    yield name,"russet",plume(p(.12,1.02,-.40),p(2.42,1.15,-.41),
                               .221,.139,(0,1,0),(0,.14,-.11),True)
    for i in range(16):
        u = i/15
        a,b,bend = primary(s,i)
        def vane(*args):
            mesh = plume(*args)
            if i<6:
                mesh.metadata["primary"] = i
            return mesh
        w = .216-.069*u
        yield name,("navy","slate","navy","ink")[i%4],vane(a,b,w,.047,(0,1,0),bend,True)
        if i<11:
            # Fine shafts on both faces. Follow each feather's own camber.
            for face,offset in ((1,.048),(-1,.034)):
                start = a+.36*(b-a)+.922*bend+[0,face*offset,0]
                end = a+.963*(b-a)+.143*bend+[0,face*offset*.34,0]
                yield name,"steel" if i%3 else "slate",vane(
                    start,end,.018,.009,(0,1,0),.364*bend+[0,face*.013,0],True)
        if i==2:
            # One small sun-yellow covert per wing. Its tip rides the dark vane.
            for face in (-1,1):
                start = a+.48*(b-a)+bend+[0,face*.052,0]
                end = a+.855*(b-a)+.496*bend+[0,face*.046,0]
                yield name,"gold",vane(start,end,.091,.029,(0,1,0),(.022*s,face*.02,-.013))
        for tier,(length,lift,pigments) in enumerate((
                (.661+.037*math.sin(i*2),-.014,("honey","amber","honey","amber")),
                (.456+.024*math.cos(i),-.012,("amber","copper","amber","russet")),
                (.294,.009,("copper","amber","honey","copper")))):
            # Full depth through the centre marks both sides of the fan.
            end = a+length*(b-a)+bend*(4*length*(1-length))+[0,lift,.008*tier]
            yield name,pigments[i%4],plume(a+[0,.009*tier,-.064],end,
                w*(.88-.067*tier),.083+tier*.027,(0,1,0),(.034*s,.013,-.012))
    for j in range(14):
        x = .18+j*.134
        a = p(x,1.022,-.523-.095*math.sin(x*1.6))
        b = p(x+.44,1.061,-.271+.031*math.sin(2*j))
        yield name,("copper","amber","russet","amber")[j%4],plume(
            a,b,.121,.094,(0,-1,-.2),(0,-.013,-.092))
        yield name,"honey" if j%3 else "amber",plume(
            a+[0,.037,-.044],b+[0,.043,-.208],.081,.065,(0,-1,-1),(0,.004,-.046))
    for j in range(13):
        x = .19+j*.147
        root = p(x,1.096,-.506-.086*math.sin(x*1.7))
        tip = p(x+.504,1.17,-.278-.11*math.sin(x))
        yield name,("copper","amber","honey")[j%3],plume(root,tip,.114,.117,
                                                           (0,1,-1),(0,.04,-.086))


    # Three swept pinstripes at the shoulder, visible on either stroke.
    for i in range(3):
        x = .46+.182*i
        for face in (-1,1):
            root = p(x,1.073+.115*face,-.618)
            tip = p(x+.36,1.064+.080*face,.013+.056*i)
            yield name,"gold",plume(root,tip,.042,.044,(0,face,0),
                                     (-.065*s,face*.079,0),True)


def ruff():
    # Several overlapping scalloped rows fitted to the sloping neck.
    for row in range(4):
        for j in range(14):
            angle = (j+.5*(row%2))*math.tau/14
            x, z = math.sin(angle), math.cos(angle)
            y = 1.163+.119*row
            r = .223-.012*row
            p = (r*.74*x,y,-.645-.077*row+.165*z)
            q = ((r+.078)*x,y-.306+.11*z+.017*math.cos(3*angle),
                 -.42-.078*row+.393*z)
            slot = ("cream","linen","cream","linen","linen")[j%5] if row else "cream"
            mesh = plume(p,q,.098,.056,(x,0,z),(.042*x,0,.052*z))
            if row>=2:
                mesh.metadata["ruff"] = ".R" if x>=0 else ".L"
            yield "neck",slot,mesh


def face(s):
    def p(x,y,z):
        return np.array([s*x,y,z])
    # Back-swept ears with a russet inner pinna and an ivory leading ridge.
    for slot,x,y,z,w,h in (("cream",.10,1.55,-.84,.103,.071),
                              ("rose",.149,1.564,-.85,.068,.045),
                              ("linen",.185,1.57,-.846,.038,.023)):
        yield "head",slot,plume(p(x,y,z),p(x*.48+.134,y+.238,z+.279),w,h,
                                 (s,0,0),(s*.022,-.021,.021))
    # Eye socket, iris, pupil, catchlight. Tilt the brow towards the beak.
    for slot,c,r in (
        ("leather",(.18,1.533,-1.035),(.047,.060,.086)),
        ("lagoon",(.204,1.53,-1.048),(.032,.050,.054)),
        ("jade",(.214,1.53,-1.05),(.027,.041,.046)),
        ("ink",(.228,1.54,-1.06),(.016,.029,.026)),
        ("pearl",(.242,1.547,-1.078),(.009,.011,.011))):
        yield "head",slot,oval(p(*c),r,(-14,s*17,0),2 if slot in ("jade","lagoon") else 1)
    yield "head","gold",plume(p(.068,1.565,-1.159),p(.057,1.446,-1.388),
                              .012,.008,(s,1,0),(s*.033,.045,0),True)
    for k in range(3):
        yield "head","linen" if k!=1 else "cream",plume(
            p(.146,1.551+.012*k,-1.154+.068*k),p(.226,1.658+.034*k,-.868+.098*k),
            .056,.054,(s,0,0),(s*.045,.005,0))
    for j in range(3):
        yield "head",("linen","cream","linen")[j],plume(
            p(.158,1.481-.041*j,-1.107+.038*j),p(.26,1.528-.087*j,-.622+.03*j),
            .075,.05,(s,0,0),(s*.045,-.06,.015))
    # Bridle anchored behind the cheek. The grip end follows the back.
    yield "neck","leather",plume(p(.205,1.444,-1.09),p(.277,1.428,-.64),
                                  .022,.018,(s,0,0),(s*.083,-.052,0))
    for slot,x,r in (("brass",.328,.046),("leather",.34,.029)):
        yield "neck",slot,oval(p(x,1.383,-.833),(.014,r,r))
    yield "rein","leather",plume(p(.332,1.38,-.846),p(.109,1.515,-.136),
                                  .018,.014,(s,0,0),(s*.058,-.053,0),True)


def finish():
    yield from ruff()
    for s in (-1,1):
        yield from wings(s)
        yield from face(s)
        for j in range(4):
            x = .345+.016*math.sin(j)
            yield "fore.R" if s>0 else "fore.L","amber" if j%2 else "copper",plume(
                (s*x,.858-.092*j,-.506),(s*(x+.046),.593-.09*j,-.238),
                .079,.053,(s,0,0),(.049*s,-.01,0))
        # Piped edge, metal rivets and a light reflected in the enamel.
        for k in range(5):
            phi = math.pi*(k-2)/6
            yield "tack","brass",oval([s*.353,.962-.143*math.cos(phi),.245+.21*math.sin(phi)],
                                        [.013,.019,.019])
        yield "tack","pearl",oval([s*.409,1.022,.215],[.009,.014,.014])
    for j in range(-1,2):
        yield "tail","umber" if j else "russet",plume(
            (.152+.031*j,.318,1.612),(.172+.048*j,.536+.041*j,1.974-.072*j),
            .074,.062,(1,0,0),(0,-.053,.014))
    for j in range(-2,3):
        yield "head","linen" if j%2 else "cream",plume(
            (j*.046,1.59,-1.096),(j*.081,1.749-.024*abs(j),-.644),
            .073,.057,(0,1,0),(0,.052,0))
    yield "tack","pearl",oval([.022,.88,-1.018],[.012,.018,.009])
