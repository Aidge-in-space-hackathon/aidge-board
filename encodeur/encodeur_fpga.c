/* Encodeur complet sur PYNQ-Z2 : le FPGA calcule les convolutions et les sommes des GDN (fpga/moteur.v), le processeur fait le
 * reste sur ses deux cœurs, en parallèle.
 *
 * Chemin d'une image 64x64 (l'étage l va de 0 à 2) :
 *   processeur  prepare   pixels rangés en fenêtres 5x5
 *   FPGA        conv 1    sommes entières S, sur 32 bits
 *   processeur  carre     y = S*échelle + biais, puis y² sur 14 bits           \
 *   FPGA        GDN       Z = somme des gamma * y²                              } trois fois
 *   processeur  divise    y / racine(beta + Z), arrondi sur 8 bits              /
 *   FPGA        conv l+2  sommes entières de la convolution suivante
 *   processeur  code      latents, puis flux binaire (codage.h)
 *
 * Le FPGA lit et écrit par le port ACP, cohérent avec les caches du processeur : aucune copie ni vidage de cache.
 * Plusieurs lots d'images avancent en même temps, pour que le FPGA et les deux cœurs aient toujours du travail.
 *
 * usage : encodeur_fpga params.bin tables.bin images.bin sortie.ais [coeurs] [images par lot] [lots] [latents.bin|-] [passages]
 * images.bin : tuiles RGB 64x64 en octets (y, x, canal). sortie.ais : "AIS1", nombre de tuiles, longueurs (uint16), flux.
 * MHZ=90.9 dans l'environnement : fréquence du FPGA, pour estimer les attentes. -DEMUL : moteur simulé en C, sans carte.
 * Dernière ligne affichée : JSON des mesures.
 * Codes de sortie : 1 arguments, 2 fichier d'entrée, 3 écriture, 5 mémoire, 6 FPGA non configuré, 7 moteur bloqué, 8 flux trop
 * long, 9 allocation. */
