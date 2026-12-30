#!/bin/bash
# Compile le programme du processeur (main.c et la bibliothèque LoCod) pour la PYNQ-Z2, dans application/locod-cpu.
# usage : FPGA=dossier_des_outils cpu.sh application   LOCOD_CFLAGS : options en plus, par exemple -DFREQ_MHZ=50
set -e  # arrêt à la première erreur
C=${FPGA:?}/LoCod/locod-core/src  # sources de la bibliothèque LoCod
arm-linux-gnueabihf-gcc -O3 -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -static -w -DTARGET_pynqz2 $LOCOD_CFLAGS -I$C -I$1 -o $1/locod-cpu $1/main.c $C/locod.c -lm
ls -l $1/locod-cpu
