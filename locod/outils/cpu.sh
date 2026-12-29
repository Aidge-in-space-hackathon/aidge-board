#!/bin/bash
# usage : cpu.sh app -> app/locod-cpu (main.c + locod.c, cible pynqz2)
set -e; C=${FPGA:?}/LoCod/locod-core/src; arm-linux-gnueabihf-gcc -O3 -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -static -w -DTARGET_pynqz2 $LOCOD_CFLAGS -I$C -I$1 -o $1/locod-cpu $1/main.c $C/locod.c -lm; ls -l $1/locod-cpu
