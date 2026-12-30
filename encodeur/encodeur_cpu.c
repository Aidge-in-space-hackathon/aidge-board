/* Encodeur complet sur le processeur de la PYNQ-Z2, sans FPGA : convolutions en entiers 8 bits, GDN en flottant NEON, codage
 * entropique, sur 2 cœurs. Il sert de référence de vitesse ; la version rapide est encodeur_fpga.c.
 *
 * Une image passe par huit étapes : conv 1, GDN 1, conv 2, GDN 2, conv 3, GDN 3, conv 4, codage. Chaque étape traite tout le lot
 * avant la suivante, en répartissant les tuiles entre les cœurs.
 *
 * usage : encodeur_cpu params.bin tables.bin images.bin sortie.ais [coeurs] [images par lot] [latents.bin]
 * images.bin : tuiles RGB 64x64 en octets (y, x, canal). sortie.ais : "AIS1", nombre de tuiles, longueurs (uint16), flux.
 * Dernière ligne affichée : JSON des mesures.
 * Codes de sortie : 1 arguments, 2 fichier d'entrée, 3 écriture, 9 allocation. */
#define _GNU_SOURCE /* fonctions POSIX récentes */
#include <arm_neon.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#define M 192         /* canaux du latent */
static int N;         /* canaux internes, lus dans params.bin : 64 ou 128 */
static int K;         /* nombre de tuiles du lot en cours */
static int NC = 2;    /* nombre de cœurs */
static int8_t *w1;    /* poids de conv 1 : par sortie, 5 lignes de 5 pixels RGB complétées à 16 octets */
static int8_t *qw[4]; /* poids des convolutions 2 à 4, rangés (sortie, ky, kx, entrée) ; qw[0] ne sert pas */
static int8_t *xq[4]; /* xq[l] : entrée INT8 de la conv l+1, bordée de 2 pixels nuls, rangée (tuile, y, x, canal) */
static float *sw[4], *b[4];  /* échelle et biais de sortie des convolutions : y = somme*sw + b */
static float *gb[3], *gg[3]; /* beta (N valeurs) et gamma (N x N, une ligne par sortie) des trois GDN */
static float *inv[3];        /* inverse du pas de l'entrée 8 bits de la convolution suivante */
static float *lat;           /* latents du lot, (tuile, canal, y, x) */
static int32_t *acc;         /* sommes entières des convolutions, (tuile, y, x, canal) */
static const int COTE[4] = {64, 32, 16, 8}; /* côté de l'entrée de chaque convolution */
static uint8_t *img;                        /* images du lot, en octets RGB (y, x, canal) */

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

/* --- Noyaux de calcul --- */
/* Première convolution, 5x5 pas 2 : image RGB 64x64 (im) vers 32x32 positions de N sommes entières (y).
 * Une fenêtre de 5x5 pixels RGB tient dans 5 lignes de 16 octets, le dernier étant nul. */
