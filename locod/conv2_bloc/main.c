/* Bloc de la conv 2 de ft98 (premiers 16 canaux d'entrée et de sortie), INT8, noyau 5x5, pas 2.
 * Généré par gen.py : ne pas modifier ici. Entrées et poids sont copiés dans les mémoires du FPGA, puis multipliés 16 par 16
 * pour chaque sortie calculée en parallèle.
 * Le fichier est compilé deux fois : pour le processeur, et par Bambu pour le FPGA (LOCOD_FPGA défini). */
#ifndef LOCOD_FPGA
#include "locod.h"
#include <time.h>
#include "donnees.h"
#endif
/* Fréquence réelle du FPGA pendant l'essai, pour convertir les durées. */
#ifndef FREQ_MHZ
#define FREQ_MHZ 100
#endif
#define COTE 36      /* entrée 32x32 avec un bord de 2 */
#define SORTIE 16    /* côté de la sortie */
/* Paramètres et résultat, échangés avec le FPGA par mots de 32 bits. */
struct p_t { int x[COTE*COTE*4]; int w[16*25*4]; };   /* 4 canaux INT8 par mot */
struct r_t { int y[SORTIE*SORTIE*8]; };               /* 2 sorties INT16 par mot */
/* Fonction accélérée. n : prochain mot de résultat ; g : passe ; b : case de poids ; a, base : cases d'entrée. */
void bloc_conv(struct p_t *param, struct r_t *result)
{
	signed char x0[COTE*COTE];
	signed char x1[COTE*COTE];
	signed char x2[COTE*COTE];
	signed char x3[COTE*COTE];
	signed char x4[COTE*COTE];
	signed char x5[COTE*COTE];
	signed char x6[COTE*COTE];
	signed char x7[COTE*COTE];
	signed char x8[COTE*COTE];
	signed char x9[COTE*COTE];
	signed char x10[COTE*COTE];
	signed char x11[COTE*COTE];
	signed char x12[COTE*COTE];
	signed char x13[COTE*COTE];
	signed char x14[COTE*COTE];
	signed char x15[COTE*COTE];
	signed char w0_0[256]; signed char w0_1[256]; signed char w0_2[256]; signed char w0_3[256]; signed char w0_4[256]; signed char w0_5[256]; signed char w0_6[256]; signed char w0_7[256]; signed char w0_8[256]; signed char w0_9[256]; signed char w0_10[256]; signed char w0_11[256]; signed char w0_12[256]; signed char w0_13[256]; signed char w0_14[256]; signed char w0_15[256];
	signed char w1_0[256]; signed char w1_1[256]; signed char w1_2[256]; signed char w1_3[256]; signed char w1_4[256]; signed char w1_5[256]; signed char w1_6[256]; signed char w1_7[256]; signed char w1_8[256]; signed char w1_9[256]; signed char w1_10[256]; signed char w1_11[256]; signed char w1_12[256]; signed char w1_13[256]; signed char w1_14[256]; signed char w1_15[256];
	int i, k, v, oy, ox, g, ky, kx, a, b, base, n = 0;
	/* Copie de l'entrée : une mémoire par canal. */
	for (i = 0; i < COTE*COTE; i++) { v = param->x[4*i+0]; x0[i] = (signed char)(v >> 0); x1[i] = (signed char)(v >> 8); x2[i] = (signed char)(v >> 16); x3[i] = (signed char)(v >> 24); }
	for (i = 0; i < COTE*COTE; i++) { v = param->x[4*i+1]; x4[i] = (signed char)(v >> 0); x5[i] = (signed char)(v >> 8); x6[i] = (signed char)(v >> 16); x7[i] = (signed char)(v >> 24); }
	for (i = 0; i < COTE*COTE; i++) { v = param->x[4*i+2]; x8[i] = (signed char)(v >> 0); x9[i] = (signed char)(v >> 8); x10[i] = (signed char)(v >> 16); x11[i] = (signed char)(v >> 24); }
	for (i = 0; i < COTE*COTE; i++) { v = param->x[4*i+3]; x12[i] = (signed char)(v >> 0); x13[i] = (signed char)(v >> 8); x14[i] = (signed char)(v >> 16); x15[i] = (signed char)(v >> 24); }
	/* Copie des poids : une mémoire par canal d'entrée et par sortie parallèle. */
	for (g = 0; g < 8; g++) for (k = 0; k < 25; k++) { v = param->w[((2*g+0)*25+k)*4+0]; i = (g << 5) + k; w0_0[i] = (signed char)(v >> 0); w0_1[i] = (signed char)(v >> 8); w0_2[i] = (signed char)(v >> 16); w0_3[i] = (signed char)(v >> 24); }
	for (g = 0; g < 8; g++) for (k = 0; k < 25; k++) { v = param->w[((2*g+0)*25+k)*4+1]; i = (g << 5) + k; w0_4[i] = (signed char)(v >> 0); w0_5[i] = (signed char)(v >> 8); w0_6[i] = (signed char)(v >> 16); w0_7[i] = (signed char)(v >> 24); }
	for (g = 0; g < 8; g++) for (k = 0; k < 25; k++) { v = param->w[((2*g+0)*25+k)*4+2]; i = (g << 5) + k; w0_8[i] = (signed char)(v >> 0); w0_9[i] = (signed char)(v >> 8); w0_10[i] = (signed char)(v >> 16); w0_11[i] = (signed char)(v >> 24); }
	for (g = 0; g < 8; g++) for (k = 0; k < 25; k++) { v = param->w[((2*g+0)*25+k)*4+3]; i = (g << 5) + k; w0_12[i] = (signed char)(v >> 0); w0_13[i] = (signed char)(v >> 8); w0_14[i] = (signed char)(v >> 16); w0_15[i] = (signed char)(v >> 24); }
	for (g = 0; g < 8; g++) for (k = 0; k < 25; k++) { v = param->w[((2*g+1)*25+k)*4+0]; i = (g << 5) + k; w1_0[i] = (signed char)(v >> 0); w1_1[i] = (signed char)(v >> 8); w1_2[i] = (signed char)(v >> 16); w1_3[i] = (signed char)(v >> 24); }
	for (g = 0; g < 8; g++) for (k = 0; k < 25; k++) { v = param->w[((2*g+1)*25+k)*4+1]; i = (g << 5) + k; w1_4[i] = (signed char)(v >> 0); w1_5[i] = (signed char)(v >> 8); w1_6[i] = (signed char)(v >> 16); w1_7[i] = (signed char)(v >> 24); }
	for (g = 0; g < 8; g++) for (k = 0; k < 25; k++) { v = param->w[((2*g+1)*25+k)*4+2]; i = (g << 5) + k; w1_8[i] = (signed char)(v >> 0); w1_9[i] = (signed char)(v >> 8); w1_10[i] = (signed char)(v >> 16); w1_11[i] = (signed char)(v >> 24); }
	for (g = 0; g < 8; g++) for (k = 0; k < 25; k++) { v = param->w[((2*g+1)*25+k)*4+3]; i = (g << 5) + k; w1_12[i] = (signed char)(v >> 0); w1_13[i] = (signed char)(v >> 8); w1_14[i] = (signed char)(v >> 16); w1_15[i] = (signed char)(v >> 24); }
	/* Calcul : pour chaque position de sortie et chaque passe, somme sur les 25 points du noyau. */
	for (oy = 0; oy < SORTIE; oy++) for (ox = 0; ox < SORTIE; ox++) for (g = 0; g < 8; g++) {
		int s0 = 0, s1 = 0;
		base = (2*oy)*COTE + 2*ox; b = g << 5;
		for (ky = 0; ky < 5; ky++) {
			for (kx = 0; kx < 5; kx++) {
				a = base + kx;
				int e0 = x0[a], e1 = x1[a], e2 = x2[a], e3 = x3[a], e4 = x4[a], e5 = x5[a], e6 = x6[a], e7 = x7[a], e8 = x8[a], e9 = x9[a], e10 = x10[a], e11 = x11[a], e12 = x12[a], e13 = x13[a], e14 = x14[a], e15 = x15[a];
				s0 += ((((e0*w0_0[b]+e1*w0_1[b])+(e2*w0_2[b]+e3*w0_3[b]))+((e4*w0_4[b]+e5*w0_5[b])+(e6*w0_6[b]+e7*w0_7[b])))+(((e8*w0_8[b]+e9*w0_9[b])+(e10*w0_10[b]+e11*w0_11[b]))+((e12*w0_12[b]+e13*w0_13[b])+(e14*w0_14[b]+e15*w0_15[b]))));
				s1 += ((((e0*w1_0[b]+e1*w1_1[b])+(e2*w1_2[b]+e3*w1_3[b]))+((e4*w1_4[b]+e5*w1_5[b])+(e6*w1_6[b]+e7*w1_7[b])))+(((e8*w1_8[b]+e9*w1_9[b])+(e10*w1_10[b]+e11*w1_11[b]))+((e12*w1_12[b]+e13*w1_13[b])+(e14*w1_14[b]+e15*w1_15[b]))));
				b++;
			}
			base += COTE;
		}
		result->y[n+0] = (s0 & 0xffff) | (s1 << 16);
		n += 1;
	}
}
#ifndef LOCOD_FPGA
/* Même calcul écrit simplement pour le processeur : c'est la référence de vitesse.
 * x : entrée (y, x, canal) ; w : poids (sortie, ky, kx, canal) ; y : sommes (y, x, sortie). */
