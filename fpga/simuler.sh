#!/bin/bash
# Simulation exacte du moteur (Verilator) sur toutes les formes de couche de l'encodeur. Demande verilator, python3 et numpy.
# usage : simuler.sh   Chaque essai doit finir par "TOUT EXACT".
set -e  # arrêt à la première erreur
cd "$(dirname "$0")/simulation"
# Compile le Verilog et sim.cpp en un programme. -DSIMU remplace les DSP Xilinx par un modèle équivalent.
verilator --cc --exe --build -O3 -CFLAGS -O2 -DSIMU -Wno-fatal -Wno-lint -Wno-WIDTH --Mdir obj --top-module moteur_top sim.cpp ../registres.v ../moteur.v >sim.log 2>&1
# Bus régulier : réponse après 30 cycles, sans attente au hasard.
/usr/bin/env python3 essai.py 30 0
# Bus perturbé : 40 cycles, 25 % d'attentes au hasard, autre tirage de données.
python3 essai.py 40 25 7