static void conv1(const uint8_t *im, int32_t *y)
{
    /* image bordée de 2 pixels ; 16 octets de marge pour les écritures par 16 */
    static __thread int8_t p[68][68 * 3 + 16];
    int i, j, o, l;
    memset(p, -128, sizeof p); /* bord noir : les pixels deviennent signés en retirant 128, donc 0 devient -128 */
    for (i = 0; i < 64; i++)
        for (j = 0; j < 192; j += 16)
            /* 6 octets : les 2 pixels de bord à gauche */
            vst1q_s8(p[i + 2] + 6 + j, vreinterpretq_s8_u8(veorq_u8(vld1q_u8(im + i * 192 + j), vdupq_n_u8(0x80))));
    for (i = 0; i < 32; i++)
        for (j = 0; j < 32; j++) {
            int8_t v[80] __attribute__((aligned(16))); /* fenêtre courante, contiguë pour les N sorties */
            for (l = 0; l < 5; l++) {
                vst1q_s8(v + 16 * l, vld1q_s8(p[2 * i + l] + 6 * j));
                v[16 * l + 15] = 0; /* le 16e octet appartient au pixel suivant */
            }
            /* Produit scalaire de 80 octets pour chaque canal de sortie. */
            for (o = 0; o < N; o++) {
                const int8_t *w = w1 + o * 80;
                int32x4_t s = vdupq_n_s32(0);
                for (l = 0; l < 80; l += 16) {
                    int8x16_t a = vld1q_s8(v + l), c = vld1q_s8(w + l); /* 16 pixels et 16 poids */
                    /* produits sur 16 bits, ajoutés deux à deux sur 32 bits */
                    s = vpadalq_s16(s, vmull_s8(vget_low_s8(a), vget_low_s8(c)));
                    s = vpadalq_s16(s, vmull_s8(vget_high_s8(a), vget_high_s8(c)));
                }
                /* Somme des quatre accumulateurs. */
                int32x2_t r = vadd_s32(vget_low_s32(s), vget_high_s32(s));
                *y++ = vget_lane_s32(vpadd_s32(r, r), 0);
            }
        }
}

/* Produits scalaires de quatre sorties à la fois, sur une fenêtre 5x5 : l'entrée n'est lue qu'une fois pour les quatre.
 * x : coin de la fenêtre ; pas : octets entre deux lignes de l'entrée ; w : poids de la première sortie ; pw : octets entre deux
 * sorties ; n : octets par ligne de fenêtre (5 pixels de N canaux) ; y : les quatre sommes. */
static inline void ps5x4(const int8_t *x, int pas, const int8_t *w, int pw, int n, int32_t *y)
{
    int32x4_t s0 = vdupq_n_s32(0), s1 = s0, s2 = s0, s3 = s0; /* un accumulateur par sortie */
    int l, i;
    const int8_t *w2 = w + 2 * pw, *w3 = w + 3 * pw, *wb = w + pw; /* poids des quatre sorties : w, wb, w2, w3 */
    for (l = 0; l < 5; l++, x += pas) {                            /* les 5 lignes de la fenêtre */
        const int8_t *p = x;
        for (i = 0; i < n; i += 16, p += 16, w += 16, wb += 16, w2 += 16, w3 += 16) {
            int8x16_t a = vld1q_s8(p), c0 = vld1q_s8(w), c1 = vld1q_s8(wb), c2 = vld1q_s8(w2), c3 = vld1q_s8(w3);
            int8x8_t al = vget_low_s8(a), ah = vget_high_s8(a);
            /* vmull puis vmlal ajoutent deux produits sur 16 bits : sans débordement, car les valeurs sont bornées
             * à 127 (2*127*127 < 32768). vpadal reporte ensuite sur 32 bits. */
            s0 = vpadalq_s16(s0, vmlal_s8(vmull_s8(al, vget_low_s8(c0)), ah, vget_high_s8(c0)));
            s1 = vpadalq_s16(s1, vmlal_s8(vmull_s8(al, vget_low_s8(c1)), ah, vget_high_s8(c1)));
            s2 = vpadalq_s16(s2, vmlal_s8(vmull_s8(al, vget_low_s8(c2)), ah, vget_high_s8(c2)));
            s3 = vpadalq_s16(s3, vmlal_s8(vmull_s8(al, vget_low_s8(c3)), ah, vget_high_s8(c3)));
        }
    }
    /* Réduit chaque accumulateur à une seule valeur, puis range les quatre côte à côte. */
    vst1q_s32(y, vcombine_s32(vpadd_s32(vadd_s32(vget_low_s32(s0), vget_high_s32(s0)),
                                        vadd_s32(vget_low_s32(s1), vget_high_s32(s1))),
                              vpadd_s32(vadd_s32(vget_low_s32(s2), vget_high_s32(s2)),
                                        vadd_s32(vget_low_s32(s3), vget_high_s32(s3)))));
}

