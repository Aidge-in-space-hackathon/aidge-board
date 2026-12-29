"""Écrit main.c (format LoCod) : bloc de convolution INT8 5x5 pas 2, 16 entrées x 16 sorties, sortie 16x16, 4 sorties en parallèle."""
import sys
P=int(sys.argv[1]); G=16//P; S={8:4,4:5,2:6}[G] if 0 else 5
L=[]
A=L.append
A('''/* Bloc de la conv 2 de ft98 (premiers 16 canaux d'entrée et de sortie), INT8, noyau 5x5, pas 2.
 * Généré par gen.py. Entrées et poids sont copiés en BRAM, puis 64 multiplications par pas. */
#ifndef LOCOD_FPGA
#include "locod.h"
#include <time.h>
#include "donnees.h"
#endif
#ifndef FREQ_MHZ
#define FREQ_MHZ 100
#endif
#define COTE 36
#define SORTIE 16
struct p_t { int x[COTE*COTE*4]; int w[16*25*4]; };   /* 4 canaux INT8 par mot */
struct r_t { int y[SORTIE*SORTIE*8]; };               /* 2 sorties INT16 par mot */
void bloc_conv(struct p_t *param, struct r_t *result)
{''')
for c in range(16): A(f'\tsigned char x{c}[COTE*COTE];')
for o in range(P):
    A('\t'+' '.join(f'signed char w{o}_{c}[{32*G}];' for c in range(16)))
A('\tint i, k, v, oy, ox, g, ky, kx, a, b, base, n = 0;')
for q in range(4):
    A(f'\tfor (i = 0; i < COTE*COTE; i++) {{ v = param->x[4*i+{q}]; '+' '.join(f'x{4*q+j}[i] = (signed char)(v >> {8*j});' for j in range(4))+' }')
for o in range(P):
    for q in range(4):
        A(f'\tfor (g = 0; g < {G}; g++) for (k = 0; k < 25; k++) {{ v = param->w[(({P}*g+{o})*25+k)*4+{q}]; i = (g << 5) + k; '+' '.join(f'w{o}_{4*q+j}[i] = (signed char)(v >> {8*j});' for j in range(4))+' }')
A('''\tfor (oy = 0; oy < SORTIE; oy++) for (ox = 0; ox < SORTIE; ox++) for (g = 0; g < '''+str(G)+'''; g++) {
\t\tint '''+', '.join(f's{o} = 0' for o in range(P))+''';
\t\tbase = (2*oy)*COTE + 2*ox; b = g << 5;
\t\tfor (ky = 0; ky < 5; ky++) {
\t\t\tfor (kx = 0; kx < 5; kx++) {
\t\t\t\ta = base + kx;''')
A('\t\t\t\tint '+', '.join(f'e{c} = x{c}[a]' for c in range(16))+';')
for o in range(P):
    t=[f'e{c}*w{o}_{c}[b]' for c in range(16)]
    while len(t)>1: t=[f'({t[i]}+{t[i+1]})' for i in range(0,len(t),2)]
    A(f'\t\t\t\ts{o} += {t[0]};')
A('''\t\t\t\tb++;
\t\t\t}
\t\t\tbase += COTE;
\t\t}
'''+''.join(f'\t\tresult->y[n+{q}] = (s{2*q} & 0xffff) | (s{2*q+1} << 16);\n' for q in range(P//2))+'''\t\tn += '''+str(P//2)+''';
\t}
}
#ifndef LOCOD_FPGA
/* Même calcul écrit simplement pour le processeur : c'est la référence de vitesse. */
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
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec*1e3 + t.tv_nsec/1e6; }
static int faux(const short *y) { int i, f = 0; for (i = 0; i < SORTIE*SORTIE*16; i++) f += y[i] != ATTENDU[i]; return f; }
static struct p_t p; static struct r_t r;
int main(void)
{
	int i, f_fpga, f_cpu; double t0, t1, tc = 0; static short y[SORTIE*SORTIE*16];
	memcpy(p.x, ENTREE, sizeof p.x); memcpy(p.w, POIDS, sizeof p.w);
	for (i = 0; i < 10; i++) { t0 = ms(); conv_cpu(ENTREE, POIDS, y); tc += ms() - t0; }
	f_cpu = faux(y);
	init_locod(1);
	t0 = ms();
	FPGA(bloc_conv, &p, &r, 0);
	wait_accelerator(&r, 0);
	t1 = ms();
	f_fpga = faux((short *)r.y);
	fprintf(stderr, "valeurs verifiees : %d ; erreurs FPGA %d, erreurs CPU %d\\n", SORTIE*SORTIE*16, f_fpga, f_cpu);
	fprintf(stderr, "FPGA : %.3f ms dans l'accelerateur, %.3f ms vus du programme ; CPU (INT8, 1 coeur) : %.3f ms\\n", get_time_ns_FPGA(0)/1e6*100/FREQ_MHZ, t1-t0, tc/10);
	deinit_locod();
	return f_fpga != 0;
}
#endif''')
open('main.c','w').write('\n'.join(L)+'\n')
