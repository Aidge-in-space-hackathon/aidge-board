#!/bin/bash
# Compile la simulation du système LoCod complet (après assembler.sh) : application/gen/obj_dir/Vlocod_top.
# usage : FPGA=dossier_des_outils simuler.sh application
set -e  # arrêt à la première erreur
source ${FPGA:?}/oss-cad-suite/environment
H=$(cd "$(dirname "$0")" && pwd)  # dossier de ce script
cd $1/gen
verilator --cc --exe --build -O3 -CFLAGS -O2 -Wno-fatal -Wno-lint -Wno-WIDTH -Wno-MULTITOP -Wno-TIMESCALEMOD --bbox-unsup --top-module locod_top $H/sim.cpp *.v >sim_build.log 2>&1 || {
    grep -E "%Error|error" sim_build.log | head -20; exit 1
}
