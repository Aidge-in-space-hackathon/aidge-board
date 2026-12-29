#!/bin/bash
# synthese.sh [graine=2] [frequence visée=100] : synthèse, placement, routage, bitstream. FPGA = dossier des outils (voir ../locod/README.md)
set -e; F=${FPGA:?dossier des outils}; cd "$(dirname "$0")"; mkdir -p sortie
( export PATH=$F/oss-cad-suite/bin:$PATH; yosys -q -l sortie/yosys.log -p "read_verilog -sv registres.v moteur.v top_acp.v; synth_xilinx -flatten -abc9 -arch xc7 -top top_acp; delete t:\$scopeinfo; tee -o sortie/ressources.txt stat; write_json sortie/top.json" ); : > sortie/vide.xdc
$F/nx/b/nextpnr-xilinx --chipdb $F/xc7z020.bin --xdc sortie/vide.xdc --json sortie/top.json --fasm sortie/top.fasm --freq ${2:-100} --timing-allow-fail --seed ${1:-2} > sortie/pnr.log 2>&1
grep "Max frequency" sortie/pnr.log | tail -1; "$PWD/../locod/outils/bitstream.sh" sortie | tail -1