#define _GNU_SOURCE /* donne accès à MAP_ANONYMOUS, MAP_NORESERVE et madvise */
#include <arm_neon.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#define M 192 /* canaux du latent */
#define N 128 /* canaux des trois premières convolutions */
#include "codage.h"
#define KO    1024u
#define T_IN  (256 * KO)       /* par tuile : entrée du FPGA, 256 Ko (y² sur deux octets : 32*32*128*2) */
#define T_S   (512 * KO)       /* par tuile : un tableau de sommes de 32 bits, 512 Ko (32*32*128*4) */
#define TUILE (T_IN + 2 * T_S) /* mémoire d'une tuile : entrée du FPGA, puis S, puis Z */
#define MAXL  16               /* nombre maximal de tuiles par lot */
#define MAXB  6                /* nombre maximal de lots en cours */
/* Horloge en millisecondes, insensible aux changements d'heure. */
static double ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* Temps de processeur consommé par tous les fils du programme, en millisecondes (utilisateur + système). */
static double cpu_ms(void)
{
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    return (r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1e3 + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e3;
}

/* Réserve n octets mis à zéro, alignés sur une ligne de cache (64 octets). */
static void *alloue(size_t n)
{
    void *p;
    if (posix_memalign(&p, 64, n))
        exit(9);
    memset(p, 0, n);
    return p;
}

/* Paramètres du modèle, un tableau par étage, une valeur par canal (écrits par exporter.py, fonction
 * params_fpga) :
 * sw, b : échelle et biais de sortie des quatre convolutions, y = S*sw + b.
 * isx : inverse du pas de y² sur 14 bits. beta, sg : z = beta + Z*sg, le dénominateur de la GDN avant la racine.
 * inv : inverse du pas de l'entrée 8 bits de la convolution suivante. */
static float *sw[4], *b[4], *isx[3], *beta[3], *sg[3], *inv[3];
static uint8_t *zone;          /* mémoire partagée avec le FPGA, vue d'un seul tenant par le programme */
static volatile uint32_t *reg; /* registres du moteur ; volatile : chaque accès doit avoir lieu */
static const uint8_t *tuiles;  /* images d'entrée, 12288 octets chacune */
static long T;                 /* nombre total de tuiles */
static uint16_t *lg;           /* longueur du flux de chaque tuile, en octets */
static uint8_t *flux;          /* flux des tuiles, un emplacement de 2048 octets chacune */
static float *lat;             /* latents avant arrondi, gardés seulement si un fichier est demandé */

/* --- Mémoire physique ---
 * Le FPGA ne connaît que les adresses physiques, et un transfert doit rester dans un bloc contigu. Linux ne garantit pas de grand
 * bloc contigu à un programme : on réserve donc un bloc par tuile et un pour les poids, puis /dev/mem les présente à la suite dans
 * `zone`, avec le cache actif. Tout le programme désigne la mémoire par un décalage dans `zone`. */
static uint32_t phys_bloc[MAXL * MAXB + 1]; /* adresse physique de chaque bloc ; le dernier est celui des poids */
static size_t zpoids;                       /* décalage des poids dans zone, juste après les tuiles */

/* Adresse physique qui correspond au décalage o dans zone. */
static uint32_t phys(size_t o)
{
    size_t i = o < zpoids ? o / TUILE : zpoids / TUILE; /* numéro du bloc */
    return phys_bloc[i] + (uint32_t)(o - i * TUILE);
}
#ifndef EMUL
/* Compare deux entiers de 64 bits, pour qsort. */
static int cmp64(const void *a, const void *c)
{
    uint64_t x = *(uint64_t *)a, y = *(uint64_t *)c;
    return x < y ? -1 : x > y;
}

/* Cherche nb blocs de TUILE octets et un bloc de tpoids octets, chacun contigu en mémoire physique, et les place dans zone.
 * Méthode : occuper beaucoup de pages, lire leur adresse physique dans /proc/self/pagemap, les trier, garder les suites
 * assez longues et rendre les autres. fd : /dev/mem ouvert. Renvoie 0 si tout est trouvé, sinon le nombre de blocs manquants. */
static int reserve(int nb, size_t tpoids, int fd)
{
    /* pg : taille d'une page ; max : 300 Mo explorés au plus ; n : pages correspondantes */
    const size_t pg = 4096, max = 300u << 20, n = max / pg;
    size_t i, j, m = 0, r; /* m : nombre de pages réellement occupées */
    /* b_ : prochain bloc à placer, du dernier (les poids) au premier */
    int pm = open("/proc/self/pagemap", O_RDONLY), b_ = nb;
    /* zone d'exploration */
    uint8_t *a = mmap(NULL, max, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    uint64_t *e = malloc(n * 16);  /* couples (numéro de page physique, rang de la page dans a) */
    uint8_t *garde = calloc(n, 1); /* 1 si la page fait partie d'un bloc retenu */
    if (pm < 0 || a == MAP_FAILED || !e || !garde) {
        perror("memoire");
        exit(5);
    }
    /* Occupe les pages une à une : écrire dedans oblige Linux à fournir de la mémoire réelle. */
    for (i = 0; i < n; i++) {
        if (!(i & 1023)) { /* toutes les 4 Mo, vérifie qu'il reste de la mémoire au système */
            long libre = 0;
            char l[96];
            FILE *f = fopen("/proc/meminfo", "r");
            while (f && fgets(l, sizeof l, f))
                if (sscanf(l, "MemAvailable: %ld", &libre) == 1)
                    break;
            if (f)
                fclose(f);
            if (libre < 60000) /* garde environ 60 Mo libres */
                break;
        }
        a[i * pg] = 1; /* premier accès : la page est attribuée */
        m = i + 1;
    }
    /* Relève l'adresse physique de chaque page. */
    for (i = 0; i < m; i++) {
        uint64_t v;
        if (pread(pm, &v, 8, ((uintptr_t)(a + i * pg) / pg) * 8) != 8) /* 8 octets par page virtuelle */
            exit(5);
        e[2 * i] = v & ((1ull << 55) - 1); /* les 55 bits bas donnent le numéro de page physique */
        e[2 * i + 1] = i;
    }
    qsort(e, m, 16, cmp64);                /* range les pages par adresse physique */
    for (i = 0; i < m && b_ >= 0; i = j) { /* parcourt les suites de pages consécutives [i, j) */
        for (j = i + 1; j < m && e[2 * j] == e[2 * j - 2] + 1; j++)
            ;
        /* Découpe la suite en autant de blocs que possible : celui des poids d'abord, puis les tuiles. Un numéro
         * de page nul signifie que le programme n'a pas les droits. */
        while (b_ >= 0 && e[2 * i]) {
            size_t np = (b_ == nb ? tpoids + pg - 1 : TUILE) / pg; /* pages nécessaires au bloc */
            if (j - i < np)
                break; /* suite trop courte */
            phys_bloc[b_] = e[2 * i] * pg;
            /* Ces pages devront rester occupées. */
            for (r = 0; r < np; r++)
                garde[e[2 * (i + r) + 1]] = 1;
            /* Présente ce bloc physique à sa place dans zone. Sans O_SYNC sur fd, le cache reste actif. */
            if (mmap(zone + (size_t)b_ * TUILE, np * pg, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd,
                     phys_bloc[b_]) == MAP_FAILED) {
                perror("/dev/mem");
                exit(5);
            }
            i += np;
            b_--;
        }
    }
    if (b_ >= 0) { /* échec : tout est rendu, l'appelant réessaiera */
        munmap(a, max);
        free(e);
        free(garde);
        close(pm);
        return b_ + 1;
    }
    /* Verrouille les pages retenues : elles restent en mémoire tant que le programme tourne. Les autres sont
     * rendues. */
    for (i = 0; i < m; i++)
        if (garde[i]) {
            if (mlock(a + i * pg, pg))
                perror("mlock");
        } else
            madvise(a + i * pg, pg, MADV_DONTNEED);
    /* Dernier contrôle : aucune page retenue n'a changé d'adresse entre la recherche et le verrouillage. */
    for (i = 0; i < m; i++) {
        uint64_t v, w;
        if (pread(pm, &v, 8, ((uintptr_t)(a + e[2 * i + 1] * pg) / pg) * 8) != 8)
            exit(5);
        w = v & ((1ull << 55) - 1);
        if (garde[e[2 * i + 1]] && w != e[2 * i]) {
            fprintf(stderr, "page deplacee\n");
            exit(5);
        }
    }
    free(e);
    free(garde);
    close(pm);
    return 0;
}
#endif
/* Prépare la mémoire partagée et l'accès aux registres du moteur. nb : nombre de tuiles ; tpoids : taille des
 * poids en octets. */
static void ouvre(int nb, size_t tpoids)
{
    size_t t = (size_t)nb * TUILE + ((tpoids + 4095) & ~4095u); /* taille totale, poids arrondis à la page */
    int i;
    zpoids = (size_t)nb * TUILE;

/* Émulation : mémoire ordinaire et adresses physiques fictives. */
#ifdef EMUL
    zone = alloue(t);
    for (i = 0; i <= nb; i++)
        phys_bloc[i] = 0x10000000 + i * TUILE;
    static uint32_t fr[16]; /* registres fictifs */
    reg = fr;
#else
    /* fr : registres, sans cache ; man : blocs manquants */
    int fd = open("/dev/mem", O_RDWR), fr = open("/dev/mem", O_RDWR | O_SYNC), man = 1;
    /* adresse des registres sur le bus du processeur */
    reg = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fr, 0x43C00000);
    /* réserve seulement une plage d'adresses, remplie par reserve */
    zone = mmap(NULL, t, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (fd < 0 || reg == MAP_FAILED || zone == MAP_FAILED) {
        perror("/dev/mem");
        exit(5);
    }
    if (reg[13] != 0x4D4F5431) { /* "MOT1" : prouve que le bon bitstream est chargé */
        fprintf(stderr, "moteur absent du FPGA (signature %08x)\n", reg[13]);
        exit(6);
    }
    for (i = 0; i < 8 && man; i++) { /* jusqu'à huit essais, la mémoire libre change d'un instant à l'autre */
        if (i)
            usleep(200000);
        man = reserve(nb, tpoids, fd);
    }
    if (man) {
        fprintf(stderr, "memoire trop morcelee : %d blocs manquants, reduire le nombre de lots\n", man);
        exit(5);
    }
    fprintf(stderr, "%d blocs reserves, %zu Ko, essai %d\n", nb + 1, t / 1024, i);
#endif
}

/* --- Commandes du moteur --- */
/* mhz : fréquence du FPGA ; occupe : temps total passé dans les commandes, en ms. */
static double mhz = 100, occupe;
static uint64_t cycles; /* cycles comptés par le moteur lui-même */
#ifdef EMUL
static int8_t wm[1024][256]; /* mémoire des poids du moteur : 1024 lignes de 256 octets */

/* Exécute une commande comme le ferait fpga/moteur.v, avec les mêmes entiers. c : contenu des registres 2 à 12.
 * Sert aux tests sur PC : le fichier produit doit être identique à celui de la carte. */
static void emule(const uint32_t *c)
{
    uint32_t op = c[4]; /* bit 0 : charger des poids ; bit 1 : charger l'entrée ; bit 2 : calculer */
    /* source, retrouvée à partir de l'adresse physique fictive */
    const int8_t *s = (int8_t *)zone + (c[0] - 0x10000000);
    static int8_t xm[8192][16]; /* mémoire d'entrée : 8192 lignes de 16 canaux */
    int i, j, p, q, l, y, x, g, k, o;
    if (op & 1) /* chargement des poids, par rafales de 128 octets */
        for (i = 0; i < (int)c[5] * 128; i++)
            wm[c[6] + i / 256][i % 256] = s[i];
    if (op & 2) {        /* chargement de l'entrée */
        if (c[5] > 1024) /* dépasserait la mémoire d'entrée du FPGA */
            abort();
        memcpy(xm, s, c[5] * 128);
    }
    if (op & 4) {
        /* Décode les champs : tw, th taille de l'entrée ; ow, oh taille de la sortie ; G groupes de 16 canaux
         * d'entrée ; K noyau ; S pas ; B bord ; V valeur hors image ; gm premier groupe des octets bas ; np passes
         * de 16 sorties. */
        int tw = c[7] & 255, th = c[7] >> 8 & 255, ow = c[7] >> 16 & 255, oh = c[7] >> 24, G = c[8] & 31,
            K = c[8] >> 8 & 7, S = c[8] >> 12 & 3, B = c[8] >> 14 & 3, V = (int8_t)(c[8] >> 16), gm = c[8] >> 24 & 31,
            np = c[9] & 31;
        /* Pour chaque position de sortie et chaque passe de 16 canaux de sortie. */
        for (i = 0; i < oh; i++)
            for (j = 0; j < ow; j++)
                for (p = 0; p < np; p++) {
                    int32_t a[16] = {0};                 /* 16 accumulateurs de 32 bits */
                    int r = c[6] + p * K * K * G, n = 0; /* r : ligne de poids courante */
                    for (l = 0; l < K; l++)
                        for (k = 0; k < K; k++)
                            for (g = 0; g < G; g++, r++, n++) {
                                y = i * S - B + l; /* position lue dans l'entrée, éventuellement hors image */
                                x = j * S - B + k;
                                /* NULL : hors image, on lit V */
                                int8_t *xx = y >= 0 && x >= 0 && y < th && x < tw ? xm[(y * tw + x) * G + g] : NULL;
                                /* Mode deux octets : les produits des octets hauts sont faits, on les multiplie
                                 * par 128 avant d'ajouter ceux des octets bas. */
                                if (gm && g == gm)
                                    for (o = 0; o < 16; o++)
                                        a[o] = (uint32_t)a[o] << 7;
                                /* 8 paires de sorties, 16 entrées. Le second poids de la paire a été diminué de 1
                                 * quand le premier est négatif (voir exporter.py) : on rétablit sa vraie valeur. */
                                for (o = 0; o < 8; o++)
                                    for (q = 0; q < 16; q++) {
                                        int w0 = wm[r][o * 32 + 2 * q], w1 = wm[r][o * 32 + 2 * q + 1] + (w0 < 0),
                                            v = xx ? xx[q] : V;
                                        a[2 * o] += w0 * v;
                                        a[2 * o + 1] += w1 * v;
                                    }
                            }
                    /* 16 sommes de 32 bits par passe */
                    memcpy(zone + (c[1] - 0x10000000) + (size_t)(i * ow + j) * (c[9] >> 16) + p * 64, a, 64);
                }
    }
}
#endif
/* Envoie une commande au moteur et attend la fin.
 * src, dst : décalages dans zone. op : 1 poids, 2 entrée, 4 calcul (6 : entrée puis calcul). raf : rafales de 128
 * octets à lire.
 * wb : première ligne de poids. tw, th : largeur et hauteur de l'entrée. ow, oh : celles de la sortie.
 * g : groupes de 16 canaux d'entrée. k, s, bord : noyau, pas, bord. vide : valeur lue hors de l'image.
 * gm : premier groupe des octets bas (0 : mode normal). np : passes de 16 canaux de sortie. dpos : octets entre
 * deux positions de sortie. */
static void cmd(size_t src, size_t dst, int op, int raf, int wb, int tw, int th, int ow, int oh, int g, int k, int s,
                int bord, int vide, int gm, int np, int dpos)
{
    /* Valeurs des registres 2 à 12. Les registres 4 et 5 (fin et durée) sont en lecture seule : leurs cases
     * restent à 0. */
    uint32_t c[11] = {
        phys(src),
        phys(dst),
        0,
        0,
        op,
        raf,
        wb,
        tw | th << 8 | ow << 16 | (uint32_t)oh << 24,
        g | k << 8 | s << 12 | bord << 14 | (vide & 255) << 16 | gm << 24,
        np | (uint32_t)dpos << 16,
        tw * g | (uint32_t)(s * tw * g)
                     << 16}; /* pas d'une ligne à l'autre, précalculé pour éviter une multiplication au FPGA */
#ifdef EMUL
    emule(c);
#else
    int i;
    double d = ms(), at; /* d : heure de départ ; at : durée de sommeil, en ms */
    /* Durée prévue en cycles. r : cycles par résultat, 8 au moins car un résultat occupe 8 mots de 64 bits à
     * l'écriture. */
    long r = k * k * g < 8 ? 8 : k * k * g, cy = raf * 16L + (op & 4 ? (long)ow * oh * np * r : 0) + 60;
    for (i = 0; i < 11; i++)
        if (i != 2 && i != 3)
            reg[i + 2] = c[i];
    __sync_synchronize(); /* les données écrites par le processeur doivent être visibles avant le départ */
    reg[0] = 1;           /* départ */
    (void)reg[4];         /* relecture : garantit que l'écriture du départ est bien arrivée */
    reg[0] = 0;           /* prêt pour la commande suivante */
    /* Dort pendant l'essentiel du calcul pour laisser le cœur aux autres fils, puis surveille la fin de près. */
    at = cy / mhz / 1e3 - 0.12;
    if (at > 0.05) {
        struct timespec t = {0, (long)(at * 1e6)};
        nanosleep(&t, NULL);
    }
    while (!(reg[4] & 1)) {
        if (ms() - d > 200) { /* aucune commande ne dure aussi longtemps */
            fprintf(stderr, "moteur bloque (op %d)\n", op);
            _exit(7);
        }
    }
    cycles += reg[5];     /* durée réelle mesurée par le moteur */
    __sync_synchronize(); /* ne lit les résultats qu'après la fin constatée */
    occupe += ms() - d;
#endif
}

/* --- Parties sur processeur ---
 * S (sommes des convolutions), Z (sommes des GDN) et l'entrée du FPGA sont rangés (y, x, canal). */
/* Prépare la première convolution : pour chaque position de sortie (32x32), recopie la fenêtre 5x5 de l'image.
 * Le moteur voit alors une convolution 1x1 sur 5 groupes de 16 valeurs, un par ligne de la fenêtre : 5 pixels RGB = 15 octets, plus
 * un octet sans effet (son poids est nul). im : image RGB (y, x, canal) ; x : 32*32*80 octets écrits. */
static void prepare(const uint8_t *im, int8_t *x)
{
    /* image bordée de 2 pixels ; 16 octets de marge pour les écritures par 16 */
    static __thread int8_t p[68][68 * 3 + 16];
    int i, j, l;
    const uint8x16_t s = vdupq_n_u8(0x80); /* inverser le bit de poids fort revient à soustraire 128 */
    memset(p, -128, sizeof p);             /* bord noir : 0 devient -128 en signé */
    for (i = 0; i < 64; i++)
        for (j = 0; j < 192; j += 16)
            /* 6 octets : les 2 pixels de bord à gauche */
            vst1q_s8(p[i + 2] + 6 + j, vreinterpretq_s8_u8(veorq_u8(vld1q_u8(im + i * 192 + j), s)));
    for (i = 0; i < 32; i++)
        for (j = 0; j < 32; j++)
            for (l = 0; l < 5; l++, x += 16)
                vst1q_s8(x, vld1q_s8(p[2 * i + l] + 6 * j)); /* pas de 2 : 2 lignes et 2 pixels (6 octets) */
}

/* Quatre canaux d'un coup : sommes entières s converties en réels, s*a + c. */
static inline float32x4_t lin(const int32_t *s, const float *a, const float *c)
{
    return vmlaq_f32(vld1q_f32(c), vcvtq_f32_s32(vld1q_s32(s)), vld1q_f32(a));
}

/* Première moitié de la GDN d'étage l : calcule y puis y² sur 14 bits, rangé comme le moteur l'attend.
 * n : nombre de pixels ; S : sommes de la convolution ; x : par pixel, les N octets hauts (bits 13 à 7) puis les N octets bas (6 à 0).
 * Le moteur ne multiplie que des entiers de 8 bits signés : il fait deux passes et recombine haut*128 + bas. */
static void carre(int l, int n, const int32_t *S, int8_t *x)
{
    int i, c;
    const float32x4_t d = vdupq_n_f32(.5f); /* la conversion en entier tronque : ajouter 0,5 arrondit */
    /* plus grande valeur sur 14 bits ; masque des 7 bits bas */
    const uint16x8_t mx = vdupq_n_u16(16383), m7 = vdupq_n_u16(127);
    for (i = 0; i < n; i++, S += N, x += 2 * N) {
        __builtin_prefetch(S + 2 * N); /* lit d'avance le pixel qui suit le suivant */
        for (c = 0; c < N; c += 16) {  /* 16 canaux à la fois, en deux moitiés de 8 */
            uint16x8_t u[2];
            int k;
            if (!(c & 31)) /* une fois par ligne de cache */
                __builtin_prefetch(S + N + N / 2 + c);
            for (k = 0; k < 2; k++) {
                /* y des canaux c+8k à c+8k+7 */
                float32x4_t p = lin(S + c + 8 * k, sw[l] + c + 8 * k, b[l] + c + 8 * k),
                            q = lin(S + c + 8 * k + 4, sw[l] + c + 8 * k + 4, b[l] + c + 8 * k + 4);
                /* y² divisé par son pas, plus 0,5 */
                p = vmlaq_f32(d, vmulq_f32(p, p), vld1q_f32(isx[l] + c + 8 * k));
                q = vmlaq_f32(d, vmulq_f32(q, q), vld1q_f32(isx[l] + c + 8 * k + 4));
                /* réels vers 16 bits, bornés à 16383 */
                u[k] = vminq_u16(vcombine_u16(vqmovn_u32(vcvtq_u32_f32(p)), vqmovn_u32(vcvtq_u32_f32(q))), mx);
            }
            vst1q_u8((uint8_t *)x + c, vcombine_u8(vshrn_n_u16(u[0], 7), vshrn_n_u16(u[1], 7)));
            vst1q_u8((uint8_t *)x + N + c,
                     vcombine_u8(vmovn_u16(vandq_u16(u[0], m7)), vmovn_u16(vandq_u16(u[1], m7))));
        }
    }
}

/* Seconde moitié de la GDN pour 4 canaux : y / racine(beta + Z*sg), divisé par le pas de l'étage suivant, arrondi
 * à l'entier. */
static inline int32x4_t fin4(int l, int c, const int32_t *S, const int32_t *Z)
{
    float32x4_t y = lin(S + c, sw[l] + c, b[l] + c), z = lin(Z + c, sg[l] + c, beta[l] + c);
    float32x4_t r = vrsqrteq_f32(z); /* première estimation de 1/racine(z), sur 8 bits environ */
    /* Deux itérations de Newton amènent 1/racine(z) à la précision d'un flottant. */
    r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(z, r), r));
    r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(z, r), r));
    y = vmulq_f32(vmulq_f32(y, r), vld1q_f32(inv[l] + c));
    /* Arrondi au plus proche : la conversion tronque vers zéro, on ajoute donc 0,5 du signe de y. */
    return vcvtq_s32_f32(vaddq_f32(y, vbslq_f32(vcltq_f32(y, vdupq_n_f32(0)), vdupq_n_f32(-.5f), vdupq_n_f32(.5f))));
}

