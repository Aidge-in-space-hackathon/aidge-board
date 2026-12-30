// Registres du moteur, vus par le processeur à partir de l'adresse 0x43C00000, et mesure de la durée des commandes.
// Même convention que LoCod pour les registres 0 à 5. Un registre = 4 octets ; le registre n est à l'adresse 4*n.
//   0  départ (front montant du bit 0)          7  rafales de 128 octets à lire
//   2  adresse source                           8  première ligne de poids
//   3  adresse destination                      9  tw | th<<8 | ow<<16 | oh<<24
//   4  (lecture) bit 0 : commande finie        10  g | k<<8 | pas<<12 | bord<<14 | vide<<16 | gm<<24
//   5  (lecture) durée en cycles               11  np | dpos<<16
//   6  opération : 1 poids, 2 entrée,          12  twg | (pas*twg)<<16
//      4 calcul, 6 entrée puis calcul          13  (lecture) signature "MOT1"
module moteur_top (  // S'appuie sur moteur.v, qui explique chaque paramètre
        input             clk,        // horloge
        input             rstn,       // remise à zéro, active à 0
        input      [11:0] awid,       // bus AXI des registres, esclave : écriture
        input      [31:0] awaddr,
        input             awvalid,
        output            awready,
        input      [31:0] wdata,
        input             wvalid,
        output            wready,
        output reg [11:0] bid,
        output reg        bvalid,
        input             bready,
        input      [11:0] arid,       // lecture
        input      [31:0] araddr,
        input             arvalid,
        output            arready,
        output reg [11:0] rid,
        output reg [31:0] rdata,
        output reg        rvalid,
        input             rready,
        output     [31:0] m_araddr,   // bus AXI des données, maître : relié au moteur
        output            m_arvalid,
        input             m_arready,
        input      [63:0] m_rdata,
        input             m_rvalid,
        output            m_rready,
        output     [31:0] m_awaddr,
        output            m_awvalid,
        input             m_awready,
        output     [63:0] m_wdata,
        output            m_wlast,
        output            m_wvalid,
        input             m_wready,
        input             m_bvalid
);
    reg [31:0] r[0:12];  // registres écrits par le processeur
    reg aw_ok;  // adresse d'écriture reçue, donnée attendue
    reg [3:0] ia;  // numéro du registre à écrire
    reg fini, marche, dep, d1;  // commande finie ; en cours ; impulsion de départ ; ancienne valeur du bit de départ
    reg [31:0] cpt, duree;  // compteur de cycles ; durée de la dernière commande
    wire fin;  // fin annoncée par le moteur
    integer i;
    // Un accès à la fois : assez pour des registres.
    assign awready = !aw_ok && !bvalid, wready = aw_ok, arready = !rvalid;
    always @(posedge clk)
        if (!rstn) begin
            aw_ok  <= 0;
            bvalid <= 0;
            rvalid <= 0;
            for (i = 0; i < 13; i = i + 1) r[i] <= 0;
        end else begin
            // Écriture : adresse, puis donnée, puis accusé.
            if (awvalid && awready) begin
                aw_ok <= 1;
                bid <= awid;
                ia <= awaddr[5:2];  // 4 octets par registre
            end
            if (wvalid && wready) begin
                aw_ok  <= 0;
                bvalid <= 1;
                if (ia < 13) r[ia] <= wdata;
            end
            if (bvalid && bready) bvalid <= 0;
            // Lecture : seuls la fin, la durée et la signature sont lisibles.
            if (arvalid && arready) begin
                rvalid <= 1;
                rid <= arid;
                rdata <= araddr[5:2] == 4 ? {31'b0, fini} : araddr[5:2] == 5 ? duree : araddr[5:2] == 13 ? 32'h4D4F5431 : 32'b0;
            end
            if (rvalid && rready) rvalid <= 0;
        end
    always @(posedge clk)
        if (!rstn) begin
            d1 <= 0;
            dep <= 0;
            marche <= 0;
            fini <= 0;
            cpt <= 0;
            duree <= 0;
        end else begin
            // Départ sur le front montant du bit 0, ignoré si une commande est en cours. Le compteur donne la durée exacte.
            d1  <= r[0][0];
            dep <= 0;
            if (r[0][0] && !d1 && !marche) begin
                dep <= 1;
                marche <= 1;
                fini <= 0;
                cpt <= 0;
            end else if (marche) cpt <= cpt + 1'b1;
            if (fin) begin  // la durée reste lisible jusqu'à la commande suivante
                marche <= 0;
                fini   <= 1;
                duree  <= cpt;
            end
        end
    // Distribution des champs des registres au moteur.
    moteur m (
            .clk(clk),
            .rstn(rstn),
            .depart(dep),
            .fini(fin),
            .src(r[2]),
            .dst(r[3]),
            .op(r[6][2:0]),
            .rafales(r[7][15:0]),
            .wbase(r[8][9:0]),
            .tw(r[9][7:0]),
            .th(r[9][15:8]),
            .ow(r[9][23:16]),
            .oh(r[9][31:24]),
            .g(r[10][4:0]),
            .k(r[10][10:8]),
            .pas(r[10][13:12]),
            .bord(r[10][15:14]),
            .vide(r[10][23:16]),
            .gm(r[10][28:24]),
            .np(r[11][4:0]),
            .dpos(r[11][31:16]),
            .twg(r[12][13:0]),
            .ptwg(r[12][30:16]),
            .araddr(m_araddr),
            .arvalid(m_arvalid),
            .arready(m_arready),
            .rdata(m_rdata),
            .rvalid(m_rvalid),
            .rready(m_rready),
            .awaddr(m_awaddr),
            .awvalid(m_awvalid),
            .awready(m_awready),
            .wdata(m_wdata),
            .wlast(m_wlast),
            .wvalid(m_wvalid),
            .wready(m_wready),
            .bvalid(m_bvalid)
    );
endmodule
