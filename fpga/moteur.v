// Moteur de convolution INT8 de l'encodeur : 16 entrées x 16 sorties par cycle, soit 256 multiplications 8x8 avec 128 DSP
// (deux produits par DSP). Les sommes sont exactes, sur 32 bits.
//
// Déroulement d'une commande : le moteur lit des poids ou une entrée en mémoire par rafales, les range dans ses mémoires
// internes, calcule, puis écrit les sommes. Le processeur fait le reste (échelles, division des GDN, codage).
//
// Mémoire des poids  : 1024 lignes de 256 octets, une ligne par cycle (16 entrées x 16 sorties).
// Mémoire d'entrée   : 8192 lignes de 16 octets, rangées (y, x, groupe de 16 canaux).
// Noyaux possibles   : 5x5 pas 2 (convolutions), 1x1 pas 1 (première couche préparée par le processeur et GDN).
//
// Mode "deux octets", pour y² sur 14 bits dans les GDN : une entrée vaut haut*128 + bas. Les groupes 0 à gm-1 contiennent les
// octets hauts, les suivants les octets bas. Au passage du groupe gm, l'accumulateur est multiplié par 128.
//
// Chemin des données, en cycles après l'émission d'une adresse par les boucles :
//   1 adresse, 2 et 3 lecture des mémoires, 4 choix entrée ou bord, 5 à 7 multiplication, 8 à 11 arbre de sommes, 12 accumulation.
module moteur (  // toutes les entrées de configuration restent stables pendant la commande
        input             clk,      // horloge
        input             rstn,     // remise à zéro, active à 0
        input             depart,   // impulsion d'un cycle : lance la commande
        output reg        fini,     // impulsion d'un cycle : commande terminée
        input      [31:0] src,      // adresse physique à lire (poids ou entrée)
        input      [31:0] dst,      // adresse physique où écrire les sommes
        input      [ 2:0] op,       // bit 0 : charger des poids, bit 1 : charger l'entrée, bit 2 : calculer
        input      [15:0] rafales,  // nombre de rafales de 128 octets à lire
        input      [ 9:0] wbase,    // première ligne de poids utilisée
        input      [ 7:0] tw,       // largeur de l'entrée
        input      [ 7:0] th,       // hauteur de l'entrée
        input      [ 4:0] g,        // groupes de 16 canaux d'entrée
        input      [ 2:0] k,        // côté du noyau
        input      [ 1:0] pas,      // pas de la convolution
        input      [ 1:0] bord,     // bord ajouté autour de l'entrée (0 ou 2)
        input      [ 7:0] vide,     // valeur lue hors de l'entrée
        input      [ 4:0] gm,       // premier groupe des octets bas, 0 : mode normal
        input      [ 7:0] ow,       // largeur de la sortie
        input      [ 7:0] oh,       // hauteur de la sortie
        input      [ 4:0] np,       // passes de 16 canaux de sortie
        input      [15:0] dpos,     // octets entre deux positions de sortie
        input      [13:0] twg,      // tw*g : lignes de mémoire par ligne d'image
        input      [14:0] ptwg,     // pas*tw*g
        output reg [31:0] araddr,   // bus AXI de lecture : adresse d'une rafale de 16 mots
        output reg        arvalid,
        input             arready,
        input      [63:0] rdata,
        input             rvalid,
        output            rready,
        output reg [31:0] awaddr,   // bus AXI d'écriture : adresse d'une rafale de 8 mots
        output reg        awvalid,
        input             awready,
        output     [63:0] wdata,
        output            wlast,
        output            wvalid,
        input             wready,
        input             bvalid    // accusé de réception d'une rafale écrite
);
    // ------------------------------------------------------------------ lecture : rafales de 16 mots de 64 bits
    // Jusqu'à 4 rafales sont demandées d'avance, pour ne pas attendre la mémoire entre deux.
    reg lit, versw;  // lecture en cours ; destination : 1 poids, 0 entrée
    reg [15:0] ra, rr;  // rafales restant à demander ; rafales restant à recevoir
    reg [2:0] vol;  // rafales demandées et pas encore reçues
    reg [3:0] rb;  // rang du mot dans la rafale en cours
    reg [19:0] rcnt;  // nombre de mots reçus depuis le début : donne l'adresse d'écriture interne
    wire fin_raf = rvalid && (&rb);  // dernier mot d'une rafale
    assign rready = 1'b1;  // le moteur accepte toujours les données
    reg go_w, go_x, go_c, calc;  // départs internes : poids, entrée, calcul (calc : inutilisé)
    reg [2:0] opr;  // opération mémorisée au départ
    reg d1;  // inutilisé
    reg lecture_finie;  // impulsion : tout est lu
    reg calcul_fini;  // impulsion : tout est écrit
    always @(posedge clk)
        if (!rstn) begin
            lit <= 0;
            arvalid <= 0;
            vol <= 0;
            lecture_finie <= 0;
            rb <= 0;
        end else begin
            lecture_finie <= 0;
            // Départ d'une lecture.
            if (go_w | go_x) begin
                lit <= 1;
                versw <= go_w;
                ra <= rafales;
                rr <= rafales;
                araddr <= src;
                rcnt <= 0;
                rb <= 0;
                vol <= 0;
                arvalid <= 0;
            end else if (lit) begin
                // Adresse acceptée : prépare la suivante, 128 octets plus loin.
                if (arvalid && arready) begin
                    arvalid <= 0;
                    araddr  <= araddr + 32'd128;
                end
                // Demande une rafale tant qu'il en reste et que moins de 4 sont en vol.
                if (!arvalid && ra != 0 && vol < 4) begin
                    arvalid <= 1;
                    ra <= ra - 1'b1;
                end
                // +1 à chaque demande, -1 à chaque rafale reçue ; les deux peuvent arriver au même cycle.
                vol <= vol + ((!arvalid && ra != 0 && vol < 4) ? 3'd1 : 3'd0) - (fin_raf ? 3'd1 : 3'd0);
                if (rvalid) begin
                    rcnt <= rcnt + 1'b1;
                    rb   <= rb + 1'b1;
                end
                if (fin_raf) begin
                    rr <= rr - 1'b1;
                    if (rr == 1) begin
                        lit <= 0;
                        lecture_finie <= 1;
                    end
                end
            end
        end
    // Un cycle de retard sur les données lues et leur rang, pour tenir la fréquence.
    reg [63:0] dq;  // donnée retardée
    reg ewq, exq;  // à écrire dans les poids, dans l'entrée
    reg [19:0] cq;  // rang du mot
    always @(posedge clk) begin
        dq  <= rdata;
        cq  <= rcnt;
        ewq <= rvalid && lit && versw;
        exq <= rvalid && lit && !versw;
    end
    // ------------------------------------------------------------------ enchaînement des phases
    reg [1:0] et;  // 0 repos, 1 lecture, 2 calcul, 3 fin
    always @(posedge clk)
        if (!rstn) begin
            et   <= 0;
            go_w <= 0;
            go_x <= 0;
            go_c <= 0;
            fini <= 0;
        end else begin
            go_w <= 0;
            go_x <= 0;
            go_c <= 0;
            fini <= 0;
            case (et)
                0:
                // Repos : la première phase dépend de l'opération demandée.
                if (depart) begin
                    opr <= op;
                    if (op[0]) begin
                        go_w <= 1;
                        et   <= 1;
                    end else if (op[1]) begin
                        go_x <= 1;
                        et   <= 1;
                    end else begin
                        go_c <= 1;
                        et   <= 2;
                    end
                end
                1:
                // Lecture finie : calcule si le bit 2 est demandé (opération 6 : entrée puis calcul).
                if (lecture_finie) begin
                    if (opr[2]) begin
                        go_c <= 1;
                        et   <= 2;
                    end else et <= 3;
                end
                2: if (calcul_fini) et <= 3;  // calcul et écritures terminés
                3: begin
                    fini <= 1;  // prévient les registres, puis revient au repos
                    et   <= 0;
                end
            endcase
        end
    // ------------------------------------------------------------------ boucles
    // De la plus lente à la plus rapide : ligne de sortie py, colonne px, passe pa, ligne du noyau ky, colonne kx, groupe ig.
    // Un tour par cycle. Aucune multiplication : les adresses avancent par additions.
    reg act;  // calcul en cours
    reg [7:0] px, py;  // position de sortie
    reg [4:0] pa;  // passe : 16 canaux de sortie à la fois
    reg [2:0] kx, ky;  // position dans le noyau
    reg [4:0] ig;  // groupe de 16 canaux d'entrée
    reg [9:0] wl;  // ligne de poids
    reg [3:0] ecart;  // cycles à attendre avant de commencer un nouveau résultat
    reg signed [8:0] x0, y0;  // coin de la fenêtre dans l'entrée, négatif sur le bord
    reg signed [15:0] ax0, ay0, axk, ayk;  // mêmes coordonnées en lignes de mémoire : ax = x*g, ay = y*tw*g
    reg signed [8:0] xk, yk;  // point courant de la fenêtre
    reg [4:0] enc;  // résultats commencés et pas encore écrits
    wire res_ecrit;  // un résultat de 16 sommes vient d'être écrit
    reg [15:0] att_b;  // inutilisé
    wire debut = ig == 0 && kx == 0 && ky == 0;  // premier produit d'un résultat
    // Un résultat ne commence que s'il aura une place dans la file de sortie, et 8 cycles au moins après le précédent : il
    // lui faut 8 mots de 64 bits pour sortir.
    wire bloque = debut && (enc >= 5'd12 || ecart != 0);
    wire av = act && !bloque;  // un produit avance à ce cycle
    // Derniers tours de chaque boucle.
    wire dg = ig==g-1'b1, dkx = kx==k-1'b1, dky = ky==k-1'b1, dpa = pa==np-1'b1, dpx = px==ow-1'b1, dpy = py==oh-1'b1;
    wire dernier = dg && dkx && dky;  // dernier produit du résultat
    // Incréments d'adresse, étendus sur 16 bits signés.
    wire signed [15:0] sg = {11'b0, g};  // un pixel vers la droite
    wire signed [15:0] stwg = {2'b0, twg}, sptwg = {1'b0, ptwg};  // une ligne d'image ; deux lignes si le pas vaut 2
    wire signed [15:0] spg = pas == 2 ? {10'b0, g, 1'b0} : {11'b0, g};  // déplacement de la fenêtre : pas*g
    // départ dans le bord : -2 pixels, -2 lignes
    wire signed [15:0] bg = bord == 2 ? -{10'b0, g, 1'b0} : 16'sd0, btwg = bord == 2 ? -{1'b0, twg, 1'b0} : 16'sd0;
    wire signed [8:0] sb = bord == 2 ? -9'sd2 : 9'sd0;  // même départ en coordonnées
    always @(posedge clk)
        if (!rstn) begin
            act   <= 0;
            ecart <= 0;
        end else begin
            if (ecart != 0) ecart <= ecart - 1'b1;
            if (go_c) begin
                // Départ : tout est placé sur la première fenêtre.
                act <= 1;
                px <= 0;
                py <= 0;
                pa <= 0;
                kx <= 0;
                ky <= 0;
                ig <= 0;
                wl <= wbase;
                ecart <= 0;
                x0 <= sb;
                xk <= sb;
                y0 <= sb;
                yk <= sb;
                ax0 <= bg;
                axk <= bg;
                ay0 <= btwg;
                ayk <= btwg;
            end else if (av) begin
                if (debut) ecart <= 4'd7;  // le prochain résultat attendra 8 cycles
                wl <= wl + 1'b1;
                ig <= ig + 1'b1;
                if (dg) begin
                    // Dernier groupe : pixel suivant du noyau.
                    ig  <= 0;
                    kx  <= kx + 1'b1;
                    xk  <= xk + 1'b1;
                    axk <= axk + sg;
                    if (dkx) begin
                        // Fin d'une ligne du noyau : ligne suivante.
                        kx  <= 0;
                        xk  <= x0;
                        axk <= ax0;
                        ky  <= ky + 1'b1;
                        yk  <= yk + 1'b1;
                        ayk <= ayk + stwg;
                        if (dky) begin
                            // Fin du noyau : passe suivante, même fenêtre, poids suivants.
                            ky  <= 0;
                            yk  <= y0;
                            ayk <= ay0;
                            pa  <= pa + 1'b1;
                            if (dpa) begin
                                // Toutes les passes faites : fenêtre suivante, retour aux premiers poids.
                                pa  <= 0;
                                wl  <= wbase;
                                px  <= px + 1'b1;
                                x0  <= x0 + $signed({7'b0, pas});
                                xk  <= x0 + $signed({7'b0, pas});
                                ax0 <= ax0 + spg;
                                axk <= ax0 + spg;
                                if (dpx) begin
                                    // Fin de la ligne de sortie : ligne suivante.
                                    px  <= 0;
                                    x0  <= sb;
                                    xk  <= sb;
                                    ax0 <= bg;
                                    axk <= bg;
                                    py  <= py + 1'b1;
                                    y0  <= y0 + $signed({7'b0, pas});
                                    yk  <= y0 + $signed({7'b0, pas});
                                    ay0 <= ay0 + sptwg;
                                    ayk <= ay0 + sptwg;
                                    if (dpy) act <= 0;  // dernière position : fin des boucles
                                end
                            end
                        end
                    end
                end
            end
        end
    // ------------------------------------------------------------------ mémoires internes
    reg [12:0] xa;  // ligne lue dans la mémoire d'entrée
    reg in1, in2, in3;  // le point est-il dans l'image ? retards 1 à 3
    reg [9:0] wa;  // inutilisé
    reg [10:0]
            v, f, l, d;  // valide, premier, dernier, décalage de 7 bits : retards de 1 à 11 cycles, en registres à décalage
    wire signed [15:0] xs = ayk + axk + {11'b0, ig};  // adresse complète du point courant
    always @(posedge clk) begin
        xa  <= xs[12:0];
        // Hors de l'image, la donnée lue sera remplacée par la valeur du bord.
        in1 <= xk >= 0 && yk >= 0 && xk < $signed({1'b0, tw}) && yk < $signed({1'b0, th});
        in2 <= in1;
        in3 <= in2;
        wa  <= wl;
        v   <= {v[9:0], av};
        f   <= {f[9:0], debut};
        l   <= {l[9:0], dernier};
        d   <= {d[9:0], gm != 0 && ig == gm};
        if (!rstn) v <= 0;  // seul "valide" doit être remis à zéro
    end
    wire [127:0] xq;  // 16 octets d'entrée
    genvar i, j;
    // Mémoire d'entrée : 2 blocs de 64 bits, donc 128 Ko.
    generate
        for (i = 0; i < 2; i = i + 1) begin : gx
            (* ram_style="block" *) reg [63:0] m[0:8191];
            reg [63:0] q, q2;
            // Port d'écriture pour le chargement, port de lecture pour le calcul ; deux registres de sortie pour tenir la
            // fréquence.
            always @(posedge clk) begin
                if (exq && cq[0] == i) m[cq[13:1]] <= dq;  // mots pairs dans le bloc 0, impairs dans le 1
                q  <= m[xa];
                q2 <= q;
            end
            assign xq[64*i+:64] = q2;
        end
    endgenerate
    wire [2047:0] wq;  // 256 octets de poids
    // Mémoire des poids : 32 blocs de 64 bits, donc 256 Ko.
    generate
        for (i = 0; i < 32; i = i + 1) begin : gw
            (* ram_style="block" *) reg [63:0] m[0:1023];
            reg [63:0] q, q2;
            reg [9:0] a;
            reg [63:0] di;
            reg e;
            reg [9:0] ad;  // chaque bloc garde sa copie de l'adresse : il peut être placé loin des autres
            always @(posedge clk) begin
                e  <= ewq && cq[4:0] == i;  // 32 mots par ligne de poids
                di <= dq;
                a  <= wbase + cq[14:5];
                if (e) m[a] <= di;
                ad <= wl;
                q  <= m[ad];
                q2 <= q;
            end
            assign wq[64*i+:64] = q2;
        end
    endgenerate
    // ------------------------------------------------------------------ produits et sommes
    reg [ 127:0] x4;  // entrées présentées aux multiplicateurs
    reg [2047:0] w4;  // poids présentés aux multiplicateurs
    always @(posedge clk) begin
        x4 <= in3 ? xq : {16{vide}};  // hors de l'image : valeur du bord
        w4 <= wq;
    end
    reg pris;  // inutilisé
    wire signed [31:0] acc[0:15];  // 16 sommes en cours
    generate
        // 8 paires de sorties ; dans chaque paire, 16 DSP font chacun deux produits par la même entrée.
        for (i = 0; i < 8; i = i + 1) begin : gp
            wire [15:0] lo[0:15], hi[0:15];  // produits de la première et de la seconde sortie
            wire [15:0] r;  // retenues à rendre à la seconde
            for (j = 0; j < 16; j = j + 1) begin : gc
                // premier poids ; second poids, préparé par exporter.py ; entrée
                wire [ 7:0] w0 = w4[(i*16+j)*16+:8], wm = w4[(i*16+j)*16+8+:8], xb = x4[8*j+:8];
                wire [47:0] p;
                // a vaut w1*65536 + w0, une fois compté le signe de w0 : p contient donc les deux produits, l'un au-dessus
                // de l'autre.
                mul2 u (
                        .clk(clk),
                        .a({wm,{8{w0[7]}},w0}),
                        .b(xb),
                        .p(p)
                );
                // si w0*x est négatif, il a pris 1 au produit du haut : r le rend
                assign lo[j] = p[15:0], hi[j] = p[31:16], r[j] = p[15];
            end
            // Première sortie de la paire : rien à corriger.
            arbre a0 (
                    clk,
                    v[10],
                    f[10],
                    d[10],
                    {
                        lo[15],
                        lo[14],
                        lo[13],
                        lo[12],
                        lo[11],
                        lo[10],
                        lo[9],
                        lo[8],
                        lo[7],
                        lo[6],
                        lo[5],
                        lo[4],
                        lo[3],
                        lo[2],
                        lo[1],
                        lo[0]
                    },
                    16'b0,
                    acc[2*i]
            );
            // Seconde sortie : les 16 retenues sont ajoutées dans l'arbre.
            arbre a1 (
                    clk,
                    v[10],
                    f[10],
                    d[10],
                    {
                        hi[15],
                        hi[14],
                        hi[13],
                        hi[12],
                        hi[11],
                        hi[10],
                        hi[9],
                        hi[8],
                        hi[7],
                        hi[6],
                        hi[5],
                        hi[4],
                        hi[3],
                        hi[2],
                        hi[1],
                        hi[0]
                    },
                    r,
                    acc[2*i+1]
            );
        end
    endgenerate
    // ------------------------------------------------------------------ sortie
    // Un résultat (16 sommes de 32 bits) est copié dans cap, poussé dans une file de 128 mots, puis écrit en une rafale de 8 mots.
    reg [511:0] cap;  // résultat en cours de rangement, décalé d'un mot par cycle
    reg [3:0] nc;  // mots de cap restant à pousser dans la file
    reg vl;  // les 16 sommes sont prêtes
    reg [63:0] file[0:127];  // file : 16 résultats au plus
    reg [6:0] fe, fl;  // position d'écriture et de lecture dans la file
    reg [4:0] prets;  // résultats complets dans la file, sans adresse envoyée
    reg [3:0] cred;  // rafales dont l'adresse est acceptée, données à envoyer
    reg [2:0] wb;  // rang du mot dans la rafale
    reg [31:0] pos;  // adresse de la position de sortie courante
    reg [4:0] apa;  // passe à écrire
    reg [20:0] rest_aw;  // inutilisé
    reg [5:0] att;  // rafales acceptées, accusé pas encore reçu
    reg [20:0] nres;  // inutilisé
    reg envoi;  // écriture en cours pour cette commande
    wire pousse = nc != 0;  // un mot entre dans la file
    wire res_pousse = nc == 1;  // c'est le dernier mot d'un résultat
    wire aw_ok = awvalid && awready;  // adresse acceptée
    wire wf = wvalid && wready;  // mot accepté
    assign wlast = &wb;  // huitième mot
    assign wvalid = cred != 0;  // jamais de donnée avant son adresse
    assign wdata = file[fl];
    assign res_ecrit = wf && wlast;
    integer q;  // variable de boucle
    always @(posedge clk) begin
        // Même retard que l'accumulateur : acc est lu au bon cycle.
        vl <= v[10] && l[10];
        if (vl) for (q = 0; q < 16; q = q + 1) cap[32*q+:32] <= acc[q];  // capture des 16 sommes
        else if (pousse) cap <= {64'b0, cap[511:64]};  // mot suivant
        if (pousse) file[fe] <= cap[63:0];
    end
    always @(posedge clk)
        if (!rstn) begin
            nc <= 0;
            fe <= 0;
            fl <= 0;
            prets <= 0;
            cred <= 0;
            wb <= 0;
            awvalid <= 0;
            enc <= 0;
            att <= 0;
            calcul_fini <= 0;
            envoi <= 0;
        end else begin
            calcul_fini <= 0;
            if (vl) nc <= 8;  // un résultat : 8 mots de 64 bits
            else if (pousse) nc <= nc - 1'b1;
            if (pousse) fe <= fe + 1'b1;
            if (wf) begin
                fl <= fl + 1'b1;
                wb <= wb + 1'b1;
            end
            // +1 au premier produit d'un résultat, -1 quand il est écrit.
            enc <= enc + ((av && debut) ? 5'd1 : 5'd0) - (res_ecrit ? 5'd1 : 5'd0);
            if (go_c) begin
                // Départ d'un calcul : première position.
                pos <= dst;
                awaddr <= dst;
                apa <= 0;
                envoi <= 1;
                att <= 0;
                nres <= 0;
                rest_aw <= 0;
            end else begin
                // Demande une rafale si un résultat complet attend ; limites : 4 en cours, 12 sans accusé.
                if (!awvalid && prets != 0 && cred < 4 && att < 12) awvalid <= 1;
                if (aw_ok) begin
                    awvalid <= 0;
                    // Passe suivante 64 octets plus loin ; après la dernière, position suivante.
                    if (apa == np - 1'b1) begin
                        apa <= 0;
                        pos <= pos + {16'b0, dpos};
                        awaddr <= pos + {16'b0, dpos};
                    end else begin
                        apa <= apa + 1'b1;
                        awaddr <= awaddr + 32'd64;
                    end
                end
                att <= att + (aw_ok ? 6'd1 : 6'd0) - (bvalid ? 6'd1 : 6'd0);
                // Fini quand plus rien n'est en route : ni calcul, ni file, ni écriture sans accusé. Le processeur peut
                // alors lire la mémoire.
                if (envoi && !act && !go_c && enc == 0 && att == 0 && !awvalid && prets == 0) begin
                    envoi <= 0;
                    calcul_fini <= 1;
                end
            end
            prets <= prets + (res_pousse ? 5'd1 : 5'd0) - (aw_ok ? 5'd1 : 5'd0);
            cred  <= cred + (aw_ok ? 4'd1 : 4'd0) - (res_ecrit ? 4'd1 : 4'd0);
        end
endmodule

// Deux produits 8x8 dans un seul DSP. a = w1*65536 + w0 sur 24 bits signés, b = x : p = w1*x*65536 + w0*x.
// Trois cycles : registres d'entrée, produit, sortie.
module mul2 (
        input         clk,
        input  [23:0] a,
        input  [ 7:0] b,
        output [47:0] p
);
`ifdef SIMU  // simulation : même calcul, mêmes retards, sans le composant Xilinx
    reg signed [23:0] ar;
    reg signed [ 7:0] br;
    reg signed [31:0] m;
    reg signed [47:0] pr;
    always @(posedge clk) begin
        ar <= a;
        br <= b;
        m  <= ar * br;
        pr <= m;
    end
    assign p = pr;
`else  // FPGA : le DSP est décrit directement pour imposer ses registres internes
    DSP48E1 #(
            .ACASCREG(1),
            .ADREG(0),
            .ALUMODEREG(0),
            .AREG(1),
            .BCASCREG(1),
            .BREG(1),
            .CARRYINREG(0),
            .CARRYINSELREG(0),
            .CREG(0),
            .DREG(0),
            .INMODEREG(0),
            .MREG(1),
            .OPMODEREG(0),
            .PREG(1),
            .USE_DPORT("FALSE"),
            .USE_MULT("MULTIPLY"),
            .USE_SIMD("ONE48")
    ) u (
            .CLK(clk),
            .A({{6{a[23]}},a}),
            .B({{10{b[7]}},b}),
            .C(48'b0),
            .D(25'b0),
            .P(p),
            .OPMODE(7'b0000101),  // P = A*B, sans addition
            .ALUMODE(4'b0),
            .INMODE(5'b0),
            .CARRYIN(1'b0),
            .CARRYINSEL(3'b0),
            .ACIN(30'b0),
            .BCIN(18'b0),
            .CEA2(1'b1),
            .CEB2(1'b1),
            .CEM(1'b1),
            .CEP(1'b1),
            .RSTA(1'b0),
            .RSTB(1'b0),
            .RSTM(1'b0),
            .RSTP(1'b0)
    );
`endif  // SIMU
endmodule

// Arbre d'additions : somme de 16 termes signés de 16 bits et de 16 retenues d'un bit, puis accumulation sur 32 bits.
// Chaque additionneur a une entrée de retenue libre : 8 + 4 + 2 + 1 + 1 = 16 retenues ajoutées sans additionneur de plus.
module arbre (
        input                     clk,  // horloge
        input                     v,    // terme valide
        input                     f,    // premier terme d'un résultat : l'accumulateur repart de zéro
        input                     d,    // multiplie l'accumulateur par 128 (mode deux octets)
        input             [255:0] t,    // 16 termes de 16 bits
        input             [ 15:0] r,    // 16 retenues
        output reg signed [ 31:0] acc   // somme en cours
);
    reg signed [16:0] a[0:7];  // étage 1 : 8 sommes
    reg signed [17:0] b[0:3];  // étage 2 : 4 sommes
    reg signed [18:0] c[0:1];  // étage 3 : 2 sommes
    reg signed [19:0] e;  // étage 4 : une somme
    reg [7:0] r1;  // retenues qui restent à ajouter après chaque étage
    reg [3:0] r2;
    reg [1:0] r3;
    reg r4;
    integer i;
    // Addition x + y + ci en une seule chaîne de retenue : le bit ajouté en bas (1 + ci) produit la retenue d'entrée.
    function signed [31:0] s3(input signed [31:0] x, input signed [31:0] y, input ci);
        reg [32:0] z;
        begin
            z  = {x, 1'b1} + {y, ci};
            s3 = z[32:1];
        end
    endfunction
    always @(posedge clk) begin
        // Étage 1 : termes deux à deux, retenues paires.
        for (i = 0; i < 8; i = i + 1) a[i] <= s3({{16{t[32*i+15]}}, t[32*i+:16]}, {{16{t[32*i+31]}}, t[32*i+16+:16]}, r[2*i]);
        r1 <= {r[15], r[13], r[11], r[9], r[7], r[5], r[3], r[1]};
        // Étage 2.
        for (i = 0; i < 4; i = i + 1) b[i] <= s3({{15{a[2*i][16]}}, a[2*i]}, {{15{a[2*i+1][16]}}, a[2*i+1]}, r1[i]);
        r2 <= r1[7:4];
        // Étage 3.
        for (i = 0; i < 2; i = i + 1) c[i] <= s3({{14{b[2*i][17]}}, b[2*i]}, {{14{b[2*i+1][17]}}, b[2*i+1]}, r2[i]);
        r3 <= r2[3:2];
        // Étage 4.
        e  <= s3({{13{c[0][18]}}, c[0]}, {{13{c[1][18]}}, c[1]}, r3[0]);
        r4 <= r3[1];
        // Accumulation : repart de zéro, décale de 7 bits ou continue.
        if (v) acc <= s3(f ? 32'b0 : d ? {acc[24:0], 7'b0} : acc, {{12{e[19]}}, e}, r4);
    end
endmodule
