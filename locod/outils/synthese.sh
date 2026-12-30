#!/bin/bash
# Synthèse, placement et routage du système LoCod complet (après assembler.sh).
# usage : FPGA=dossier_des_outils synthese.sh application [fréquence visée en MHz=100]
set -e  # arrêt à la première erreur
F=${FPGA:?dossier des outils, voir README}
H=$(cd "$(dirname "$0")" && pwd)  # dossier de ce script
A=$(cd $1 && pwd)  # dossier de l'application
FQ=${2:-100}
X=$F/ox/opt
cd $A/gen
# La synthèse est gardée : supprimer top.json pour la refaire.
[ -f $A/top.json ] || (
    source $F/oss-cad-suite/environment
    yosys -q -l $A/yosys.log -p "read_verilog -sv $(ls *.v | tr '\n' ' ') $H/top_libre.v; synth_xilinx -flatten -abc9 -arch xc7 -top top_libre; delete t:\$scopeinfo; tee -o $A/ressources.txt stat; write_json $A/top.json" >$A/yosys.out 2>&1
) || {
    tail -5 $A/yosys.out; exit 1
}
cd $A
: >vide.xdc  # aucune broche externe
# Placement et routage ; échoue seulement s'il n'y a pas de solution, pas si la fréquence est trop basse.
$F/nx/b/nextpnr-xilinx --chipdb $F/xc7z020.bin --xdc vide.xdc --json top.json --fasm top.fasm --freq $FQ --timing-allow-fail >pnr.log 2>&1 || {
    tail -8 pnr.log; exit 1
}
grep "Max frequency" pnr.log | tail -1
