"""Present detail crops alongside the original Caldeira screenshots."""
from pathlib import Path
import sys
from PIL import Image, ImageDraw, ImageFont

def render(out):
    page = """<!doctype html><html lang="fr"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Caldeira · Quatre révisions</title>
<style>
*{box-sizing:border-box}body{max-width:1160px;margin:auto;padding:4vw;background:#151217;color:#fff3dc;font:17px/1.55 system-ui}
small,a,summary{color:#ffbd80}h1,h2{font:normal clamp(30px,5vw,58px)/1.1 Georgia;margin:.4em 0}h2{font-size:32px}
p{max-width:75ch;color:#ddcfd2}section{border-top:1px solid #664942;margin:40px 0;padding-top:22px}
img{width:100%;display:block;border:1px solid #533a39;border-radius:8px}article{display:grid;grid-template-columns:1fr 1fr;gap:14px}
summary{cursor:pointer;padding:12px 0}details img{max-width:740px;margin:auto}textarea{width:100%;height:9em;background:#21191e;color:white;font:16px/1.5 system-ui;padding:10px}
@media(max-width:700px){article{display:block}article div{margin-bottom:20px}}</style>
<small>BROKEN SKY　 /　 ATELIER WEB　 /　 17 DÉCEMBRE 2026</small>
<h1>Régler la Caldeira</h1>
<p>Quatre révisions dans le simulateur local. Les paramètres changent depuis les fenêtres de l’atelier. Cliquez sur un détail pour ouvrir la capture complète.</p>
<a href="locked.png">Pierre des scores verrouillée</a>　·　<a href="instance1.png">Accès administrateur</a>"""
    if (out / "archives/index.html").exists():
        page+='　·　<a href="archives/index.html">F1, plans et pierres</a>'
    for title, key, box, versions, labels, text in [
        ("Déplacer le gardien", "instance", (295,200,597,390), ("instance1","instance2"),
         ("V1 · Case (23, 7)", "V2 · Case (29, 7)"),
         "Dans la salle nord, l’étoile orange se déplace de six cases vers la droite. L’instance passe de cinq à trois places et de quinze à vingt minutes."),
        ("Renforcer le gardien", "boss", (768,239,1190,453), ("boss2","boss3"),
         ("V2 · 500 PV","V3 · 780 PV"), "Les PV de base augmentent de 56 %. L’éditeur conserve les 780 PV après rechargement."),
        ("Restaurer la première configuration", "retour", (744,769,1150,1100), ("instance2","instance4"),
         ("V2 · 3 places, 20 minutes","V4 · 5 places, 15 minutes"),
         "La restauration de V1 crée V4. L’empreinte de la configuration complète retrouve sa valeur initiale, y compris les 500 PV et la position du gardien.")]:
        page+=f'<section><h2>{title}</h2><p>{text}</p><article>'
        frames=[]
        for name,label in zip(versions,labels):
            with Image.open(out/(name+'.png')) as im:
                crop=im.convert('RGB').crop(box)
            crop.save(out/(name+'-'+key+'.png'))
            card=Image.new("RGB",(crop.width,crop.height+42),"#33242a")
            ImageDraw.Draw(card).text((12,8),label.replace('Case ', 'Tile ').replace(' PV',' HP').replace(' places',' slots'),font=ImageFont.truetype("C:/Windows/Fonts/segoeui.ttf",17),fill="#ffd194")
            card.paste(crop,(0,42))
            frames.append(card)
            page+=f'<div>{label}<a href="{name}.png"><img src="{name}-{key}.png" alt="{label}"></a></div>'
        frames[0].save(out/(key+'.webp'),save_all=True,append_images=frames[1:],lossless=True,duration=1900,loop=0)
        page+=f'</article><details><summary>Alterner les deux détails</summary><img src="{key}.webp" alt="{title}"></details><a href="{key}/index.html">{"Profil du boss avant et après restauration" if key=="retour" else "Comparer les écrans complets"}</a></section>'
    page+="""
<a href="states.json">Valeurs et empreintes des quatre révisions</a>
<p>Captures Edge en 1280 × 1800. Le scénario appelle le simulateur Python avec une base SQLite temporaire. L’intégration des fenêtres et des pierres 3D dans Unreal reste à vérifier.</p>
<details><summary>Prompt à copier pour le prochain test</summary>
<textarea readonly onclick="this.select()">Dans Broken Sky, vérifie la présence du plugin Caldeira et les droits des deux rôles avant de lancer un essai privé. Dans Unreal, cadre la salle nord avant et après le déplacement du gardien de (23, 7) à (29, 7). Teste les profils à 500 et 780 PV, puis restaure la première révision. Compare les vues à cadrage constant, contrôle les valeurs côté serveur et documente les refus du rôle GM. Garde les données réelles intactes. Respecte AGENTS.md et ne publie rien.</textarea></details></html>"""
    (out/"index.html").write_text(page,encoding="utf8")
    from bilingual import localize
    localize(out / "index.html")

if __name__=="__main__":
    render(Path(sys.argv[1]))
