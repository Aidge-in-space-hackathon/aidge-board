#!/bin/bash
# usage : synthese.sh app [freq_MHz]
set -e; F=${FPGA:?dossier des outils, voir README}; H=$(cd "$(dirname "$0")" && pwd); A=$(cd $1 && pwd); FQ=${2:-100}; X=$F/ox/opt; cd $A/gen
[ -f $A/top.json ] || (source $F/oss-cad-suite/environment; yosys -q -l $A/yosys.log -p "read_verilog -sv $(ls *.v | tr '\n' ' ') $H/top_libre.v; synth_xilinx -flatten -abc9 -arch xc7 -top top_libre; delete t:\$scopeinfo; tee -o $A/ressources.txt stat; write_json $A/top.json" > $A/yosys.out 2>&1) || { tail -5 $A/yosys.out; exit 1; }
cd $A; : > vide.xdc
$F/nx/b/nextpnr-xilinx --chipdb $F/xc7z020.bin --xdc vide.xdc --json top.json --fasm top.fasm --freq $FQ --timing-allow-fail > pnr.log 2>&1 || { tail -8 pnr.log; exit 1; }
grep "Max frequency" pnr.log | tail -1
