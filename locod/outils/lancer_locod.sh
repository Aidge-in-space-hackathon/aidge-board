#!/bin/sh
# lancer_locod.sh application : envoie build/locod/<application> sur la carte et l'exécute sous chien de garde
ICI=$(cd "$(dirname "$0")" && pwd); CLE=${CLE:-$ICI/../../build/cle_carte}   # clé en droits 600
O="-i $CLE -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=8"; H=${AIDGE_CARTE_HOTE:-root@192.168.0.13}; cd $ICI/../../build/locod/$1 || exit 1
ssh -n $O $H "mkdir -p /tmp/locod/$1" && scp -q $O fpga.bin locod-cpu $H:/tmp/locod/$1/ && scp -q $O "$ICI/essai.sh" $H:/tmp/locod/
timeout 90 ssh -n $O $H "chmod +x /tmp/locod/$1/locod-cpu; MHZ=$2 sh /tmp/locod/essai.sh /tmp/locod/$1 locod-cpu" 2>&1 | grep -vE "^(init_|start_|wait_|cp_|get_|deinit_)|^$"
