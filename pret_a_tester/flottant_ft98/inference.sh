#!/bin/sh
# À exécuter sur la carte : affiche l'état du matériel, puis lance l'encodeur ft98 exporté par Aidge, sur le processeur seul.
# usage : sh inference.sh [iterations=5] [echauffement=1]   LANCEUR : émulateur, pour un essai sur PC (qemu-arm-static)
# La dernière ligne affichée est le JSON des mesures.
cd "$(dirname "$0")" || exit 1
# Contexte de la mesure : processeur, mémoire, état du FPGA.
echo "== carte"
uname -a
grep -m1 'model name' /proc/cpuinfo
echo "coeurs : $(grep -c '^processor' /proc/cpuinfo)"
grep -E 'MemTotal|MemFree|CmaTotal|CmaFree' /proc/meminfo
cat /sys/class/fpga_manager/fpga0/state 2>/dev/null
if [ -z "$LANCEUR" ] && [ "$(uname -m)" != armv7l ]; then  # évite un essai sur la mauvaise machine
    echo "ce n'est pas une carte ARM 32 bits, arret" >&2; exit 1
fi
chmod +x encodeur_arm
echo "== inference"
# Sortie : sortie.bin (latents) et une ligne JSON.
$LANCEUR ./encodeur_arm tuiles.bin sortie.bin "${1:-5}" "${2:-1}"
