"""Décode sur PC le fichier produit par la carte et mesure la qualité.

usage : python encodeur/outils/bilan.py modele.pt sortie.ais images.bin [--csv mesures.csv] [--planche avant_apres.png]
"""

import argparse
import struct

import numpy as np
from PIL import Image, ImageDraw, ImageFont

from modele import M, charger  # M : canaux du latent ; modele ajoute aussi aidge_in_space au chemin des imports
from aidge_in_space.coding import factorized_decode, factorized_tables


def lire(chemin):
    """Flux de chaque tuile dans un fichier .ais : "AIS1", nombre de tuiles, longueurs (uint16), flux."""
    d = open(chemin, "rb").read()
    if d[:4] != b"AIS1":
        raise SystemExit(f"{chemin} n'est pas un fichier .ais")
    (n,) = struct.unpack("<I", d[4:8])
    p = 8 + 2 * n + np.concatenate([[0], np.cumsum(np.frombuffer(d, "<u2", n, 8).astype(int))])
    if p[-1] != len(d):
        raise SystemExit(f"{chemin} est incomplet")
    return [d[a:b] for a, b in zip(p, p[1:])], len(d)


def planche(images, decodees, psnr, flux, chemin, colonnes=8):
    """Planche originale / décodée, de la moins bonne à la meilleure qualité.

    psnr et flux donnent le texte sous chaque image ; colonnes : nombre d'images montrées, réparties sur tout le jeu.
    """
    o = np.argsort(psnr)
    o = o[np.linspace(0, len(o) - 1, min(colonnes, len(o))).astype(int)]
    c, g, x0 = 192, 14, 130  # côté d'une vignette, espace entre deux, largeur de la légende de gauche
    im = Image.new("RGB", (x0 + len(o) * (c + g), 2 * (c + g) + 70), "white")
    d = ImageDraw.Draw(im)

    def police(t):
        """Police de t points, ou celle de Pillow si DejaVu n'est pas installée."""
        try:
            return ImageFont.truetype("DejaVuSans.ttf", t)
        except OSError:
            return ImageFont.load_default()

    # Légende de chaque ligne.
    for l, nom in enumerate(("Originale", "Décodée")):
        d.text((g, g + l * (c + g) + c // 2 - 10), nom, fill="#111", font=police(18))
    # Une colonne par image : originale, décodée, puis PSNR et taille.
    for j, i in enumerate(o):
        for l, a in enumerate((images[i], decodees[i])):
            im.paste(Image.fromarray(a).resize((c, c), Image.NEAREST), (x0 + j * (c + g), g + l * (c + g)))
        d.text((x0 + j * (c + g), g + 2 * (c + g)), f"{psnr[i]:.1f} dB", fill="#111", font=police(18))
        d.text(
            (x0 + j * (c + g), g + 2 * (c + g) + 26),
            f"{len(flux[i])} octets, {12288 / len(flux[i]):.0f} fois moins",
            fill="#444",
            font=police(13),
        )
    im.save(chemin)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("modele")
    p.add_argument("fichier")
    p.add_argument("images")
    p.add_argument("--csv")
    p.add_argument("--planche")
    a = p.parse_args()
    m = charger(a.modele)  # le décodeur (g_s) reste en flottant : il tourne au sol, pas sur la carte
    tb = factorized_tables(m.prior)  # mêmes tables que sur la carte
    flux, taille = lire(a.fichier)
    n = len(flux)  # le fichier d'images peut en contenir davantage
    images = np.fromfile(a.images, np.uint8).reshape(-1, 64, 64, 3)[:n]
    # Décodage complet : flux, latents, image flottante bornée à [0, 1], puis octets (y, x, canal).
    dec = np.stack(
        [
            (m.g_s(factorized_decode(m.prior, tb, f, (1, M, 4, 4))).clamp(0, 1) * 255)
            .round()[0]
            .numpy()
            .astype(np.uint8)
            .transpose(1, 2, 0)
            for f in flux
        ]
    )
    # le plancher évite une division par zéro sur une image parfaite
    psnr = 10 * np.log10(255**2 / np.maximum(((dec.astype(float) - images) ** 2).mean((1, 2, 3)), 1e-3))
    # 64*64 = 4096 pixels par image ; en-tête du fichier non compté
    bpp = np.array([len(f) for f in flux]) * 8 / 4096
    print(
        f"{n} images, {bpp.mean():.4f} bpp, {taille} octets avec en-tête, {images.nbytes / taille:.1f} fois plus petit que le RGB brut"
    )
    print(f"PSNR moyen {psnr.mean():.3f} dB, médian {np.median(psnr):.2f}, de {psnr.min():.2f} à {psnr.max():.2f}")
    if a.csv:
        with open(a.csv, "w", encoding="utf-8") as f:
            f.write(
                "image,octets,bpp,psnr\n"
                + "".join(f"{i + 1},{len(x)},{b:.4f},{q:.3f}\n" for i, (x, b, q) in enumerate(zip(flux, bpp, psnr)))
            )
    if a.planche:
        planche(images, dec, psnr, flux, a.planche)
