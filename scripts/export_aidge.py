"""Export d'un encodeur ONNX en C++ avec Aidge, taille de tuile figée.

Le dossier produit contient les sources (dnn/) et .aidge-export.json, dont scripts/build.sh tire les tailles d'entrée et de sortie.
Un export précédent du même nom est effacé.

Usage : python scripts/export_aidge.py models/encodeur.onnx --tile 3 64 64 --out build/essai
"""

import argparse, os, shutil
from pathlib import Path
import numpy as np
import aidge_core, aidge_backend_cpu  # noqa: F401  (aidge_core d'abord)
import aidge_core.export_utils as eu
import aidge_onnx

# Ligne de commande.
p = argparse.ArgumentParser()
p.add_argument("onnx")
p.add_argument("--tile", nargs=3, type=int, default=[3, 64, 64])
p.add_argument("--out", required=True)
a = p.parse_args()

c, h, w = a.tile
out = Path(a.out).resolve()
shutil.rmtree(out, ignore_errors=True)  # repart d'un dossier vide
out.parent.mkdir(parents=True, exist_ok=True)

model = aidge_onnx.load_onnx(a.onnx)
# entrée d'exemple : elle fixe la taille des tuiles dans le code produit
sample = np.random.default_rng(0).random((1, c, h, w), dtype=np.float32)
# Code C++ générique, en flottant 32 bits, non compilé ici : scripts/build.sh s'en charge.
cfg = eu.config.ExportConfig(
    target="host",
    export_folder=str(out),
    compile=False,
    cuda=False,
    dtype="float32",
    legacy=False,
    dformat="nchw",
    nb_test=0,
)
# L'export écrit dans le dossier courant : on s'y place, puis on revient.
prev = os.getcwd()
os.chdir(out.parent)
try:
    art = eu.export(graph=model, config=cfg, input_tensors=[aidge_core.Tensor(sample)], labels=None)
finally:
    os.chdir(prev)
# Affiche les tailles retenues, pour vérification.
print("entrées :", art.manifest.inputs)
print("sorties :", art.manifest.outputs)
