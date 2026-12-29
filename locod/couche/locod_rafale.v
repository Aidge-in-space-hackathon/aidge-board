// Variante de locod_top pour un accélérateur : mêmes registres et même API C que LoCod, mémoire en rafales.
module locod_top(input clk_i, input rstn_i,
  input [11:0] S_AXI_awid, input [31:0] S_AXI_awaddr, input [7:0] S_AXI_awlen, input [2:0] S_AXI_awsize, input [1:0] S_AXI_awburst, input S_AXI_awlock, input [3:0] S_AXI_awcache, input [2:0] S_AXI_awprot, input [3:0] S_AXI_awqos, input S_AXI_awvalid, output S_AXI_awready,
  input [31:0] S_AXI_wdata, input [3:0] S_AXI_wstrb, input S_AXI_wlast, input S_AXI_wvalid, output S_AXI_wready, output reg [11:0] S_AXI_bid, output [1:0] S_AXI_bresp, output reg S_AXI_bvalid, input S_AXI_bready,
  input [11:0] S_AXI_arid, input [31:0] S_AXI_araddr, input [7:0] S_AXI_arlen, input [2:0] S_AXI_arsize, input [1:0] S_AXI_arburst, input S_AXI_arlock, input [3:0] S_AXI_arcache, input [2:0] S_AXI_arprot, input [3:0] S_AXI_arqos, input S_AXI_arvalid, output S_AXI_arready,
  output reg [11:0] S_AXI_rid, output reg [31:0] S_AXI_rdata, output [1:0] S_AXI_rresp, output S_AXI_rlast, output reg S_AXI_rvalid, input S_AXI_rready,
  output [5:0] M_AXI_awid, output [31:0] M_AXI_awaddr, output [7:0] M_AXI_awlen, output [2:0] M_AXI_awsize, output [1:0] M_AXI_awburst, output M_AXI_awlock, output [3:0] M_AXI_awcache, output [2:0] M_AXI_awprot, output [3:0] M_AXI_awqos, output M_AXI_awvalid, input M_AXI_awready,
  output [31:0] M_AXI_wdata, output [3:0] M_AXI_wstrb, output M_AXI_wlast, output M_AXI_wvalid, input M_AXI_wready, input [5:0] M_AXI_bid, input [1:0] M_AXI_bresp, input M_AXI_bvalid, output M_AXI_bready,
  output [5:0] M_AXI_arid, output [31:0] M_AXI_araddr, output [7:0] M_AXI_arlen, output [2:0] M_AXI_arsize, output [1:0] M_AXI_arburst, output M_AXI_arlock, output [3:0] M_AXI_arcache, output [2:0] M_AXI_arprot, output [3:0] M_AXI_arqos, output M_AXI_arvalid, input M_AXI_arready,
  input [5:0] M_AXI_rid, input [31:0] M_AXI_rdata, input [1:0] M_AXI_rresp, input M_AXI_rlast, input M_AXI_rvalid, output M_AXI_rready);
  assign S_AXI_bresp=0, S_AXI_rresp=0, S_AXI_rlast=1; assign M_AXI_awid=0, M_AXI_awsize=2, M_AXI_awburst=1, M_AXI_awlock=0, M_AXI_awcache=0, M_AXI_awprot=0, M_AXI_awqos=0, M_AXI_arid=0, M_AXI_arsize=2, M_AXI_arburst=1, M_AXI_arlock=0, M_AXI_arcache=0, M_AXI_arprot=0, M_AXI_arqos=0;
  // registres : 0 départ, 1 remise à zéro, 2 param, 3 result, 4 fin, 5 durée
  reg [31:0] r[0:3]; reg fini; reg [31:0] duree, cpt; reg marche; reg aw_ok; reg [11:0] idw; reg [2:0] aw_i; integer i;
  assign S_AXI_awready=!aw_ok && !S_AXI_bvalid, S_AXI_wready=aw_ok, S_AXI_arready=!S_AXI_rvalid;
  always @(posedge clk_i) if(!rstn_i) begin aw_ok<=0; S_AXI_bvalid<=0; S_AXI_rvalid<=0; for(i=0;i<4;i=i+1) r[i]<=0; end else begin
    if(S_AXI_awvalid&&S_AXI_awready) begin aw_ok<=1; idw<=S_AXI_awid; aw_i<=S_AXI_awaddr[4:2]; end
    if(S_AXI_wvalid&&S_AXI_wready) begin aw_ok<=0; S_AXI_bvalid<=1; S_AXI_bid<=idw; if(!aw_i[2] && &S_AXI_wstrb) r[aw_i[1:0]]<=S_AXI_wdata; end
    if(S_AXI_bvalid&&S_AXI_bready) S_AXI_bvalid<=0;
    if(S_AXI_arvalid&&S_AXI_arready) begin S_AXI_rvalid<=1; S_AXI_rid<=S_AXI_arid; S_AXI_rdata<= !S_AXI_araddr[4] ? r[S_AXI_araddr[3:2]] : S_AXI_araddr[3:2]==0 ? {31'b0,fini} : duree; end
    if(S_AXI_rvalid&&S_AXI_rready) S_AXI_rvalid<=0; end
  reg d1, depart; reg ip_rst; reg att_fin; wire stop, oe, we, pret, fin_ecrite; wire [31:0] adr, wd, rd;
  always @(posedge clk_i) if(!rstn_i) begin d1<=0; depart<=0; marche<=0; fini<=0; duree<=0; cpt<=0; ip_rst<=0; att_fin<=0; end else begin
    ip_rst<=1; d1<=r[0][0]; depart<=0;
    if(r[0][0]&&!d1&&!marche) begin depart<=1; marche<=1; fini<=0; cpt<=0; end else if(marche) cpt<=cpt+1;
    if(stop) att_fin<=1;
    if(att_fin&&fin_ecrite) begin att_fin<=0; marche<=0; fini<=1; duree<=cpt; end end
  memoire_rafale mem(.clk(clk_i),.rstn(rstn_i),.vider(depart),.oe(oe),.we(we),.adr(adr),.wdata(wd),.rdata(rd),.pret(pret),.fin(att_fin),.fin_ecrite(fin_ecrite),
    .araddr(M_AXI_araddr),.arlen(M_AXI_arlen),.arvalid(M_AXI_arvalid),.arready(M_AXI_arready),.r_data(M_AXI_rdata),.r_last(M_AXI_rlast),.r_valid(M_AXI_rvalid),.r_ready(M_AXI_rready),
    .awaddr(M_AXI_awaddr),.awlen(M_AXI_awlen),.awvalid(M_AXI_awvalid),.awready(M_AXI_awready),.w_data(M_AXI_wdata),.w_strb(M_AXI_wstrb),.w_last(M_AXI_wlast),.w_valid(M_AXI_wvalid),.w_ready(M_AXI_wready),.b_valid(M_AXI_bvalid),.b_ready(M_AXI_bready));
  `ACCEL ip(.clock(clk_i),.reset(ip_rst),.start_port(depart),.param(r[2]),.result(r[3]),.M_Rdata_ram(rd),.M_DataRdy(pret),.done_port(stop),.Mout_oe_ram(oe),.Mout_we_ram(we),.Mout_addr_ram(adr),.Mout_Wdata_ram(wd),.Mout_data_ram_size());
endmodule
