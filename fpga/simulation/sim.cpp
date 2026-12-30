// Simulation du moteur (moteur_top) par Verilator, avec un modèle de la mémoire et du bus AXI.
// Le programme joue le rôle du processeur : il écrit les registres, lance chaque commande et attend la fin.
//
// usage : Vmoteur_top mem.bin cmds.bin mem_sortie.bin latence alea
//   mem.bin        contenu de la mémoire avant l'essai, placé à l'adresse 0x10000000
//   cmds.bin       commandes : 11 mots de 32 bits chacune, pour les registres 2 à 12
//   mem_sortie.bin contenu de la mémoire après l'essai
//   latence        cycles entre une demande et sa réponse
//   alea           % de chances que le bus fasse attendre à chaque cycle (0 : bus régulier)
// Code de sortie : 0 si le bus a été utilisé correctement, 1 sinon, 4 si une commande ne finit pas. Appelé par essai.py.
#include "Vmoteur_top.h"
#include "verilated.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <deque>
#include <cstring>
#include <cstdint>
typedef uint32_t u32;
typedef uint64_t u64;
static Vmoteur_top *d;           // le moteur simulé
static u64 cyc = 0;              // cycles écoulés
static std::vector<uint8_t> mem; // mémoire vue par le moteur
static const u32 B = 0x10000000; // adresse de son premier octet
static int LAT, AL;              // latence et % d'attente
static bool err = false;         // une règle du bus n'a pas été respectée

// Rafale demandée : adresse et cycle à partir duquel elle peut être servie.
struct R {
    u32 a;
    u64 t;
};
static std::deque<R> rq, wq; // rafales de lecture et d'écriture en attente
static std::deque<u64> bq;   // accusés d'écriture à rendre
static int rk = 0, wk = 0;   // rang du mot dans la rafale lue, écrite

// Vrai si le bus doit faire attendre à ce cycle.
static bool alea()
{
    return AL && (rand() % 100 < AL);
}

// Avance d'un cycle d'horloge. Les échanges acceptés sont relevés avant le front montant, puis le modèle de mémoire répond.
static void tick()
{
    d->eval();
    // Un échange a lieu quand "valide" et "prêt" sont vrais ensemble.
    bool arf = d->m_arvalid && d->m_arready, awf = d->m_awvalid && d->m_awready, wf = d->m_wvalid && d->m_wready,
         rf = d->m_rvalid && d->m_rready, bf = d->m_bvalid;
    // Valeurs à relever avant le front : le moteur peut les changer juste après.
    u32 ar = d->m_araddr, aw = d->m_awaddr;
    u64 w = d->m_wdata;
    bool wl = d->m_wlast;
    d->clk = 1;
    d->eval();
    if (arf)
        rq.push_back({ar, cyc + LAT});
    if (awf)
        wq.push_back({aw, cyc});
    // Donnée écrite : contrôle l'ordre, l'adresse et le marqueur de fin de rafale (8 mots).
    if (wf) {
        if (wq.empty()) {
            puts("DONNEE SANS ADRESSE");
            err = true;
        } else {
            u64 x = (u64)wq.front().a - B + 8 * wk;
            if (x + 8 > mem.size()) {
                printf("ecriture hors zone %lx\n", x);
                err = true;
            } else
                memcpy(&mem[x], &w, 8);
            wk++;
            if (wl != (wk == 8)) {
                puts("WLAST FAUX");
                err = true;
            }
            if (wk == 8) {
                wk = 0;
                wq.pop_front();
                bq.push_back(cyc + LAT);
            }
        }
    }
    // Donnée lue acceptée : mot suivant, puis rafale suivante au bout de 16.
    if (rf) {
        rk++;
        if (rk == 16) {
            rk = 0;
            rq.pop_front();
        }
    }
    d->m_rvalid = 0;
    d->m_bvalid = 0;
    // Présente la prochaine donnée lue, si la latence est passée.
    if (!rq.empty() && cyc >= rq.front().t && !alea()) {
        u64 x = (u64)rq.front().a - B + 8 * rk, v = 0;
        if (x + 8 > mem.size()) {
            printf("lecture hors zone %lx\n", x);
            err = true;
        } else
            memcpy(&v, &mem[x], 8);
        d->m_rdata = v;
        d->m_rvalid = 1;
    }
    // Accusé d'écriture.
    if (!bq.empty() && cyc >= bq.front() && !alea()) {
        d->m_bvalid = 1;
        bq.pop_front();
    }
    // Le bus accepte de nouvelles demandes tant que ses files ne sont pas pleines.
    d->m_arready = rq.size() < 8 && !alea();
    d->m_awready = wq.size() < 4 && !alea();
    d->m_wready = !alea();
    d->eval();
    // Front descendant.
    d->clk = 0;
    d->eval();
    cyc++;
}

