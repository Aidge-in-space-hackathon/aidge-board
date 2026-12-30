"""Rassemble des images en tuiles RGB 64x64 pour la carte.  usage : python encodeur/outils/images.py dossier images.bin

Les images plus grandes sont découpées ; les bords qui ne remplissent pas une tuile sont ignorés.
"""

import sys
from pathlib import Path

import numpy as np
from PIL import Image


def decouper(f):
    """Tuiles RGB 64x64 du fichier image f, tableau (n, 64, 64, 3) d'octets."""
    a = np.asarray(Image.open(f).convert("RGB"))
    h, w = a.shape[0] // 64, a.shape[1] // 64  # nombre de tuiles entières en hauteur et en largeur
    return a[: h * 64, : w * 64].reshape(h, 64, w, 64, 3).transpose(0, 2, 1, 3, 4).reshape(-1, 64, 64, 3)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    fichiers = sorted(p for p in Path(sys.argv[1]).iterdir() if p.suffix.lower() in (".png", ".jpg", ".jpeg"))
    t = [decouper(f) for f in fichiers]  # dans l'ordre alphabétique des noms de fichiers
    if not sum(map(len, t)):
        raise SystemExit("Aucune tuile 64x64 dans ce dossier.")
    np.concatenate(t).tofile(sys.argv[2])  # octets bruts (y, x, canal), le format lu par les encodeurs
    print(f"{len(fichiers)} images, {sum(map(len, t))} tuiles -> {sys.argv[2]}")
