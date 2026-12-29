#!/bin/sh
# compiler.sh [dossier=build/bin] : compile les deux encodeurs pour la carte, et la version émulée pour les tests sur PC
set -e; cd "$(dirname "$0")"; S=${1:-../build/bin}; mkdir -p "$S"; CC=${CC:-arm-linux-gnueabihf-gcc}
O="-O3 -ffast-math -funroll-loops -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -static -pthread -Wall -Wno-misleading-indentation"
$CC $O -o "$S/encodeur_fpga" encodeur_fpga.c -lm
$CC $O -o "$S/encodeur_cpu" encodeur_cpu.c -lm
$CC $O -DEMUL -o "$S/encodeur_fpga_emul" encodeur_fpga.c -lm
ls -l "$S"
