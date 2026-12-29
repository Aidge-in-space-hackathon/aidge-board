"""Prépare un modèle entraîné pour la carte : écrit params.bin (poids entiers) et tables.bin (codeur entropique).

usage : python encodeur/outils/exporter.py modele.pt --cible fpga|cpu --sortie build/final [--kodak data/kodak]
        --reference images.bin : écrit aussi reference.bin, les latents attendus pour ces images
"""
import argparse
from pathlib import Path

import numpy as np
import torch

from modele import M, N, Quant, QuantFPGA, calibration, charger
from aidge_in_space.coding import factorized_tables


def octets(a, t):
    return np.ascontiguousarray(np.asarray(a, t)).tobytes()


def lignes(w):
    """Poids (sorties, lignes, 16 entrées) rangés pour le moteur : lignes de 256 octets, deux poids par DSP.

    Le second poids de chaque paire est diminué de 1 quand le premier est négatif : il absorbe la retenue du produit double.
    """
    w = np.asarray(w, np.int32)
    w0, w1 = w[0::2], w[1::2]
    a = np.stack([w0, w1 - (w0 < 0)], -1)
    assert abs(a).max() <= 128
    return octets(a.reshape(w.shape[0] // 16, 8, -1, 16, 2).transpose(0, 2, 1, 3, 4), np.int8)


def params_fpga(q):
    o = octets([0x31304C50, N, M, 0], "<i4")
    b1 = q.b[0].numpy() + 128 * q.sw[0].numpy() * q.qw[0].numpy().sum((1, 2, 3))      # le zéro de l'image vaut -128
    o += octets(q.sw[0], "<f4") + octets(b1, "<f4")
    for l in (1, 2, 3):
        o += octets(q.sw[l], "<f4") + octets(q.b[l], "<f4")
    for l in range(3):
        for v in (q.isx[l], q.gdn[l][0], q.sg[l], 1 / q.sx[l + 1]):
            o += octets(v, "<f4")
    o += b"\0" * (-len(o) % 256)
    c = np.zeros((N, 5, 16))                                      # conv 1 : cinq lignes de 5 pixels RGB, complétées à 16
    c[:, :, :15] = q.qw[0].numpy().transpose(0, 2, 3, 1).reshape(N, 5, 15)
    o += lignes(c)
    for l in range(3):                                            # GDN : mêmes gammas pour l'octet haut et l'octet bas
        g = q.gq[l].numpy().reshape(N, 8, 16)
        o += lignes(np.concatenate([g, g], 1))
    for l in (1, 2, 3):                                           # conv 2 à 4 : dalles de 64 sorties
        k = q.qw[l].numpy().transpose(0, 2, 3, 1).reshape(-1, 200, 16)
        for i in range(0, k.shape[0], 64):
            o += lignes(k[i:i + 64])
    return o


def params_cpu(q):
    o = octets([N, M, 0, 0], "<i4")
    w1 = np.zeros((N, 5, 16), np.int8)
    w1[:, :, :15] = q.qw[0].numpy().transpose(0, 2, 3, 1).reshape(N, 5, 15)
    b1 = q.b[0].numpy() + 128 * q.sw[0].numpy() * q.qw[0].numpy().sum((1, 2, 3))
    o += octets(w1, np.int8) + octets(q.sw[0], "<f4") + octets(b1, "<f4")
    for l in (1, 2, 3):
        o += octets(q.qw[l].numpy().transpose(0, 2, 3, 1), np.int8) + octets(q.sw[l], "<f4") + octets(q.b[l], "<f4")
    for l in range(3):
        o += octets(q.gdn[l][0], "<f4") + octets(q.gdn[l][1], "<f4") + octets(1 / q.sx[l + 1], "<f4")
    return o


def tables(m):
    t = factorized_tables(m.prior)
    o = octets([len(t.lo)], "<i4")
    for lo, c in zip(t.lo, t.cum):
        o += octets([lo, len(c)] + list(c), "<i4")
    return o + octets(m.prior.medians().numpy(), "<f4")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("modele")
    p.add_argument("--cible", choices=("fpga", "cpu"), default="fpga")
    p.add_argument("--kodak", default="data/kodak", help="dossier des images Kodak, pour la calibration")
    p.add_argument("--sortie", default="build/final")
    p.add_argument("--reference", help="images.bin dont on veut les latents attendus")
    a = p.parse_args()
    m, d = charger(a.modele), Path(a.sortie)
    q = (QuantFPGA if a.cible == "fpga" else Quant)(m, calibration(a.kodak))
    d.mkdir(parents=True, exist_ok=True)
    for nom, o in (("params.bin", (params_fpga if a.cible == "fpga" else params_cpu)(q)), ("tables.bin", tables(m))):
        (d / nom).write_bytes(o)
        print(d / nom, len(o), "octets")
    if a.reference:
        x = np.fromfile(a.reference, np.uint8).reshape(-1, 64, 64, 3).transpose(0, 3, 1, 2)
        torch.cat([q(x[i:i + 64]) for i in range(0, len(x), 64)]).numpy().astype("<f4").tofile(d / "reference.bin")
        print(d / "reference.bin", len(x), "images")
