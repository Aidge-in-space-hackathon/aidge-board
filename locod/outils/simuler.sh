#!/bin/bash
# usage : simuler.sh app  -> app/gen/obj_dir/Vlocod_top
set -e; source ${FPGA:?}/oss-cad-suite/environment; H=$(cd "$(dirname "$0")" && pwd); cd $1/gen
verilator --cc --exe --build -O3 -CFLAGS -O2 -Wno-fatal -Wno-lint -Wno-WIDTH -Wno-MULTITOP -Wno-TIMESCALEMOD --bbox-unsup --top-module locod_top $H/sim.cpp *.v > sim_build.log 2>&1 || { grep -E "%Error|error" sim_build.log | head -20; exit 1; }
