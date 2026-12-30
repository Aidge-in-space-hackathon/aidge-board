#!/bin/bash
# Produit le système LoCod complet en Verilog à partir du C, sans Vivado. Reprend les étapes 2 et 3 de locod.sh, puis convertit
# le VHDL de LoCod en Verilog avec ghdl, car yosys et verilator ne lisent que le Verilog.
# usage : FPGA=dossier_des_outils assembler.sh application   (main.c au format LoCod ; un accélérateur par appel FPGA())
set -e  # arrêt à la première erreur
F=${FPGA:?dossier des outils, voir README}
L=$F/LoCod/submodules/locod-fpga/src  # sources VHDL et Verilog de LoCod
A=$(cd $1 && pwd)  # dossier de l'application
O=$A/gen  # fichiers produits
mkdir -p $O
cd $A
sansc() { sed 's@/\*.*\*/@@g; s@//.*@@' main.c; }  # main.c sans ses commentaires d'une ligne
# Nombre d'accélérateurs, lu dans init_locod(n) ; puis couples "fonction numéro", lus dans les appels FPGA(fonction,
# ..., numéro).
NB=$(sansc | grep -oP '(?<=init_locod\().*?(?=\))')
mapfile -t PAIRES < <(sansc | grep -oP 'FPGA\(\s*\w+\s*,[^;]*\)' | sed -E 's/FPGA\(\s*(\w+)\s*,.*,\s*([0-9]+)\s*\)/\1 \2/' | sort -u)
echo "accélérateurs : $NB ; ${PAIRES[*]}"
# Options de LoCod : Verilog, interface minimale, bus de 32 bits, un accès mémoire à la fois.
OPT="--writer=V --generate-interface=MINIMAL --memory-allocation-policy=LSS --channels-type=MEM_ACC_11 --memory-ctrl-type=D21 --addr-bus-bitsize=32 --data-bus-bitsize=32 -D_FORTIFY_SOURCE=0 -DLOCOD_FPGA -O2 $BAMBU_PLUS"
# Module principal de LoCod, dimensionné pour ce nombre d'accélérateurs.
cp $L/top_design/rtl/top_template.vhd $O/locod_top.vhd
sed -i "s/NB_ACCELERATORS/$NB/g" $O/locod_top.vhd
FONCS=""
# Pour chaque accélérateur : C vers Verilog, enveloppe VHDL, puis branchement dans le module principal.
for p in "${PAIRES[@]}"; do
    set -- $p
    f=$1
    n=$2
    if [ ! -f $O/$f.v ]; then  # déjà traduit : supprimer gen/ pour recommencer
        (cd $A && $F/bambu.sh $OPT --top-fname=$f main.c >$O/bambu_$f.log 2>&1)
        mv $f.v $O/
        mv *.mem $O/ 2>/dev/null || true
    fi
    FONCS="$FONCS $f"
    sed "s/accelerator_X/accelerator_$n/g; s/entity work.XXXX/entity work.$f/; s/M_DataRdy => data_rdy,/M_DataRdy => data_rdy,/" $L/accelerator/rtl/accelerator_template.vhd >$O/accelerator_$n.vhd
    # Registres de l'accélérateur n : départ, remise à zéro, adresses des paramètres et du résultat, fin, durée.
    cat >>$O/locod_top.vhd <<V
accelerator_${n}_inst : entity work.accelerator_${n} port map(
 clk => clk_i, rst => rstn_i, start => registers_out(0)($n), reset => registers_out(1)($n),
 param => registers_out(2*$n+1+1), result => registers_out(2*$n+1+1+1),
 status_end_process => registers_in(0)($n), duration_count_latched => registers_in($n+1),
 M_AXI_out => M_AXIL_out_array($n), M_AXI_in => M_AXIL_in_array($n));
V
done
echo "end Behavioral;" >>$O/locod_top.vhd
# Les blocs Verilog sont vus par ghdl comme des composants externes : ce script écrit leur déclaration VHDL dans
# locod_vlog.vhd, à partir des ports lus dans les fichiers Verilog.
python3 - "$O" "$L" $(echo $FONCS | tr ' ' '\n' | sort -u) <<'P'
import re,sys
# O : dossier produit, L : sources de LoCod, fs : fonctions accélérées
O,L,fs=sys.argv[1],sys.argv[2],sys.argv[3:]
# Déclaration VHDL d'un composant. ports : liste (nom, sens, type).
def comp(nom,ports): return f"component {nom} is port(\n"+";\n".join(f"  {n} : {d} {t}" for n,d,t in ports)+");\nend component;\n"
# Ports d'un module Verilog dont les largeurs dépendent de paramètres ; par donne la valeur de chacun.
def lit(chemin,mod,par):
    t=open(chemin,errors='replace').read(); t=re.sub(r'/\*.*?\*/','',t,flags=re.S); t=re.sub(r'//.*','',t)
    m=re.search(r'module\s+%s\b(.*?)\);\s*'%mod,t,re.S); corps=t[m.start():t.index(');',t.index('input' ,m.start()))]
    r=[]
    for d,w,n in re.findall(r'(input|output)\s+(?:wire|reg)?\s*(\[[^\]]*\])?\s*(\w+)',corps):
        if w:
            h=w[1:-1].split(':')[0]
            # remplace les paramètres par leur valeur, puis calcule la largeur
            for k,v in par.items(): h=re.sub(r'\b%s\b'%k,str(v),h)
            t_=f"std_logic_vector({eval(h.replace('/','//'))} downto 0)"
        else: t_="std_logic"
        r.append((n,'in' if d=='input' else 'out',t_))
    return r
