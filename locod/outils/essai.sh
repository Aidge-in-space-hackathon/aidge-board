#!/bin/sh
# essai.sh dossier executable [arguments] : charge fpga.bin puis lance l'exécutable, sous chien de garde (10 s, redémarrage si blocage)
cd "$1" || exit 1; x="$2"; shift 2
sync
exec 3>/dev/watchdog
# MHZ=50 : horloge FCLK0 abaissée le temps de l'essai (registre SLCR, revient aussi à 100 MHz au redémarrage)
if [ "$MHZ" = 50 ]; then devmem 0xF8000008 32 0xDF0D; devmem 0xF8000170 32 0x00400500; echo "FCLK0 : $(devmem 0xF8000170 32)"; fi
if [ -f fpga.bin ]; then fpgautil -b fpga.bin; echo "etat FPGA : $(cat /sys/class/fpga_manager/fpga0/state)"; fi
printf . >&3
"./$x" "$@" 3>&- & p=$!
i=0; while kill -0 $p 2>/dev/null && [ $i -lt 8 ]; do sleep 1; i=$((i+1)); done
if kill -0 $p 2>/dev/null; then echo "DELAI DEPASSE (8 s), arret"; kill -9 $p; fi
wait $p; r=$?
if [ "$MHZ" = 50 ]; then devmem 0xF8000170 32 0x00200500; devmem 0xF8000004 32 0x767B; fi
printf V >&3; exec 3>&-
echo "code retour $r"; exit $r
