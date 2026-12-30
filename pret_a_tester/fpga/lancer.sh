#!/bin/sh
# À exécuter sur la carte, en root : charge le FPGA, règle son horloge et compresse des tuiles RGB 64x64.
# Le chien de garde matériel redémarre la carte si elle se bloque.
# usage : lancer.sh [images.bin] [sortie.ais]
#   Sans argument : compresse les 8 images d'exemple et vérifie que le résultat est identique à reference.ais.
#   DIVISEUR=13 lancer.sh : horloge du FPGA à 1000/13 = 76,9 MHz, au lieu de 1000/11 = 90,9 MHz (de 10 à 20).
D=$(cd "$(dirname "$0")" && pwd)  # dossier de ce script
E=${1:-$D/images.bin}             # images à compresser
S=${2:-/tmp/sortie.ais}           # flux produit
DIVISEUR=${DIVISEUR:-11}

# Contrôles : mieux vaut un message clair qu'un échec obscur.
arret() {
    echo "ERREUR : $1" >&2
    exit 1
}
[ "$(id -u)" = 0 ] || arret "à lancer en root (accès à /dev/mem)"
[ "$(uname -m)" = armv7l ] || arret "ce programme est fait pour la PYNQ-Z2 (armv7l), pas pour $(uname -m)"
for outil in devmem fpgautil; do
    command -v $outil >/dev/null || arret "outil absent de l'image Linux de la carte : $outil"
done
for f in "$E" "$D/encodeur_fpga" "$D/fpga.bin" "$D/params.bin" "$D/tables.bin"; do
    [ -f "$f" ] || arret "fichier absent : $f"
done
case $DIVISEUR in
    1[0-9] | 20) ;;
    *) arret "DIVISEUR doit être compris entre 10 et 20" ;;
esac
# L'horloge du FPGA vient de la PLL d'entrées-sorties, à 20 x 50 MHz sur l'image fournie pour le challenge.
[ "$(devmem 0xF8000108)" = 0x00014000 ] || echo "Attention : PLL réglée autrement que sur l'image du challenge, fréquence du FPGA incertaine." >&2

export MHZ=$(awk "BEGIN { print 1000 / $DIVISEUR }")  # transmis au programme, qui estime ses attentes
chmod +x "$D/encodeur_fpga"
rm -f "$S"  # évite de prendre un ancien résultat pour le nouveau
sync        # écrit les fichiers en attente, au cas où la carte redémarrerait
CHIEN=/dev/watchdog
[ -c $CHIEN ] || CHIEN=/dev/null  # image sans chien de garde : on s'en passe
exec 3>$CHIEN  # ouvrir ce fichier arme le chien de garde
# Horloge FCLK0 : déverrouille les registres, puis 1000 MHz / DIVISEUR. Elle reste ainsi jusqu'au redémarrage de la carte.
devmem 0xF8000008 32 0xDF0D
devmem 0xF8000170 32 $(printf '0x%08X' $((0x00100000 | DIVISEUR << 8)))
fpgautil -b "$D/fpga.bin" | tail -n 1
printf . >&3  # signe de vie, après le chargement du FPGA
# 2 cœurs, lots de 8 images, 4 lots en cours. Le programme n'hérite pas du chien de garde.
"$D/encodeur_fpga" "$D/params.bin" "$D/tables.bin" "$E" "$S" 2 8 4 3>&- &
p=$!
i=0
# Donne signe de vie chaque seconde, pendant 5 minutes au plus.
while kill -0 $p 2>/dev/null && [ $i -lt 300 ]; do
    sleep 1
    printf . >&3
    i=$((i + 1))
done
# toujours en cours après 5 minutes
kill -0 $p 2>/dev/null && {
    echo "délai dépassé"
    kill -9 $p
}
wait $p
c=$?                         # code de sortie de l'encodeur
devmem 0xF8000004 32 0x767B  # verrouille les registres
printf V >&3                 # "V" désarme le chien de garde
exec 3>&-
[ $c = 0 ] || arret "l'encodeur s'est arrêté avec le code $c"
ls -l "$S"
# Avec les images d'exemple, le bon résultat est connu.
if [ "$E" = "$D/images.bin" ] && [ -f "$D/reference.ais" ]; then
    if cmp -s "$S" "$D/reference.ais"; then
        echo "VÉRIFIÉ : résultat identique à la référence."
    else
        arret "résultat différent de la référence. Réessayer avec une horloge plus lente : DIVISEUR=13 sh $0"
    fi
fi
