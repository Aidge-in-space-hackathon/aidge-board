#!/bin/sh
# Chaîne complète : ONNX, export Aidge C++, binaire pour la PYNQ-Z2, référence onnxruntime et contrôle sur PC.
# usage : scripts/pipeline.sh models/encodeur.onnx essai   (depuis la racine du dépôt, dans l'image Docker)
set -eu  # arrêt à la première erreur ou variable absente
ONNX=$1
NOM=$2  # nom des fichiers produits dans build/
mkdir -p build  # absent d'un clone neuf
# Export Aidge ; les messages ne sont montrés qu'en cas d'échec.
python3 scripts/export_aidge.py "$ONNX" --tile 3 64 64 --out "build/$NOM" >"build/$NOM.export.log" 2>&1 || {
    tail -20 "build/$NOM.export.log"; exit 1
}
sh scripts/build.sh "build/$NOM" host  # version PC, pour le contrôle ci-dessous
sh scripts/build.sh "build/$NOM" arm  # version carte
# Tuiles d'essai et latents de référence.
python3 scripts/carte.py tuiles data/tuiles --out build/tuiles.bin
python3 scripts/carte.py ref "$ONNX" build/tuiles.bin --out "build/$NOM.ref.bin"
# Contrôle sur PC : le code produit par Aidge doit donner les mêmes latents qu'onnxruntime.
"build/$NOM/encodeur_host" build/tuiles.bin "build/$NOM.host.bin" 3 1 | tail -1
python3 scripts/carte.py comparer "build/$NOM.host.bin" "build/$NOM.ref.bin"
echo "Prêt : build/$NOM/encodeur_arm et build/tuiles.bin à envoyer sur la carte (scripts/carte.py run)."
