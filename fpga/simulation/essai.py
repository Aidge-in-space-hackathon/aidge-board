"""Essai du moteur FPGA en simulation, sur toutes les formes de couche de l'encodeur.

Le script tire des poids et des entrées au hasard, prépare la mémoire et les commandes, lance la simulation, puis compare
chaque somme à un calcul fait avec NumPy. Certaines couches n'utilisent que les valeurs extrêmes, pour provoquer les plus grandes
sommes possibles.

usage : essai.py latence alea [graine]   (voir ../simuler.sh ; latence et alea sont décrits dans sim.cpp)
Dernière ligne : TOUT EXACT ou ERREURS.
"""

import numpy as np, subprocess, sys

r = np.random.default_rng(int(sys.argv[3]) if len(sys.argv) > 3 else 1)
B = 0x10000000  # adresse du début de la mémoire simulée
mem = np.zeros(6 << 20, np.uint8)  # 6 Mo
pos = 0  # prochain octet libre
cmds = []  # commandes à envoyer
att = []  # résultats attendus : (nom, position en mémoire, valeurs)


def place(b):
    """Copie b dans la mémoire simulée, sur un multiple de 4096, et renvoie sa position."""
    global pos
    b = np.frombuffer(np.ascontiguousarray(b).tobytes(), np.uint8)
    a = pos
    mem[a : a + len(b)] = b
    pos += (len(b) + 4095) & ~4095
    return a


def poids(W):
    """Range les poids comme le moteur les lit : une ligne de 256 octets par cycle, soit 8 paires de sorties x 16
    entrées.

    W : tableau (sorties, lignes, 16 entrées). Dans chaque paire, le second poids est diminué de 1 si le premier
    est négatif : le
    DSP fait deux produits d'un coup, et le signe du premier poids déborde sur le second.
    """
    w0, w1 = W[0::2], W[1::2]  # premier et second poids de chaque paire
    wm = (w1.astype(int) - (w0 < 0)).astype(np.int8)
    a = np.stack([w0, wm], -1).astype(np.int8)  # 8*np, lignes, 16, 2
    n = W.shape[0] // 16
    return a.reshape(n, 8, -1, 16, 2).transpose(0, 2, 1, 3, 4)  # passe, ligne, paire, c, 2


def cmd(op, src=0, dst=0, raf=0, wb=0, tw=0, th=0, ow=0, oh=0, g=0, k=1, pas=1, bord=0, vide=0, gm=0, np_=0, dpos=0):
    """Ajoute une commande. Les valeurs suivent l'ordre des registres 2 à 12 (voir ../registres.v) ; 4 et 5 ne
    s'écrivent pas.
    """
    cmds.append(
        [
            B + src,
            B + dst,
            0,
            0,
            op,
            raf,
            wb,
            tw | th << 8 | ow << 16 | oh << 24,
            g | k << 8 | pas << 12 | bord << 14 | (vide & 255) << 16 | gm << 24,
            np_ | dpos << 16,
            (tw * g) | (pas * tw * g) << 16,
        ]
    )


def couche(nom, tw, th, g, k, pas, npa, wb=0, gm=0, vide=0, ext=False):
    """Prépare une couche aléatoire et calcule son résultat attendu.

    nom : texte affiché ; tw, th : taille de l'entrée ; g : groupes de 16 canaux ; k, pas : noyau et pas ; npa :
    passes de 16 sorties.
    wb : première ligne de poids ; gm : mode deux octets ; vide : valeur du bord ; ext : seulement des valeurs
    extrêmes.
    """
    global pos
    no = 16 * npa  # canaux de sortie
    W = r.integers(-127, 128, (no, k * k * g, 16))  # poids
    X = r.integers(0 if gm else -127, 128, (th, tw, g, 16))  # entrée ; les octets de y² sont positifs
    # Tout à +127 ou -127 : les sommes atteignent leur maximum.
    if ext:
        W[:] = 127 * np.sign(W + 0.5)
        X[:] = 127 if gm else -127 * np.sign(X + 0.5)
    # Mêmes gammas pour les octets hauts et les octets bas.
    if gm:
        W[:, gm:] = W[:, :gm]
    a = place(poids(W))
    assert poids(W).size % 128 == 0
    cmd(1, a, raf=poids(W).size // 128, wb=wb)  # commande 1 : chargement des poids
    x = place(X.astype(np.int8))
    ow, oh = tw // pas, th // pas
    # Réserve la place du résultat : 4 octets par somme.
    y = pos
    pos += ow * oh * no * 4
    pos = (pos + 4095) & ~4095
    p = 2 if k == 5 else 0  # bord
    # commande 6 : chargement de l'entrée puis calcul
    cmd(6, x, y, X.size // 128, wb, tw, th, ow, oh, g, k, pas, p, vide, gm, npa, no * 4)
    # Référence : même calcul, en entiers de 64 bits, sur l'entrée entourée de son bord.
    Z = np.full((th + 2 * p, tw + 2 * p, g, 16), vide, np.int64)
    Z[p : p + th, p : p + tw] = X
    ref = np.zeros((oh, ow, no), np.int64)
    Wk = W.reshape(no, k, k, g, 16)
    for i in range(oh):
        for j in range(ow):
            v = Z[pas * i : pas * i + k, pas * j : pas * j + k]
            # Mode deux octets : la somme des octets hauts compte 128 fois.
            ref[i, j] = (
                np.einsum("okqgc,kqgc->o", Wk[:, :, :, :gm], v[:, :, :gm]) * 128
                + np.einsum("okqgc,kqgc->o", Wk[:, :, :, gm:], v[:, :, gm:])
                if gm
                else np.einsum("okqgc,kqgc->o", Wk, v)
            )
    att.append((nom, y, ref))


# Les formes utilisées par l'encodeur, réduites pour que la simulation reste rapide.
couche("conv1 (1x1, g5)", 32, 8, 5, 1, 1, 8, wb=900)
couche("gdn1", 32, 4, 16, 1, 1, 8, wb=800, gm=8)
couche("conv2", 16, 16, 8, 5, 2, 4)
couche("conv5x5 vide -128", 8, 8, 1, 5, 2, 2, vide=-128)
couche("conv4", 8, 8, 8, 5, 2, 4, ext=True)
couche("gdn3", 8, 8, 16, 1, 1, 8, gm=8, ext=True)
# Lance la simulation, puis compare la mémoire produite aux résultats attendus.
mem.tofile("mem.bin")
np.array(cmds, "<u4").tofile("cmds.bin")
print(
    subprocess.run(
        ["./obj/Vmoteur_top", "mem.bin", "cmds.bin", "sortie.bin", sys.argv[1], sys.argv[2]],
        capture_output=True,
        text=True,
    ).stdout
)
m = np.fromfile("sortie.bin", np.uint8)
ok = True
for n, y, ref in att:
    z = np.frombuffer(m[y : y + ref.size * 4].tobytes(), "<i4").reshape(ref.shape)
    e = int((z != ref).sum())
    ok &= e == 0
    print(n, "erreurs", e, "sur", ref.size)
print("TOUT EXACT" if ok else "ERREURS")
