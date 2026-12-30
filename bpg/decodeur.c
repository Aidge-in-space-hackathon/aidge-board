/* Décode le fichier produit par banc_bpg avec la bibliothèque libbpg, pour mesurer la qualité.
 * usage : decodeur sortie.bpgs images.rgb   (octets RGB, 12288 par image) */
#include "libbpg.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* Lit n octets, ou arrête le programme. */
static void lit(void *p, size_t n, FILE *f)
{
    if (fread(p, 1, n, f) != n) {
        fprintf(stderr, "fichier tronqué\n");
        exit(2);
    }
}

int main(int c, char **v)
{
    FILE *f, *o;
    uint32_t n, i; /* nombre d'images ; image courante */
    int32_t *l;    /* taille de chaque image compressée */
    uint8_t *b, r[192];
    int y;
    if (c < 3 || !(f = fopen(v[1], "rb")) || !(o = fopen(v[2], "wb"))) {
        fprintf(stderr, "usage : %s sortie.bpgs images.rgb\n", v[0]);
        return 1;
    }
    lit(&n, 4, f);
    l = malloc(4 * n);
    lit(l, 4 * n, f);
    for (i = 0; i < n; i++) {
        BPGDecoderContext *d = bpg_decoder_open();
        BPGImageInfo s;
        b = malloc(l[i]);
        lit(b, l[i], f);
        if (bpg_decoder_decode(d, b, l[i]) < 0 || bpg_decoder_get_info(d, &s) || s.width != 64 || s.height != 64) {
            fprintf(stderr, "image %u illisible\n", i);
            return 3;
        }
        bpg_decoder_start(d, BPG_OUTPUT_FORMAT_RGB24);
        for (y = 0; y < 64; y++) {
            bpg_decoder_get_line(d, r);
            fwrite(r, 1, sizeof r, o);
        }
        bpg_decoder_close(d);
        free(b);
    }
    return fclose(o) != 0;
}
