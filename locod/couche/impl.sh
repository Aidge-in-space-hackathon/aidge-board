#!/bin/bash
# Synthèse, placement, routage et bitstream d'un accélérateur avec la mémoire en rafales (après sim.sh, qui produit le Verilog).
# usage : FPGA=dossier_des_outils impl.sh application fonction fréquence   GRAINE=n : autre placement ; SYNTH_PLUS : options yosys
set -e  # arrêt à la première erreur
F=${FPGA:?dossier des outils, voir ../README.md}
H=$(cd "$(dirname "$0")" && pwd)  # dossier de ce script
cd $1
X=$F/ox/opt
DB=$X/nextpnr-xilinx/external/prjxray-db/zynq7  # base de données de la puce
# Synthèse. ACCEL donne à locod_rafale.v le nom du module produit par Bambu.
(
    export PATH=$F/oss-cad-suite/bin:$PATH
    yosys -q -l yosys.log -p "read_verilog -sv -DACCEL=$2 $H/memoire_rafale.v $H/locod_rafale.v $H/../outils/top_libre.v gen/$2.v; synth_xilinx -flatten -abc9 -arch xc7 $SYNTH_PLUS -top top_libre; delete t:\\\$scopeinfo; tee -o ressources.txt stat; write_json top.json" >yosys.out 2>&1
) || {
    tail -5 yosys.out; exit 1
}
: >vide.xdc  # aucune broche externe
# Placement et routage ; échoue seulement s'il n'y a pas de solution, pas si la fréquence est trop basse.
$F/nx/b/nextpnr-xilinx --chipdb $F/xc7z020.bin --xdc vide.xdc --json top.json --fasm top.fasm --freq $3 --timing-allow-fail ${GRAINE:+--seed $GRAINE} >pnr.log 2>&1 || {
    grep ERROR pnr.log | tail -3; exit 1
}
grep "Max frequency" pnr.log | tail -1
# Ressources utilisées, sur une ligne.
grep -E "SLICE_LUTX:|SLICE_FFX:|DSP48E1:|RAMB18E1:|RAMB36E1:" pnr.log | sed 's/Info: *//' | tr '\n' ';'
echo
$H/../outils/bitstream.sh . 2>/dev/null | tail -1
