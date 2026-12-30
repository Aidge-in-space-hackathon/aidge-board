#!/bin/sh
# Compile les deux encodeurs pour la carte, et la version émulée (moteur simulé en C) pour les tests sur PC.
# usage : compiler.sh [dossier=build/bin]   CC=autre compilateur croisé, si besoin
set -e  # arrêt à la première erreur
cd "$(dirname "$0")"
S=${1:-../build/bin}  # dossier de sortie
mkdir -p "$S"
CC=${CC:-arm-linux-gnueabihf-gcc}
# Cortex-A9 avec NEON. -ffast-math autorise les instructions NEON sur les flottants. -static évite de dépendre des
# bibliothèques de la carte.
O="-O3 -ffast-math -funroll-loops -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -static -pthread -Wall -Wno-misleading-indentation"
$CC $O -o "$S/encodeur_fpga" encodeur_fpga.c -lm
$CC $O -o "$S/encodeur_cpu" encodeur_cpu.c -lm
$CC $O -DEMUL -o "$S/encodeur_fpga_emul" encodeur_fpga.c -lm  # même source, sans FPGA
ls -l "$S"
