// Banc embarqué : exécute l'encodeur exporté par Aidge sur des tuiles lues dans un fichier
// et mesure le temps d'inférence sur le processeur (PS) de la carte.
//
// Usage : ./encodeur entree.bin sortie.bin [iterations=20] [echauffement=2]
//   entree.bin : K tuiles float32 NCHW (N_IN valeurs chacune), écrites à la suite
//   sortie.bin : K latents float32 (N_OUT valeurs chacun)
// Dernière ligne de stdout : un objet JSON lu par scripts/carte.py et par la plateforme.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>
#include <sys/resource.h>
#include "forward.hpp"

#ifndef N_IN
#error "définir N_IN (taille d'une tuile en flottants)"
#endif
#ifndef N_OUT
#error "définir N_OUT (taille d'un latent en flottants)"
#endif

// Horloge en millisecondes, insensible aux changements d'heure.
static double now_ms()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

// Temps de processeur consommé par le programme, en millisecondes (utilisateur + système).
static double cpu_ms()
{
    rusage r;
    getrusage(RUSAGE_SELF, &r);
    return (r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1e3 + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e3;
}

// Lit les tuiles, échauffe, mesure chaque inférence, écrit les latents puis affiche les mesures en JSON.
int main(int argc, char **argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "usage : %s entree.bin sortie.bin [iterations] [echauffement]\n", argv[0]);
        return 1;
    }
    const int iters = argc > 3 ? std::atoi(argv[3]) : 20; // passages mesurés sur toutes les tuiles
    const int warmup = argc > 4 ? std::atoi(argv[4]) : 2; // inférences non mesurées, le temps de remplir les caches

    FILE *f = std::fopen(argv[1], "rb");
    if (!f) {
        std::perror(argv[1]);
        return 2;
    }
    // Taille du fichier : donne le nombre de tuiles, et révèle un mauvais format.
    std::fseek(f, 0, SEEK_END);
    long bytes = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (bytes <= 0 || bytes % (N_IN * sizeof(float)) != 0) {
        std::fprintf(stderr, "taille d'entrée %ld non multiple d'une tuile (%d flottants)\n", bytes, N_IN);
        return 2;
    }
    const long tiles = bytes / (N_IN * sizeof(float));
    std::vector<float> in(tiles * N_IN), out(tiles * N_OUT); // tout est en mémoire : aucune lecture pendant la mesure
    if (std::fread(in.data(), sizeof(float), in.size(), f) != in.size())
        return 2;
    std::fclose(f);

    float *y = nullptr; // sortie du modèle, allouée par le code d'Aidge
    for (int w = 0; w < warmup; ++w)
        model_forward(in.data(), &y);

    std::vector<double> per_tile; // durée de chaque inférence
    per_tile.reserve(iters * tiles);
    const double cpu0 = cpu_ms(), wall0 = now_ms();
    for (int it = 0; it < iters; ++it) {
        for (long t = 0; t < tiles; ++t) {
            const double t0 = now_ms();
            model_forward(in.data() + t * N_IN, &y);
            per_tile.push_back(now_ms() - t0);
            if (it == 0)
                std::memcpy(out.data() + t * N_OUT, y, N_OUT * sizeof(float)); // latents gardés une seule fois
        }
    }
    const double wall = now_ms() - wall0, cpu = cpu_ms() - cpu0;

    f = std::fopen(argv[2], "wb");
    if (!f || std::fwrite(out.data(), sizeof(float), out.size(), f) != out.size())
        return 3;
    std::fclose(f);

    // Statistiques : moyenne, extrêmes, médiane et 95e centile.
    std::sort(per_tile.begin(), per_tile.end());
    double sum = 0;
    for (double v : per_tile)
        sum += v;
    const size_t n = per_tile.size();
    rusage r;
    getrusage(RUSAGE_SELF, &r);
    // Dernière ligne, lue par scripts/carte.py et par la plateforme : ne rien afficher après.
    std::printf(
        "{\"tuiles\": %ld, \"iterations\": %d, \"ms_moyen\": %.3f, \"ms_min\": %.3f, \"ms_median\": %.3f, "
        "\"ms_p95\": %.3f, \"ms_max\": %.3f, \"tuiles_par_s\": %.2f, \"charge_cpu\": %.3f, \"rss_max_ko\": %ld}\n",
        tiles, iters, sum / n, per_tile[0], per_tile[n / 2], per_tile[(size_t)(0.95 * (n - 1))], per_tile[n - 1],
        1e3 * n / wall, cpu / wall, r.ru_maxrss);
    return 0;
}
