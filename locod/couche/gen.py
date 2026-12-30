"""Écrit couche.h (format LoCod) : convolution INT8 5x5 pas 2, 64 canaux vers 64, deux couches de poids gardées dans le FPGA.

Bambu ne met en parallèle que ce qui est écrit séparément. Le script déroule donc le code : une fonction de produit scalaire de
16 termes, exécutée en pipeline, pour chaque sortie calculée en parallèle, et une mémoire par groupe de 4 canaux.
usage : gen.py sorties_en_parallele
"""

import sys

P = int(sys.argv[1])  # sorties calculées en parallèle
G = 64 // P  # passes nécessaires pour 64 sorties
S = 36  # côté de l'entrée avec son bord (32 + 4)
L = []  # lignes de code produites
A = L.append  # A(texte) ajoute une ligne
A(f"""/* Généré par gen.py : convolution INT8 5x5, pas 2, 64 canaux vers 64, {P} sorties x 16 entrées par cycle.
 * mode 1 : charge h[1] mots de poids à partir du mot h[2]. mode 2 : calcule la couche h[1] (0 : 32x32 vers 16x16, 1 : 16x16
 * vers 8x8), sortie = (somme + arrondi) >> h[2], saturée sur 16 bits. Les poids restent en BRAM entre deux appels. */
#define NMOTS 16384
struct p_t {{ int h[4]; int d[NMOTS]; }};
struct r_t {{ int y[16*16*32]; }};""")
# Une fonction par sortie parallèle : 16 produits de 8 bits, additionnés en arbre. "noinline" en fait un bloc à part.
for o in range(P):
    A(
        f"static int __attribute__((noinline)) ps{o}(int e0, int e1, int e2, int e3, int w0, int w1, int w2, int w3)\n{{"
    )
    # e et w contiennent chacun 4 valeurs de 8 bits
    t = [f"(signed char)(e{q} >> {8*k})*(signed char)(w{q} >> {8*k})" for q in range(4) for k in range(4)]
    while len(t) > 1:  # additions deux à deux : arbre de profondeur 4
        t = [f"({t[i]} + {t[i+1]})" for i in range(0, len(t), 2)]
    A(f"\treturn {t[0]};\n}}")
# Fonction accélérée. "static" garde les mémoires d'un appel à l'autre : 4 pour l'entrée, 4 par sortie parallèle.
A("void couche(struct p_t *param, struct r_t *result)\n{")
A("\t" + " ".join(f"static int x{q}[{4*S*S}];" for q in range(4)))
for o in range(P):
    A("\t" + " ".join(f"static int w{o}_{q}[{2*4*G*25}];" for q in range(4)))
# Variables, puis mode 1 : chaque mot de poids va dans la mémoire et la case données par son rang.
A("\tint mode = param->h[0], a1 = param->h[1], dec = param->h[2], i, j, n, v, g, y, z, T, arr;")
A(
    f"\tif (mode == 1) {{\n\t\tfor (i = 0; i < a1; i++) {{\n\t\t\tv = param->d[i]; j = (dec + i) >> {2+P.bit_length()-1}; n = (dec + i) & {4*P-1};"
)
A("\t\t\tswitch (n) {")
for o in range(P):
    A("\t\t\t" + " ".join(f"case {o*4+q}: w{o}_{q}[j] = v; break;" for q in range(4)))
A("\t\t\t}\n\t\t}\n\t} else {")
# Mode 2 : copie l'entrée dans les mémoires, entourée d'un bord de zéros.
A(f"""\t\tT = a1 ? 16 : 32; n = 0; arr = (1 << dec) >> 1;
\t\tfor (g = 0; g < 4; g++) for (y = 0; y < T; y++) {{
\t\t\tj = g*{S*S} + (y + 2)*{S} + 2;
\t\t\tfor (z = 0; z < T; z++) {{""")
A("\t\t\t\t" + " ".join(f"x{q}[j] = param->d[n+{q}];" for q in range(4)))
A("\t\t\t\tn += 4; j++;\n\t\t\t}")
A("\t\t\t" + " ".join(f"x{q}[j] = 0; x{q}[j+1] = 0;" for q in range(4)) + "\n\t\t}")
A(
    f"\t\tfor (g = 0; g < 4; g++) for (y = T + 2; y < T + 4; y++) for (z = 0; z < T + 4; z++) {{\n\t\t\tj = g*{S*S} + y*{S} + z;\n\t\t\t"
    + " ".join(f"x{q}[j] = 0;" for q in range(4))
    + "\n\t\t}"
)
A(
    # Boucles de calcul : position de sortie (y, z), passe i, puis 4 groupes de 16 canaux d'entrée.
    f"""\t\tn = 0;
\t\tfor (y = 0; y < T; y += 2) for (z = 0; z < T; z += 2) for (i = 0; i < {G}; i++) {{
\t\t\tint """
    + ", ".join(f"s{o} = arr" for o in range(P))
    + f""";
\t\t\tint a = y*{S} + z, b = a1*{4*G*25} + i*100;
\t\t\tfor (g = 0; g < 4; g++) {{"""
)
# Les 25 points du noyau, déroulés : une lecture et P produits scalaires chacun.
for k in range(25):
    ky, kx = divmod(k, 5)
    of = ky * S + kx  # décalage du point dans l'entrée bordée
    A("\t\t\t\t{ int " + ", ".join(f"e{q} = x{q}[a+{of}]" for q in range(4)) + ";")
    for o in range(P):
        A(f"\t\t\t\ts{o} += ps{o}(e0, e1, e2, e3, " + ", ".join(f"w{o}_{q}[b+{k}]" for q in range(4)) + ");")
    A("\t\t\t\t}")
A(f"\t\t\t\ta += {S*S}; b += 25;\n\t\t\t}}")
for o in range(P):
    # Arrondi, décalage et saturation sur 16 bits.
    A(f"\t\t\ts{o} >>= dec; s{o} = s{o} > 32767 ? 32767 : s{o} < -32768 ? -32768 : s{o};")
# Deux sorties de 16 bits par mot de résultat.
for q in range(P // 2):
    A(f"\t\t\tresult->y[n+{q}] = (s{2*q} & 0xffff) | (s{2*q+1} << 16);")
A(f"\t\t\tn += {P//2};\n\t\t}}\n\t}}\n}}")
open("couche.h", "w").write("\n".join(L) + "\n")
