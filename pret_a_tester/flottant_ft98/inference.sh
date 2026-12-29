#!/bin/sh
# À exécuter sur la carte : contexte matériel puis inférence de l'encodeur ft98 sur le PS.
# Usage : sh inference.sh [iterations=5] [echauffement=1]
# La dernière ligne affichée est le JSON des mesures.
cd "$(dirname "$0")" || exit 1
echo "== carte"; uname -a; grep -m1 'model name' /proc/cpuinfo
echo "coeurs : $(grep -c '^processor' /proc/cpuinfo)"
grep -E 'MemTotal|MemFree|CmaTotal|CmaFree' /proc/meminfo
cat /sys/class/fpga_manager/fpga0/state 2>/dev/null
if [ -z "$LANCEUR" ] && [ "$(uname -m)" != armv7l ]; then echo "ce n'est pas une carte ARM 32 bits, arret" >&2; exit 1; fi
chmod +x encodeur_arm
echo "== inference"
$LANCEUR ./encodeur_arm tuiles.bin sortie.bin "${1:-5}" "${2:-1}"
