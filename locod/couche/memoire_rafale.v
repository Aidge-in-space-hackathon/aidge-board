// Contrôleur mémoire en rafales pour un accélérateur LoCod (interface mémoire de Bambu 0.9.8, accès de 32 bits).
// Lecture : deux lignes de 16 mots, la ligne suivante est demandée d'avance. Écriture : mots consécutifs regroupés.
module memoire_rafale(input clk, input rstn, input vider,
  input oe, input we, input [31:0] adr, input [31:0] wdata, output [31:0] rdata, output pret,
  input fin, output fin_ecrite,
  output reg [31:0] araddr, output [7:0] arlen, output reg arvalid, input arready,
  input [31:0] r_data, input r_last, input r_valid, output r_ready,
  output reg [31:0] awaddr, output reg [7:0] awlen, output reg awvalid, input awready,
  output [31:0] w_data, output [3:0] w_strb, output w_last, output reg w_valid, input w_ready, input b_valid, output b_ready);
  // --- lecture
  reg [31:0] l0[0:15], l1[0:15]; reg [25:0] t0, t1; reg v0, v1; reg [4:0] n0, n1;   // n : mots déjà reçus
  reg occ, cible, jeter; reg [3:0] ir;
  wire [25:0] lg = adr[31:6]; wire [3:0] m = adr[5:2];
  wire h0 = v0 && t0==lg, h1 = v1 && t1==lg; wire lu = oe && ((h0 && m<n0) || (h1 && m<n1));
  assign rdata = h0 ? l0[m] : l1[m];
  // --- écriture : ligne en remplissage (e, mots présents dans ep), ligne en envoi (s, sp). Ordre libre dans la ligne.
  reg [31:0] e[0:15], s[0:15]; reg [15:0] ep, sp; reg [25:0] el; reg sact; reg [3:0] si; wire en = |ep;
  wire suite = en && adr[31:6]==el;
  wire libre_s = !sact;
  wire vidange = en && ( (we && !suite) || fin || (oe && !h0 && !h1) || (&ep) );
  wire ecrit = we && (!en || suite) && !vidange;
  assign pret = lu | ecrit;
  assign fin_ecrite = fin && !en && !sact;
  wire repos_ecr = !en && !sact;
  // demande de ligne : défaut d'abord, puis anticipation de la ligne suivant la dernière servie
  wire defaut = oe && !h0 && !h1;
  reg [25:0] der; reg der_v; wire [25:0] suiv = der + 1'b1;
  wire antic = der_v && !(v0 && t0==suiv) && !(v1 && t1==suiv) && !(en && el==suiv) && !(sact && awaddr[31:6]==suiv);
  assign arlen = 8'd15; assign r_ready = 1'b1;
  integer k;
  always @(posedge clk) begin
    if(!rstn || vider) begin v0<=0; v1<=0; n0<=0; n1<=0; der_v<=0; if(!rstn) begin occ<=0; arvalid<=0; jeter<=0; end else if(occ) jeter<=1; end
    else begin
      if(lu) begin der<=lg; der_v<=1; end
      if(ecrit) begin if(v0 && t0==lg) v0<=0; if(v1 && t1==lg) v1<=0; end
      if(!occ) begin
        if(defaut && repos_ecr) begin
          // remplace la ligne qui n'est pas la dernière servie
          occ<=1; arvalid<=1; araddr<={lg,6'b0}; ir<=0;
          if(v0 && der_v && t0==der) begin cible<=1; v1<=1; t1<=lg; n1<=0; end else begin cible<=0; v0<=1; t0<=lg; n0<=0; end
        end else if(antic && !defaut) begin
          occ<=1; arvalid<=1; araddr<={suiv,6'b0}; ir<=0;
          if(v0 && t0==der) begin cible<=1; v1<=1; t1<=suiv; n1<=0; end else begin cible<=0; v0<=1; t0<=suiv; n0<=0; end
        end
      end
    end
    if(rstn) begin
      if(arvalid && arready) arvalid<=0;
      if(occ && r_valid) begin
        if(!jeter && !vider) begin if(cible) begin l1[ir]<=r_data; n1<=n1+1'b1; end else begin l0[ir]<=r_data; n0<=n0+1'b1; end end
        ir<=ir+1'b1; if(r_last) begin occ<=0; jeter<=0; end
      end
    end
  end
  // écriture
  assign w_data = s[si]; assign w_strb = {4{sp[si]}}; assign w_last = &si; assign b_ready = 1'b1;
  always @(posedge clk) begin
    if(!rstn) begin ep<=0; sact<=0; awvalid<=0; w_valid<=0; end else begin
      if(ecrit) begin e[adr[5:2]]<=wdata; ep[adr[5:2]]<=1'b1; if(!en) el<=adr[31:6]; end
      if(vidange && libre_s) begin
        for(k=0;k<16;k=k+1) s[k]<=e[k];
        sp<=ep; si<=0; sact<=1; awvalid<=1; awaddr<={el,6'b0}; awlen<=8'd15; w_valid<=1; ep<=0;
      end
      if(awvalid && awready) awvalid<=0;
      if(w_valid && w_ready) begin if(w_last) w_valid<=0; si<=si+1'b1; end
      if(sact && b_valid) sact<=0;
    end
  end
endmodule
