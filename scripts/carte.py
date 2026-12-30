"""Outil PC pour qualifier un encodeur sur la PYNQ-Z2, par Ethernet (ssh / scp d'OpenSSH).

Sous-commandes :
  tuiles   dossier de PNG -> tuiles.bin (float32 NCHW, valeurs 0..1) + liste des noms
  ref      sortie de référence onnxruntime pour tuiles.bin
  run      copie le binaire et les tuiles sur la carte, lance le banc, rapatrie sortie et mesures
  comparer % de symboles identiques (latents arrondis) entre la carte et la référence

Exemple de bout en bout :
  python scripts/carte.py tuiles data/tuiles --out build/tuiles.bin
  python scripts/carte.py ref models/encodeur.onnx build/tuiles.bin --out build/ref.bin
  python scripts/carte.py run build/essai/encodeur_arm build/tuiles.bin --nom essai
  python scripts/carte.py comparer resultats/essai/sortie.bin build/ref.bin
"""

import argparse, csv, datetime, json, os, subprocess, sys
from pathlib import Path
import numpy as np

HOTE = os.environ.get("AIDGE_CARTE_HOTE", "root@192.168.0.13")  # adresse de la carte
DOSSIER_CARTE = "/home/root/bench"  # dossier de travail sur la carte
# accepte une carte inconnue, refuse une clé d'hôte modifiée
SSH_OPTS = ["-o", "StrictHostKeyChecking=accept-new", "-o", "ConnectTimeout=5"]
if os.environ.get("AIDGE_CARTE_CLE"):
    SSH_OPTS += ["-i", os.environ["AIDGE_CARTE_CLE"]]  # clé SSH, sinon mot de passe
TUILE = (3, 64, 64)  # canaux, hauteur, largeur


def tuiles(args):
    """Sous-commande tuiles : rassemble des PNG en un fichier de tuiles flottantes et écrit la liste des noms à côté."""
    from PIL import Image

    fichiers = sorted(p for p in Path(args.dossier).iterdir() if p.suffix.lower() == ".png")
    c, h, w = TUILE
    x = np.stack(  # une image d'une autre taille est redimensionnée
        [
            np.asarray(Image.open(p).convert("RGB").resize((w, h)), np.float32).transpose(2, 0, 1) / 255
            for p in fichiers
        ]
    )
    Path(args.out).parent.mkdir(parents=True, exist_ok=True)
    x.astype(np.float32).tofile(args.out)
    Path(args.out).with_suffix(".txt").write_text("\n".join(p.name for p in fichiers) + "\n", encoding="utf-8")
    print(f"{len(fichiers)} tuiles {TUILE} -> {args.out}")


def ref(args):
    """Sous-commande ref : latents calculés par onnxruntime, la référence de justesse."""
    import onnxruntime as ort

    x = np.fromfile(args.tuiles, np.float32).reshape(-1, *TUILE)
    s = ort.InferenceSession(args.onnx, providers=["CPUExecutionProvider"])
    nom = s.get_inputs()[0].name  # nom de l'entrée du modèle
    y = np.concatenate([s.run(None, {nom: t[None]})[0] for t in x])
    y.astype(np.float32).tofile(args.out)
    print(f"référence {y.shape} -> {args.out}")


def sh(cmd):
    """Affiche puis exécute une commande ; renvoie sa sortie, ou lève une erreur si elle échoue."""
    print("$", " ".join(cmd))
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def run(args):
    """Sous-commande run : envoie le binaire et les tuiles, lance le banc, rapatrie les latents et enregistre les
    mesures.
    """
    out = Path(args.resultats) / args.nom
    out.mkdir(parents=True, exist_ok=True)
    sh(["ssh", *SSH_OPTS, args.hote, f"mkdir -p {DOSSIER_CARTE}"])
    sh(["scp", *SSH_OPTS, args.binaire, args.tuiles, f"{args.hote}:{DOSSIER_CARTE}/"])
    b, t = Path(args.binaire).name, Path(args.tuiles).name  # noms des fichiers une fois sur la carte
    log = sh(
        [
            "ssh",
            *SSH_OPTS,
            args.hote,
            f"cd {DOSSIER_CARTE} && chmod +x {b} && ./{b} {t} sortie.bin {args.iterations} {args.echauffement}",
        ]
    )
    sh(["scp", *SSH_OPTS, f"{args.hote}:{DOSSIER_CARTE}/sortie.bin", str(out / "sortie.bin")])
    mesures = json.loads(log.strip().splitlines()[-1])  # la dernière ligne du banc est le JSON des mesures
    mesures.update(
        nom=args.nom,
        date=datetime.datetime.now().isoformat(timespec="seconds"),
        taille_binaire_o=Path(args.binaire).stat().st_size,
    )
    (out / "mesures.json").write_text(json.dumps(mesures, indent=2, ensure_ascii=False), encoding="utf-8")
    # Historique commun à tous les essais, partagé avec la plateforme : l'ordre des colonnes ne doit pas changer.
    journal = Path(args.resultats) / "mesures.csv"
    neuf = not journal.exists()
    with journal.open("a", newline="", encoding="utf-8") as f:
        wr = csv.DictWriter(f, fieldnames=list(mesures))
        if neuf:
            wr.writeheader()
        wr.writerow(mesures)
    print(json.dumps(mesures, indent=2, ensure_ascii=False))


def comparer(args):
    """Sous-commande comparer : part de latents identiques après arrondi. Code de sortie 1 sous le seuil."""
    a, b = np.fromfile(args.carte, np.float32), np.fromfile(args.reference, np.float32)
    if a.shape != b.shape:
        sys.exit(f"tailles différentes : {a.shape} et {b.shape}")
    same = float(np.mean(np.round(a) == np.round(b)) * 100)
    print(f"symboles identiques : {same:.3f} %   écart max avant arrondi : {np.abs(a - b).max():.2e}")
    sys.exit(0 if same >= args.seuil else 1)


# Ligne de commande : une sous-commande par fonction, retenue dans f.
p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
sp = p.add_subparsers(required=True)
q = sp.add_parser("tuiles")
q.add_argument("dossier")
q.add_argument("--out", required=True)
q.set_defaults(f=tuiles)
q = sp.add_parser("ref")
q.add_argument("onnx")
q.add_argument("tuiles")
q.add_argument("--out", required=True)
q.set_defaults(f=ref)
q = sp.add_parser("run")
q.add_argument("binaire")
q.add_argument("tuiles")
q.add_argument("--nom", required=True)
q.add_argument("--hote", default=HOTE)
q.add_argument("--iterations", type=int, default=20)
q.add_argument("--echauffement", type=int, default=2)
q.add_argument("--resultats", default="resultats")
q.set_defaults(f=run)
q = sp.add_parser("comparer")
q.add_argument("carte")
q.add_argument("reference")
q.add_argument("--seuil", type=float, default=99.0)
q.set_defaults(f=comparer)
a = p.parse_args()
a.f(a)  # exécute la sous-commande choisie