// Écrit v dans le registre r, comme le ferait le processeur.
static void wr(int r, u32 v)
{
    d->awaddr = 0x43C00000 + 4 * r;
    d->awvalid = 1;
    d->wdata = v;
    d->wvalid = 1;
    d->bready = 1;
    bool b = false; // vrai quand l'accusé est arrivé
    while (!b) {
        d->eval();
        bool x = d->awready && d->awvalid, y = d->wready && d->wvalid, z = d->bvalid;
        tick();
        if (x)
            d->awvalid = 0;
        if (y)
            d->wvalid = 0;
        if (z)
            b = true;
    }
}

// Lit le registre r.
static u32 rr(int r)
{
    d->araddr = 0x43C00000 + 4 * r;
    d->arvalid = 1;
    d->rready = 1;
    while (1) {
        d->eval();
        bool x = d->arready && d->arvalid, v = d->rvalid;
        u32 q = d->rdata;
        tick();
        if (x)
            d->arvalid = 0;
        if (v)
            return q;
    }
}

// Contenu complet d'un fichier.
static std::vector<uint8_t> lit(const char *n)
{
    FILE *f = fopen(n, "rb");
    fseek(f, 0, 2);
    std::vector<uint8_t> v(ftell(f));
    rewind(f);
    if (fread(v.data(), 1, v.size(), f) != v.size())
        exit(1);
    fclose(f);
    return v;
}
int main(int c, char **v)
{
    d = new Vmoteur_top;
    mem = lit(v[1]);
    auto k = lit(v[2]);
    LAT = atoi(v[4]);
    AL = atoi(v[5]);
    // Remise à zéro.
    d->rstn = 0;
    for (int i = 0; i < 20; i++)
        tick();
    d->rstn = 1;
    for (int i = 0; i < 9; i++)
        tick();
    printf("signature %08x\n", rr(13)); // 4d4f5431 attendu
    u32 *q = (u32 *)k.data();
    int n = k.size() / 44; // 11 mots de 4 octets par commande
    u64 tot = 0;
    for (int i = 0; i < n; i++, q += 11) {
        // Paramètres, puis départ par une impulsion sur le registre 0.
        for (int j = 0; j < 11; j++)
            wr(j + 2, q[j]);
        wr(0, 1);
        wr(0, 0);
        u64 t = cyc;
        // Attend le bit de fin, comme le programme de la carte.
        while (!(rr(4) & 1)) {
            for (int j = 0; j < 20; j++)
                tick();
            if (cyc - t > 3000000) {
                puts("BLOCAGE");
                return 4;
            }
        }
        u32 e = rr(5); // durée comptée par le moteur
        tot += e;
        printf("commande %d op %u : %u cycles\n", i, q[4], e);
    }
    printf("total %lu cycles %s\n", tot, err ? "ERREUR" : "sans erreur de bus");
    // La mémoire finale est comparée à la référence par essai.py.
    FILE *f = fopen(v[3], "wb");
    fwrite(mem.data(), 1, mem.size(), f);
    fclose(f);
    return err;
}