/* Applique fin4 à n pixels et écrit l'entrée 8 bits de la convolution suivante, bornée à [-127, 127]. */
static void divise(int l, int n, const int32_t *S, const int32_t *Z, int8_t *x)
{
    int i, c;
    const int8x16_t mn = vdupq_n_s8(-127); /* -128 est exclu : le modèle est quantifié de façon symétrique */
    for (i = 0; i < n; i++, S += N, Z += N, x += N)
        for (c = 0; c < N; c += 16) {
            if (!(c & 31)) {
                __builtin_prefetch(S + N + c);
                __builtin_prefetch(Z + N + c);
            }
            /* les conversions saturent : 32 bits vers 16, puis vers 8 */
            int16x8_t p = vcombine_s16(vqmovn_s32(fin4(l, c, S, Z)), vqmovn_s32(fin4(l, c + 4, S, Z))),
                      q = vcombine_s16(vqmovn_s32(fin4(l, c + 8, S, Z)), vqmovn_s32(fin4(l, c + 12, S, Z)));
            vst1q_s8(x + c, vmaxq_s8(vcombine_s8(vqmovn_s16(p), vqmovn_s16(q)), mn));
        }
}

/* --- Enchaînement ---
 * Un lot passe par 15 étapes, st = 0 à 14 : les paires se font sur le processeur (tuile par tuile, sur les deux cœurs), les
 * impaires sur le FPGA (lot entier, pour ne recharger les poids qu'une fois). Le numéro passé aux fonctions est st/2 :
 *   etape_cpu  : 0 prepare, 1 carre 1, 2 divise 1, 3 carre 2, 4 divise 2, 5 carre 3, 6 divise 3, 7 codage
 *   etape_fpga : 0 conv 1, 1 GDN 1, 2 conv 2, 3 GDN 2, 4 conv 3, 5 GDN 3, 6 conv 4 */
