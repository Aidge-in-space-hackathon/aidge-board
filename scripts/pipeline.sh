#!/bin/sh
# ONNX -> export Aidge C++ -> binaire ARM pour la PYNQ-Z2, plus la référence onnxruntime.
# Usage : scripts/pipeline.sh models/ft74_encodeur.onnx ft74_fp32
set -eu
ONNX=$1; NOM=$2
python3 scripts/export_aidge.py "$ONNX" --tile 3 64 64 --out "build/$NOM" > "build/$NOM.export.log" 2>&1 || { tail -20 "build/$NOM.export.log"; exit 1; }
sh scripts/build.sh "build/$NOM" host
sh scripts/build.sh "build/$NOM" arm
python3 scripts/carte.py tuiles data/tuiles --out build/tuiles.bin
python3 scripts/carte.py ref "$ONNX" build/tuiles.bin --out "build/$NOM.ref.bin"
"build/$NOM/encodeur_host" build/tuiles.bin "build/$NOM.host.bin" 3 1 | tail -1
python3 scripts/carte.py comparer "build/$NOM.host.bin" "build/$NOM.ref.bin"
echo "Prêt : build/$NOM/encodeur_arm et build/tuiles.bin à envoyer sur la carte (scripts/carte.py run)."
