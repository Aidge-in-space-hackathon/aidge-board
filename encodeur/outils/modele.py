"""Chargement du modèle, quantification en entiers et mesure de la qualité.

Le paquet aidge_in_space (dépôt AIDGE-IN-SPACE) fournit l'architecture et le codeur entropique. Il est cherché dans le
dossier donné par la variable AIDGE_IN_SPACE, puis à côté de ce dépôt.
"""

import glob
import os
import sys
from pathlib import Path

import numpy as np
import torch
import torch.nn.functional as F
from PIL import Image

RACINE = Path(__file__).resolve().parents[2]  # racine du dépôt aidge-board
# Rend le paquet aidge_in_space importable, d'où qu'on lance le script.
for _d in (os.environ.get("AIDGE_IN_SPACE"), RACINE.parent / "AIDGE-IN-SPACE"):
    if _d and (Path(_d) / "aidge_in_space").is_dir():
        sys.path.insert(0, str(_d))
        break
try:
    from aidge_in_space import nn as mn
except ImportError:
    raise SystemExit(
        "Paquet aidge_in_space introuvable : cloner AIDGE-IN-SPACE à côté de ce dépôt, ou définir AIDGE_IN_SPACE."
    )

torch.set_grad_enabled(False)  # aucun entraînement ici : économise mémoire et temps
N, M = 128, 192  # canaux internes et canaux du latent
Y2_MAX = 16383  # y² des GDN sur 14 bits (deux octets de 7 bits)


def charger(chemin):
    """Modèle bmshj2018 factorisé N=128, M=192 à partir d'un checkpoint d'aidge-train."""
    c = torch.load(chemin, map_location="cpu", weights_only=False)
    return mn.load_compatible(mn.FactorizedPrior2018(N, M), c.get("state_dict", c))