static void conv_cpu(const signed char *x, const signed char *w, short *y)
{
	int oy, ox, o, ky, kx, c;
	for (oy = 0; oy < SORTIE; oy++) for (ox = 0; ox < SORTIE; ox++) for (o = 0; o < 16; o++) {
		int s = 0;
		for (ky = 0; ky < 5; ky++) { const signed char *a = x + ((2*oy+ky)*COTE + 2*ox)*16, *b = w + (o*25 + ky*5)*16;
			for (c = 0; c < 80; c++) s += a[c]*b[c]; }
		*y++ = s;
	}
}
/* Horloge en millisecondes. */
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec*1e3 + t.tv_nsec/1e6; }
/* Nombre de valeurs différentes du résultat attendu. */
static int faux(const short *y) { int i, f = 0; for (i = 0; i < SORTIE*SORTIE*16; i++) f += y[i] != ATTENDU[i]; return f; }
static struct p_t p; static struct r_t r;
/* Compare le processeur et le FPGA sur le même bloc : justesse, puis durée. Renvoie 1 si le FPGA se trompe. */
int main(void)
{
	int i, f_fpga, f_cpu; double t0, t1, tc = 0; static short y[SORTIE*SORTIE*16];
	memcpy(p.x, ENTREE, sizeof p.x); memcpy(p.w, POIDS, sizeof p.w);
	/* Processeur : moyenne de 10 passages. */
	for (i = 0; i < 10; i++) { t0 = ms(); conv_cpu(ENTREE, POIDS, y); tc += ms() - t0; }
	f_cpu = faux(y);
	/* FPGA : appel LoCod, qui copie les paramètres, lance le calcul, attend et copie le résultat. */
	init_locod(1);
	t0 = ms();
	FPGA(bloc_conv, &p, &r, 0);
	wait_accelerator(&r, 0);
	t1 = ms();
	f_fpga = faux((short *)r.y);
	fprintf(stderr, "valeurs verifiees : %d ; erreurs FPGA %d, erreurs CPU %d\n", SORTIE*SORTIE*16, f_fpga, f_cpu);
	/* LoCod convertit les cycles en supposant 100 MHz : on corrige avec la fréquence réelle. */
	fprintf(stderr, "FPGA : %.3f ms dans l'accelerateur, %.3f ms vus du programme ; CPU (INT8, 1 coeur) : %.3f ms\n", get_time_ns_FPGA(0)/1e6*100/FREQ_MHZ, t1-t0, tc/10);
	deinit_locod();
	return f_fpga != 0;
}
#endif
