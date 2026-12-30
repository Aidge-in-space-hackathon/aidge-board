// Simule locod_top avec la mémoire en rafales : même suite de registres que locod.c et modèle de la DDR.
// Plusieurs calculs peuvent s'enchaîner sans remise à zéro, pour vérifier que les poids restent dans le FPGA.
// usage : Vlocod_top latence param1 taille1 sortie1 [param2 taille2 sortie2 ...]
//   latence : cycles avant chaque réponse de la mémoire ; param : contenu de la structure d'entrée ; taille : octets du résultat
#include "Vlocod_top.h"
#include "verilated.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <cstring>
#include <cstdint>
static Vlocod_top *d;                    // le système simulé
static uint64_t cyc = 0;                 // cycles écoulés
static std::vector<uint8_t> mem;         // mémoire : paramètres puis résultat
static const uint32_t BASE = 0x10000000; // adresse de son premier octet
static int LAT = 20, cr = -1,
           cw = -1;     // latence ; cycles avant la réponse de lecture et d'écriture (-1 : rien en attente)
static uint32_t ar, aw; // adresses de la rafale lue et de la rafale écrite
static bool haw = false, hw = false; // adresse d'écriture reçue (hw : inutilisé ici)
static uint32_t wd, ws;              // inutilisés ici
static uint64_t nr = 0, nw = 0;      // mots lus et écrits
static bool err = false;             // accès hors de la mémoire

// Lit un mot en contrôlant l'adresse. Inutilisé ici ; sert dans la version de ../outils.
static uint32_t rd32(uint32_t a)
{
    uint32_t v = 0;
    if (a < BASE || a + 4 > BASE + mem.size()) {
        fprintf(stderr, "lecture hors zone %08x\n", a);
        err = true;
        return 0xdeadbeef;
    }
    memcpy(&v, &mem[a - BASE], 4);
    return v;
}
static int rl = 0, rk = 0;      // longueur de la rafale lue moins 1 ; mots déjà rendus
static uint32_t al = 0;         // inutilisé
static int wk = 0;              // mots déjà écrits de la rafale
static bool hb = false;         // inutilisé
static uint64_t br = 0, bw = 0; // rafales de lecture et d'écriture

// Avance d'un cycle d'horloge. Les échanges acceptés sont relevés avant le front montant, puis la mémoire répond.
static void tick()
{
    d->eval();
    bool arf = d->M_AXI_arvalid && d->M_AXI_arready, awf = d->M_AXI_awvalid && d->M_AXI_awready,
         wf = d->M_AXI_wvalid && d->M_AXI_wready, rf = d->M_AXI_rvalid && d->M_AXI_rready,
         bf = d->M_AXI_bvalid && d->M_AXI_bready;
    uint32_t ara = d->M_AXI_araddr, arl = d->M_AXI_arlen, awa = d->M_AXI_awaddr, wdt = d->M_AXI_wdata,
             wst = d->M_AXI_wstrb;
    bool wla = d->M_AXI_wlast;
    d->clk_i = 1;
    d->eval();
    if (awf) { // nouvelle rafale d'écriture
        aw = awa;
        haw = true;
        wk = 0;
        bw++;
    }
    // Mot écrit : seuls les octets marqués changent. Un mot sans aucun octet marqué ne compte pas.
    if (wf) {
        if (!haw) {
            fprintf(stderr, "donnee avant adresse\n");
        }
        uint32_t x = aw + 4 * wk++;
        if (wst && (x < BASE || x + 4 > BASE + mem.size())) {
            fprintf(stderr, "ecriture hors zone %08x\n", x);
            err = true;
        } else if (wst)
            for (int i = 0; i < 4; i++)
                if (wst >> i & 1)
                    mem[x - BASE + i] = wdt >> (8 * i);
        nw += (wst != 0);
        if (wla) {
            haw = false;
            cw = LAT;
        }
    }
    if (rf) { // mot lu accepté
        d->M_AXI_rvalid = 0;
        rk++;
        if (rk > rl)
            cr = -1;
    }
    if (arf) { // nouvelle rafale de lecture
        ar = ara;
        rl = arl;
        rk = 0;
        cr = LAT;
        br++;
    }
    if (bf)
        d->M_AXI_bvalid = 0;
    // Rend les mots un par un une fois la latence passée.
    if (cr > 0)
        cr--;
    if (cr == 0 && !d->M_AXI_rvalid) {
        uint32_t x = (ar & ~3u) + 4 * rk;
        uint32_t v = 0xdeadbeef;
        if (x >= BASE && x + 4 <= BASE + mem.size())
            memcpy(&v, &mem[x - BASE], 4);
        d->M_AXI_rvalid = 1;
        d->M_AXI_rdata = v;
        d->M_AXI_rlast = (rk == rl);
        nr++;
    }
    if (cw > 0 && --cw == 0) { // accusé d'écriture
        d->M_AXI_bvalid = 1;
        cw = -1;
    }
    d->M_AXI_arready = (cr < 0); // une seule rafale à la fois dans chaque sens
    d->M_AXI_awready = !haw && cw < 0;
    d->M_AXI_wready = haw;
    d->eval();
    d->clk_i = 0;
    d->eval();
    cyc++;
}

