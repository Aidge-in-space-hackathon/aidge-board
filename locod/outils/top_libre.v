// Module principal du FPGA pour LoCod avec les outils libres. Il remplace le "block design" que LoCod crée avec Vivado : bloc
// processeur (PS7) relié à locod_top. Aucune broche externe n'est utilisée, ni LED ni GPIO.
//   M_AXI_GP0 : le processeur accède aux registres de LoCod.
//   S_AXI_GP0 : les accélérateurs accèdent à la mémoire, sans passer par les caches du processeur.
module top_libre;
    wire [3:0] fclk, frstn;  // horloges et remises à zéro fournies par le processeur ; seule la première sert
    wire clk;  // horloge du FPGA (FCLK0)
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
    wire rstn = rs[7];
    // Bus des registres (préfixe s).
    wire [11:0] sawid, sarid, sbid, srid, swid;
    wire [31:0] sawaddr, saraddr, swdata, srdata;
    wire [3:0] sawlen, sarlen, swstrb, sawcache, sarcache, sawqos, sarqos;
    wire [1:0] sawsize, sarsize, sawburst, sarburst, sawlock, sarlock, sbresp, srresp;
    wire [2:0] sawprot, sarprot;
    wire sawvalid, sawready, swlast, swvalid, swready, sbvalid, sbready, sarvalid, sarready, srlast, srvalid, srready;
    // Bus de la mémoire (préfixe m).
    wire [5:0] mawid, marid, mbid, mrid;
    wire [31:0] mawaddr, maraddr, mwdata, mrdata;
    wire [7:0] mawlen, marlen;
    wire [3:0] mwstrb, mawcache, marcache, mawqos, marqos;
    wire [2:0] mawprot, marprot;
    wire [1:0] mawburst, marburst, mbresp, mrresp;
    wire mawlock, marlock;
    wire mawvalid, mawready, mwlast, mwvalid, mwready, mbvalid, mbready, marvalid, marready, mrlast, mrvalid, mrready;
    // Système LoCod. Le port du processeur est en AXI3 : les longueurs sur 4 bits sont complétées à 8.
    locod_top l (
            .clk_i(clk),
            .rstn_i(rstn),
            .S_AXI_awid(sawid),
            .S_AXI_awaddr(sawaddr),
            .S_AXI_awlen({4'b0,sawlen}),
            .S_AXI_awsize({1'b0,sawsize}),
            .S_AXI_awburst(sawburst),
            .S_AXI_awlock(sawlock[0]),
            .S_AXI_awcache(sawcache),
            .S_AXI_awprot(sawprot),
            .S_AXI_awqos(sawqos),
            .S_AXI_awvalid(sawvalid),
            .S_AXI_awready(sawready),
            .S_AXI_wdata(swdata),
            .S_AXI_wstrb(swstrb),
            .S_AXI_wlast(swlast),
            .S_AXI_wvalid(swvalid),
            .S_AXI_wready(swready),
            .S_AXI_bid(sbid),
            .S_AXI_bresp(sbresp),
            .S_AXI_bvalid(sbvalid),
            .S_AXI_bready(sbready),
            .S_AXI_arid(sarid),
            .S_AXI_araddr(saraddr),
            .S_AXI_arlen({4'b0,sarlen}),
            .S_AXI_arsize({1'b0,sarsize}),
            .S_AXI_arburst(sarburst),
            .S_AXI_arlock(sarlock[0]),
            .S_AXI_arcache(sarcache),
            .S_AXI_arprot(sarprot),
            .S_AXI_arqos(sarqos),
            .S_AXI_arvalid(sarvalid),
            .S_AXI_arready(sarready),
            .S_AXI_rid(srid),
            .S_AXI_rdata(srdata),
            .S_AXI_rresp(srresp),
            .S_AXI_rlast(srlast),
            .S_AXI_rvalid(srvalid),
            .S_AXI_rready(srready),
            .M_AXI_awid(mawid),
            .M_AXI_awaddr(mawaddr),
            .M_AXI_awlen(mawlen),
            .M_AXI_awsize(),
            .M_AXI_awburst(mawburst),
            .M_AXI_awlock(mawlock),
            .M_AXI_awcache(mawcache),
            .M_AXI_awprot(mawprot),
            .M_AXI_awqos(mawqos),
            .M_AXI_awvalid(mawvalid),
            .M_AXI_awready(mawready),
            .M_AXI_wdata(mwdata),
            .M_AXI_wstrb(mwstrb),
            .M_AXI_wlast(mwlast),
            .M_AXI_wvalid(mwvalid),
            .M_AXI_wready(mwready),
            .M_AXI_bid(mbid),
            .M_AXI_bresp(mbresp),
            .M_AXI_bvalid(mbvalid),
            .M_AXI_bready(mbready),
            .M_AXI_arid(marid),
            .M_AXI_araddr(maraddr),
            .M_AXI_arlen(marlen),
            .M_AXI_arsize(),
            .M_AXI_arburst(marburst),
            .M_AXI_arlock(marlock),
            .M_AXI_arcache(marcache),
            .M_AXI_arprot(marprot),
            .M_AXI_arqos(marqos),
            .M_AXI_arvalid(marvalid),
            .M_AXI_arready(marready),
            .M_AXI_rid(mrid),
            .M_AXI_rdata(mrdata),
            .M_AXI_rresp(mrresp),
            .M_AXI_rlast(mrlast),
            .M_AXI_rvalid(mrvalid),
            .M_AXI_rready(mrready)
    );
    // Bloc processeur du Zynq. "keep" empêche la synthèse de le retirer.
    // Côté mémoire, la taille est forcée à 4 octets (2'b10) : l'adaptateur LoCod annonce 16 octets sur un bus de 32 bits.
    (* keep *)
    PS7 ps7_i (
            .FCLKCLK(fclk),
            .FCLKRESETN(frstn),
            .FCLKCLKTRIGN(4'b0),
            .FPGAIDLEN(1'b1),
            .MAXIGP0ACLK(clk),
            .MAXIGP0AWID(sawid),
            .MAXIGP0AWADDR(sawaddr),
            .MAXIGP0AWLEN(sawlen),
            .MAXIGP0AWSIZE(sawsize),
            .MAXIGP0AWBURST(sawburst),
            .MAXIGP0AWLOCK(sawlock),
            .MAXIGP0AWCACHE(sawcache),
            .MAXIGP0AWPROT(sawprot),
            .MAXIGP0AWQOS(sawqos),
            .MAXIGP0AWVALID(sawvalid),
            .MAXIGP0AWREADY(sawready),
            .MAXIGP0WID(swid),
            .MAXIGP0WDATA(swdata),
            .MAXIGP0WSTRB(swstrb),
            .MAXIGP0WLAST(swlast),
            .MAXIGP0WVALID(swvalid),
            .MAXIGP0WREADY(swready),
            .MAXIGP0BID(sbid),
            .MAXIGP0BRESP(sbresp),
            .MAXIGP0BVALID(sbvalid),
            .MAXIGP0BREADY(sbready),
            .MAXIGP0ARID(sarid),
            .MAXIGP0ARADDR(saraddr),
            .MAXIGP0ARLEN(sarlen),
            .MAXIGP0ARSIZE(sarsize),
            .MAXIGP0ARBURST(sarburst),
            .MAXIGP0ARLOCK(sarlock),
            .MAXIGP0ARCACHE(sarcache),
            .MAXIGP0ARPROT(sarprot),
            .MAXIGP0ARQOS(sarqos),
            .MAXIGP0ARVALID(sarvalid),
            .MAXIGP0ARREADY(sarready),
            .MAXIGP0RID(srid),
            .MAXIGP0RDATA(srdata),
            .MAXIGP0RRESP(srresp),
            .MAXIGP0RLAST(srlast),
            .MAXIGP0RVALID(srvalid),
            .MAXIGP0RREADY(srready),
            .SAXIGP0ACLK(clk),
            .SAXIGP0AWID(mawid),
            .SAXIGP0AWADDR(mawaddr),
            .SAXIGP0AWLEN(mawlen[3:0]),
            .SAXIGP0AWSIZE(2'b10),
            .SAXIGP0AWBURST(mawburst),
            .SAXIGP0AWLOCK({1'b0,mawlock}),
            .SAXIGP0AWCACHE(mawcache),
            .SAXIGP0AWPROT(mawprot),
            .SAXIGP0AWQOS(mawqos),
            .SAXIGP0AWVALID(mawvalid),
            .SAXIGP0AWREADY(mawready),
            .SAXIGP0WID(mawid),
            .SAXIGP0WDATA(mwdata),
            .SAXIGP0WSTRB(mwstrb),
            .SAXIGP0WLAST(mwlast),
            .SAXIGP0WVALID(mwvalid),
            .SAXIGP0WREADY(mwready),
            .SAXIGP0BID(mbid),
            .SAXIGP0BRESP(mbresp),
            .SAXIGP0BVALID(mbvalid),
            .SAXIGP0BREADY(mbready),
            .SAXIGP0ARID(marid),
            .SAXIGP0ARADDR(maraddr),
            .SAXIGP0ARLEN(marlen[3:0]),
            .SAXIGP0ARSIZE(2'b10),
            .SAXIGP0ARBURST(marburst),
            .SAXIGP0ARLOCK({1'b0,marlock}),
            .SAXIGP0ARCACHE(marcache),
            .SAXIGP0ARPROT(marprot),
            .SAXIGP0ARQOS(marqos),
            .SAXIGP0ARVALID(marvalid),
            .SAXIGP0ARREADY(marready),
            .SAXIGP0RID(mrid),
            .SAXIGP0RDATA(mrdata),
            .SAXIGP0RRESP(mrresp),
            .SAXIGP0RLAST(mrlast),
            .SAXIGP0RVALID(mrvalid),
            .SAXIGP0RREADY(mrready)
    );
endmodule
