/* Mesure du coût des échanges entre le FPGA et la mémoire avec LoCod : l'accélérateur lit N mots de 32 bits, puis en écrit N.
 * Quatre essais : rien (0), lecture seule (1), écriture seule (2), les deux (3). L'essai 0 donne le temps fixe d'un appel, retiré
 * des autres. Le fichier est compilé deux fois : pour le processeur, et par Bambu pour le FPGA (LOCOD_FPGA défini). */
#ifndef LOCOD_FPGA
#include "locod.h"
#include <time.h>
#endif
#define N 4096 /* mots échangés */
/* Paramètres lus par l'accélérateur. */
struct p_t {
    int mode; /* bit 0 : lire, bit 1 : écrire */
    int x[N];
};

/* Résultat écrit par l'accélérateur. */
struct r_t {
    int somme; /* somme des mots lus : oblige à les lire vraiment */
    int y[N];
};

/* Fonction accélérée. */
void echange(struct p_t *param, struct r_t *result)
{
    int i, s = 0, m = param->mode;
    if (m & 1) /* lecture de N mots */
        for (i = 0; i < N; i++)
            s += param->x[i];
    if (m & 2) /* écriture de N mots */
        for (i = 0; i < N; i++)
            result->y[i] = i ^ 0x55;
    result->somme = s;
}
#ifndef LOCOD_FPGA /* la suite ne concerne que le processeur */
extern int next_addr;

/* Rend à LoCod toute sa zone d'échange : elle serait épuisée après plusieurs appels. */
static void next_addr_reset(void)
{
    next_addr = DMA_BASE_ADDR;
}
static struct p_t p;
static struct r_t r;

/* Lance les quatre essais, vérifie les valeurs, puis affiche les débits. */
int main(void)
{
    int m, i, attendu = 0, ns[4]; /* attendu : somme correcte ; ns : durée de chaque essai */
    for (i = 0; i < N; i++) {
        p.x[i] = i * 2654435 + 7;
        attendu += p.x[i];
    }
    init_locod(1);
    for (m = 0; m < 4; m++) {
        int faux = 0;
        p.mode = m;
        memset(&r, 0, sizeof r);
        next_addr_reset();
        /* Appel LoCod : copie des paramètres, départ, attente, copie du résultat. */
        FPGA(echange, &p, &r, 0);
        wait_accelerator(&r, 0);
        ns[m] = get_time_ns_FPGA(0);
        /* Contrôle du résultat, selon ce que l'essai demandait. */
        if (r.somme != ((m & 1) ? attendu : 0))
            faux++;
        if (m & 2)
            for (i = 0; i < N; i++)
                faux += r.y[i] != (i ^ 0x55);
        fprintf(stderr, "mode %d : %d ns, erreurs %d\n", m, ns[m], faux);
    }
    /* Le FPGA est à 100 MHz : 10 ns par cycle, 4 octets par mot. */
    fprintf(stderr, "lecture : %.1f cycles par mot, %.1f Mo/s ; ecriture : %.1f cycles par mot, %.1f Mo/s\n",
            (ns[1] - ns[0]) / 10.0 / N, 4e3 * N / (ns[1] - ns[0]), (ns[2] - ns[0]) / 10.0 / N,
            4e3 * N / (ns[2] - ns[0]));
    deinit_locod();
    return 0;
}
#endif
