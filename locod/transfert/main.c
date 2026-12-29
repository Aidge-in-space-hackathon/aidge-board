/* Coût des échanges PS/PL avec LoCod : l'accélérateur lit N mots de 32 bits en DDR puis en écrit N. */
#ifndef LOCOD_FPGA
#include "locod.h"
#include <time.h>
#endif
#define N 4096
struct p_t { int mode; int x[N]; };
struct r_t { int somme; int y[N]; };
void echange(struct p_t *param, struct r_t *result)
{
	int i, s = 0, m = param->mode;
	if (m & 1) for (i = 0; i < N; i++) s += param->x[i];
	if (m & 2) for (i = 0; i < N; i++) result->y[i] = i ^ 0x55;
	result->somme = s;
}
#ifndef LOCOD_FPGA
extern int next_addr; static void next_addr_reset(void) { next_addr = DMA_BASE_ADDR; }
static struct p_t p; static struct r_t r;
int main(void)
{
	int m, i, attendu = 0, ns[4];
	for (i = 0; i < N; i++) { p.x[i] = i * 2654435 + 7; attendu += p.x[i]; }
	init_locod(1);
	for (m = 0; m < 4; m++) {
		int faux = 0; p.mode = m; memset(&r, 0, sizeof r);
		next_addr_reset();
		FPGA(echange, &p, &r, 0);
		wait_accelerator(&r, 0);
		ns[m] = get_time_ns_FPGA(0);
		if (r.somme != ((m & 1) ? attendu : 0)) faux++;
		if (m & 2) for (i = 0; i < N; i++) faux += r.y[i] != (i ^ 0x55);
		fprintf(stderr, "mode %d : %d ns, erreurs %d\n", m, ns[m], faux);
	}
	fprintf(stderr, "lecture : %.1f cycles par mot, %.1f Mo/s ; ecriture : %.1f cycles par mot, %.1f Mo/s\n",
		(ns[1]-ns[0])/10.0/N, 4e3*N/(ns[1]-ns[0]), (ns[2]-ns[0])/10.0/N, 4e3*N/(ns[2]-ns[0]));
	deinit_locod(); return 0;
}
#endif
