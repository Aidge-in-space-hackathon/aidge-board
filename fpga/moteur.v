// Moteur de convolution INT8 : 16 entrées x 16 sorties par cycle (128 DSP, deux produits 8x8 par DSP), sorties exactes sur 32 bits.
// Poids : 1024 lignes de 256 octets. Entrée : 8192 lignes de 16 octets (y, x, groupe de 16 canaux). Noyau 5x5 pas 2 ou 1x1 pas 1.
// Mode "deux octets" (GDN) : à partir du groupe gm, l'accumulateur est décalé de 7 bits ; l'entrée vaut haut*128 + bas.
module moteur(input clk, input rstn, input depart, output reg fini,
  input [31:0] src, input [31:0] dst, input [2:0] op, input [15:0] rafales, input [9:0] wbase,
  input [7:0] tw, input [7:0] th, input [4:0] g, input [2:0] k, input [1:0] pas, input [1:0] bord, input [7:0] vide, input [4:0] gm,
  input [7:0] ow, input [7:0] oh, input [4:0] np, input [15:0] dpos, input [13:0] twg, input [14:0] ptwg,
  output reg [31:0] araddr, output reg arvalid, input arready, input [63:0] rdata, input rvalid, output rready,
  output reg [31:0] awaddr, output reg awvalid, input awready, output [63:0] wdata, output wlast, output wvalid, input wready, input bvalid);
  // ------------------------------------------------------------------ lecture : rafales de 16 mots de 64 bits, 4 en vol
  reg lit, versw; reg [15:0] ra, rr; reg [2:0] vol; reg [3:0] rb; reg [19:0] rcnt; wire fin_raf = rvalid && (&rb); assign rready = 1'b1;
  reg go_w, go_x, go_c, calc; reg [2:0] opr; reg d1; reg lecture_finie; reg calcul_fini;
  always @(posedge clk) if(!rstn) begin lit<=0; arvalid<=0; vol<=0; lecture_finie<=0; rb<=0; end else begin
    lecture_finie<=0;
    if(go_w|go_x) begin lit<=1; versw<=go_w; ra<=rafales; rr<=rafales; araddr<=src; rcnt<=0; rb<=0; vol<=0; arvalid<=0; end
    else if(lit) begin
      if(arvalid&&arready) begin arvalid<=0; araddr<=araddr+32'd128; end
      if(!arvalid && ra!=0 && vol<4) begin arvalid<=1; ra<=ra-1'b1; end
      vol <= vol + ((!arvalid && ra!=0 && vol<4)?3'd1:3'd0) - (fin_raf?3'd1:3'd0);
      if(rvalid) begin rcnt<=rcnt+1'b1; rb<=rb+1'b1; end
      if(fin_raf) begin rr<=rr-1'b1; if(rr==1) begin lit<=0; lecture_finie<=1; end end
    end end
  reg [63:0] dq; reg ewq, exq; reg [19:0] cq;
  always @(posedge clk) begin dq<=rdata; cq<=rcnt; ewq<=rvalid&&lit&&versw; exq<=rvalid&&lit&&!versw; end
  // ------------------------------------------------------------------ enchaînement
  reg [1:0] et;
  always @(posedge clk) if(!rstn) begin et<=0; go_w<=0; go_x<=0; go_c<=0; fini<=0; end else begin
    go_w<=0; go_x<=0; go_c<=0; fini<=0;
    case(et)
      0: if(depart) begin opr<=op; if(op[0]) begin go_w<=1; et<=1; end else if(op[1]) begin go_x<=1; et<=1; end else begin go_c<=1; et<=2; end end
      1: if(lecture_finie) begin if(opr[2]) begin go_c<=1; et<=2; end else et<=3; end
      2: if(calcul_fini) et<=3;
      3: begin fini<=1; et<=0; end
    endcase end
  // ------------------------------------------------------------------ boucles : position, passe, ky, kx, groupe
  reg act; reg [7:0] px, py; reg [4:0] pa; reg [2:0] kx, ky; reg [4:0] ig; reg [9:0] wl; reg [3:0] ecart;
  reg signed [8:0] x0, y0; reg signed [15:0] ax0, ay0, axk, ayk; reg signed [8:0] xk, yk;   // origine de la fenêtre et point courant
  reg [4:0] enc; wire res_ecrit;                                       // résultats lancés et pas encore écrits
  reg [15:0] att_b; wire debut = ig==0 && kx==0 && ky==0; wire bloque = debut && (enc>=5'd12 || ecart!=0);
  wire av = act && !bloque; wire dg = ig==g-1'b1, dkx = kx==k-1'b1, dky = ky==k-1'b1, dpa = pa==np-1'b1, dpx = px==ow-1'b1, dpy = py==oh-1'b1;
  wire dernier = dg&&dkx&&dky;
  wire signed [15:0] sg = {11'b0,g}; wire signed [15:0] stwg = {2'b0,twg}, sptwg = {1'b0,ptwg}; wire signed [15:0] spg = pas==2 ? {10'b0,g,1'b0} : {11'b0,g};
  wire signed [15:0] bg = bord==2 ? -{10'b0,g,1'b0} : 16'sd0, btwg = bord==2 ? -{1'b0,twg,1'b0} : 16'sd0; wire signed [8:0] sb = bord==2 ? -9'sd2 : 9'sd0;
  always @(posedge clk) if(!rstn) begin act<=0; ecart<=0; end else begin
    if(ecart!=0) ecart<=ecart-1'b1;
    if(go_c) begin act<=1; px<=0; py<=0; pa<=0; kx<=0; ky<=0; ig<=0; wl<=wbase; ecart<=0; x0<=sb; xk<=sb; y0<=sb; yk<=sb; ax0<=bg; axk<=bg; ay0<=btwg; ayk<=btwg; end
    else if(av) begin
      if(debut) ecart<=4'd7;
      wl<=wl+1'b1; ig<=ig+1'b1;
      if(dg) begin ig<=0; kx<=kx+1'b1; xk<=xk+1'b1; axk<=axk+sg;
        if(dkx) begin kx<=0; xk<=x0; axk<=ax0; ky<=ky+1'b1; yk<=yk+1'b1; ayk<=ayk+stwg;
          if(dky) begin ky<=0; yk<=y0; ayk<=ay0; pa<=pa+1'b1;
            if(dpa) begin pa<=0; wl<=wbase; px<=px+1'b1; x0<=x0+$signed({7'b0,pas}); xk<=x0+$signed({7'b0,pas}); ax0<=ax0+spg; axk<=ax0+spg;
              if(dpx) begin px<=0; x0<=sb; xk<=sb; ax0<=bg; axk<=bg; py<=py+1'b1; y0<=y0+$signed({7'b0,pas}); yk<=y0+$signed({7'b0,pas}); ay0<=ay0+sptwg; ayk<=ay0+sptwg; if(dpy) act<=0; end
    end end end end end end
  // ------------------------------------------------------------------ mémoires
  reg [12:0] xa; reg in1,in2,in3; reg [9:0] wa; reg [10:0] v,f,l,d;      // valide, premier, dernier, décalage : retards 1 à 11
  wire signed [15:0] xs = ayk+axk+{11'b0,ig};
  always @(posedge clk) begin
    xa<=xs[12:0]; in1<= xk>=0 && yk>=0 && xk<$signed({1'b0,tw}) && yk<$signed({1'b0,th}); in2<=in1; in3<=in2; wa<=wl;
    v<={v[9:0],av}; f<={f[9:0],debut}; l<={l[9:0],dernier}; d<={d[9:0],gm!=0 && ig==gm};
    if(!rstn) v<=0; end
  wire [127:0] xq; genvar i,j;
  generate for(i=0;i<2;i=i+1) begin: gx
    (* ram_style="block" *) reg [63:0] m[0:8191]; reg [63:0] q,q2;
    always @(posedge clk) begin if(exq && cq[0]==i) m[cq[13:1]]<=dq; q<=m[xa]; q2<=q; end
    assign xq[64*i+:64]=q2; end endgenerate
  wire [2047:0] wq;
  generate for(i=0;i<32;i=i+1) begin: gw
    (* ram_style="block" *) reg [63:0] m[0:1023]; reg [63:0] q,q2; reg [9:0] a; reg [63:0] di; reg e; reg [9:0] ad;   // adresses locales : placement libre
    always @(posedge clk) begin e<=ewq && cq[4:0]==i; di<=dq; a<=wbase+cq[14:5]; if(e) m[a]<=di; ad<=wl; q<=m[ad]; q2<=q; end
    assign wq[64*i+:64]=q2; end endgenerate
  // ------------------------------------------------------------------ produits et sommes
  reg [127:0] x4; reg [2047:0] w4; always @(posedge clk) begin x4<= in3 ? xq : {16{vide}}; w4<=wq; end
  reg pris; wire signed [31:0] acc[0:15];
  generate for(i=0;i<8;i=i+1) begin: gp
    wire [15:0] lo[0:15], hi[0:15]; wire [15:0] r;
    for(j=0;j<16;j=j+1) begin: gc
      wire [7:0] w0=w4[(i*16+j)*16+:8], wm=w4[(i*16+j)*16+8+:8], xb=x4[8*j+:8]; wire [47:0] p;
      mul2 u(.clk(clk),.a({wm,{8{w0[7]}},w0}),.b(xb),.p(p)); assign lo[j]=p[15:0], hi[j]=p[31:16], r[j]=p[15]; end
    arbre a0(clk,v[10],f[10],d[10],{lo[15],lo[14],lo[13],lo[12],lo[11],lo[10],lo[9],lo[8],lo[7],lo[6],lo[5],lo[4],lo[3],lo[2],lo[1],lo[0]},16'b0,acc[2*i]);
    arbre a1(clk,v[10],f[10],d[10],{hi[15],hi[14],hi[13],hi[12],hi[11],hi[10],hi[9],hi[8],hi[7],hi[6],hi[5],hi[4],hi[3],hi[2],hi[1],hi[0]},r,acc[2*i+1]);
  end endgenerate
  // ------------------------------------------------------------------ sortie : capture, file de 128 mots, rafales de 8
  reg [511:0] cap; reg [3:0] nc; reg vl; reg [63:0] file[0:127]; reg [6:0] fe, fl; reg [4:0] prets; reg [3:0] cred; reg [2:0] wb;
  reg [31:0] pos; reg [4:0] apa; reg [20:0] rest_aw; reg [5:0] att; reg [20:0] nres; reg envoi;
  wire pousse = nc!=0; wire res_pousse = nc==1; wire aw_ok = awvalid&&awready; wire wf = wvalid&&wready; assign wlast = &wb; assign wvalid = cred!=0; assign wdata = file[fl]; assign res_ecrit = wf&&wlast;
  integer q;
  always @(posedge clk) begin vl<= v[10]&&l[10];
    if(vl) for(q=0;q<16;q=q+1) cap[32*q+:32]<=acc[q]; else if(pousse) cap<={64'b0,cap[511:64]};
    if(pousse) file[fe]<=cap[63:0]; end
  always @(posedge clk) if(!rstn) begin nc<=0; fe<=0; fl<=0; prets<=0; cred<=0; wb<=0; awvalid<=0; enc<=0; att<=0; calcul_fini<=0; envoi<=0; end else begin
    calcul_fini<=0;
    if(vl) nc<=8; else if(pousse) nc<=nc-1'b1;
    if(pousse) fe<=fe+1'b1; if(wf) begin fl<=fl+1'b1; wb<=wb+1'b1; end
    enc <= enc + ((av&&debut)?5'd1:5'd0) - (res_ecrit?5'd1:5'd0);
    if(go_c) begin pos<=dst; awaddr<=dst; apa<=0; envoi<=1; att<=0; nres<=0; rest_aw<=0; end
    else begin
      if(!awvalid && prets!=0 && cred<4 && att<12) awvalid<=1;
      if(aw_ok) begin awvalid<=0; if(apa==np-1'b1) begin apa<=0; pos<=pos+{16'b0,dpos}; awaddr<=pos+{16'b0,dpos}; end else begin apa<=apa+1'b1; awaddr<=awaddr+32'd64; end end
      att <= att + (aw_ok?6'd1:6'd0) - (bvalid?6'd1:6'd0);
      if(envoi && !act && !go_c && enc==0 && att==0 && !awvalid && prets==0) begin envoi<=0; calcul_fini<=1; end
    end
    prets <= prets + (res_pousse?5'd1:5'd0) - (aw_ok?5'd1:5'd0);
    cred <= cred + (aw_ok?4'd1:4'd0) - (res_ecrit?4'd1:4'd0);
  end
endmodule
// deux produits 8x8 : a = m1*65536 + w0 (24 bits signés), b = x ; registres A/B, M, P
module mul2(input clk, input [23:0] a, input [7:0] b, output [47:0] p);
`ifdef SIMU
  reg signed [23:0] ar; reg signed [7:0] br; reg signed [31:0] m; reg signed [47:0] pr; always @(posedge clk) begin ar<=a; br<=b; m<=ar*br; pr<=m; end assign p=pr;
`else
  DSP48E1 #(.ACASCREG(1),.ADREG(0),.ALUMODEREG(0),.AREG(1),.BCASCREG(1),.BREG(1),.CARRYINREG(0),.CARRYINSELREG(0),.CREG(0),.DREG(0),.INMODEREG(0),.MREG(1),.OPMODEREG(0),.PREG(1),.USE_DPORT("FALSE"),.USE_MULT("MULTIPLY"),.USE_SIMD("ONE48"))
   u(.CLK(clk),.A({{6{a[23]}},a}),.B({{10{b[7]}},b}),.C(48'b0),.D(25'b0),.P(p),.OPMODE(7'b0000101),.ALUMODE(4'b0),.INMODE(5'b0),.CARRYIN(1'b0),.CARRYINSEL(3'b0),
     .ACIN(30'b0),.BCIN(18'b0),.CEA2(1'b1),.CEB2(1'b1),.CEM(1'b1),.CEP(1'b1),.RSTA(1'b0),.RSTB(1'b0),.RSTM(1'b0),.RSTP(1'b0));
`endif
endmodule
// somme de 16 termes signés de 16 bits et de 16 retenues (une par additionneur), puis accumulation
module arbre(input clk, input v, input f, input d, input [255:0] t, input [15:0] r, output reg signed [31:0] acc);
  reg signed [16:0] a[0:7]; reg signed [17:0] b[0:3]; reg signed [18:0] c[0:1]; reg signed [19:0] e; reg [7:0] r1; reg [3:0] r2; reg [1:0] r3; reg r4; integer i;
  function signed [31:0] s3(input signed [31:0] x, input signed [31:0] y, input ci); reg [32:0] z; begin z={x,1'b1}+{y,ci}; s3=z[32:1]; end endfunction
  always @(posedge clk) begin
    for(i=0;i<8;i=i+1) a[i]<=s3({{16{t[32*i+15]}},t[32*i+:16]},{{16{t[32*i+31]}},t[32*i+16+:16]},r[2*i]); r1<={r[15],r[13],r[11],r[9],r[7],r[5],r[3],r[1]};
    for(i=0;i<4;i=i+1) b[i]<=s3({{15{a[2*i][16]}},a[2*i]},{{15{a[2*i+1][16]}},a[2*i+1]},r1[i]); r2<=r1[7:4];
    for(i=0;i<2;i=i+1) c[i]<=s3({{14{b[2*i][17]}},b[2*i]},{{14{b[2*i+1][17]}},b[2*i+1]},r2[i]); r3<=r2[3:2];
    e<=s3({{13{c[0][18]}},c[0]},{{13{c[1][18]}},c[1]},r3[0]); r4<=r3[1];
    if(v) acc<=s3(f ? 32'b0 : d ? {acc[24:0],7'b0} : acc, {{12{e[19]}},e}, r4); end
endmodule
