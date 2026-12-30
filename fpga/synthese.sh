#!/bin/bash
# Du Verilog au fichier de configuration du FPGA, avec des outils libres : synthèse, placement, routage, bitstream.
# usage : FPGA=dossier_des_outils synthese.sh [graine=2] [fréquence visée=100]   (outils : voir ../locod/README.md)
# Résultats dans sortie/ : fpga.bin (à charger), ressources.txt, pnr.log.
set -e  # arrêt à la première erreur
F=${FPGA:?dossier des outils}
cd "$(dirname "$0")"
mkdir -p sortie
# Synthèse par yosys, dans un sous-shell pour ne pas modifier PATH ensuite.
(
    export PATH=$F/oss-cad-suite/bin:$PATH
    yosys -q -l sortie/yosys.log -p "read_verilog -sv registres.v moteur.v top_acp.v; synth_xilinx -flatten -abc9 -arch xc7 -top top_acp; delete t:\$scopeinfo; tee -o sortie/ressources.txt stat; write_json sortie/top.json"
)
: >sortie/vide.xdc  # aucune broche externe : contraintes vides
# Placement et routage. Le résultat dépend de la graine, mais aussi des numéros de ligne du Verilog, que yosys met dans les noms
# internes : ajouter un commentaire suffit à changer le placement. Le fpga.bin de pret_a_tester/fpga vient du commit a91bf73
# (même Verilog, avant les commentaires), graine 2. Celui que donne la source commentée est différent, mais tout aussi exact sur
# la carte à 90,9 MHz (1 248 images, trois fois). Tout nouveau bitstream est à vérifier avec pret_a_tester/fpga/lancer.sh.
# La fréquence annoncée est optimiste : ce bitstream se trompe à 111 MHz sur la carte alors que nextpnr annonce 117 MHz.
$F/nx/b/nextpnr-xilinx --chipdb $F/xc7z020.bin --xdc sortie/vide.xdc --json sortie/top.json --fasm sortie/top.fasm --freq ${2:-100} --timing-allow-fail --seed ${1:-2} >sortie/pnr.log 2>&1
grep "Max frequency" sortie/pnr.log | tail -1
# Conversion en bitstream ; affiche la taille et l'identifiant de la puce.
"$PWD/../locod/outils/bitstream.sh" sortie | tail -1