/* Convolution 5x5 pas 2, numéro l+1. x : entrée bordée de 2 pixels de chaque côté ; y : sommes (y, x, canal) ; no : sorties.
 * Les sorties sont faites par 4 sur toute l'image : leurs poids restent ainsi dans le cache L1. */
static void conv(int l, const int8_t *x, int32_t *y, int no)
{
    /* P : octets par ligne de l'entrée bordée ; H : côté de la sortie */
    int T = COTE[l], P = (T + 4) * N, H = T / 2, i, j, o;
    for (o = 0; o < no; o += 4)
        for (i = 0; i < H; i++)
            for (j = 0; j < H; j++)
                ps5x4(x + 2 * i * P + 2 * j * N, P, qw[l] + (size_t)o * 25 * N, 25 * N, 5 * N,
                      y + (i * H + j) * no + o);
}

/* GDN d'étage l : y = s*sw + b, puis y / racine(beta + somme des gamma*y²), arrondi sur 8 bits dans sortie (= xq[l+1]).
 * Le calcul se fait par ligne de T pixels, rangée canal par canal, pour traiter 4 pixels par instruction. */
static void gdn(int l, const int32_t *s, int8_t *sortie)
{
    int T = COTE[l] / 2, P = (T + 4) * N, i, j, o, c; /* P : octets par ligne de la sortie bordée */
    /* une ligne : valeurs et carrés */
    static __thread float y[32 * M] __attribute__((aligned(16))), y2[32 * M] __attribute__((aligned(16)));
    for (i = 0; i < T; i++, s += T * N) {
        for (j = 0; j < T; j++)
            for (c = 0; c < N;
                 c += 4) { /* lit 4 canaux d'un pixel, les écrit dans 4 lignes de canal (transposition) */
                float32x4_t v =
                    vmlaq_f32(vld1q_f32(b[l] + c), vcvtq_f32_s32(vld1q_s32(s + j * N + c)), vld1q_f32(sw[l] + c));
                vst1q_lane_f32(y + (c + 0) * T + j, v, 0);
                vst1q_lane_f32(y + (c + 1) * T + j, v, 1);
                vst1q_lane_f32(y + (c + 2) * T + j, v, 2);
                vst1q_lane_f32(y + (c + 3) * T + j, v, 3);
            }
        for (c = 0; c < N * T; c += 4) { /* carrés de toute la ligne */
            float32x4_t v = vld1q_f32(y + c);
            vst1q_f32(y2 + c, vmulq_f32(v, v));
        }
        int8_t *d = sortie + (i + 2) * P + 2 * N; /* saute le bord : 2 lignes et 2 pixels */
        for (o = 0; o < N; o++) {                 /* chaque canal de sortie combine les N carrés */
            const float *g = gg[l] + o * N;       /* ligne de gamma */
            float32x4_t iv = vdupq_n_f32(inv[l][o]);
            float z[32] __attribute__((aligned(16))); /* dénominateur avant la racine, un par pixel */
            for (j = 0; j < T; j += 8) {              /* 8 pixels à la fois */
                /* a : pixels 0 à 3, e : pixels 4 à 7. Deux accumulateurs pour chacun : les multiplications
                 * n'attendent pas la précédente. */
                float32x4_t a = vdupq_n_f32(gb[l][o]), e = a, a2 = vdupq_n_f32(0), e2 = a2;
                const float *q = y2 + j;
                for (c = 0; c < N; c += 4, q += 4 * T) { /* 4 canaux d'entrée par tour */
                    float32x4_t k = vld1q_f32(g + c);    /* 4 coefficients gamma */
                    float32x2_t kl = vget_low_f32(k), kh = vget_high_f32(k);
                    a = vmlaq_lane_f32(a, vld1q_f32(q), kl, 0);
                    e = vmlaq_lane_f32(e, vld1q_f32(q + 4), kl, 0);
                    a2 = vmlaq_lane_f32(a2, vld1q_f32(q + T), kl, 1);
                    e2 = vmlaq_lane_f32(e2, vld1q_f32(q + T + 4), kl, 1);
                    a = vmlaq_lane_f32(a, vld1q_f32(q + 2 * T), kh, 0);
                    e = vmlaq_lane_f32(e, vld1q_f32(q + 2 * T + 4), kh, 0);
                    a2 = vmlaq_lane_f32(a2, vld1q_f32(q + 3 * T), kh, 1);
                    e2 = vmlaq_lane_f32(e2, vld1q_f32(q + 3 * T + 4), kh, 1);
                }
                vst1q_f32(z + j, vaddq_f32(a, a2));
                vst1q_f32(z + j + 4, vaddq_f32(e, e2));
            }
            for (j = 0; j < T; j += 4) { /* y / racine(z) / pas, arrondi au plus proche */
                float32x4_t v = vld1q_f32(z + j), r = vrsqrteq_f32(v); /* estimation de 1/racine(z) */
                /* Deux itérations de Newton : précision d'un flottant. */
                r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(v, r), r));
                r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(v, r), r));
                float32x4_t u = vmulq_f32(vmulq_f32(vld1q_f32(y + o * T + j), r), iv);
                /* La conversion tronque vers zéro : ajoute 0,5 du signe de u pour arrondir. */
                uint32x4_t neg = vcltq_f32(u, vdupq_n_f32(0));
                u = vaddq_f32(u, vbslq_f32(neg, vdupq_n_f32(-.5f), vdupq_n_f32(.5f)));
                int16x4_t h = vqmovn_s32(vcvtq_s32_f32(u));
                /* 32 bits vers 8 avec saturation ; -128 exclu */
                int8x8_t t = vmax_s8(vqmovn_s16(vcombine_s16(h, h)), vdup_n_s8(-127));
                /* Les 4 pixels ne sont pas voisins en mémoire : la sortie est rangée (y, x, canal). */
                vst1_lane_s8(d + (j + 0) * N + o, t, 0);
                vst1_lane_s8(d + (j + 1) * N + o, t, 1);
                vst1_lane_s8(d + (j + 2) * N + o, t, 2);
                vst1_lane_s8(d + (j + 3) * N + o, t, 3);
            }
        }
    }
}

