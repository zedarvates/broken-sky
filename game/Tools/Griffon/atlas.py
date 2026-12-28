"""Paint the griffon's shared saddle, coat and feather charts in bind space."""
import base64
from functools import lru_cache
import io
import zlib

import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter

# 8 x 4 charts. Reuse across the two wings, never across material classes.
SIZE = 1024
PAD = 10
TILES = (
    "navy", "slate", "ink", "saffron", "russet", "copper", "amber", "honey",
    "linen", "cream", "rose", "tuft", "mane", "fur", "leg", "paw",
    "talon", "beak", "jaw", "eye", "iris", "glint", "gold", "brass",
    "saddle", "strap", "cloth", "gems", "enamel", "hide", "tail", "quill",
)


def coordinates(name, color, mesh):
    v = np.asarray(mesh.vertices)
    feather = mesh.metadata.get("feather")
    if name.startswith("wing"):
        key = "quill" if mesh.metadata.get("shaft") else color
        if color=="gold":
            key = "saffron"  # Reserved saffron feather chart, separate from beak highlights.
    elif name=="head":
        key = {"brass":"beak","honey":"jaw","jade":"iris","lagoon":"iris","ink":"eye",
               "leather":"eye","pearl":"glint","umber":"eye"}.get(color,color)
    elif name=="neck":
        key = {"brass":"brass","leather":"strap"}.get(color,color if feather else "mane")
    elif name.startswith(("fore","hind")):
        key = color if feather else {"honey":"paw","copper":"leg","ink":"talon"}[color]
    elif name=="body":
        key = "fur"
    elif name=="tail":
        key = "tail" if color=="copper" else "tuft"
    elif name=="rein":
        key = "strap"
    else:
        key = {"pine":"cloth","lagoon":"enamel","jade":"gems","pearl":"glint",
               "brass":"brass","umber":"hide","leather":"saddle" if len(v)>100 else "strap"}[color]

    if feather:
        # Match the tip and each of the six vertices in every sculpted ring.
        uv = np.array(feather)
    else:
        # Side projections wrap onto both flanks without a seam on the back.
        # Slight obliqueness prevents edge-on triangles collapsing to lines.
        x,y,z = v.T
        uv = np.column_stack((z+.09*x,-y+.035*x))
        if key in ("leg","fur","paw","mane","tail"):
            # Turn the projection around the rump and hocks. Otherwise the
            # rider looks straight down the hair strokes on the rear faces.
            uv[:,0] = z-.62*np.abs(x)+.035*x
        if key in ("gems","enamel","brass","glint","cloth","iris","eye"):
            uv[:,0] = x+.07*z if np.ptp(x)>np.ptp(z) else z+.07*x
        if key in ("beak","jaw","talon"):
            uv = np.column_stack((y+.05*x,-z+.013*x))
        if key in ("saddle","hide"):
            uv = np.column_stack((x+.05*y,z+.12*y))
        if key=="strap":
            axis = v-v.mean(0)
            length,width,depth = np.linalg.svd(axis,full_matrices=False)[2]
            uv = axis @ np.column_stack((width+.21*depth,length+.36*depth))
        uv = (uv-uv.min(0))/np.maximum(np.ptp(uv,axis=0),1e-8)
    index = TILES.index(key)
    texel = np.array([128*(index%8),256*(index//8)])+PAD+.5
    return (texel+uv*(np.array([128,256])-2*PAD-1))/SIZE


def step(t):
    x = np.clip(t,0.,1.)
    return x*x*(3-2*x)


def mix(a,b,x):
    return np.array(a)+(np.array(b)-np.array(a))*np.asarray(x)[...,None]


def paint(key,seed):
    rng = np.random.default_rng(seed)
    y,x = np.mgrid[0:256,0:128]
    u = (x-PAD)/(127-2*PAD)
    t = (y-PAD)/(255-2*PAD)
    a = 2*u-1
    r = np.hypot(a,2*t-1)
    def noise(sigma):
        n = gaussian_filter(rng.normal(size=t.shape),sigma)
        return n/max(n.std(),1e-8)
    grain = noise(.62)
    wash = noise((13,6))
    brush = noise((6,1.3))
    rough = np.full(t.shape,.76)
    metal = np.zeros_like(rough)
    ao = np.ones_like(rough)
    quills = {
        "navy":((136,74,45),(47,65,99)), "slate":((159,89,50),(66,87,121)),
        "ink":((130,70,42),(39,50,80)), "saffron":((232,117,6),(255,234,64)),
        "quill":((104,62,38),(77,100,130)), "russet":((90,39,29),(191,91,41)),
        "copper":((119,54,30),(224,124,56)), "amber":((133,61,29),(245,154,70)),
        "honey":((154,77,39),(255,202,115)), "linen":((174,126,78),(255,246,211)),
        "cream":((141,95,59),(245,218,162)), "rose":((104,44,37),(233,124,77)),
        "tuft":((76,39,30),(168,90,64)),
    }
    if key in quills:
        dark = key in ("navy","slate","ink","quill")
        # Narrow the painted barb field towards both tips. The oblique strokes
        # run from the shaft to the edges instead of crossing adjacent feathers.
        shape = [(0,0),(.06,.4),(.31,.91),(.63,1),(.83,.74),(.94,.38),(1,0)] if dark else [
            (0,0),(.10,.49),(.41,1),(.74,.82),(1,0)]
        radius = np.interp(t,*zip(*shape))
        edge = np.abs(a)/np.maximum(.05,radius)
        arc = t-.138*np.abs(a)-.023*a*a+.008*wash+.003*brush
        f = step((arc-.36)/.39) if dark else step((t+.03*wash)/.71)
        rgb = mix(*quills[key],f)
        if dark:
            # Cool black tips and a warm base. Keep the shaft legible in silhouette.
            rgb = mix(rgb,[15,24,44],.54*step((t-.58)/.41))
        bands = np.sin(arc*87+seed)+.58*np.sin(arc*183+3*a)+.28*np.sin(arc*330)
        barb = (bands*9+grain*1.8+wash*4+brush*2)*step(edge/.26)
        split = np.zeros_like(t)
        for side in (-1,1):
            for cut in rng.uniform(.26,.86,6 if dark else 3):
                split += step(1-np.abs(arc-cut)/.012)*step((a*side-.42)/.26)
        border = step((edge-.70+.02*wash)/.30)
        rachis = np.exp(-((a+.021*np.sin(5*t))/.039)**2)*step((1-t)/.16)
        glow = np.exp(-((a-.14)/.26)**2)
        rgb *= (1-.37*border-.20*split-.12*step(-a/.05)+.1*glow)[...,None]
        rgb += (barb+rachis*(52 if dark else 31)+glow*6)[...,None]
        rgb += step((edge-.989)/.04)[...,None]*[12,9,7]
        ao -= .14*border
        rough -= .12*rachis
    elif key in ("fur","leg","mane","tail","paw"):
        # Directional broken strokes and a lighter chest/belly.
        root,tip = {
            "fur":((113,53,30),(213,125,65)), "leg":((124,56,31),(216,117,54)),
            "paw":((163,83,41),(251,174,79)), "mane":((167,120,77),(252,229,182)),
            "tail":((125,61,34),(209,112,54))
        }[key]
        angle = u*2.7+t*.54+.10*np.sin(5*t)+.038*wash
        hairs = np.sin(angle*44+brush)*5+np.sin(angle*123)*3+brush*5+grain*2
        belly = step((t-.59+.09*wash-.07*brush)/.38)
        rgb = mix(root,tip,.30+.53*step(1-r)+.13*wash+.06*brush)
        if key=="fur":
            rgb = mix(rgb,[241,182,117],belly*.88)
        rgb += hairs[...,None]
        rough += .05
    elif key in ("hide","saddle","strap","cloth"):
        cloth = key=="cloth"
        trim = np.abs(a) if key=="strap" else r
        rgb = mix([8,45,54] if cloth else [49,23,20],
                  [21,110,113] if cloth else [136,75,47],
                  .8-.55*trim+.1*wash+.06*brush)
        rgb += (grain*4+3*np.sin(138*u)*np.sin(208*t))[...,None]
        hem = np.exp(-((trim-.79)/.032)**2)
        stitches = np.exp(-((trim-.67)/.019)**2)*step(np.sin((t if key=="strap" else np.arctan2(2*t-1,a))*86)*2)
        if cloth:
            # Gilt chevrons around the turquoise saddle stone.
            chevron = np.abs(np.abs(a)+np.abs(2*t-1)-.83)
            hem += np.exp(-(chevron/.036)**2)
            hem += np.exp(-((trim-.56)/.026)**2)*step(np.cos(8*np.arctan2(2*t-1,a))*4)
        rgb = mix(rgb,[239,171,78] if cloth else [189,117,70],np.clip(hem+.75*stitches,0,1))
        rough -= .14
        metal += np.clip(hem,0,1)*(.46 if cloth else 0)
    else:
        low,high,polish,metallic = {
            "talon":((16,22,36),(74,86,109),.38,.05),
            "eye":((12,14,24),(46,33,26),.34,0), "iris":((5,51,74),(30,251,255),.20,0),
            "glint":((225,240,240),(255,255,255),.2,0),
            "gems":((5,88,103),(76,246,230),.18,.06),
            "enamel":((8,54,68),(24,153,161),.22,.13),
            "gold":((222,141,42),(255,237,157),.37,.13),
            "brass":((149,72,22),(255,206,100),.36,.63),
            "beak":((144,71,22),(255,196,64),.46,0),
            "jaw":((106,51,19),(231,139,47),.51,0)
        }[key]
        k = 1-.84*step(r*.95)+.045*wash
        if key in ("gems","iris","enamel"):
            k = step((1-r)/.22)*(.48+.62*step(t))+.03*brush
            k += np.sin(28*np.arctan2(a,t*2-1))*.065
        if key in ("beak","jaw","talon"):
            k = .24+.80*step(u)-.32*step((t-.64)/.34)+.06*brush
        rgb = mix(low,high,k)
        rough.fill(polish)
        metal.fill(metallic)
    orm = np.stack([ao,rough+wash*.022,metal],axis=2)*255
    return [np.rint(np.clip(i,0,255)).astype(np.uint8) for i in (rgb,orm)]


@lru_cache(maxsize=1)
def maps():
    sheets = [np.zeros((SIZE,SIZE,3),np.uint8) for _ in range(2)]
    for i,key in enumerate(TILES):
        x,y = i%8*128,i//8*256
        for out,tile in zip(sheets,paint(key,919+i)):
            out[y:y+256,x:x+128] = tile
    return Image.fromarray(sheets[0]),Image.fromarray(sheets[1]).resize((512,512),Image.Resampling.BOX)


def png(image):
    data = io.BytesIO()
    image.save(data,format="PNG")
    return data.getvalue()


def packed(image):
    # BGRA matches PF_B8G8R8A8 on the client. Stop at 64px to preserve padding.
    levels = []
    while image.width>=64:
        levels.append(image.convert("RGBA").tobytes("raw","BGRA"))
        image = image.resize((image.width//2,)*2,Image.Resampling.BOX)
    return base64.b64encode(zlib.compress(b"".join(levels),6)).decode("ascii")
