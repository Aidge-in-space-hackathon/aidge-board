/* Codage entropique : codeur arithmétique 32 bits identique à aidge_in_space/entropy.py (même flux, bit pour bit).
 * tables.bin : M (int32), puis par canal : premier symbole, nombre de bornes n, n bornes cumulées (int32) ; puis M médianes (float). */
static int32_t *t_lo, *t_n, **t_cum; static float *t_med;
typedef struct { uint32_t low, high; int attente; uint8_t *s; size_t n; uint32_t cour; int nb; } codeur;
static inline void bit_(codeur *c, int b) { c->cour = c->cour << 1 | b; if (++c->nb == 8) { c->s[c->n++] = c->cour; c->cour = 0; c->nb = 0; } }
static inline void code_(codeur *c, uint32_t a, uint32_t b, int pr)
{
	uint64_t r = (uint64_t)c->high - c->low + 1; uint32_t l = c->low;
	c->high = l + (uint32_t)((r*b) >> pr) - 1; c->low = l + (uint32_t)((r*a) >> pr);
	while (!((c->low ^ c->high) >> 31)) { int k = c->low >> 31; bit_(c, k); for (; c->attente; c->attente--) bit_(c, !k); c->low <<= 1; c->high = c->high << 1 | 1; }
	while (c->low & ~c->high & 0x40000000u) { c->attente++; c->low = (c->low << 1) ^ 0x80000000u; c->high = ((c->high ^ 0x80000000u) << 1) | 0x80000001u; }
}
/* code les latents d'une tuile (canal, 4, 4) ; renvoie le nombre d'octets */
static size_t code_tuile(const float *z, uint8_t *sortie)
{
	codeur c = {0, 0xFFFFFFFFu, 0, sortie, 0, 0, 0}; int o, i, b;
	for (o = 0; o < M; o++) for (i = 0; i < 16; i++) {
		int v = (int)lrintf(*z++ - t_med[o]), s = v - t_lo[o], e = t_n[o] - 2; const int32_t *q = t_cum[o];
		if (s >= 0 && s < e) code_(&c, q[s], q[s+1], 16);
		else { uint32_t y = v >= 0 ? 2*v : -2*v - 1; code_(&c, q[e], q[e+1], 16); for (b = 19; b >= 0; b--) code_(&c, y >> b & 1, (y >> b & 1) + 1, 1); }
	}
	bit_(&c, 1); while (c.nb) bit_(&c, 0); return c.n;
}
static void lit_tables(const char *nom)
{
	FILE *f = fopen(nom, "rb"); int32_t m, h[2]; int i; if (!f || fread(&m, 4, 1, f) != 1 || m != M) { fprintf(stderr, "%s illisible\n", nom); exit(2); }
	t_lo = malloc(4*M); t_n = malloc(4*M); t_cum = malloc(M*sizeof *t_cum); t_med = malloc(4*M);
	for (i = 0; i < M; i++) { if (fread(h, 4, 2, f) != 2) exit(2); t_lo[i] = h[0]; t_n[i] = h[1]; t_cum[i] = malloc(4*h[1]); if (fread(t_cum[i], 4, h[1], f) != (size_t)h[1]) exit(2); }
	if (fread(t_med, 4, M, f) != M) exit(2); fclose(f);
}