/* --- Partage du travail entre les cœurs, tuile par tuile --- */
static int prochaine;      /* prochaine tuile à traiter, protégée par mx */
static void (*tache)(int); /* étape en cours */
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;

/* Fil de calcul : prend les tuiles une à une jusqu'à la fin du lot. */
static void *ouvrier(void *a)
{
    int t;
    (void)a;
    for (;;) {
        pthread_mutex_lock(&mx);
        t = prochaine++;
        pthread_mutex_unlock(&mx);
        if (t >= K)
            return NULL;
        tache(t);
    }
}

/* Applique l'étape f à toutes les tuiles du lot, sur NC cœurs, et attend la fin. Le fil principal travaille aussi. */
static void parallele(void (*f)(int))
{
    pthread_t h[4];
    int i;
    tache = f;
    prochaine = 0;
    for (i = 1; i < NC; i++)
        pthread_create(h + i, NULL, ouvrier, NULL);
    ouvrier(NULL);
    for (i = 1; i < NC; i++)
        pthread_join(h[i], NULL);
}

/* Taille en octets de l'entrée bordée de la convolution l+1, pour une tuile. */
static size_t tx(int l)
{
    return (size_t)(COTE[l] + 4) * (COTE[l] + 4) * N;
}

/* Sommes entières de la tuile t. L'emplacement est dimensionné pour la plus grande sortie, celle de conv 1. */
static int32_t *ac(int t)
{
    return acc + (size_t)t * 32 * 32 * N;
}

