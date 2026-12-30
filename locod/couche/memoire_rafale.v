// Contrôleur mémoire en rafales pour un accélérateur LoCod, à la place du contrôleur d'origine qui lit un mot à la fois.
// Il parle l'interface mémoire de Bambu 0.9.8 : l'accélérateur présente une adresse et attend que "pret" passe à 1.
// Lecture  : deux lignes de 16 mots (64 octets) sont gardées ; la ligne suivante est demandée d'avance.
// Écriture : les mots d'une même ligne sont regroupés, puis envoyés en une rafale.
module memoire_rafale (
        input             clk,
        input             rstn,
        input             vider,
        input             oe,
        input             we,
        input      [31:0] adr,
        input      [31:0] wdata,
        output     [31:0] rdata,
        output            pret,
        input             fin,
        output            fin_ecrite,
        output reg [31:0] araddr,
        output     [ 7:0] arlen,
        output reg        arvalid,
        input             arready,
        input      [31:0] r_data,
        input             r_last,
        input             r_valid,
        output            r_ready,
        output reg [31:0] awaddr,
        output reg [ 7:0] awlen,
        output reg        awvalid,
        input             awready,
        output     [31:0] w_data,
        output     [ 3:0] w_strb,
        output            w_last,
        output reg        w_valid,
        input             w_ready,
        input             b_valid,
        output            b_ready
);
    // --- lecture : deux lignes gardées, l0 et l1
    reg [31:0] l0[0:15], l1[0:15];  // contenu
    reg [25:0] t0, t1;  // numéro de ligne en mémoire (adresse / 64)
    reg v0, v1;  // ligne valide
    reg [4:0] n0, n1;  // n : mots déjà reçus
    reg occ, cible, jeter;  // rafale en cours ; ligne à remplir ; réponse à ignorer
    reg [3:0] ir;  // rang du prochain mot reçu
    wire [25:0] lg = adr[31:6];  // ligne demandée par l'accélérateur
    wire [3:0] m = adr[5:2];  // mot demandé dans la ligne
    wire h0 = v0 && t0 == lg, h1 = v1 && t1 == lg;  // la ligne demandée est-elle présente ?
    wire lu = oe && ((h0 && m < n0) || (h1 && m < n1));  // le mot demandé est déjà arrivé, même si la ligne n'est pas complète
    assign rdata = h0 ? l0[m] : l1[m];
    // --- écriture : une ligne en remplissage (e, mots présents marqués dans ep) et une ligne en envoi (s, sp).
    // Les mots d'une ligne peuvent arriver dans n'importe quel ordre.
    reg [31:0] e[0:15], s[0:15];
    reg [15:0] ep, sp;
    reg [25:0] el;  // numéro de la ligne en remplissage
    reg sact;  // envoi en cours
    reg [3:0] si;  // rang du mot envoyé
    wire en = |ep;  // la ligne en remplissage contient au moins un mot
    wire suite = en && adr[31:6] == el;  // l'écriture demandée tombe dans cette même ligne
    wire libre_s = !sact;  // la place d'envoi est libre
    // La ligne part si l'écriture change de ligne, à la fin du calcul, si une lecture va attendre la mémoire, ou si elle
    // est pleine.
    wire vidange = en && ((we && !suite) || fin || (oe && !h0 && !h1) || (&ep));
    wire ecrit = we && (!en || suite) && !vidange;  // le mot est accepté
    assign pret = lu | ecrit;  // accès servi à ce cycle
    assign fin_ecrite = fin && !en && !sact;  // plus aucune écriture en route
    wire repos_ecr = !en && !sact;  // aucune écriture en attente : on peut lire sans risquer une valeur périmée
    // --- demande de ligne : celle qui manque d'abord, sinon celle qui suit la dernière servie
    wire defaut = oe && !h0 && !h1;  // la ligne demandée est absente
    reg [25:0] der;  // dernière ligne servie
    reg der_v;  // der est valide
    wire [25:0] suiv = der + 1'b1;  // ligne à demander d'avance
    // Anticipe seulement si cette ligne n'est ni déjà présente, ni en cours d'écriture.
    wire antic = der_v && !(v0 && t0 == suiv) && !(v1 && t1 == suiv) && !(en && el == suiv) && !(sact && awaddr[31:6] == suiv);
    assign arlen   = 8'd15;  // rafales de 16 mots
    assign r_ready = 1'b1;
    integer k;  // variable de boucle
    always @(posedge clk) begin
        // Début d'un calcul : tout ce qui était gardé est oublié. Une rafale déjà en route sera reçue mais ignorée.
        if (!rstn || vider) begin
            v0 <= 0;
            v1 <= 0;
            n0 <= 0;
            n1 <= 0;
            der_v <= 0;
            if (!rstn) begin
                occ <= 0;
                arvalid <= 0;
                jeter <= 0;
            end else if (occ) jeter <= 1;
        end else begin
            if (lu) begin  // retient la dernière ligne servie
                der   <= lg;
                der_v <= 1;
            end
            // Une ligne gardée devient fausse dès qu'on écrit dedans.
            if (ecrit) begin
                if (v0 && t0 == lg) v0 <= 0;
                if (v1 && t1 == lg) v1 <= 0;
            end
            if (!occ) begin
                if (defaut && repos_ecr) begin
                    // Ligne manquante : remplace celle des deux qui n'est pas la dernière servie.
                    occ <= 1;
                    arvalid <= 1;
                    araddr <= {lg, 6'b0};
                    ir <= 0;
                    if (v0 && der_v && t0 == der) begin
                        cible <= 1;
                        v1 <= 1;
                        t1 <= lg;
                        n1 <= 0;
                    end else begin
                        cible <= 0;
                        v0 <= 1;
                        t0 <= lg;
                        n0 <= 0;
                    end
                    // Anticipation, dans la ligne qui n'est pas en cours d'usage.
                end else if (antic && !defaut) begin
                    occ <= 1;
                    arvalid <= 1;
                    araddr <= {suiv, 6'b0};
                    ir <= 0;
                    if (v0 && t0 == der) begin
                        cible <= 1;
                        v1 <= 1;
                        t1 <= suiv;
                        n1 <= 0;
                    end else begin
                        cible <= 0;
                        v0 <= 1;
                        t0 <= suiv;
                        n0 <= 0;
                    end
                end
            end
        end
        if (rstn) begin
            if (arvalid && arready) arvalid <= 0;
            // Réception des mots ; ils sont utilisables un par un.
            if (occ && r_valid) begin
                if (!jeter && !vider) begin
                    if (cible) begin
                        l1[ir] <= r_data;
                        n1 <= n1 + 1'b1;
                    end else begin
                        l0[ir] <= r_data;
                        n0 <= n0 + 1'b1;
                    end
                end
                ir <= ir + 1'b1;
                if (r_last) begin
                    occ   <= 0;
                    jeter <= 0;
                end
            end
        end
    end
    // --- envoi des écritures
    assign w_data  = s[si];
    assign w_strb  = {4{sp[si]}};  // seuls les mots réellement écrits par l'accélérateur sont modifiés en mémoire
    assign w_last  = &si;
    assign b_ready = 1'b1;
    always @(posedge clk) begin
        if (!rstn) begin
            ep <= 0;
            sact <= 0;
            awvalid <= 0;
            w_valid <= 0;
        end else begin
            // Ajoute le mot à la ligne en remplissage.
            if (ecrit) begin
                e[adr[5:2]]  <= wdata;
                ep[adr[5:2]] <= 1'b1;
                if (!en) el <= adr[31:6];
            end
            // Passe la ligne en envoi ; la place est libre pour la suivante.
            if (vidange && libre_s) begin
                for (k = 0; k < 16; k = k + 1) s[k] <= e[k];
                sp <= ep;
                si <= 0;
                sact <= 1;
                awvalid <= 1;
                awaddr <= {el, 6'b0};
                awlen <= 8'd15;
                w_valid <= 1;
                ep <= 0;
            end
            if (awvalid && awready) awvalid <= 0;
            if (w_valid && w_ready) begin
                if (w_last) w_valid <= 0;
                si <= si + 1'b1;
            end
            if (sact && b_valid) sact <= 0;  // accusé reçu
        end
    end
endmodule
