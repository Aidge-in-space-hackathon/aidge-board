#!/bin/bash
# Traduit une fonction C en Verilog avec Bambu, puis compile la simulation avec la mémoire en rafales.
# usage : FPGA=dossier_des_outils sim.sh application fonction   BAMBU_PLUS : options Bambu en plus
set -e  # arrêt à la première erreur
F=${FPGA:?dossier des outils, voir ../README.md}
H=$(cd "$(dirname "$0")" && pwd)  # dossier de ce script
cd $1
mkdir -p gen
# Options de LoCod : Verilog, interface minimale, bus de 32 bits, un accès mémoire à la fois.
OPT="--writer=V --generate-interface=MINIMAL --memory-allocation-policy=LSS --channels-type=MEM_ACC_11 --memory-ctrl-type=D21 --addr-bus-bitsize=32 --data-bus-bitsize=32 -D_FORTIFY_SOURCE=0 -DLOCOD_FPGA -O2 $BAMBU_PLUS"
# Bambu est lent : il ne tourne que si main.c a changé.
if [ ! -f gen/$2.v ] || [ main.c -nt gen/$2.v ]; then
    rm -f *.mem gen/*.mem
    $F/bambu.sh $OPT --top-fname=$2 main.c >gen/bambu.log 2>&1 || {
        tail -5 gen/bambu.log; exit 1
    }
    mv $2.v gen/
    # Fichiers d'initialisation que le Verilog lit même quand ils sont inutiles.
    for f in array array_a array_b; do echo 0 >$f.mem; done
fi
export PATH=$F/oss-cad-suite/bin:$PATH
# Simulation : gen/obj/Vlocod_top.
verilator --cc --exe --build -O3 -CFLAGS -O2 -Wno-fatal -Wno-lint -Wno-WIDTH -Wno-MULTITOP -Wno-TIMESCALEMOD --bbox-unsup -DACCEL=$2 --Mdir gen/obj --top-module locod_top $H/sim.cpp $H/locod_rafale.v $H/memoire_rafale.v gen/$2.v >gen/sim.log 2>&1 || {
    grep -E "%Error|error" gen/sim.log | head; exit 1
}