// Écrit v dans le registre r, comme le processeur. Arrête tout après 1000 cycles sans réponse.
static void wr(int r, uint32_t v)
{
    d->S_AXI_awaddr = 0x43C00000 + 4 * r;
    d->S_AXI_awsize = 2;
    d->S_AXI_awburst = 1;
    d->S_AXI_awvalid = 1;
    d->S_AXI_wdata = v;
    d->S_AXI_wstrb = 15;
    d->S_AXI_wlast = 1;
    d->S_AXI_wvalid = 1;
    d->S_AXI_bready = 1;
    bool a = 0, w = 0, b = 0; // adresse, donnée et accusé échangés
    int g = 0;
    while (!(a && w && b)) {
        d->eval();
        bool x = d->S_AXI_awready && d->S_AXI_awvalid, y = d->S_AXI_wready && d->S_AXI_wvalid, z = d->S_AXI_bvalid;
        tick();
        if (x) {
            a = 1;
            d->S_AXI_awvalid = 0;
        }
        if (y) {
            w = 1;
            d->S_AXI_wvalid = 0;
        }
        if (z)
            b = 1;
        if (++g > 1000) {
            fprintf(stderr, "BLOCAGE ecriture registre\n");
            exit(3);
        }
    }
}

// Lit le registre r.
static uint32_t rr(int r)
{
    d->S_AXI_araddr = 0x43C00000 + 4 * r;
    d->S_AXI_arsize = 2;
    d->S_AXI_arburst = 1;
    d->S_AXI_arvalid = 1;
    d->S_AXI_rready = 1;
    int g = 0;
    while (1) {
        d->eval();
        bool x = d->S_AXI_arready && d->S_AXI_arvalid;
        bool v = d->S_AXI_rvalid;
        uint32_t q = d->S_AXI_rdata;
        tick();
        if (x)
            d->S_AXI_arvalid = 0;
        if (v)
            return q;
        if (++g > 1000) {
            fprintf(stderr, "BLOCAGE lecture registre\n");
            exit(3);
        }
    }
}

// Voir l'usage en tête de fichier.
int main(int c, char **v)
{
    LAT = atoi(v[1]);
    d = new Vlocod_top;
    d->rstn_i = 0;
    d->clk_i = 0; // mémoire minimale pendant la remise à zéro
    mem.assign(64, 0);
    for (int i = 0; i < 20; i++)
        tick();
    d->rstn_i = 1;
    for (int i = 0; i < 20; i++)
        tick();
    int bad = 0;
    // Un calcul par groupe de trois arguments.
    for (int k = 2; k + 2 < c; k += 3) {
        FILE *f = fopen(v[k], "rb");
        fseek(f, 0, 2);
        long pl = ftell(f);
        rewind(f);
        long rl = atol(v[k + 1]);
        mem.assign(pl + rl + 4096, 0xAA); // 0xAA : rend visibles les cases que l'accélérateur n'a pas écrites
        if (fread(&mem[0], 1, pl, f) != (size_t)pl)
            return 1;
        fclose(f);
        nr = br = nw = bw = 0;
        // Suite de locod.c : remise à zéro, adresses des paramètres et du résultat, départ.
        wr(1, 0xffffffff);
        wr(1, 0);
        wr(2, BASE);
        wr(3, BASE + pl);
        wr(0, 1);
        wr(0, 0);
        uint64_t t0 = cyc;
        // Attend la fin.
        while (!(rr(4) & 1)) {
            for (int i = 0; i < 200; i++)
                tick();
            if (cyc - t0 > 400000000ull) {
                puts("DELAI DEPASSE");
                return 4;
            }
        }
        uint32_t n = rr(5); // durée comptée par le FPGA
        printf("%s : %u cycles  lectures %lu mots en %lu rafales, ecritures %lu en %lu%s\n", v[k], n, nr, br, nw, bw,
               err ? "  ERREUR ADRESSE" : "");
        bad |= err;
        f = fopen(v[k + 2], "wb");
        fwrite(&mem[pl], 1, rl, f);
        fclose(f);
    }
    return bad;
}
