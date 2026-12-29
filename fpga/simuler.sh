#!/bin/bash
# simuler.sh : simulation exacte du moteur sur toutes les formes de couche, bus régulier puis perturbé
set -e; cd "$(dirname "$0")/simulation"; verilator --cc --exe --build -O3 -CFLAGS -O2 -DSIMU -Wno-fatal -Wno-lint -Wno-WIDTH --Mdir obj --top-module moteur_top sim.cpp ../registres.v ../moteur.v > sim.log 2>&1
/usr/bin/env python3 essai.py 30 0; python3 essai.py 40 25 7