typedef struct {
    int st, n, pris, faits; /* étape ; nombre de tuiles ; tuiles attribuées à un fil ; tuiles finies */
    long t0;                /* numéro de la première tuile du lot */
} lot_t;
static lot_t lots[MAXB];                               /* lots en cours, protégés par mx */
static int NC = 2, L = 4, B = 3;                       /* cœurs utilisés ; tuiles par lot ; lots en cours */
static long suivant;                                   /* première tuile pas encore confiée à un lot */
static int restants;                                   /* lots encore actifs ; 0 : tout est fini */
static double tcpu[8];                                 /* temps cumulé de chaque étape du processeur, en ms */
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER; /* protège tout ce qui précède */

/* signale qu'une étape est finie, donc que du travail est peut-être prêt */
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static const int PX[3] = {1024, 256, 64}; /* pixels par tuile à la sortie des convolutions 1, 2 et 3 */

/* Décalage, dans zone, de la tuile t du lot k. */
static size_t base(int k, int t)
{
    return ((size_t)k * L + t) * TUILE;
}

/* Exécute l'étape e du processeur sur la tuile t du lot k. */
static void etape_cpu(int k, int t, int e)
{
    uint8_t *z = zone + base(k, t);
    int8_t *in = (int8_t *)z;                                             /* entrée du FPGA */
    int32_t *S = (int32_t *)(z + T_IN), *Z = (int32_t *)(z + T_IN + T_S); /* sorties du FPGA */
    long id = lots[k].t0 + t;                                             /* numéro de l'image dans le fichier */
    int l = (e - 1) / 2;                                                  /* étage de la GDN concernée */
    if (e == 0)
        prepare(tuiles + id * 12288, in);
    /* Codage : latents réels, remis dans l'ordre (canal, position), puis flux. */
    else if (e == 7) {
        float y[M * 16];
        int o, i;
        for (i = 0; i < 16; i++)
            for (o = 0; o < M; o++)
                y[o * 16 + i] = S[i * M + o] * sw[3][o] + b[3][o];
        lg[id] = code_tuile(y, flux + id * 2048);
        if (lg[id] > 2048) { /* l'emplacement voisin serait écrasé */
            fprintf(stderr, "flux trop long\n");
            _exit(8);
        }
        if (lat)
            memcpy(lat + id * M * 16, y, sizeof y);
    } else if (e & 1)
        carre(l, PX[l], S, in);
    else
        divise(l, PX[l], S, Z, in);
}

