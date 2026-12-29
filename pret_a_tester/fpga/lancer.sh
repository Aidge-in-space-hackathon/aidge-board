#!/bin/sh
# lancer.sh [images.bin] [sortie.ais] : à exécuter sur la carte. Charge le FPGA, règle son horloge à 90,9 MHz et compresse
# des tuiles RGB 64x64. Le chien de garde redémarre la carte si elle se bloque.
D=$(cd "$(dirname "$0")" && pwd); E=${1:-$D/images.bin}; S=${2:-/tmp/sortie.ais}; export MHZ=90.9
[ -f "$E" ] || { echo "fichier absent : $E"; exit 1; }
[ "$(uname -m)" = armv7l ] || { echo "a executer sur la carte"; exit 1; }
chmod +x "$D/encodeur_fpga"; sync; exec 3>/dev/watchdog
devmem 0xF8000008 32 0xDF0D; devmem 0xF8000170 32 0x00100B00; fpgautil -b "$D/fpga.bin" | tail -n 1; printf . >&3
"$D/encodeur_fpga" "$D/params.bin" "$D/tables.bin" "$E" "$S" 2 8 4 3>&- & p=$!; i=0
while kill -0 $p 2>/dev/null && [ $i -lt 300 ]; do sleep 1; printf . >&3; i=$((i+1)); done
kill -0 $p 2>/dev/null && { echo "delai depasse"; kill -9 $p; }; wait $p; c=$?
devmem 0xF8000004 32 0x767B; printf V >&3; ls -l "$S"; exit $c
