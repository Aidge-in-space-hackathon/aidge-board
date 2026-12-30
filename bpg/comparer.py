"""Débit de BPG à la même qualité que notre encodeur.

BPG se règle par un entier (QP). Le script compresse et décode les images avec plusieurs QP, puis interpole le débit de BPG pour
le PSNR demandé. L'en-tête de 13 octets de chaque fichier BPG n'est pas compté, comme celui de notre format.

usage : python bpg/comparer.py images.bin --psnr 34.789 --bpp 0.9359 [--outils build/bpg_banc]
        --psnr et --bpp : qualité et débit de notre encodeur sur les mêmes images (affichés par encodeur/outils/bilan.py)
Les temps de calcul se mesurent à part, sur la carte, avec banc_arm.
"""

import argparse
import json
import subprocess
import tempfile
from pathlib import Path

import numpy as np

REGLAGES = [(444, 9), (444, 8), (444, 1), (420, 9), (420, 1), (420, 0)]  # (chroma, niveau d'effort)
QP = [26, 28, 29, 30, 31, 32, 33, 35]


def mesure(outils, images, chroma, niveau, qp):
    """(bits par pixel, PSNR moyen) de BPG pour un réglage."""
    with tempfile.TemporaryDirectory() as d:
        s = subprocess.run(
            [outils / "banc_pc", images, f"{d}/s.bpgs", str(qp), str(chroma), str(niveau), "2"],
            check=True, capture_output=True, text=True,
        )
        subprocess.run([outils / "decodeur", f"{d}/s.bpgs", f"{d}/s.rgb"], check=True)
        y = np.fromfile(f"{d}/s.rgb", np.uint8).reshape(-1, 12288).astype(np.float32)
    x = np.fromfile(images, np.uint8).reshape(-1, 12288)
    eqm = np.maximum(((y - x) ** 2).mean(1), 1e-3)  # le plancher évite une division par zéro
    return json.loads(s.stdout.splitlines()[-1])["bpp"] - 13 * 8 / 4096, float((10 * np.log10(255**2 / eqm)).mean())


p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
p.add_argument("images")
p.add_argument("--psnr", type=float, required=True)
p.add_argument("--bpp", type=float, required=True)
p.add_argument("--outils", type=Path, default=Path(__file__).resolve().parents[1] / "build/bpg_banc")
a = p.parse_args()

print(f"notre encodeur : {a.bpp:.3f} bpp à {a.psnr:.2f} dB")
for chroma, niveau in REGLAGES:
    # Du plus grand QP au plus petit, donc par qualité croissante.
    r = np.array([mesure(a.outils, a.images, chroma, niveau, q) for q in reversed(QP)])
    if not r[0, 1] <= a.psnr <= r[-1, 1]:
        print(f"BPG {chroma} niveau {niveau} : {a.psnr} dB hors de la plage mesurée")
        continue
    bpp = np.exp(np.interp(a.psnr, r[:, 1], np.log(r[:, 0])))
    print(f"BPG {chroma} niveau {niveau} : {bpp:.3f} bpp à la même qualité, soit {100 * (a.bpp / bpp - 1):+.1f} % de bits pour nous")
