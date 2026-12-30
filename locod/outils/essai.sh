#!/bin/sh
# Sur la carte : charge fpga.bin puis lance un programme, sous la surveillance du chien de garde matériel.
# Si un accélérateur fautif bloque la carte, plus rien n'alimente le chien de garde et elle redémarre seule au bout de 10 s.
# usage : essai.sh dossier executable [arguments]   MHZ=50 : horloge du FPGA à 50 MHz pendant l'essai
cd "$1" || exit 1
x="$2"; shift 2
sync  # écrit les fichiers en attente, au cas où la carte redémarrerait
exec 3>/dev/watchdog  # ouvrir ce fichier arme le chien de garde
# Horloge FCLK0 : registre 0xF8000170, déverrouillé par 0xF8000008. 1000 MHz / 5 / 4 = 50 MHz. Un redémarrage remet 100 MHz.
if [ "$MHZ" = 50 ]; then
    devmem 0xF8000008 32 0xDF0D
    devmem 0xF8000170 32 0x00400500
    echo "FCLK0 : $(devmem 0xF8000170 32)"
fi
if [ -f fpga.bin ]; then
    fpgautil -b fpga.bin
    echo "etat FPGA : $(cat /sys/class/fpga_manager/fpga0/state)"
fi
printf . >&3  # signe de vie : repart pour 10 s
"./$x" "$@" 3>&- &  # le programme n'hérite pas du chien de garde
p=$!
# Attend 8 s au plus, moins que le délai du chien de garde.
i=0
while kill -0 $p 2>/dev/null && [ $i -lt 8 ]; do
    sleep 1
    i=$((i + 1))
done
if kill -0 $p 2>/dev/null; then
    echo "DELAI DEPASSE (8 s), arret"
    kill -9 $p
fi
wait $p
r=$?
# Remet 100 MHz (1000 / 5 / 2) et verrouille les registres.
if [ "$MHZ" = 50 ]; then
    devmem 0xF8000170 32 0x00200500
    devmem 0xF8000004 32 0x767B
fi
printf V >&3  # "V" désarme le chien de garde, puis fermeture
exec 3>&-
echo "code retour $r"; exit $r
