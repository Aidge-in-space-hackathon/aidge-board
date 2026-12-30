/* Banc d'essai de BPG : compresse des tuiles RGB 64x64 déjà en mémoire et mesure le temps.
 * compiler.sh ajoute ce fichier à la fin de bpgenc.c (libbpg 0.9.8), débarrassé de son programme principal et de la lecture des
 * fichiers PNG et JPEG. Les fonctions de libbpg sont donc appelées directement : ni lecture ni démarrage ne sont comptés.
 *
 * usage : banc_bpg images.bin sortie.bpgs qp chroma niveau cœurs
 *   images.bin  : octets RGB, 12288 par image (même fichier que pour notre encodeur)
 *   sortie.bpgs : nombre d'images (uint32), longueur de chaque image (int32), puis les fichiers BPG bout à bout
 *   qp          : quantification, de 0 à 51 (plus grand : plus petit fichier) ; chroma : 444 ou 420
 *   niveau      : effort de 0 (rapide) à 9 (meilleure compression) ; cœurs : nombre de processus
 * Dernière ligne affichée : JSON des mesures. */
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define IMAGE 12288 /* octets d'une image brute, 64*64*3 */
#define PLACE 32768 /* octets réservés pour une image compressée */

/* Horloge en millisecondes, insensible aux changements d'heure. */
static double ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* Sortie d'une image : d, les octets, et n, leur nombre. */
typedef struct {
    uint8_t *d;
    int n;
} tampon;

/* Appelée par libbpg pour écrire n octets b. */
static int ajoute(void *o, const uint8_t *b, int n)
{
    tampon *t = o;
    if (t->n + n > PLACE)
        abort();
    memcpy(t->d + t->n, b, n);
    t->n += n;
    return n;
}

/* Mémoire remplie de zéros, partagée entre les processus. */
static void *partage(size_t n)
{
    return mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
}

/* Compresse une image rgb avec les réglages p, comme le programme bpgenc. Renvoie la taille obtenue, ou -1. */
static int compresse(BPGEncoderParameters *p, const uint8_t *rgb, uint8_t *sortie)
{
    ColorConvertState cv;
    tampon t = {sortie, 0};
    int y, e;
    Image *g = image_alloc(64, 64, BPG_FORMAT_444, 0, BPG_CS_YCbCr, 8);
    BPGEncoderContext *c;
    g->limited_range = 0;
    g->premultiplied_alpha = 0;
    convert_init(&cv, 8, 8, BPG_CS_YCbCr, 0);
    /* Conversion de RGB vers YCbCr, ligne par ligne. */
    for (y = 0; y < 64; y++)
        rgb_to_cs[0][BPG_CS_YCbCr](&cv, (PIXEL *)(g->data[0] + y * g->linesize[0]), (PIXEL *)(g->data[1] + y * g->linesize[1]),
                                   (PIXEL *)(g->data[2] + y * g->linesize[2]), rgb + y * 192, 64, 3);
    c = bpg_encoder_open(p);
    e = bpg_encoder_encode(c, g, ajoute, &t);
    image_free(g);
    bpg_encoder_close(c);
    return e ? -1 : t.n;
}

/* Répartit les images entre les cœurs, écrit les fichiers BPG et affiche les mesures. */
int main(int c, char **v)
{
    FILE *f;
    long T, i, tot = 0; /* T : nombre d'images ; tot : octets produits */
    int k, nc, st, mal = 0;
    uint8_t *im, *out;
    int *n;              /* taille de chaque image compressée */
    volatile long *suiv; /* prochaine image à traiter, commune à tous les processus */
    uint32_t nt;
    struct rusage r;
    double d;
    BPGEncoderParameters *p;
    if (c < 7) {
        fprintf(stderr, "usage : %s images.bin sortie.bpgs qp chroma niveau coeurs\n", v[0]);
        return 1;
    }
    nc = atoi(v[6]);
    f = fopen(v[1], "rb");
    if (!f)
        return 2;
    fseek(f, 0, SEEK_END);
    T = ftell(f) / IMAGE;
    rewind(f);
    im = malloc(T * IMAGE);
    if (fread(im, IMAGE, T, f) != T)
        return 2;
    fclose(f);
    out = partage(T * PLACE);
    n = partage(T * sizeof *n);
    suiv = partage(sizeof *suiv);
    p = bpg_encoder_param_alloc();
    p->qp = atoi(v[3]);
    p->preferred_chroma_format = atoi(v[4]) == 444 ? BPG_FORMAT_444 : BPG_FORMAT_420;
    p->compress_level = atoi(v[5]);
    /* Un processus par cœur : x265 garde des variables globales, il ne supporte pas bien plusieurs fils. */
    d = ms();
    for (k = 0; k < nc; k++)
        if (!fork()) {
            while ((i = __sync_fetch_and_add(suiv, 1)) < T)
                if ((n[i] = compresse(p, im + i * IMAGE, out + i * PLACE)) < 0)
                    _exit(3);
            _exit(0);
        }
    for (k = 0; k < nc; k++) {
        wait(&st);
        mal |= st;
    }
    d = ms() - d;
    getrusage(RUSAGE_CHILDREN, &r);
    f = fopen(v[2], "wb");
    if (mal || !f)
        return 3;
    nt = T;
    fwrite(&nt, 4, 1, f);
    fwrite(n, 4, T, f);
    for (i = 0; i < T; i++) {
        fwrite(out + i * PLACE, 1, n[i], f);
        tot += n[i];
    }
    fclose(f);
    printf("{\"qp\": %s, \"chroma\": %s, \"niveau\": %s, \"coeurs\": %d, \"tuiles\": %ld, \"ms_par_image\": %.3f, "
           "\"cpu_ms_par_image\": %.3f, \"octets\": %ld, \"bpp\": %.4f}\n",
           v[3], v[4], v[5], nc, T, d / T,
           ((r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1e3 + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e3) / T, tot,
           8.0 * tot / T / 4096);
    return 0;
}