/* Poids présents dans le FPGA. Sa mémoire de 1024 lignes est partagée ainsi : 0 à 799, une dalle (64 sorties d'une convolution 5x5) ;
 * 800 à 839, conv 1 (chargée une fois pour toutes) ; 840 à 967, gammas d'une GDN. -1 : rien de chargé. */
static int r_gdn = -1, r_dalle = -1;

/* Charge la dalle d si elle n'est pas déjà présente. Dalles 0 et 1 : conv 2 ; 2 et 3 : conv 3 ; 4 à 6 : conv 4.
 * Dans le fichier, elles suivent conv 1 (40 lignes de 256 octets) et les trois GDN (384 lignes) ; chacune fait
 * 204 800 octets. */
static void dalle(int d)
{
    if (r_dalle != d) {
        /* 1600 rafales de 128 octets */
        cmd(zpoids + 256 * (40 + 384) + (size_t)d * 204800, 0, 1, 1600, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
        r_dalle = d;
    }
}

/* Exécute l'étape e du FPGA sur toutes les tuiles du lot k. */
static void etape_fpga(int k, int e)
{
    int t, d, n = lots[k].n; /* t : tuile ; d : dalle ; n : tuiles du lot */
    const int s = T_IN;      /* décalage de S dans une tuile */
    if (e == 0) { /* conv 1 : noyau 1x1 sur les 5 groupes préparés, 32x32 positions, 8 passes de 16 sorties */
        for (t = 0; t < n; t++)
            cmd(base(k, t), base(k, t) + s, 6, 640, 800, 32, 32, 32, 32, 5, 1, 1, 0, 0, 0, 8, 512);
        return;
    }
    if (e & 1) { /* GDN : combinaison 1x1 des 128 canaux de y² */
        /* c : côté de l'image. h : lignes traitées par commande ; à 32x32, y² occupe deux fois la mémoire d'entrée
         * du FPGA, donc deux moitiés. */
        int l = e / 2, c = 32 >> l, h = l ? c : 16, i;
        if (r_gdn != l) {
            cmd(zpoids + 256 * (40 + 128 * l), 0, 1, 256, 840, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
            r_gdn = l;
        }
        for (t = 0; t < n; t++)
            for (i = 0; i < c; i += h)
                /* 16 groupes : 8 d'octets hauts puis 8 d'octets bas, d'où gm = 8. Le résultat va dans Z. */
                cmd(base(k, t) + i * c * 256, base(k, t) + s + T_S + i * c * 512, 6, c * h * 2, 840, c, h, c, h, 16,
                    1, 1, 0, 0, 8, 8, 512);
        return;
    }
    {                                          /* conv 2 à 4, noyau 5x5 pas 2 */
        int l = e / 2, c = 64 >> l;            /* convolution l+1, entrée de côté c */
        int nd = l == 3 ? 3 : 2;               /* nombre de dalles : 192 sorties pour conv 4, 128 sinon */
        int dep = l == 1 ? 0 : l == 2 ? 2 : 4; /* première dalle de cette convolution */
        int q;
        /* Commence par la dalle déjà présente s'il y en a une : un chargement de moins par lot. */
        int d0 = r_dalle >= dep && r_dalle < dep + nd ? r_dalle - dep : 0;
        for (q = 0; q < nd; q++) {
            d = (d0 + q) % nd;
            dalle(dep + d);
            /* La dalle d écrit 64 canaux de 4 octets, à 256*d octets du début de chaque position. */
            for (t = 0; t < n; t++)
                cmd(base(k, t), base(k, t) + s + d * 256, 6, c * c, 0, c, c, c / 2, c / 2, 8, 5, 2, 2, 0, 0, 4,
                    l == 3 ? 768 : 512);
        }
    }
}

/* Confie les images suivantes au lot k, ou le retire s'il n'y en a plus. À appeler avec mx verrouillé (ou avant le
 * départ des fils). */
static void charge(int k)
{
    lot_t *q = lots + k;
    q->t0 = suivant;
    q->n = T - suivant < L ? T - suivant : L;
    suivant += q->n;
    q->st = q->n ? 0 : 99; /* 99 : lot terminé, ignoré par les fils */
    q->pris = q->faits = 0;
    if (!q->n)
        restants--;
}

/* Fil de calcul, un par cœur : prend une tuile dans le lot le plus avancé dont l'étape revient au processeur. */
static void *ouvrier(void *a)
{
    (void)a;
    pthread_mutex_lock(&mx);
    while (restants) {
        int k, m = -1;
        /* Le lot le plus avancé passe d'abord : il libère sa place au plus tôt. */
        for (k = 0; k < B; k++)
            if (lots[k].st < 99 && !(lots[k].st & 1) && lots[k].pris < lots[k].n &&
                (m < 0 || lots[k].st > lots[m].st))
                m = k;
        if (m < 0) {
            pthread_cond_wait(&cv, &mx); /* rien à faire : attend la fin d'une étape */
            continue;
        }
        int t = lots[m].pris++, e = lots[m].st / 2; /* réserve la tuile avant de rendre le verrou */
        pthread_mutex_unlock(&mx);                  /* le calcul se fait sans verrou */
        double d = ms();
        etape_cpu(m, t, e);
        d = ms() - d;
        pthread_mutex_lock(&mx);
        tcpu[e] += d;
        if (++lots[m].faits == lots[m].n) { /* dernière tuile du lot : le lot change d'étape */
            if (lots[m].st == 14)
                charge(m); /* flux écrit : le lot repart avec de nouvelles images */
            else {
                lots[m].st++;
                lots[m].pris = lots[m].faits = 0;
            }
            pthread_cond_broadcast(&cv);
        }
    }
    pthread_cond_broadcast(&cv); /* réveille les autres fils pour qu'ils s'arrêtent aussi */
    pthread_mutex_unlock(&mx);
    return NULL;
}

/* Fil qui pilote le FPGA : exécute les étapes impaires, là aussi en commençant par le lot le plus avancé. */
static void *pilote(void *a)
{
    (void)a;
    /* Priorité temps réel : le FPGA est relancé dès qu'il est libre. Sans effet si le programme n'a pas les
     * droits. */
    struct sched_param p = {.sched_priority = 10};
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &p);
    pthread_mutex_lock(&mx);
    while (restants) {
        int k, m = -1;
        for (k = 0; k < B; k++)
            if (lots[k].st < 99 && (lots[k].st & 1) && (m < 0 || lots[k].st > lots[m].st))
                m = k;
        if (m < 0) {
            pthread_cond_wait(&cv, &mx);
            continue;
        }
        pthread_mutex_unlock(&mx);
        /* personne d'autre ne modifie ce lot : aucun fil ne prend une étape impaire */
        etape_fpga(m, lots[m].st / 2);
        pthread_mutex_lock(&mx);
        lots[m].st++;
        lots[m].pris = lots[m].faits = 0;
        pthread_cond_broadcast(&cv);
    }
    pthread_mutex_unlock(&mx);
    return NULL;
}

/* Lit n octets dans f, ou arrête le programme. 64 octets de marge permettent aux lectures NEON de dépasser la fin. */
static void *lit(FILE *f, size_t n)
{
    void *p = alloue(n + 64);
    if (fread(p, 1, n, f) != n) {
        fprintf(stderr, "params incomplet\n");
        exit(2);
    }
    return p;
}

/* Lit les fichiers, prépare le FPGA, traite toutes les images, écrit le flux puis affiche les mesures. */
int main(int c, char **v)
{
    int i, h[4], ps = 1, r; /* h : en-tête de params.bin ; ps : nombre de passages ; r : passage courant */
    FILE *f;
    if (c < 5) {
        fprintf(stderr,
                "usage : %s params.bin tables.bin images.bin sortie.ais [coeurs] [images par lot] [lots] "
                "[latents.bin|-] [passages]\n",
                v[0]);
        return 1;
    }
    /* Arguments facultatifs. */
    if (c > 5)
        NC = atoi(v[5]);
    if (c > 6)
        L = atoi(v[6]);
    if (c > 7)
        B = atoi(v[7]);
    if (c > 9)
        ps = atoi(v[9]);
    if (getenv("MHZ"))
        mhz = atof(getenv("MHZ"));
    if (NC < 1 || NC > 4 || L < 1 || L > MAXL || B < 1 || B > MAXB)
        return 1;
    /* 0x31304C50 : "PL01", paramètres faits pour le FPGA */
    if (!(f = fopen(v[1], "rb")) || fread(h, 4, 4, f) != 4 || h[0] != 0x31304C50 || h[1] != N || h[2] != M) {
        fprintf(stderr, "%s illisible\n", v[1]);
        return 2;
    }
    /* Échelles et biais des quatre convolutions. */
    for (i = 0; i < 4; i++) {
        int n = i == 3 ? M : N;
        sw[i] = lit(f, 4 * n);
        b[i] = lit(f, 4 * n);
    }
    /* Constantes des trois GDN. */
    for (i = 0; i < 3; i++) {
        isx[i] = lit(f, 4 * N);
        beta[i] = lit(f, 4 * N);
        sg[i] = lit(f, 4 * N);
        inv[i] = lit(f, 4 * N);
    }
    fseek(f, (ftell(f) + 255) & ~255, SEEK_SET); /* les poids commencent sur un multiple de 256 */
    size_t np = 256 * (40 + 384) + 7 * 204800;   /* conv 1 et GDN, puis 7 dalles */
    void *po = lit(f, np);
    fclose(f);
    lit_tables(v[2]);
    if (!(f = fopen(v[3], "rb"))) {
        perror(v[3]);
        return 2;
    }
    /* Images : 64*64*3 = 12288 octets chacune. */
    fseek(f, 0, SEEK_END);
    T = ftell(f) / 12288;
    rewind(f);
    if (T < 1)
        return 2;
    tuiles = lit(f, T * 12288);
    fclose(f);
    lg = alloue(T * 2);
    flux = alloue(T * 2048);
    if (c > 8 && strcmp(v[8], "-"))
        lat = alloue((size_t)T * M * 64);
    ouvre(L * B, np);              /* réserve la mémoire partagée */
    memcpy(zone + zpoids, po, np); /* poids à la fin de zone */
    /* conv 1 reste dans le FPGA : 80 rafales, à partir de la ligne 800 */
    cmd(zpoids, 0, 1, 80, 800, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    double d = 0, e = 0;       /* durée et temps de processeur cumulés */
    pthread_t th[5];           /* le pilote et quatre fils de calcul au plus */
    for (r = 0; r < ps; r++) { /* plusieurs passages sur les mêmes images donnent des mesures plus stables */
        double d0 = ms(), e0 = cpu_ms();
        suivant = 0;
        restants = B;
        for (i = 0; i < B; i++)
            charge(i); /* premières images de chaque lot */
        pthread_create(th, NULL, pilote, NULL);
        for (i = 0; i < NC; i++)
            pthread_create(th + 1 + i, NULL, ouvrier, NULL);
        for (i = 0; i <= NC; i++)
            pthread_join(th[i], NULL);
        d += ms() - d0;
        e += cpu_ms() - e0;
    }
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    size_t oc = 0; /* taille totale des flux */
    for (i = 0; i < T; i++)
        oc += lg[i];
    uint32_t nt = T;           /* nombre de tuiles sur 32 bits, pour l'en-tête */
    double q = (double)T * ps; /* tuiles traitées, passages compris */
    /* Fichier .ais : signature, nombre de tuiles, longueurs, puis les flux bout à bout. */
    if (!(f = fopen(v[4], "wb")))
        return 3;
    fwrite("AIS1", 4, 1, f);
    fwrite(&nt, 4, 1, f);
    fwrite(lg, 2, T, f);
    for (i = 0; i < T; i++)
        fwrite(flux + (size_t)i * 2048, 1, lg[i], f);
    fclose(f);
    /* Latents avant arrondi, pour comparer à la référence. */
    if (lat) {
        f = fopen(v[8], "wb");
        fwrite(lat, 4, (size_t)T * M * 16, f);
        fclose(f);
    }
    fprintf(stderr,
            "processeur, ms par tuile (un coeur) : preparation %.2f, GDN1 %.2f + %.2f, GDN2 %.2f + %.2f, GDN3 %.2f + "
            "%.2f, codage %.2f\nFPGA : %.2f ms par tuile, %.0f cycles, occupe %.0f %% du temps\n",
            tcpu[0] / q, tcpu[1] / q, tcpu[2] / q, tcpu[3] / q, tcpu[4] / q, tcpu[5] / q, tcpu[6] / q, tcpu[7] / q,
            occupe / q, cycles / q, 100 * occupe / d);
    /* Ligne lue par les scripts et la plateforme : elle doit rester la dernière. bpp : bits par pixel, sur 64*64 =
     * 4096 pixels. */
    printf("{\"tuiles\": %ld, \"passages\": %d, \"ms_moyen\": %.3f, \"tuiles_par_s\": %.2f, \"charge_cpu\": %.3f, "
           "\"rss_max_ko\": %ld, \"coeurs\": %d, \"fpga\": 1, \"octets\": %zu, \"bpp\": %.4f}\n",
           T, ps, d / q, 1e3 * q / d, e / d, ru.ru_maxrss, NC, oc, 8.0 * oc / T / 4096);
    return 0;
}
