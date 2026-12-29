"""Historique resultats/mesures.csv, partagé avec scripts/carte.py.

scripts/carte.py ajoute des lignes dans l'ordre de COLONNES_CARTE sans relire l'en-tête : les colonnes de la
plateforme sont donc toujours placées à la fin, et une ligne plus courte reste lisible.
"""
import csv
from pathlib import Path

MESURES = ["tuiles", "iterations", "ms_moyen", "ms_min", "ms_median", "ms_p95", "ms_max", "tuiles_par_s",
           "charge_cpu", "rss_max_ko"]
COLONNES_CARTE = MESURES + ["nom", "date", "taille_binaire_o"]
COLONNES = COLONNES_CARTE + ["cible", "symboles_identiques", "jeu", "binaire_sha256"]


def lire(chemin):
    if not Path(chemin).exists():
        return []
    with open(chemin, newline="", encoding="utf-8") as f:
        lignes = list(csv.DictReader(f, restval=""))
    for l in lignes:
        l["cible"] = l.get("cible") or "carte (script)"
    return lignes


def ajouter(chemin, mesure):
    """Ajoute une ligne ; complète d'abord l'en-tête d'un fichier créé par scripts/carte.py."""
    chemin = Path(chemin)
    chemin.parent.mkdir(parents=True, exist_ok=True)
    ancien = chemin.read_text(encoding="utf-8") if chemin.exists() else ""
    entete = ancien.splitlines()[0].split(",") if ancien else None
    if entete == COLONNES_CARTE:
        chemin.write_text(",".join(COLONNES) + "\n" + "\n".join(ancien.splitlines()[1:]) + "\n", encoding="utf-8")
    elif entete not in (None, COLONNES):
        raise ValueError(f"En-tête inattendu dans {chemin} : ligne non ajoutée.")
    with chemin.open("a", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, COLONNES, lineterminator="\n")
        if entete is None:
            w.writeheader()
        w.writerow(mesure)
