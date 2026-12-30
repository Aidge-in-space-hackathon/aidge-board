/* Codage entropique des latents : codeur arithmétique 32 bits identique à aidge_in_space/entropy.py (même flux, bit pour bit).
 * Le fichier qui inclut cet en-tête doit définir M (nombre de canaux du latent) et inclure stdio, stdlib, stdint et math.
 *
 * Principe : un intervalle [low, high] de 32 bits est réduit à chaque symbole, en proportion de sa probabilité. Dès que les
 * deux bornes commencent par le même bit, ce bit est définitif et part dans le flux. Un symbole probable réduit peu
 * l'intervalle, donc coûte peu de bits.
 *
 * tables.bin, écrit par encodeur/outils/exporter.py : M (int32), puis pour chaque canal le premier symbole, le nombre de
 * bornes n et n bornes cumulées sur 16 bits (int32) ; enfin les M médianes (float). */

/* Tables lues par lit_tables, une entrée par canal du latent :
 * t_lo : plus petit symbole de la table ; t_n : nombre de bornes cumulées ; t_cum : bornes cumulées, de 0 à 65536. */
static int32_t *t_lo, *t_n, **t_cum;
static float *t_med; /* médiane du canal, retirée avant l'arrondi */

/* État du codeur pour une tuile. */
typedef struct {
    uint32_t low, high; /* bornes de l'intervalle courant, incluses */
    int attente;        /* bits en attente : leur valeur dépend du prochain bit fixé */
    uint8_t *s;         /* tampon de sortie */
    size_t n;           /* nombre d'octets déjà écrits dans s */
    uint32_t cour;      /* octet en cours de remplissage, bit de poids fort d'abord */
    int nb;             /* nombre de bits déjà placés dans cour */
} codeur;

/* Ajoute un bit b au flux ; l'octet est écrit quand il est complet. */
static inline void bit_(codeur *c, int b)
{
    c->cour = c->cour << 1 | b;
    if (++c->nb == 8) {
        c->s[c->n++] = c->cour;
        c->cour = 0;
        c->nb = 0;
    }
}

/* Code un symbole qui occupe la part [a, b) d'un total de 2^pr.
 * a, b : bornes cumulées du symbole ; pr : précision des tables, 16 bits pour un symbole, 1 pour un bit brut. */
static inline void code_(codeur *c, uint32_t a, uint32_t b, int pr)
{
    /* largeur de l'intervalle ; sur 64 bits, car elle peut valoir 2^32 */
    uint64_t r = (uint64_t)c->high - c->low + 1;
    uint32_t l = c->low; /* ancienne borne basse, encore utile après la mise à jour de high */
    /* Nouvel intervalle : la part [a, b) de l'ancien. */
    c->high = l + (uint32_t)((r * b) >> pr) - 1;
    c->low = l + (uint32_t)((r * a) >> pr);
    /* Même premier bit pour low et high : il est définitif, on l'écrit et on décale. */
    while (!((c->low ^ c->high) >> 31)) {
        int k = c->low >> 31;
        /* Les bits en attente valent tous l'inverse de celui qui vient d'être fixé. */
        bit_(c, k);
        for (; c->attente; c->attente--)
            bit_(c, !k);
        c->low <<= 1;
        c->high = c->high << 1 | 1; /* high se complète par des 1, low par des 0 */
    }
    /* Débordement proche (low = 01..., high = 10...) : l'intervalle entoure le milieu sans fixer de bit. On retire
     * le deuxième bit des deux bornes et on retient qu'un bit reste à écrire. */
    while (c->low & ~c->high & 0x40000000u) {
        c->attente++;
        c->low = (c->low << 1) ^ 0x80000000u;
        c->high = ((c->high ^ 0x80000000u) << 1) | 0x80000001u;
    }
}

/* Code les latents d'une tuile.
 * z : M*16 valeurs rangées (canal, y, x) sur une grille de 4x4 ; sortie : tampon assez grand (2048 octets suffisent en pratique).
 * Renvoie le nombre d'octets écrits. */
static size_t code_tuile(const float *z, uint8_t *sortie)
{
    codeur c = {0, 0xFFFFFFFFu, 0, sortie, 0, 0, 0}; /* intervalle de départ complet */
    int o, i, b;
    for (o = 0; o < M; o++)
        for (i = 0; i < 16; i++) {
            /* v : latent entier une fois la médiane retirée ; s : rang dans la table ; e : rang du symbole
             * d'échappement, le dernier. */
            int v = (int)lrintf(*z++ - t_med[o]), s = v - t_lo[o], e = t_n[o] - 2;
            const int32_t *q = t_cum[o];
            if (s >= 0 && s < e) /* cas courant : la valeur est dans la table */
                code_(&c, q[s], q[s + 1], 16);
            /* Valeur hors table : on code l'échappement, puis la valeur sur 20 bits bruts. */
            else {
                /* signe replié : 0, -1, 1, -2, 2... donnent 0, 1, 2, 3, 4... */
                uint32_t y = v >= 0 ? 2 * v : -2 * v - 1;
                code_(&c, q[e], q[e + 1], 16);
                for (b = 19; b >= 0; b--)
                    code_(&c, y >> b & 1, (y >> b & 1) + 1, 1); /* bit équiprobable : part [0, 1) ou [1, 2) sur 2 */
            }
        }
    /* Fin du flux : un bit à 1 désigne un point de l'intervalle, puis des 0 complètent le dernier octet. Le
     * décodeur lit des 0 au-delà. */
    bit_(&c, 1);
    while (c.nb)
        bit_(&c, 0);
    return c.n;
}

/* Lit tables.bin et remplit t_lo, t_n, t_cum et t_med. Arrête le programme (code 2) si le fichier ne convient pas. */
static void lit_tables(const char *nom)
{
    FILE *f = fopen(nom, "rb");
    int32_t m, h[2]; /* m : nombre de canaux lu ; h : premier symbole et nombre de bornes d'un canal */
    int i;
    if (!f || fread(&m, 4, 1, f) != 1 || m != M) { /* des tables faites pour un autre modèle sont refusées */
        fprintf(stderr, "%s illisible\n", nom);
        exit(2);
    }
    t_lo = malloc(4 * M);
    t_n = malloc(4 * M);
    t_cum = malloc(M * sizeof *t_cum);
    t_med = malloc(4 * M);
    for (i = 0; i < M; i++) {
        if (fread(h, 4, 2, f) != 2)
            exit(2);
        t_lo[i] = h[0];
        t_n[i] = h[1];
        t_cum[i] = malloc(4 * h[1]);
        if (fread(t_cum[i], 4, h[1], f) != (size_t)h[1])
            exit(2);
    }
    if (fread(t_med, 4, M, f) != M)
        exit(2);
    fclose(f);
}
