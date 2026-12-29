/* Encodeur complet sur PYNQ-Z2 : convolutions et sommes des GDN sur le FPGA (fpga/moteur.v), le reste sur les deux cœurs, en parallèle.
 * Le FPGA lit et écrit par le port ACP, cohérent avec les caches : aucune copie. Plusieurs lots avancent en même temps.
 * usage : encodeur_fpga params.bin tables.bin images.bin sortie.ais [coeurs] [images par lot] [lots] [latents.bin|-] [passages]
 * images.bin : tuiles RGB 64x64 en octets (y, x, canal). sortie.ais : "AIS1", nombre de tuiles, longueurs (uint16), flux.
 * MHZ=90.9 dans l'environnement : fréquence du FPGA, pour estimer les attentes. -DEMUL : moteur simulé en C, sans carte.
 * Dernière ligne affichée : JSON des mesures. */
#define _GNU_SOURCE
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
#define M 192
#define N 128
#include "codage.h"
#define KO 1024u
#define T_IN (256*KO)
#define T_S (512*KO)
#define TUILE (T_IN + 2*T_S)                                         /* entrée du FPGA, sortie des convolutions, sommes des GDN */
#define MAXL 16
#define MAXB 6
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec*1e3 + t.tv_nsec/1e6; }
static double cpu_ms(void) { struct rusage r; getrusage(RUSAGE_SELF, &r); return (r.ru_utime.tv_sec + r.ru_stime.tv_sec)*1e3 + (r.ru_utime.tv_usec + r.ru_stime.tv_usec)/1e3; }
static void *alloue(size_t n) { void *p; if (posix_memalign(&p, 64, n)) exit(9); memset(p, 0, n); return p; }
static float *sw[4], *b[4], *isx[3], *beta[3], *sg[3], *inv[3];
static uint8_t *zone; static volatile uint32_t *reg;
static const uint8_t *tuiles; static long T; static uint16_t *lg; static uint8_t *flux; static float *lat;
/* --- mémoire physique : un bloc contigu par tuile et un pour les poids, vus à la suite par /dev/mem (cache actif) --- */
static uint32_t phys_bloc[MAXL*MAXB + 1]; static size_t zpoids;
static uint32_t phys(size_t o) { size_t i = o < zpoids ? o/TUILE : zpoids/TUILE; return phys_bloc[i] + (uint32_t)(o - i*TUILE); }
#ifndef EMUL
static int cmp64(const void *a, const void *c) { uint64_t x = *(uint64_t *)a, y = *(uint64_t *)c; return x < y ? -1 : x > y; }
static int reserve(int nb, size_t tpoids, int fd)                  /* 0 si tous les blocs sont trouvés */
{
	const size_t pg = 4096, max = 300u << 20, n = max/pg; size_t i, j, m = 0, r; int pm = open("/proc/self/pagemap", O_RDONLY), b_ = nb;
	uint8_t *a = mmap(NULL, max, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); uint64_t *e = malloc(n*16); uint8_t *garde = calloc(n, 1);
	if (pm < 0 || a == MAP_FAILED || !e || !garde) { perror("memoire"); exit(5); }
	for (i = 0; i < n; i++) {
		if (!(i & 1023)) { long libre = 0; char l[96]; FILE *f = fopen("/proc/meminfo", "r"); while (f && fgets(l, sizeof l, f)) if (sscanf(l, "MemAvailable: %ld", &libre) == 1) break; if (f) fclose(f); if (libre < 60000) break; }
		a[i*pg] = 1; m = i + 1; }
	for (i = 0; i < m; i++) { uint64_t v; if (pread(pm, &v, 8, ((uintptr_t)(a + i*pg)/pg)*8) != 8) exit(5); e[2*i] = v & ((1ull << 55) - 1); e[2*i+1] = i; }
	qsort(e, m, 16, cmp64);
	for (i = 0; i < m && b_ >= 0; i = j) {                          /* suites de pages : le bloc des poids d'abord, puis les tuiles */
		for (j = i + 1; j < m && e[2*j] == e[2*j-2] + 1; j++) ;
		while (b_ >= 0 && e[2*i]) { size_t np = (b_ == nb ? tpoids + pg - 1 : TUILE)/pg; if (j - i < np) break; phys_bloc[b_] = e[2*i]*pg; for (r = 0; r < np; r++) garde[e[2*(i+r)+1]] = 1;
			if (mmap(zone + (size_t)b_*TUILE, np*pg, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, phys_bloc[b_]) == MAP_FAILED) { perror("/dev/mem"); exit(5); } i += np; b_--; } }
	if (b_ >= 0) { munmap(a, max); free(e); free(garde); close(pm); return b_ + 1; }
	for (i = 0; i < m; i++) if (garde[i]) { if (mlock(a + i*pg, pg)) perror("mlock"); } else madvise(a + i*pg, pg, MADV_DONTNEED);
	for (i = 0; i < m; i++) { uint64_t v, w; if (pread(pm, &v, 8, ((uintptr_t)(a + e[2*i+1]*pg)/pg)*8) != 8) exit(5); w = v & ((1ull << 55) - 1); if (garde[e[2*i+1]] && w != e[2*i]) { fprintf(stderr, "page deplacee\n"); exit(5); } }
	free(e); free(garde); close(pm); return 0;
}
#endif
static void ouvre(int nb, size_t tpoids)
{
	size_t t = (size_t)nb*TUILE + ((tpoids + 4095) & ~4095u); int i; zpoids = (size_t)nb*TUILE;
#ifdef EMUL
	zone = alloue(t); for (i = 0; i <= nb; i++) phys_bloc[i] = 0x10000000 + i*TUILE; static uint32_t fr[16]; reg = fr;
#else
	int fd = open("/dev/mem", O_RDWR), fr = open("/dev/mem", O_RDWR | O_SYNC), man = 1;
	reg = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fr, 0x43C00000); zone = mmap(NULL, t, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	if (fd < 0 || reg == MAP_FAILED || zone == MAP_FAILED) { perror("/dev/mem"); exit(5); }
	if (reg[13] != 0x4D4F5431) { fprintf(stderr, "moteur absent du FPGA (signature %08x)\n", reg[13]); exit(6); }
	for (i = 0; i < 8 && man; i++) { if (i) usleep(200000); man = reserve(nb, tpoids, fd); }
	if (man) { fprintf(stderr, "memoire trop morcelee : %d blocs manquants, reduire le nombre de lots\n", man); exit(5); }
	fprintf(stderr, "%d blocs reserves, %zu Ko, essai %d\n", nb + 1, t/1024, i);
#endif
}
/* --- commandes du moteur --- */
static double mhz = 100, occupe; static uint64_t cycles;
#ifdef EMUL
static int8_t wm[1024][256];
static void emule(const uint32_t *c)
{
	uint32_t op = c[4]; const int8_t *s = (int8_t *)zone + (c[0] - 0x10000000); static int8_t xm[8192][16]; int i, j, p, q, l, y, x, g, k, o;
	if (op & 1) for (i = 0; i < (int)c[5]*128; i++) wm[c[6] + i/256][i%256] = s[i];
	if (op & 2) { if (c[5] > 1024) abort(); memcpy(xm, s, c[5]*128); }
	if (op & 4) { int tw = c[7] & 255, th = c[7] >> 8 & 255, ow = c[7] >> 16 & 255, oh = c[7] >> 24, G = c[8] & 31, K = c[8] >> 8 & 7, S = c[8] >> 12 & 3, B = c[8] >> 14 & 3, V = (int8_t)(c[8] >> 16), gm = c[8] >> 24 & 31, np = c[9] & 31;
		for (i = 0; i < oh; i++) for (j = 0; j < ow; j++) for (p = 0; p < np; p++) { int32_t a[16] = {0}; int r = c[6] + p*K*K*G, n = 0;
			for (l = 0; l < K; l++) for (k = 0; k < K; k++) for (g = 0; g < G; g++, r++, n++) { y = i*S - B + l; x = j*S - B + k; int8_t *xx = y >= 0 && x >= 0 && y < th && x < tw ? xm[(y*tw + x)*G + g] : NULL;
				if (gm && g == gm) for (o = 0; o < 16; o++) a[o] = (uint32_t)a[o] << 7;
				for (o = 0; o < 8; o++) for (q = 0; q < 16; q++) { int w0 = wm[r][o*32+2*q], w1 = wm[r][o*32+2*q+1] + (w0 < 0), v = xx ? xx[q] : V; a[2*o] += w0*v; a[2*o+1] += w1*v; } }
			memcpy(zone + (c[1] - 0x10000000) + (size_t)(i*ow + j)*(c[9] >> 16) + p*64, a, 64); } }
}
#endif
static void cmd(size_t src, size_t dst, int op, int raf, int wb, int tw, int th, int ow, int oh, int g, int k, int s, int bord, int vide, int gm, int np, int dpos)
{
	uint32_t c[11] = {phys(src), phys(dst), 0, 0, op, raf, wb, tw | th << 8 | ow << 16 | (uint32_t)oh << 24, g | k << 8 | s << 12 | bord << 14 | (vide & 255) << 16 | gm << 24, np | (uint32_t)dpos << 16, tw*g | (uint32_t)(s*tw*g) << 16};
#ifdef EMUL
	emule(c);
#else
	int i; double d = ms(), at; long r = k*k*g < 8 ? 8 : k*k*g, cy = raf*16L + (op & 4 ? (long)ow*oh*np*r : 0) + 60;
	for (i = 0; i < 11; i++) if (i != 2 && i != 3) reg[i+2] = c[i];
	__sync_synchronize(); reg[0] = 1; (void)reg[4]; reg[0] = 0;
	at = cy/mhz/1e3 - 0.12; if (at > 0.05) { struct timespec t = {0, (long)(at*1e6)}; nanosleep(&t, NULL); }
	while (!(reg[4] & 1)) { if (ms() - d > 200) { fprintf(stderr, "moteur bloque (op %d)\n", op); _exit(7); } }
	cycles += reg[5]; __sync_synchronize(); occupe += ms() - d;
#endif
}
/* --- parties sur processeur ; S, Z et l'entrée sont rangés (y, x, canal) --- */
static void prepare(const uint8_t *im, int8_t *x)                  /* fenêtres 5x5 de l'image : 5 lignes de 15 octets par position */
{
	static __thread int8_t p[68][68*3 + 16]; int i, j, l; const uint8x16_t s = vdupq_n_u8(0x80); memset(p, -128, sizeof p);
	for (i = 0; i < 64; i++) for (j = 0; j < 192; j += 16) vst1q_s8(p[i+2] + 6 + j, vreinterpretq_s8_u8(veorq_u8(vld1q_u8(im + i*192 + j), s)));
	for (i = 0; i < 32; i++) for (j = 0; j < 32; j++) for (l = 0; l < 5; l++, x += 16) vst1q_s8(x, vld1q_s8(p[2*i+l] + 6*j));
}
static inline float32x4_t lin(const int32_t *s, const float *a, const float *c) { return vmlaq_f32(vld1q_f32(c), vcvtq_f32_s32(vld1q_s32(s)), vld1q_f32(a)); }
static void carre(int l, int n, const int32_t *S, int8_t *x)       /* y² sur 14 bits : octets hauts puis octets bas */
{
	int i, c; const float32x4_t d = vdupq_n_f32(.5f); const uint16x8_t mx = vdupq_n_u16(16383), m7 = vdupq_n_u16(127);
	for (i = 0; i < n; i++, S += N, x += 2*N) { __builtin_prefetch(S + 2*N); for (c = 0; c < N; c += 16) { uint16x8_t u[2]; int k; if (!(c & 31)) __builtin_prefetch(S + N + N/2 + c);
		for (k = 0; k < 2; k++) { float32x4_t p = lin(S+c+8*k, sw[l]+c+8*k, b[l]+c+8*k), q = lin(S+c+8*k+4, sw[l]+c+8*k+4, b[l]+c+8*k+4);
			p = vmlaq_f32(d, vmulq_f32(p, p), vld1q_f32(isx[l]+c+8*k)); q = vmlaq_f32(d, vmulq_f32(q, q), vld1q_f32(isx[l]+c+8*k+4));
			u[k] = vminq_u16(vcombine_u16(vqmovn_u32(vcvtq_u32_f32(p)), vqmovn_u32(vcvtq_u32_f32(q))), mx); }
		vst1q_u8((uint8_t *)x + c, vcombine_u8(vshrn_n_u16(u[0], 7), vshrn_n_u16(u[1], 7))); vst1q_u8((uint8_t *)x + N + c, vcombine_u8(vmovn_u16(vandq_u16(u[0], m7)), vmovn_u16(vandq_u16(u[1], m7)))); } }
}
static inline int32x4_t fin4(int l, int c, const int32_t *S, const int32_t *Z)
{
	float32x4_t y = lin(S+c, sw[l]+c, b[l]+c), z = lin(Z+c, sg[l]+c, beta[l]+c), r = vrsqrteq_f32(z);
	r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(z, r), r)); r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(z, r), r)); y = vmulq_f32(vmulq_f32(y, r), vld1q_f32(inv[l]+c));
	return vcvtq_s32_f32(vaddq_f32(y, vbslq_f32(vcltq_f32(y, vdupq_n_f32(0)), vdupq_n_f32(-.5f), vdupq_n_f32(.5f))));
}
static void divise(int l, int n, const int32_t *S, const int32_t *Z, int8_t *x)
{
	int i, c; const int8x16_t mn = vdupq_n_s8(-127);
	for (i = 0; i < n; i++, S += N, Z += N, x += N) for (c = 0; c < N; c += 16) { if (!(c & 31)) { __builtin_prefetch(S + N + c); __builtin_prefetch(Z + N + c); }
		int16x8_t p = vcombine_s16(vqmovn_s32(fin4(l, c, S, Z)), vqmovn_s32(fin4(l, c+4, S, Z))), q = vcombine_s16(vqmovn_s32(fin4(l, c+8, S, Z)), vqmovn_s32(fin4(l, c+12, S, Z)));
		vst1q_s8(x + c, vmaxq_s8(vcombine_s8(vqmovn_s16(p), vqmovn_s16(q)), mn)); }
}
/* --- étapes : paires sur processeur (tuile par tuile), impaires sur FPGA (lot entier) --- */
typedef struct { int st, n, pris, faits; long t0; } lot_t;
static lot_t lots[MAXB]; static int NC = 2, L = 4, B = 3; static long suivant; static int restants; static double tcpu[8];
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static const int PX[3] = {1024, 256, 64};
static size_t base(int k, int t) { return ((size_t)k*L + t)*TUILE; }
static void etape_cpu(int k, int t, int e)
{
	uint8_t *z = zone + base(k, t); int8_t *in = (int8_t *)z; int32_t *S = (int32_t *)(z + T_IN), *Z = (int32_t *)(z + T_IN + T_S); long id = lots[k].t0 + t; int l = (e-1)/2;
	if (e == 0) prepare(tuiles + id*12288, in);
	else if (e == 7) { float y[M*16]; int o, i; for (i = 0; i < 16; i++) for (o = 0; o < M; o++) y[o*16+i] = S[i*M+o]*sw[3][o] + b[3][o]; lg[id] = code_tuile(y, flux + id*2048); if (lg[id] > 2048) { fprintf(stderr, "flux trop long\n"); _exit(8); } if (lat) memcpy(lat + id*M*16, y, sizeof y); }
	else if (e & 1) carre(l, PX[l], S, in); else divise(l, PX[l], S, Z, in);
}
static int r_gdn = -1, r_dalle = -1;                                 /* poids présents : dalle de convolution (lignes 0 à 799), conv1 (800), GDN (840) */
static void dalle(int d) { if (r_dalle != d) { cmd(zpoids + 256*(40 + 384) + (size_t)d*204800, 0, 1, 1600, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); r_dalle = d; } }
static void etape_fpga(int k, int e)
{
	int t, d, n = lots[k].n; const int s = T_IN;
	if (e == 0) { for (t = 0; t < n; t++) cmd(base(k, t), base(k, t) + s, 6, 640, 800, 32, 32, 32, 32, 5, 1, 1, 0, 0, 0, 8, 512); return; }
	if (e & 1) { int l = e/2, c = 32 >> l, h = l ? c : 16, i; if (r_gdn != l) { cmd(zpoids + 256*(40 + 128*l), 0, 1, 256, 840, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); r_gdn = l; }
		for (t = 0; t < n; t++) for (i = 0; i < c; i += h) cmd(base(k, t) + i*c*256, base(k, t) + s + T_S + i*c*512, 6, c*h*2, 840, c, h, c, h, 16, 1, 1, 0, 0, 8, 8, 512); return; }
	{ int l = e/2, c = 64 >> l, nd = l == 3 ? 3 : 2, dep = l == 1 ? 0 : l == 2 ? 2 : 4, q;                       /* conv l+1 : 64 sorties par dalle, dalle déjà chargée d'abord */
		int d0 = r_dalle >= dep && r_dalle < dep + nd ? r_dalle - dep : 0;
		for (q = 0; q < nd; q++) { d = (d0 + q) % nd;
			dalle(dep + d); for (t = 0; t < n; t++) cmd(base(k, t), base(k, t) + s + d*256, 6, c*c, 0, c, c, c/2, c/2, 8, 5, 2, 2, 0, 0, 4, l == 3 ? 768 : 512); } }
}
static void charge(int k) { lot_t *q = lots + k; q->t0 = suivant; q->n = T - suivant < L ? T - suivant : L; suivant += q->n; q->st = q->n ? 0 : 99; q->pris = q->faits = 0; if (!q->n) restants--; }
static void *ouvrier(void *a)
{
	(void)a; pthread_mutex_lock(&mx);
	while (restants) {
		int k, m = -1; for (k = 0; k < B; k++) if (lots[k].st < 99 && !(lots[k].st & 1) && lots[k].pris < lots[k].n && (m < 0 || lots[k].st > lots[m].st)) m = k;
		if (m < 0) { pthread_cond_wait(&cv, &mx); continue; }
		int t = lots[m].pris++, e = lots[m].st/2; pthread_mutex_unlock(&mx); double d = ms(); etape_cpu(m, t, e); d = ms() - d; pthread_mutex_lock(&mx); tcpu[e] += d;
		if (++lots[m].faits == lots[m].n) { if (lots[m].st == 14) charge(m); else { lots[m].st++; lots[m].pris = lots[m].faits = 0; } pthread_cond_broadcast(&cv); }
	}
	pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mx); return NULL;
}
static void *pilote(void *a)
{
	(void)a; struct sched_param p = {.sched_priority = 10}; pthread_setschedparam(pthread_self(), SCHED_FIFO, &p); pthread_mutex_lock(&mx);
	while (restants) {
		int k, m = -1; for (k = 0; k < B; k++) if (lots[k].st < 99 && (lots[k].st & 1) && (m < 0 || lots[k].st > lots[m].st)) m = k;
		if (m < 0) { pthread_cond_wait(&cv, &mx); continue; }
		pthread_mutex_unlock(&mx); etape_fpga(m, lots[m].st/2); pthread_mutex_lock(&mx); lots[m].st++; lots[m].pris = lots[m].faits = 0; pthread_cond_broadcast(&cv);
	}
	pthread_mutex_unlock(&mx); return NULL;
}
static void *lit(FILE *f, size_t n) { void *p = alloue(n + 64); if (fread(p, 1, n, f) != n) { fprintf(stderr, "params incomplet\n"); exit(2); } return p; }
int main(int c, char **v)
{
	int i, h[4], ps = 1, r; FILE *f; if (c < 5) { fprintf(stderr, "usage : %s params.bin tables.bin images.bin sortie.ais [coeurs] [images par lot] [lots] [latents.bin|-] [passages]\n", v[0]); return 1; }
	if (c > 5) NC = atoi(v[5]); if (c > 6) L = atoi(v[6]); if (c > 7) B = atoi(v[7]); if (c > 9) ps = atoi(v[9]); if (getenv("MHZ")) mhz = atof(getenv("MHZ"));
	if (NC < 1 || NC > 4 || L < 1 || L > MAXL || B < 1 || B > MAXB) return 1;
	if (!(f = fopen(v[1], "rb")) || fread(h, 4, 4, f) != 4 || h[0] != 0x31304C50 || h[1] != N || h[2] != M) { fprintf(stderr, "%s illisible\n", v[1]); return 2; }
	for (i = 0; i < 4; i++) { int n = i == 3 ? M : N; sw[i] = lit(f, 4*n); b[i] = lit(f, 4*n); }
	for (i = 0; i < 3; i++) { isx[i] = lit(f, 4*N); beta[i] = lit(f, 4*N); sg[i] = lit(f, 4*N); inv[i] = lit(f, 4*N); }
	fseek(f, (ftell(f) + 255) & ~255, SEEK_SET); size_t np = 256*(40 + 384) + 7*204800; void *po = lit(f, np); fclose(f); lit_tables(v[2]);
	if (!(f = fopen(v[3], "rb"))) { perror(v[3]); return 2; } fseek(f, 0, SEEK_END); T = ftell(f)/12288; rewind(f); if (T < 1) return 2; tuiles = lit(f, T*12288); fclose(f);
	lg = alloue(T*2); flux = alloue(T*2048); if (c > 8 && strcmp(v[8], "-")) lat = alloue((size_t)T*M*64);
	ouvre(L*B, np); memcpy(zone + zpoids, po, np);
	cmd(zpoids, 0, 1, 80, 800, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
	double d = 0, e = 0; pthread_t th[5];
	for (r = 0; r < ps; r++) { double d0 = ms(), e0 = cpu_ms(); suivant = 0; restants = B; for (i = 0; i < B; i++) charge(i);
		pthread_create(th, NULL, pilote, NULL); for (i = 0; i < NC; i++) pthread_create(th + 1 + i, NULL, ouvrier, NULL); for (i = 0; i <= NC; i++) pthread_join(th[i], NULL); d += ms() - d0; e += cpu_ms() - e0; }
	struct rusage ru; getrusage(RUSAGE_SELF, &ru); size_t oc = 0; for (i = 0; i < T; i++) oc += lg[i]; uint32_t nt = T; double q = (double)T*ps;
	if (!(f = fopen(v[4], "wb"))) return 3; fwrite("AIS1", 4, 1, f); fwrite(&nt, 4, 1, f); fwrite(lg, 2, T, f); for (i = 0; i < T; i++) fwrite(flux + (size_t)i*2048, 1, lg[i], f); fclose(f);
	if (lat) { f = fopen(v[8], "wb"); fwrite(lat, 4, (size_t)T*M*16, f); fclose(f); }
	fprintf(stderr, "processeur, ms par tuile (un coeur) : preparation %.2f, GDN1 %.2f + %.2f, GDN2 %.2f + %.2f, GDN3 %.2f + %.2f, codage %.2f\nFPGA : %.2f ms par tuile, %.0f cycles, occupe %.0f %% du temps\n", tcpu[0]/q, tcpu[1]/q, tcpu[2]/q, tcpu[3]/q, tcpu[4]/q, tcpu[5]/q, tcpu[6]/q, tcpu[7]/q, occupe/q, cycles/q, 100*occupe/d);
	printf("{\"tuiles\": %ld, \"passages\": %d, \"ms_moyen\": %.3f, \"tuiles_par_s\": %.2f, \"charge_cpu\": %.3f, \"rss_max_ko\": %ld, \"coeurs\": %d, \"fpga\": 1, \"octets\": %zu, \"bpp\": %.4f}\n", T, ps, d/q, 1e3*q/d, e/d, ru.ru_maxrss, NC, oc, 8.0*oc/T/4096);
	return 0;
}
