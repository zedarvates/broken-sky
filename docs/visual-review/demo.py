"""Replay a historical example from the supplied README media."""
import sys
import tempfile
from pathlib import Path
from PIL import Image
from review import build

with tempfile.TemporaryDirectory() as tmp:
    paths = [Path(tmp) / f"{n}.png" for n in (72, 90)]
    with Image.open(Path(sys.argv[1]) / "docs/media/readme/road.webp") as source:
        for index, path in zip((72, 90), paths):
            source.seek(index)
            source.convert("RGB").save(path)
    build(*paths, Path("example"), ["12.6B tokens · image 72", "49.5B tokens · image 90"],
          "La route à cheval · archives du README",
          "La nouvelle rangée d’arbres encadre la route et masque une partie de l’horizon. "
          "Vérifier en mouvement si le prochain repère reste visible. Source : docs/media/readme/road.webp "
          "(indices à partir de zéro). Le cavalier et le cadrage diffèrent. "
          "Exemple historique, sans mesure de la branche Odycer.")
