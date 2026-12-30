// Module principal du FPGA : relie le processeur (bloc PS7) au moteur. Aucune broche externe.
//   M_AXI_GP0 : le processeur écrit et lit les registres du moteur.
//   S_AXI_ACP : le moteur lit et écrit la mémoire en passant par les caches du processeur. Les deux voient donc toujours les mêmes
//               données, sans vidage de cache ni copie.
module top_acp;
    wire [3:0] fclk, frstn;  // horloges et remises à zéro fournies par le processeur ; seule la première sert
    wire clk;  // horloge du moteur (FCLK0)
    // Réseau d'horloge global.
    BUFG bufg_i (
            .I(fclk[0]),
            .O(clk)
    );
    // Remise à zéro : immédiate, mais relâchée en phase avec l'horloge, après 8 cycles.
    (* ASYNC_REG="true" *) reg [7:0] rs = 0;
    always @(posedge clk or negedge frstn[0])
        if (!frstn[0]) rs <= 0;
        else rs <= {rs[6:0], 1'b1};
    reg rstn = 0;  // copie finale, dans une bascule ordinaire
    always @(posedge clk) rstn <= rs[7];
    // Bus des registres.
    wire [11:0] awid, arid, bid, rid;
    wire [31:0] awaddr, araddr, wdata, rdata;
    wire awvalid, awready, wvalid, wready, bvalid, bready, arvalid, arready, rvalid, rready;
    // Bus des données : m = maître, r = lecture, w = écriture.
    wire [31:0] mar, maw;
    wire [63:0] mrd, mwd;
    wire marv, marr, mrv, mrr, mawv, mawr, mwl, mwv, mwr, mbv;
    moteur_top t (
            .clk(clk),
            .rstn(rstn),
            .awid(awid),
            .awaddr(awaddr),
            .awvalid(awvalid),
            .awready(awready),
            .wdata(wdata),
            .wvalid(wvalid),
            .wready(wready),
            .bid(bid),
            .bvalid(bvalid),
            .bready(bready),
            .arid(arid),
            .araddr(araddr),
            .arvalid(arvalid),
            .arready(arready),
            .rid(rid),
            .rdata(rdata),
            .rvalid(rvalid),
            .rready(rready),
            .m_araddr(mar),
            .m_arvalid(marv),
            .m_arready(marr),
            .m_rdata(mrd),
            .m_rvalid(mrv),
            .m_rready(mrr),
            .m_awaddr(maw),
            .m_awvalid(mawv),
            .m_awready(mawr),
            .m_wdata(mwd),
            .m_wlast(mwl),
            .m_wvalid(mwv),
            .m_wready(mwr),
            .m_bvalid(mbv)
    );
    // Bloc processeur du Zynq. "keep" empêche la synthèse de le retirer.
    (* keep *)
    PS7 ps7_i (
            .FCLKCLK(fclk),
            .FCLKRESETN(frstn),
            .FCLKCLKTRIGN(4'b0),
            .FPGAIDLEN(1'b1),
            // Registres : transferts simples, la réponse est toujours "OK" et chaque lecture tient en un mot.
            .MAXIGP0ACLK(clk),
            .MAXIGP0AWID(awid),
            .MAXIGP0AWADDR(awaddr),
            .MAXIGP0AWVALID(awvalid),
            .MAXIGP0AWREADY(awready),
            .MAXIGP0WDATA(wdata),
            .MAXIGP0WVALID(wvalid),
            .MAXIGP0WREADY(wready),
            .MAXIGP0BID(bid),
            .MAXIGP0BRESP(2'b0),
            .MAXIGP0BVALID(bvalid),
            .MAXIGP0BREADY(bready),
            .MAXIGP0ARID(arid),
            .MAXIGP0ARADDR(araddr),
            .MAXIGP0ARVALID(arvalid),
            .MAXIGP0ARREADY(arready),
            .MAXIGP0RID(rid),
            .MAXIGP0RDATA(rdata),
            .MAXIGP0RRESP(2'b0),
            .MAXIGP0RLAST(1'b1),
            .MAXIGP0RVALID(rvalid),
            .MAXIGP0RREADY(rready),
            // Lecture par le port ACP : 16 mots (ARLEN = 15) de 8 octets (ARSIZE = 3), adresses croissantes.
            .SAXIACPACLK(clk),
            .SAXIACPARADDR(mar),
            .SAXIACPARVALID(marv),
            .SAXIACPARREADY(marr),
            .SAXIACPARID(3'b0),
            .SAXIACPARLEN(4'hF),
            .SAXIACPARSIZE(2'b11),
            .SAXIACPARBURST(2'b01),
            .SAXIACPARLOCK(2'b0),
            // ARCACHE et ARUSER à 1 : accès cohérent, servi par les caches s'ils contiennent la donnée.
            .SAXIACPARCACHE(4'hF),
            .SAXIACPARPROT(3'b0),
            .SAXIACPARQOS(4'b0),
            .SAXIACPARUSER(5'h1F),
            .SAXIACPRDATA(mrd),
            .SAXIACPRVALID(mrv),
            .SAXIACPRREADY(1'b1),
            // Écriture par le port ACP : 8 mots (AWLEN = 7) de 8 octets, avec la même cohérence.
            .SAXIACPAWADDR(maw),
            .SAXIACPAWVALID(mawv),
            .SAXIACPAWREADY(mawr),
            .SAXIACPAWID(3'b0),
            .SAXIACPAWLEN(4'h7),
            .SAXIACPAWSIZE(2'b11),
            .SAXIACPAWBURST(2'b01),
            .SAXIACPAWLOCK(2'b0),
            .SAXIACPAWCACHE(4'hF),
            .SAXIACPAWPROT(3'b0),
            .SAXIACPAWQOS(4'b0),
            .SAXIACPAWUSER(5'h1F),
            .SAXIACPWDATA(mwd),
            .SAXIACPWSTRB(8'hFF),  // tous les octets sont écrits
            .SAXIACPWLAST(mwl),
            .SAXIACPWVALID(mwv),
            .SAXIACPWREADY(mwr),
            .SAXIACPWID(3'b0),
            .SAXIACPBVALID(mbv),
            .SAXIACPBREADY(1'b1)
    );
endmodule
