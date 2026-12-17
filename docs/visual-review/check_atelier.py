"""Verify the documented Caldeira scenario, local links and lossless exports."""
import json
from pathlib import Path
import re
import sys
from PIL import Image

root=Path(sys.argv[1])
states=json.loads((root/"states.json").read_text())
assert [[s[k] for k in ("version","cap","minutes","x","hp")] for s in states]==[
    [1,5,15,23,500],[2,3,20,29,500],[3,3,20,29,780],[4,5,15,23,500]]
assert states[0]["digest"]==states[3]["digest"] and len({s["digest"] for s in states})==3
for page in root.rglob("index.html"):
    for ref in re.findall('(?:src|href)="([^"]+)"',page.read_text("utf8")):
        if not ref.startswith("#"):
            assert (page.parent/ref).is_file(),ref
for key, names in [("instance",["instance1","instance2"]),("boss",["boss2","boss3"]),("retour",["boss3","boss4"])]:
    with Image.open(root/key/"pair.png") as pair, Image.open(root/key/"change.webp") as full, Image.open(root/(key+".webp")) as zoom:
        assert full.n_frames==zoom.n_frames==2
        for i,name in enumerate(names):
            with Image.open(root/(name+".png")) as source:
                w,h=source.size
                assert (w,h)==(1280,1800)
                data=source.convert("RGB").tobytes()
                assert pair.crop((w*i,30,w*(i+1),h+30)).tobytes()==data
                full.seek(i)
                assert full.convert("RGB").crop((0,30,w,h+30)).tobytes()==data
            zoom.seek(i)
            detail=name if key!="retour" else ("instance2","instance4")[i]
            with Image.open(root/(detail+"-"+key+".png")) as crop:
                assert zoom.convert("RGB").crop((0,42,zoom.width,zoom.height)).tobytes()==crop.tobytes()
print("MRV_PASS gallery")
