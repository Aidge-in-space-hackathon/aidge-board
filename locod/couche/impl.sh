#!/bin/bash
# impl.sh app fonction freq : synthèse, placement, routage, bitstream
set -e; F=${FPGA:?dossier des outils, voir ../README.md}; H=$(cd "$(dirname "$0")" && pwd); cd $1; X=$F/ox/opt; DB=$X/nextpnr-xilinx/external/prjxray-db/zynq7
( export PATH=$F/oss-cad-suite/bin:$PATH; yosys -q -l yosys.log -p "read_verilog -sv -DACCEL=$2 $H/memoire_rafale.v $H/locod_rafale.v $H/../outils/top_libre.v gen/$2.v; synth_xilinx -flatten -abc9 -arch xc7 $SYNTH_PLUS -top top_libre; delete t:\\\$scopeinfo; tee -o ressources.txt stat; write_json top.json" > yosys.out 2>&1 ) || { tail -5 yosys.out; exit 1; }
: > vide.xdc; $F/nx/b/nextpnr-xilinx --chipdb $F/xc7z020.bin --xdc vide.xdc --json top.json --fasm top.fasm --freq $3 --timing-allow-fail ${GRAINE:+--seed $GRAINE} > pnr.log 2>&1 || { grep ERROR pnr.log | tail -3; exit 1; }
grep "Max frequency" pnr.log | tail -1; grep -E "SLICE_LUTX:|SLICE_FFX:|DSP48E1:|RAMB18E1:|RAMB36E1:" pnr.log | sed 's/Info: *//' | tr '\n' ';'; echo
$H/../outils/bitstream.sh . 2>/dev/null | tail -1