/* Les huit étapes, pour la tuile t. Chacune lit le résultat de la précédente. */
static void f_conv1(int t)
{
    conv1(img + (size_t)t * 64 * 64 * 3, ac(t));
}
static void f_gdn1(int t)
{
    gdn(0, ac(t), xq[1] + t * tx(1));
}
static void f_conv2(int t)
{
    conv(1, xq[1] + t * tx(1), ac(t), N);
}
static void f_gdn2(int t)
{
    gdn(1, ac(t), xq[2] + t * tx(2));
}
static void f_conv3(int t)
{
    conv(2, xq[2] + t * tx(2), ac(t), N);
}
static void f_gdn3(int t)
{
    gdn(2, ac(t), xq[3] + t * tx(3));
}

/* Dernière convolution : la sortie est remise à l'échelle réelle et rangée (canal, y, x), l'ordre attendu par le
 * codeur. */
static void f_conv4(int t)
{
    int i, j, o;
    int32_t *s = ac(t);
    float *z = lat + (size_t)t * M * 16;
    conv(3, xq[3] + t * tx(3), s, M);
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++)
            for (o = 0; o < M; o++)
                z[o * 16 + i * 4 + j] = *s++ * sw[3][o] + b[3][o];
}
#include "codage.h"     /* a besoin de M, défini plus haut */
static uint8_t *flux;   /* flux du lot, 16384 octets par tuile */
static uint32_t *nflux; /* longueur du flux de chaque tuile du lot */

/* Codage entropique de la tuile t. */
static void f_code(int t)
{
    nflux[t] = code_tuile(lat + (size_t)t * M * 16, flux + (size_t)t * 16384);
}

/* Lit n éléments de t octets dans f, ou arrête le programme. 64 octets de marge permettent aux lectures NEON de
 * dépasser la fin. */
static void *lit(FILE *f, size_t n, size_t t)
{
    void *p = alloue(n * t + 64);
    if (fread(p, t, n, f) != n) {
        fprintf(stderr, "params.bin incomplet\n");
        exit(2);
    }
    return p;
}

