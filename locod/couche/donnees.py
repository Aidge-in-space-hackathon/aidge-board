"""Données d'essai aléatoires pour couche.h. À lancer dans le dossier de l'essai, avant essai_couche.sh.

Écrit pw0..pw3.bin (chargement des poids, en quatre fois), px0 et px1.bin (calcul de chaque couche), ref0 et ref1.bin (résultats
attendus). Chaque fichier p*.bin est le contenu exact de la structure p_t.
usage : donnees.py sorties_en_parallele   (même valeur que pour gen.py)
"""

import numpy as np, sys

P = int(sys.argv[1])  # sorties calculées en parallèle
G = 64 // P  # passes nécessaires pour 64 sorties
r = np.random.default_rng(1)  # tirage reproductible
W = r.integers(-127, 128, (2, 64, 64, 25)).astype(np.int8)  # couche, sortie, entrée, k


def mots_poids(W):
    """Poids en mots de 32 bits (4 octets), dans l'ordre où couche.h les distribue à ses mémoires."""
    # adresse j = couche*4G*25 + pair*100 + g*25 + k ; dans chaque adresse : sortie o puis banque q de 4 octets
    a = W.reshape(2, G, P, 4, 16, 25).transpose(0, 1, 3, 5, 2, 4)  # couche,pair,g,k,o,c16
    return np.ascontiguousarray(a).view(np.uint8).reshape(-1).view("<i4")


def mots_x(x):
    """Entrée (64, T, T) en mots de 32 bits : groupe de 16 canaux, puis y, x et canal."""
    return (
        np.ascontiguousarray(x.reshape(4, 16, *x.shape[1:]).transpose(0, 2, 3, 1))
        .view(np.uint8)
        .reshape(-1)
        .view("<i4")
    )


def conv(x, w, dec):
    """Résultat attendu : convolution 5x5 pas 2, arrondi, décalage de dec bits, saturation sur 16 bits."""
    T = x.shape[1]  # côté de l'entrée
    q = np.zeros((64, T + 4, T + 4), np.int64)  # entrée entourée d'un bord de 2
    q[:, 2:-2, 2:-2] = x
    y = np.zeros((T // 2, T // 2, 64), np.int64)
    for i in range(T // 2):
        for j in range(T // 2):
            y[i, j] = np.einsum(
                "oik,ik->o", w.astype(np.int64), q[:, 2 * i : 2 * i + 5, 2 * j : 2 * j + 5].reshape(64, 25)
            )
    return np.clip((y + ((1 << dec) >> 1)) >> dec, -32768, 32767).astype("<i2")


if __name__ == "__main__":
    m = mots_poids(W)
    print("mots de poids", m.size)

    def ecrit(n, h, d):
        """Écrit une structure p_t : 4 mots d'en-tête h, puis les données d, complétées par des zéros."""
        b = np.zeros(4 + 16384, "<i4")
        b[:4] = h
        b[4 : 4 + len(d)] = d
        b.tofile(n)

    # Mode 1 : chargement des poids par paquets de 16384 mots.
    for i in range(0, m.size, 16384):
        c = m[i : i + 16384]
        ecrit(f"pw{i//16384}.bin", [1, len(c), i, 0], c)
    # Mode 2 : calcul de chaque couche, avec un décalage de 6 bits.
    for l, T in ((0, 32), (1, 16)):
        x = r.integers(-127, 128, (64, T, T)).astype(np.int8)
        ecrit(f"px{l}.bin", [2, l, 6, 0], mots_x(x))
        conv(x, W[l], 6).tofile(f"ref{l}.bin")