def tuiles(fichiers):
    """Images découpées en tuiles RGB 64x64, tableau (n, 3, 64, 64) d'octets."""
    r = []  # tuiles de chaque image
    for f in fichiers:
        a = np.asarray(Image.open(f).convert("RGB"))
        # les bords qui ne remplissent pas une tuile sont ignorés
        h, w = a.shape[0] // 64 * 64, a.shape[1] // 64 * 64
        r.append(a[:h, :w].reshape(h // 64, 64, w // 64, 64, 3).transpose(0, 2, 4, 1, 3).reshape(-1, 3, 64, 64))
    return np.concatenate(r)


def calibration(dossier, n=8):
    """Tuiles de calibration : les n premières images Kodak."""
    f = sorted(glob.glob(os.path.join(dossier, "*.png")))[:n]
    if len(f) < n:
        raise SystemExit(f"{n} images Kodak attendues dans {dossier}, {len(f)} trouvées.")
    return tuiles(f)


def par_canal(v):
    """Vecteur de canaux prêt à multiplier un tenseur (canal, y, x)."""
    return v[:, None, None]


class Quant:
    """Convolutions INT8 (échelle par canal d'entrée et de sortie), GDN en flottant : version processeur."""

    def __init__(self, m, cal):
        """Quantifie le modèle m. cal : tuiles de calibration (octets), qui fixent les échelles des activations."""
        g = m.g_a  # encodeur : convolutions aux rangs pairs, GDN aux rangs impairs
        self.convs = [g[0], g[2], g[4], g[6]]
        # beta et gamma de chaque GDN
        self.gdn = [tuple(p.detach() for p in g[k].effective_params()) for k in (1, 3, 5)]
        self.w = [c.weight.detach() for c in self.convs]  # poids flottants
        self.b = [c.bias.detach() for c in self.convs]  # biais, gardés en flottant
        x = torch.tensor(cal).float() / 255
        self.sx = [None]  # échelle de l'entrée de chaque convolution
        for l in range(4):
            # Le plus grand module de chaque canal sur la calibration devient 127.
            if l:
                self.sx.append(x.abs().transpose(0, 1).reshape(N, -1).max(1).values.clamp(min=1e-3) / 127)
            if l < 3:  # entrée de l'étage suivant, calculée en flottant
                x = self.gdn_flottant(l, F.conv2d(x, self.w[l], self.b[l], stride=2, padding=2))
        self.qw, self.sw = [], []  # poids entiers et échelle de sortie
        for l in range(4):
            # poids ramenés aux entrées entières (l'image est en 0 à 255)
            e = self.w[l] * (1 / 255 if l == 0 else self.sx[l][None, :, None, None])
            # échelle de chaque sortie : son plus grand poids devient 127
            p = e.abs().amax((1, 2, 3)).clamp(min=1e-9) / 127
            self.sw.append(p)
            self.qw.append(torch.round(e / p[:, None, None, None]).clamp(-127, 127))

    def gdn_flottant(self, l, y):
        """GDN d'étage l en flottant : y / racine(beta + somme des gamma*y²)."""
        beta, gamma = self.gdn[l]
        return y / torch.sqrt(par_canal(beta) + torch.einsum("oi,bihw->bohw", gamma, y * y))

    def lineaire(self, l, x):
        """Convolution entière, remise à l'échelle réelle."""
        return F.conv2d(x, self.qw[l], stride=2, padding=2) * par_canal(self.sw[l]) + par_canal(self.b[l])

    def etage(self, l, x):
        """Convolution l puis GDN et arrondi sur 8 bits ; la dernière convolution rend les latents."""
        y = self.lineaire(l, x)
        return y if l == 3 else torch.round(self.gdn_flottant(l, y) / par_canal(self.sx[l + 1])).clamp(-127, 127)

    def __call__(self, images):
        """Latents, avant arrondi, d'images en octets (n, 3, 64, 64)."""
        x = torch.tensor(images).float()
        for l in range(4):
            x = self.etage(l, x)
        return x


class QuantFPGA(Quant):
    """Comme Quant, avec la somme des GDN en entiers (y² sur 14 bits, gamma sur 8 bits) et les biais corrigés."""

    def __init__(self, m, cal):
        """Comme Quant, puis fixe les échelles de la somme entière des GDN et corrige les biais."""
        super().__init__(m, cal)
        x = torch.tensor(cal).float()
        self.isx, self.sg, self.gq = [], [], []  # inverse du pas de y², pas de la somme, gamma entiers
        for l in range(3):
            y = self.lineaire(l, x)
            # pas de y² : le plus grand carré de chaque canal devient 16383
            sy = (y * y).transpose(0, 1).reshape(N, -1).max(1).values.clamp(min=1e-6) / Y2_MAX
            e = self.gdn[l][1] * sy[None, :]  # gamma ramené à y² entier
            # échelle de chaque sortie : son plus grand gamma devient 127
            sg = e.abs().max(1).values.clamp(min=1e-12) / 127
            self.isx.append(1 / sy)
            self.sg.append(sg)
            self.gq.append(torch.round(e / sg[:, None]))
            x = super().etage(l, x)  # l'étage suivant se calibre sur la sortie de celui-ci
        self._corriger_biais(cal)

    def _corriger_biais(self, cal):
        """Retire le décalage moyen par canal que l'arrondi introduit, convolution par convolution."""
        x = torch.tensor(cal).float()
        f = x / 255  # même entrée pour le modèle flottant et pour l'entier
        for l in range(4):
            b0 = self.convs[l].bias.detach()
            yf = F.conv2d(f, self.w[l], stride=2, padding=2)  # sortie flottante, sans biais
            # sortie entière remise à l'échelle, sans biais
            yq = F.conv2d(x, self.qw[l], stride=2, padding=2) * par_canal(self.sw[l])
            self.b[l] = b0 + (yf - yq).mean((0, 2, 3))  # le biais absorbe l'écart moyen de chaque canal
            if l < 3:
                f = self.gdn_flottant(l, yf + par_canal(b0))
                x = self.etage(l, x)

    def etage(self, l, x):
        """Étage l comme sur la carte : y² sur 14 bits, somme entière, puis division et arrondi sur 8 bits."""
        y = self.lineaire(l, x)
        if l == 3:
            return y
        # même arrondi que carre dans encodeur_fpga.c
        u = torch.floor(y * y * par_canal(self.isx[l]) + 0.5).clamp(0, Y2_MAX)
        # en double : la somme entière reste exacte
        s = torch.einsum("oi,bihw->bohw", self.gq[l].double(), u.double()).float()
        z = par_canal(self.gdn[l][0]) + par_canal(self.sg[l]) * s  # beta + Z*sg
        return torch.round(y / torch.sqrt(z) * par_canal(1 / self.sx[l + 1])).clamp(-127, 127)