/* Lit les fichiers, traite les images lot par lot, écrit le flux puis affiche les mesures. */
int main(int c, char **v)
{
    int i, l, h[4], lot = 32; /* h : en-tête de params.bin ; lot : tuiles par lot */
    FILE *f, *fl = NULL;      /* f : fichier courant ; fl : latents, si demandés */
    long T, t0;               /* T : nombre de tuiles ; t0 : première tuile du lot */
    if (c < 5) {
        fprintf(stderr,
                "usage : %s params.bin tables.bin images.bin sortie.ais [coeurs] [images par lot] [latents.bin]\n",
                v[0]);
        return 1;
    }
    /* Arguments facultatifs. */
    if (c > 5)
        NC = atoi(v[5]);
    if (c > 6)
        lot = atoi(v[6]);
    if (NC < 1 || NC > 4 || lot < 1 || lot > 64)
        return 1;
    if (!(f = fopen(v[1], "rb")) || fread(h, 4, 4, f) != 4) {
        perror(v[1]);
        return 2;
    }
    N = h[0]; /* l'en-tête donne N puis M */
    if (h[1] != M || (N != 64 && N != 128))
        return 2;
    /* Poids, échelles et biais, dans l'ordre d'écriture de params_cpu (exporter.py). */
    w1 = lit(f, N * 80, 1);
    sw[0] = lit(f, N, 4);
    b[0] = lit(f, N, 4);
    for (l = 1; l < 4; l++) {
        int no = l == 3 ? M : N;
        qw[l] = lit(f, (size_t)no * 25 * N, 1);
        sw[l] = lit(f, no, 4);
        b[l] = lit(f, no, 4);
    }
    for (l = 0; l < 3; l++) {
        gb[l] = lit(f, N, 4);
        gg[l] = lit(f, N * N, 4);
        inv[l] = lit(f, N, 4);
    }
    fclose(f);
    lit_tables(v[2]);
    if (!(f = fopen(v[3], "rb"))) {
        perror(v[3]);
        return 2;
    }
    /* Images : 64*64*3 = 12288 octets chacune. Elles sont lues lot par lot. */
    fseek(f, 0, SEEK_END);
    T = ftell(f) / 12288;
    rewind(f);
    if (T < 1)
        return 2;
    img = alloue((size_t)lot * 12288);
    for (l = 1; l < 4; l++)
        xq[l] = alloue(lot * tx(l));
    acc = alloue((size_t)lot * 32 * 32 * N * 4);
    lat = alloue((size_t)lot * M * 16 * 4);
    flux = alloue((size_t)lot * 16384);
    nflux = alloue(lot * 4);
    uint8_t *tout = malloc(T * 4096), *q = tout; /* flux de toutes les tuiles bout à bout, et position d'écriture */
    uint16_t *lg = alloue(T * 2);                /* longueurs pour l'en-tête */
    if (c > 7)
        fl = fopen(v[7], "wb");
    double t[8] = {0}, tot = 0, cpu = 0; /* temps par étape, durée totale et temps de processeur */
    void (*et[8])(int) = {f_conv1, f_gdn1, f_conv2, f_gdn2, f_conv3, f_gdn3, f_conv4, f_code};
    size_t cap = T * 4096; /* taille de tout, doublée si besoin */
    for (t0 = 0; t0 < T; t0 += K) {
        K = T - t0 < lot ? T - t0 : lot; /* le dernier lot peut être incomplet */
        if (fread(img, 12288, K, f) != (size_t)K)
            return 2;
        double d = ms(), e = cpu_ms(); /* la lecture du fichier n'est pas comptée */
        for (i = 0; i < 8; i++) {
            double a = ms();
            parallele(et[i]);
            t[i] += ms() - a;
        }
        tot += ms() - d;
        cpu += cpu_ms() - e;
        /* Range les flux du lot à la suite. */
        for (i = 0; i < K; i++) {
            if ((size_t)(q - tout) + nflux[i] > cap) {
                size_t n = q - tout;
                tout = realloc(tout, cap *= 2);
                q = tout + n; /* realloc a pu déplacer le tampon */
            }
            memcpy(q, flux + (size_t)i * 16384, nflux[i]);
            q += nflux[i];
            lg[t0 + i] = nflux[i];
        }
        if (fl)
            fwrite(lat, 4, (size_t)K * M * 16, fl);
    }
    fclose(f);
    if (fl)
        fclose(fl);
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    uint32_t n = T; /* nombre de tuiles sur 32 bits, pour l'en-tête */
    /* Fichier .ais : signature, nombre de tuiles, longueurs, puis les flux bout à bout. */
    if (!(f = fopen(v[4], "wb")))
        return 3;
    fwrite("AIS1", 4, 1, f);
    fwrite(&n, 4, 1, f);
    fwrite(lg, 2, T, f);
    fwrite(tout, 1, q - tout, f);
    fclose(f);
    fprintf(stderr,
            "ms par tuile : conv1 %.2f, gdn1 %.2f, conv2 %.2f, gdn2 %.2f, conv3 %.2f, gdn3 %.2f, conv4 %.2f, codage "
            "%.2f\n",
            t[0] / T, t[1] / T, t[2] / T, t[3] / T, t[4] / T, t[5] / T, t[6] / T, t[7] / T);
    /* Ligne lue par les scripts et la plateforme : elle doit rester la dernière. bpp : bits par pixel, sur 64*64 =
     * 4096 pixels. */
    printf("{\"tuiles\": %ld, \"ms_moyen\": %.3f, \"tuiles_par_s\": %.2f, \"charge_cpu\": %.3f, \"rss_max_ko\": %ld, "
           "\"coeurs\": %d, \"fpga\": 0, \"octets\": %ld, \"bpp\": %.4f}\n",
           T, tot / T, 1e3 * T / tot, cpu / tot, ru.ru_maxrss, NC, (long)(q - tout), 8.0 * (q - tout) / T / 4096);
    return 0;
}