# Les trois blocs Verilog de LoCod utilisés par le VHDL.
p="library ieee; use ieee.std_logic_1164.all;\npackage locod_vlog is\n"
p+=comp('axi_axil_adapter_f',lit(L+'/axi_axil_adapter/rtl/axi_axil_adapter.v','axi_axil_adapter',dict(ADDR_WIDTH=32,AXI_DATA_WIDTH=32,AXI_STRB_WIDTH=4,AXI_ID_WIDTH=12,AXIL_DATA_WIDTH=32,AXIL_STRB_WIDTH=4)))
p+=comp('axil_adapter_f',lit(L+'/axil_adapter/rtl/axil_adapter.v','axil_adapter',dict(ADDR_WIDTH=32,S_DATA_WIDTH=32,S_STRB_WIDTH=4,M_DATA_WIDTH=32,M_STRB_WIDTH=4)))
p+=comp('master_memory_ctrl',lit(L+'/master_memory_ctrl/rtl/master_memory_ctrl.v','master_memory_ctrl',dict(C_M_AXI_ADDR_WIDTH=32,C_M_AXI_DATA_WIDTH=32)))
fixes=dict(clock='std_logic',reset='std_logic',start_port='std_logic')
# Un composant par fonction traduite par Bambu ; ses largeurs sont déjà des nombres.
for f in fs:
    t=open(f'{O}/{f}.v').read(); c=t[t.index(f'module {f}('):]; c=c[c.index(');'):c.index('endmodule')]
    ps=[]
    for d,w,n in re.findall(r'^\s*(input|output)\s+(\[\d+:0\])?\s*(\w+);',c,re.M):
        ps.append((n,'in' if d=='input' else 'out',f"std_logic_vector({w[1:-3]} downto 0)" if w else 'std_logic'))
    p+=comp(f,ps)
p+="end package;\n"; open(O+'/locod_vlog.vhd','w').write(p)
P
# Autres sources de LoCod, copiées à côté.
cp $L/axi_reg/rtl/axi_reg.vhd $L/start_stop_ctrl/rtl/start_stop_ctrl.vhd $L/axi_interconnect/rtl/axi_{channel_buffer,interconnect,master_interface,slave_interface}.vhd $L/axil_axi_adapter/rtl/axil_axi_adapter.vhd $L/common/locod_package.vhd $O/
cp $L/master_memory_ctrl/rtl/*.v $L/axi_axil_adapter/rtl/*.v $L/axil_adapter/rtl/*.v $O/
# Le VHDL ne peut pas régler les paramètres d'un bloc externe : ils sont figés (32 bits, identifiant de 12 bits) dans des copies
# Verilog nommées *_f, et le VHDL est modifié pour les utiliser.
python3 - $O <<'P'
import re,sys
O=sys.argv[1]
for f in ('locod_top.vhd','axil_axi_adapter.vhd'):
    t=open(f'{O}/{f}').read()
    for n in('axi_axil_adapter','axil_adapter'):
        t=re.sub(r'entity\s+work\.%s\b\s*generic\s+map\s*\(.*?\)\s*port map'%n,f'{n}_f port map',t,flags=re.S)
    t=re.sub(r'(use work\.locod_pkg\.all;)',r'\1\nuse work.locod_vlog.all;',t,count=1)
    if 'locod_vlog' not in t: t=re.sub(r'(entity axil_axi_adapter is)',r'use work.locod_vlog.all;\n\1',t,count=1)
    open(f'{O}/{f}','w').write(t)
import glob
# Enveloppes des accélérateurs : les blocs Verilog deviennent des composants externes.
for f in glob.glob(O+'/accelerator_*.vhd'):
    t=open(f).read(); t=t.replace('use work.locod_pkg.all;','use work.locod_pkg.all;\nuse work.locod_vlog.all;',1)
    t=t.replace('entity work.master_memory_ctrl','master_memory_ctrl'); t=re.sub(r'generated_ip_inst : entity work\.','generated_ip_inst : ',t); open(f,'w').write(t)
P
# Copies aux paramètres figés.
sed 's/module axi_axil_adapter #/module axi_axil_adapter_f #/; s/parameter AXI_ID_WIDTH = 8/parameter AXI_ID_WIDTH = 12/' $O/axi_axil_adapter.v >$O/axi_axil_adapter_f.v
sed 's/module axil_adapter #/module axil_adapter_f #/' $O/axil_adapter.v >$O/axil_adapter_f.v
rm $O/axi_axil_adapter.v $O/axil_adapter.v
source $F/oss-cad-suite/environment
cd $O
rm -f work-obj*.cf
# Analyse du VHDL, puis conversion en Verilog. BASE_ADDRESS : 0x43C00000, l'adresse des registres.
ghdl -a --std=08 -frelaxed -fsynopsys locod_package.vhd locod_vlog.vhd axi_reg.vhd start_stop_ctrl.vhd axi_channel_buffer.vhd axi_slave_interface.vhd axi_master_interface.vhd axi_interconnect.vhd axil_axi_adapter.vhd accelerator_*.vhd locod_top.vhd
ghdl --synth --std=08 -frelaxed -fsynopsys --out=verilog -gS_AXI_ADDR_WIDTH=32 -gS_AXI_DATA_WIDTH=32 -gS_AXI_ID_WIDTH=12 -gM_AXI_ADDR_WIDTH=32 -gM_AXI_DATA_WIDTH=32 -gM_AXI_ID_WIDTH=6 -gBASE_ADDRESS="01000011110000000000000000000000" locod_top >locod_vhdl.v
# Contrôle : nombre de modules convertis et liste des fichiers.
grep -c '^module' locod_vhdl.v
ls -la
