"""Offline regression checks for the baked West Field griffon. Standard library only."""
import base64
import collections
import itertools
import json
import math
from pathlib import Path
import struct
import unittest
import zlib


GAME = Path(__file__).resolve().parents[2]
DATA = GAME / "Content/BrokenSky/Data/Griffon/flight.json"
NET = GAME / "Source/BrokenSky/Net"


def unpack(section, field, fmt):
    return list(struct.iter_unpack(fmt, base64.b64decode(section[field], validate=True)))


def apply(row, point):
    x, y, z, w, tx, ty, tz = row
    a, b, c = point
    u, v, r = 2*(y*c-z*b), 2*(z*a-x*c), 2*(x*b-y*a)
    return (a+w*u+y*r-z*v+tx, b+w*v+z*u-x*r+ty, c+w*r+x*v-y*u+tz)


class Griffon(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.doc = json.loads(DATA.read_text("ascii"))
        cls.frames = unpack(cls.doc, "frames", "<7f")
        cls.names = cls.doc["bones"]

    def test_closed_surfaces(self):
        faces = points = 0
        for item in self.doc["sections"]:
            self.assertRegex(item["rgb"], r"^[a-f0-9]{6}$")
            vertices = unpack(item, "vertices", "<9h")
            points += len(vertices)
            edges = collections.Counter()
            for a, b, c in unpack(item, "triangles", "<3H"):
                self.assertEqual(len({a,b,c}), 3)
                self.assertLess(max(a,b,c), len(vertices))
                # Quantization to UE millimetres must preserve triangle area.
                x,y,z = (vertices[i][:3] for i in (a,b,c))
                u,v,w = (j-i for i,j in zip(x,y))
                r,s,t = (j-i for i,j in zip(x,z))
                self.assertNotEqual((v*t-w*s,w*r-u*t,u*s-v*r),(0,0,0))
                edges.update(((a,b), (b,c), (c,a)))
                faces += 1
            self.assertTrue(all(n == edges[b,a] == 1 for (a,b),n in edges.items()))
        self.assertEqual((points, faces), (18173, 34426))

    def test_feathers_and_reins(self):
        sections = {item["rgb"]:unpack(item,"vertices","<9h") for item in self.doc["sections"]}
        self.assertLessEqual(len(self.doc["sections"]),24)
        self.assertEqual(len(sections),19)
        for side,sign in (("R",1),("L",-1)):
            outer = self.names.index("Tip0."+side)
            tip = [sign*x for rgb in ("23304a","314060","192336")
                   for x,y,z,u,v,w,a,b,r in sections[rgb] if b==outer and r==32767]
            self.assertGreater(max(tip),4400)
            leather = [(sign*x,y,z,a,b,r) for x,y,z,u,v,w,a,b,r in sections["492822"]]
            self.assertIn((133,1848,-166,0,2,0),leather)
            self.assertIn((405,1684,-1032,0,2,32767),leather)

    def test_wind_and_shoulder_marks(self):
        sections = {item["rgb"]:unpack(item,"vertices","<9h") for item in self.doc["sections"]}
        count = len(self.names)

        def movement(name, parent, colors):
            joint, base = self.names.index(name), self.names.index(parent)
            # Use an actual fully weighted vertex and subtract the parent motion.
            points = [(x*.001,y*.001,z*.001) for rgb in colors
                      for x,y,z,u,v,w,a,b,r in sections[rgb] if b==joint and r==32767]
            self.assertTrue(points,name)
            point = max(points,key=lambda p:math.hypot(*p))
            offsets = [apply(self.frames[k+joint],point)[1]-apply(self.frames[k+base],point)[1]
                       for k in range(0,len(self.frames),count)]
            for end in (offsets[0],offsets[-1]):
                self.assertAlmostEqual(end,0,places=5)
            self.assertLess(max(abs(a-b) for a,b in itertools.pairwise(offsets)),.11)
            glide = offsets[132:204]
            self.assertGreater(max(glide)-min(glide),.03)
            return glide

        movement("Breast","Back",sections)
        gold = collections.Counter((self.names[a],self.names[b]) for *_,a,b,r in sections["ffd479"])
        for side in (".L",".R"):
            movement("Ruff"+side,"Neck",sections)
            # Each mark has a matching underside. The yellow covert follows primary 2.
            self.assertEqual(gold["Wing"+side,"Elbow"+side],3*2*32)
            self.assertEqual(gold["Wrist"+side,"Tip2"+side],2*20)
            waves = [movement(f"Tip{i}"+side,"Wrist"+side,("23304a","314060","192336"))
                     for i in range(6)]
            for wave in waves:
                self.assertTrue(.12 < max(wave)-min(wave) < .35)
            for a,b in itertools.pairwise(waves):
                self.assertGreater(max(abs(x-y) for x,y in zip(a,b)),.015)

    def test_texture_charts(self):
        for part in self.doc["sections"]:
            uv = unpack(part,"uv","<2H")
            self.assertEqual(len(uv),len(unpack(part,"vertices","<9h")))
            charts = []
            for x,y in uv:
                u,v = x*1024/65535,y*1024/65535
                self.assertTrue(10 < u%128 < 118 and 10 < v%256 < 246)
                charts.append((int(u//128),int(v//256)))
            for a,b,c in unpack(part,"triangles","<3H"):
                self.assertEqual(charts[a],charts[b])
                self.assertEqual(charts[a],charts[c])
                x,y = uv[a]
                self.assertNotEqual((uv[b][0]-x)*(uv[c][1]-y),(uv[b][1]-y)*(uv[c][0]-x))

    def test_texture_levels(self):
        for key,size in (("colour",1024),("orm",512)):
            buf = zlib.decompress(base64.b64decode(self.doc[key],validate=True))
            offset = 0
            while size>=64:
                level = buf[offset:offset+size*size*4]
                self.assertEqual(level[3::4],bytes([255])*size**2)
                self.assertGreater(len(set(level[1::4])),35)
                if key=="orm":
                    self.assertGreater(max(level[::4]),100)
                    self.assertGreater(min(level[2::4]),200)
                offset += len(level)
                size //= 2
            self.assertEqual(len(buf),offset)

    def test_painted_material(self):
        path = GAME/"Content/BrokenSky/Characters/Hero/M_Hero.uasset"
        material = path.read_bytes()
        source = (NET/"BSGriffon.cpp").read_text(encoding="utf-8")
        for slot in ("Colour","OcclusionRoughnessMetallic","Normal"):
            self.assertIn(slot.encode()+bytes([0]),material)
            self.assertIn('SetTextureParameterValue(TEXT("'+slot+'")',source)
        self.assertIn("CreateMeshSection(0,P,Joined,N,UV",source)
        self.assertIn("AtlasTexture(Colour,1024,true)",source)
        self.assertIn("AtlasTexture(ORM,512,false)",source)

    def test_weights_and_joints(self):
        self.assertEqual(self.doc["schema"], 1)
        self.assertEqual(len(set(self.names)), 34)
        self.assertEqual(self.names[:2], ["Back","RiderSocket"])
        used = set()
        for part in self.doc["sections"]:
            for x,y,z,u,v,w,a,b,r in unpack(part, "vertices", "<9h"):
                self.assertLess(abs(math.hypot(u,v,w) - 32767), 2)
                self.assertTrue(0 <= r <= 32767)
                self.assertTrue(0 <= min(a,b) <= max(a,b) < len(self.names))
                if r < 32767:
                    used.add(self.names[a])
                if r > 0:
                    used.add(self.names[b])
        self.assertEqual(used, set(self.names)-{"RiderSocket"})

    def test_seat_and_beats(self):
        self.assertEqual((self.doc["fps"],self.doc["seconds"]), (24,14))
        self.assertEqual(len(self.frames),337*len(self.names))
        heights, tips = [], []
        for i in range(337):
            row = self.frames[i*len(self.names):(i+1)*len(self.names)]
            for q in row:
                self.assertAlmostEqual(math.hypot(*q[:4]),1.,places=5)
                self.assertTrue(math.hypot(*q[4:])<10)
            seat = apply(row[1], self.doc["seat"])
            self.assertLess(math.dist(seat,apply(row[0],self.doc["seat"])),1.e-5)
            heights.append(seat[1])
            tips.append(apply(row[self.names.index("Wrist.R")],(4.4,1.2,1.35))[1])
        self.assertLess(max(abs(a-b) for a,b in itertools.pairwise(heights)),.045)
        self.assertGreater(max(tips[24:96])-min(tips[24:96]), 3)
        self.assertLess(max(tips[144:192])-min(tips[144:192]),1.)
        self.assertAlmostEqual(heights[0],heights[-1],places=5)
        self.assertGreater(min(heights),1.35)
        self.assertLess(max(heights),1.8)

    def test_forward_reverse_and_connection(self):
        for frame in range(337):
            t = frame/336
            for rev in (True,False):
                x = 1-t if rev else t
                s = x*x*(3-2*x)
                p = .5-math.sin(math.asin(1-2*s)/3)
                self.assertAlmostEqual(14*(1-p if rev else p),14*t)
                left = 14*(1-t) + (0 if rev else 5)
                self.assertAlmostEqual(14-(left-(0 if rev else 5)),14*t)

    def test_client(self):
        source = (NET/"BSOdycerTransit.cpp").read_text(encoding="utf-8")
        self.assertIn("Seat.Griffon.Fly",source)
        self.assertIn("Griffon.Clear()",source)
        self.assertNotIn("Glider",source)
        self.assertIn("Mounts.FindRef(Id)",source)
        for clip in ("A_Hero_RideIdle","A_Hero_RideTrot"):
            self.assertIn(clip,source)
            asset=GAME/"Content/BrokenSky/Characters/Hero/Animations"/(clip+".uasset")
            self.assertGreater(asset.stat().st_size,1000)
        files=list((GAME/"Loc").glob("*/code_transit.json"))
        self.assertEqual(len(files),10)
        for path in files:
            entries=json.loads(path.read_text(encoding="utf-8-sig"))
            self.assertTrue(entries["Griffon||transit"])
            self.assertNotIn("Glider||transit",entries)


if __name__=="__main__":
    unittest.main()
