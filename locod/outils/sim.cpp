// Simule locod_top : même séquence de registres que locod.c, mémoire DDR modélisée.
// usage : sim param.bin taille_resultat sortie.bin [latence_lecture] [accel nb_acc]
#include "Vlocod_top.h"
#include "verilated.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <cstring>
#include <cstdint>
static Vlocod_top *d; static uint64_t cyc=0; static std::vector<uint8_t> mem; static const uint32_t BASE=0x10000000;
static int LAT=20, cr=-1, cw=-1; static uint32_t ar,aw; static bool haw=false,hw=false; static uint32_t wd,ws; static uint64_t nr=0,nw=0; static bool err=false;
static uint32_t rd32(uint32_t a){ uint32_t v=0; if(a<BASE||a+4>BASE+mem.size()){fprintf(stderr,"lecture hors zone %08x\n",a);err=true;return 0xdeadbeef;} memcpy(&v,&mem[a-BASE],4); return v;}
static void tick(){
  // modèle esclave DDR évalué avant le front
  d->eval();
  bool arf=d->M_AXI_arvalid&&d->M_AXI_arready, awf=d->M_AXI_awvalid&&d->M_AXI_awready, wf=d->M_AXI_wvalid&&d->M_AXI_wready, rf=d->M_AXI_rvalid&&d->M_AXI_rready, bf=d->M_AXI_bvalid&&d->M_AXI_bready;
  uint32_t ara=d->M_AXI_araddr, awa=d->M_AXI_awaddr, wdt=d->M_AXI_wdata, wst=d->M_AXI_wstrb;
  d->clk_i=1; d->eval(); 
  if(arf){ar=ara;cr=LAT;nr++;} if(awf){aw=awa;haw=true;} if(wf){wd=wdt;ws=wst;hw=true;}
  if(haw&&hw){ if(aw<BASE||aw+4>BASE+mem.size()){fprintf(stderr,"ecriture hors zone %08x\n",aw);err=true;} else for(int i=0;i<4;i++) if(ws>>i&1) mem[aw-BASE+i]=wd>>(8*i); haw=hw=false; cw=LAT; nw++; }
  if(rf){d->M_AXI_rvalid=0;} if(bf){d->M_AXI_bvalid=0;}
  if(cr>0&&--cr==0){d->M_AXI_rvalid=1;d->M_AXI_rdata=rd32(ar&~3u);d->M_AXI_rlast=1;cr=-1;}
  if(cw>0&&--cw==0){d->M_AXI_bvalid=1;cw=-1;}
  d->M_AXI_arready=(cr<0&&!d->M_AXI_rvalid); d->M_AXI_awready=!haw&&cw<0; d->M_AXI_wready=!hw&&cw<0;
  d->eval(); d->clk_i=0; d->eval(); cyc++;
}
static void wr(int r,uint32_t v){ d->S_AXI_awaddr=0x43C00000+4*r; d->S_AXI_awsize=2; d->S_AXI_awburst=1; d->S_AXI_awvalid=1; d->S_AXI_wdata=v; d->S_AXI_wstrb=15; d->S_AXI_wlast=1; d->S_AXI_wvalid=1; d->S_AXI_bready=1; bool a=0,w=0,b=0; int g=0;
  while(!(a&&w&&b)){ d->eval(); bool x=d->S_AXI_awready&&d->S_AXI_awvalid,y=d->S_AXI_wready&&d->S_AXI_wvalid,z=d->S_AXI_bvalid; tick(); if(x){a=1;d->S_AXI_awvalid=0;} if(y){w=1;d->S_AXI_wvalid=0;} if(z)b=1; if(++g>1000){fprintf(stderr,"BLOCAGE ecriture registre\n");exit(3);} } }
static uint32_t rr(int r){ d->S_AXI_araddr=0x43C00000+4*r; d->S_AXI_arsize=2; d->S_AXI_arburst=1; d->S_AXI_arvalid=1; d->S_AXI_rready=1; int g=0; while(1){ d->eval(); bool x=d->S_AXI_arready&&d->S_AXI_arvalid; bool v=d->S_AXI_rvalid; uint32_t q=d->S_AXI_rdata; tick(); if(x)d->S_AXI_arvalid=0; if(v)return q; if(++g>1000){fprintf(stderr,"BLOCAGE lecture registre\n");exit(3);} } }
int main(int c,char**v){ FILE*f=fopen(v[1],"rb"); fseek(f,0,2); long pl=ftell(f); rewind(f); long rl=atol(v[2]); mem.assign(pl+rl+4096,0xAA); if(fread(&mem[0],1,pl,f)!=(size_t)pl)return 1; fclose(f); if(c>4)LAT=atoi(v[4]); int ac=c>5?atoi(v[5]):0, nb=c>6?atoi(v[6]):1;
  d=new Vlocod_top; d->rstn_i=0; d->clk_i=0; for(int i=0;i<20;i++)tick(); d->rstn_i=1; for(int i=0;i<20;i++)tick();
  wr(1,0xffffffff); wr(1,0); wr(2*ac+2,BASE); wr(2*ac+3,BASE+pl); if(rr(2*ac+2)!=BASE){puts("registre incorrect");return 2;}
  wr(0,1u<<ac); wr(0,0); uint64_t t0=cyc; while(!(rr(2*nb+2)>>ac&1)){ for(int i=0;i<200;i++)tick(); if(cyc-t0>4000000000ull){puts("DELAI DEPASSE");return 4;} }
  uint32_t n=rr(2*nb+1+ac+2); printf("cycles accelerateur : %u (%.3f ms a 100 MHz)  lectures DDR %lu  ecritures %lu%s\n",n,n/1e5,nr,nw,err?"  ERREUR ADRESSE":""); f=fopen(v[3],"wb"); fwrite(&mem[pl],1,rl,f); fclose(f); return err; }
