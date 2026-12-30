"""Interface web (Gradio) d'Aidge-board : choisir une cible, un binaire et des images, lancer un essai, lire les mesures.

Lancement : python -m plateforme.app, puis http://127.0.0.1:7870
Cette page ne fait que l'affichage. Le contrôle des fichiers est dans donnees.py, la connexion à la carte dans cibles.py et
l'historique dans mesures.py. Les erreurs prévues sont des Refus, dont le message est affiché tel quel.
"""
import datetime
import html
import json
import os
import re
from pathlib import Path

import gradio as gr
import numpy as np
import pandas as pd

from . import cibles, donnees, mesures
from .donnees import Refus

RACINE = cibles.RACINE  # racine du dépôt
RESULTATS = RACINE / "resultats"  # un dossier par essai
JOURNAL = RESULTATS / "mesures.csv"  # historique commun avec scripts/carte.py
REELLE, SIMULEE = "Carte réelle", "Carte simulée"  # choix proposés dans la page
# Temps par tuile supposé tant qu'aucun essai n'existe, par type de cible (vrai : simulée).
MS_PAR_DEFAUT = {False: 1908.0, True: 900.0}                   # ft98 : carte le 29/12/2026, qemu sur PC
# Lien public temporaire (gradio.live) : connexion obligatoire, adresse de carte figée, envoi de binaire fermé par défaut
# car un binaire s'exécute en root sur la carte.
LIEN = os.environ.get("AIDGE_BOARD_LIEN", "") == "1"
# l'envoi de binaire est-il permis ?
ENVOI_BINAIRE = not LIEN or os.environ.get("AIDGE_BOARD_LIEN_BINAIRE", "") == "1"
AVERTISSEMENT = "⚠️ **Temps émulés, non représentatifs de la carte.** Seule la justesse est exploitable."
# Colonnes montrées dans l'historique, avec leur titre.
NOMS = {"date": "Date", "nom": "Essai", "cible": "Cible", "ms_moyen": "ms par tuile", "tuiles_par_s": "Tuiles/s",
        "charge_cpu": "Charge CPU", "rss_max_ko": "Mémoire (Ko)", "symboles_identiques": "Symboles identiques (%)",
        "tuiles": "Tuiles", "iterations": "Itérations", "jeu": "Jeu"}


def _presents(*motifs):
    """Fichiers du dépôt qui correspondent aux motifs, en chemins relatifs triés."""
    return sorted({p.relative_to(RACINE).as_posix() for m in motifs for p in RACINE.glob(m) if p.is_file()})


def binaires():
    """Encodeurs compilés pour ARM présents dans le dépôt."""
    return _presents("pret_a_tester/encodeur_arm", "pret_a_tester/*/encodeur_arm", "build/*/encodeur_arm")


def onnx():
    """Modèles ONNX présents, utilisables comme référence."""
    return _presents("models/*.onnx")


def jeux():
    """Dossiers de data/ qui contiennent des images."""
    d = RACINE / "data"
    return sorted({p.parent.relative_to(RACINE).as_posix() for p in d.rglob("*") if p.suffix.lower() in donnees.EXTENSIONS})


def _choisir(envoye, present, permis, quoi):
    """Chemin du fichier envoyé, sinon du choix local, qui doit faire partie de la liste proposée."""
    if envoye:
        return Path(envoye)
    if present in permis:
        return RACINE / present
    raise Refus(f"Choisissez {quoi}.")


def _binaire(envoye, present):
    """Binaire à tester ; refuse un envoi quand la page est ouverte par un lien public."""
    if envoye and not ENVOI_BINAIRE:
        raise Refus("L'envoi de binaire est fermé en accès distant : choisissez un binaire présent.")
    return _choisir(envoye, present, binaires(), "un binaire")


def _cible(type_cible, hote):
    """Cible choisie dans la page. Par un lien public, l'adresse de la carte ne peut pas être changée."""
    return cibles.cible(type_cible == SIMULEE, cibles.HOTE_REEL if LIEN else hote)


def _images(envoyees, jeu):
    """(images, nom du jeu) : les images envoyées si elles existent, sinon le dossier choisi."""
    if envoyees:
        return donnees.lire_images(envoyees), "envoi : " + ", ".join(Path(f).name for f in envoyees)[:80]
    if jeu not in jeux():
        raise Refus("Choisissez un jeu d'images.")
    fichiers = [p for p in sorted((RACINE / jeu).iterdir()) if p.suffix.lower() in donnees.EXTENSIONS]
    return donnees.lire_images(fichiers), jeu


def _ms_estimees(simulee):
    """Dernier temps mesuré sur ce type de cible, sinon la valeur de référence de ft98."""
    for l in reversed(mesures.lire(JOURNAL)):  # du plus récent au plus ancien
        if ("simulée" in l["cible"]) == simulee:
            try:
                return float(l["ms_moyen"])
            except ValueError:
                pass
    return MS_PAR_DEFAUT[simulee]


def voir_etat(type_cible, hote):
    """Bouton « Vérifier la cible » : joint la cible et décrit ce qu'elle est."""
    try:
        c = _cible(type_cible, hote)
        i = cibles.etat(c)
    except Refus as e:
        return f"🔴 **Injoignable ou refusée.** {e}"
    # Mémoire en Mo, à partir d'une valeur en Ko.
    mo = lambda k: f"{int(i[k]) // 1024} Mo" if i.get(k, "").isdigit() else "inconnue"   # noqa: E731
    if c.simulee:
        return (f"🟡 **Carte simulée joignable** : Cortex-A9 émulé par qemu sur {i['arch']}, {i['coeurs']} cœurs, "
                f"{mo('ram_ko')} de RAM, pas de FPGA.\n\n{AVERTISSEMENT}")
    return (f"🟢 **Carte réelle joignable** : {i['arch']}, {i['coeurs']} cœurs, {mo('ram_ko')} de RAM "
            f"({mo('libre_ko')} disponibles), FPGA : {i['fpga'] or 'non détecté'}, noyau {i['noyau']}.")


def voir_binaire(envoye, present):
    """Décrit le binaire choisi, ou explique pourquoi il est refusé."""
    try:
        p = _binaire(envoye, present)
        sha, statique = donnees.controler_elf(p)
    except Refus as e:
        return f"🔴 {e}"
    lien = "" if statique else "\n\n⚠️ Lien dynamique : il peut échouer si la carte n'a pas les mêmes bibliothèques."
    return f"🟢 **{p.name}**, {p.stat().st_size / 1e6:.1f} Mo, ARM 32 bits\n\nSHA-256 : `{sha}`{lien}"


def voir_jeu(type_cible, envoyees, jeu, maximum, iterations, echauffement):
    """Décrit le jeu choisi : nombre de tuiles testées et durée estimée."""
    try:
        images, _ = _images(envoyees, jeu)
        total = sum(donnees.compter(images))
    except Refus as e:
        return f"🔴 {e}"
    n = min(total, int(maximum))  # tuiles réellement testées
    # durée estimée, en secondes
    s = _ms_estimees(type_cible == SIMULEE) * (n * int(iterations) + int(echauffement)) / 1000
    return (f"{len(images)} image(s), {total} tuiles 64×64 ; **{n} seront testées**"
            f"{', réparties sur tout le jeu' if n < total else ''}. Durée estimée : **{s:.0f} s** hors transfert.")


def tableau():
    """Historique affiché, essai le plus récent en premier."""
    d = pd.DataFrame(reversed(mesures.lire(JOURNAL)), columns=mesures.COLONNES)
    return d[list(NOMS)].rename(columns=NOMS)


def graphique():
    """Temps par tuile des 12 derniers essais, en barres ; la couleur sépare la carte de l'émulation."""
    essais = []
    for l in mesures.lire(JOURNAL)[-12:]:
        try:
            essais.append((l["nom"], l["cible"], float(l["ms_moyen"])))
        except ValueError:  # ligne incomplète : ignorée
            continue
    if not essais:
        return "Aucun essai pour l'instant."
    maxi = max(ms for *_, ms in essais) or 1  # barre la plus longue ; jamais nul
    barres = "".join(
        f'<div style="margin:6px 0"><div>{html.escape(nom)} <small>({html.escape(c)})</small></div>'
        f'<div style="display:flex;align-items:center;gap:8px"><div style="height:14px;border-radius:4px;'
        f'width:{75 * ms / maxi:.1f}%;background:{"#f59e0b" if "simulée" in c else "#4f46e5"}"></div>{ms:.0f} ms</div></div>'
        for nom, c, ms in reversed(essais))
    return f"<b>Temps par tuile, 12 derniers essais</b> (orange : émulé, non comparable){barres}"


def lancer(type_cible, hote, bin_envoye, bin_present, img_envoyees, jeu, maximum, onnx_envoye, onnx_present,
           nom, iterations, echauffement, delai):
    """Un essai complet ; produit (message, résultats, historique, graphique, bouton lancer, bouton arrêter)."""
    # États des deux boutons : pendant l'essai, seul l'arrêt est possible.
    rien, occupe = gr.skip(), (gr.update(interactive=False), gr.update(interactive=True))
    libre = (gr.update(interactive=True), gr.update(interactive=False))
    # Chaque yield met la page à jour ; "rien" laisse un élément tel quel.
    yield "⏳ Préparation", "", rien, rien, *occupe
    try:
        # Tout est contrôlé avant de toucher à la cible.
        c = _cible(type_cible, hote)
        binaire = _binaire(bin_envoye, bin_present)
        sha, _ = donnees.controler_elf(binaire)
        images, nom_jeu = _images(img_envoyees, jeu)
        tuiles, noms, total = donnees.decouper(images, maximum)
        reference = Path(onnx_envoye) if onnx_envoye else (RACINE / onnx_present if onnx_present in onnx() else None)
        # Suit l'essai : executer donne l'avancement, puis renvoie les mesures et les latents par StopIteration.
        essai = cibles.executer(c, binaire, tuiles, iterations, echauffement, delai, _ms_estimees(c.simulee))
        try:
            while True:
                try:
                    part, message = next(essai)
                except StopIteration as fin:
                    m, latents = fin.value
                    break
                yield f"⏳ {message}\n\n`{'█' * round(part * 30):░<30}` {part:.0%}", rien, rien, rien, *occupe
        finally:
            essai.close()  # page fermée ou erreur : déclenche le nettoyage dans executer
        if not latents or len(latents) % (4 * len(tuiles)):  # 4 octets par valeur, même nombre pour chaque tuile
            raise Refus("La taille des latents ne correspond pas au nombre de tuiles.")
        if m["tuiles"] != len(tuiles):
            raise Refus(f"Le binaire a lu {m['tuiles']} tuiles au lieu de {len(tuiles)} : il n'attend pas des tuiles 3×64×64.")
        # latents ; message d'alerte ; justesse ; écart maximal
        sortie, probleme, exact, ecart = np.frombuffer(latents, "<f4"), "", None, None
        if reference:
            yield "⏳ Comparaison avec onnxruntime", rien, rien, rien, *occupe
            try:
                exact, ecart = donnees.justesse(tuiles, sortie, reference)
            except Refus as e:  # l'essai reste valable, même sans comparaison
                probleme = f"\n\n🔴 {e}"
        # Enregistrement : le nom est nettoyé, car il sert de nom de dossier et finit dans un tableur.
        date = datetime.datetime.now().astimezone()
        nom = re.sub(r"[^\w.-]+", "_", nom or "").strip("._-")[:60] or "essai"
        m |= {"nom": nom, "date": date.isoformat(timespec="seconds"), "taille_binaire_o": binaire.stat().st_size,
              "cible": c.nom, "symboles_identiques": "" if exact is None else round(exact, 3),
              # un texte commençant par =, +, - ou @ serait lu comme une formule
              "jeu": re.sub(r"[\r\n]|^[=+@-]+", "", nom_jeu), "binaire_sha256": sha}
        dossier = RESULTATS / f"{nom}_{date:%Y%m%d_%H%M%S}"
        dossier.mkdir(parents=True)
        (dossier / "sortie.bin").write_bytes(latents)
        (dossier / "mesures.json").write_text(json.dumps(m | {"noms_tuiles": noms}, indent=2, ensure_ascii=False), encoding="utf-8")
        mesures.ajouter(JOURNAL, m)
    except (Refus, ValueError, OSError) as e:  # erreur prévue : affichée, puis la page redevient utilisable
        yield f"🔴 {e}", rien, rien, rien, *libre
        return
    # Texte des résultats.
    juste = "non vérifiée (pas d'ONNX)" if exact is None else f"**{exact:.3f} %** de symboles identiques (écart max {ecart:.1e})"
    if exact is not None and exact < 99:
        probleme = "\n\n🔴 Justesse trop faible : vérifiez d'abord que l'ONNX est bien le modèle de ce binaire."
    texte = (f"{AVERTISSEMENT + chr(10) * 2 if c.simulee else ''}| Mesure | {c.nom} |\n| :- | :- |\n"
             f"| Temps par tuile | **{m['ms_moyen']:.0f} ms** (p95 {m['ms_p95']:.0f} ms) |\n"
             f"| Débit | {m['tuiles_par_s']:.2f} tuiles/s |\n| Charge CPU | {m['charge_cpu']:.0%} d'un cœur |\n"
             f"| Mémoire maximale | {m['rss_max_ko'] / 1024:.1f} Mo{' (qemu compris)' if c.simulee else ''} |\n"
             f"| Justesse face à onnxruntime | {juste} |\n"
             f"| Tuiles | {len(tuiles)} sur {total}, {m['iterations']} itération(s) |\n\n"
             f"Fichiers : `resultats/{dossier.name}/`{probleme}")
    yield f"✅ Essai terminé sur {c.nom}.", texte, tableau(), graphique(), *libre


def arreter(type_cible, hote):
    """Bouton « Arrêter » : demande la fin de l'essai en cours sur la cible choisie."""
    try:
        ok = cibles.demander_arret(_cible(type_cible, hote))
    except Refus as e:
        ok, texte = False, str(e)
    else:
        texte = "Arrêt demandé." if ok else "Aucun essai en cours sur cette cible."
    gr.Info(texte)


def recharger():
    """Met à jour les listes et l'historique à l'ouverture de la page, en proposant ft98 par défaut."""
    b, o, j = binaires(), onnx(), jeux()
    ft98 = next((x for x in b if "ft98" in x), b[0] if b else None)
    return (gr.update(choices=b, value=ft98), gr.update(choices=["(aucune)"] + o, value=next((x for x in o if "ft98" in x), "(aucune)")),
            gr.update(choices=j, value=j[0] if j else None), tableau(), graphique())


def construire():
    """Construit la page : réglages à gauche, lancement et résultats à droite, historique en dessous."""
    with gr.Blocks(title="Aidge-board") as page:
        gr.Markdown("# Aidge-board\nEnvoyez un encodeur compilé pour ARM sur la PYNQ-Z2 (ou sur une carte simulée), "
                    "faites-lui traiter un jeu d'images et mesurez sa vitesse et sa justesse.")
        with gr.Row():
            # Colonne de gauche : cible, binaire, images, référence, réglages.
            with gr.Column():
                with gr.Group():
                    type_cible = gr.Radio([REELLE, SIMULEE], value=SIMULEE, label="1. Cible")
                    hote = gr.Textbox(cibles.HOTE_REEL, label="Adresse de la carte réelle", visible=False, interactive=not LIEN,
                                      info="Connexion par clé SSH uniquement (build/cle_carte).")
                verifier = gr.Button("Vérifier la cible")
                etat = gr.Markdown()
                with gr.Tab("2. Binaire présent"):
                    bin_present = gr.Dropdown(binaires(), label="Encodeur compilé pour ARM")
                with gr.Tab("Envoyer un binaire", visible=ENVOI_BINAIRE):
                    bin_envoye = gr.File(label="Exécutable ELF ARM 32 bits (prioritaire s'il est rempli)", type="filepath")
                info_bin = gr.Markdown()
                with gr.Tab("3. Jeu présent"):
                    jeu = gr.Dropdown(jeux(), label="Dossier sous data/")
                with gr.Tab("Envoyer des images"):
                    img = gr.File(label="PNG, JPG ou zip (prioritaire s'il est rempli)", file_count="multiple",
                                  file_types=[".png", ".jpg", ".jpeg", ".zip"], type="filepath")
                maximum = gr.Slider(1, 512, 8, step=1, label="Nombre maximal de tuiles")
                info_jeu = gr.Markdown()
                with gr.Tab("4. Référence ONNX (facultatif)"):
                    onnx_present = gr.Dropdown(["(aucune)"] + onnx(), value="(aucune)", label="Même modèle, sous models/")
                with gr.Tab("Envoyer un ONNX"):
                    onnx_envoye = gr.File(label="Encodeur ONNX (prioritaire s'il est rempli)", file_types=[".onnx"], type="filepath")
                with gr.Accordion("Réglages", open=False):
                    iterations = gr.Slider(1, 20, 1, step=1, label="Itérations (répétitions de chaque tuile)")
                    echauffement = gr.Slider(0, 5, 1, step=1, label="Passages d'échauffement (non mesurés)")
                    delai = gr.Slider(10, 3600, 600, step=10, label="Délai maximal (s)")
            with gr.Column():
                # Colonne de droite : lancement et résultats.
                nom = gr.Textbox("ft98_fp32", label="5. Nom de l'essai", max_length=60)
                with gr.Row():
                    go = gr.Button("Lancer l'essai", variant="primary")
                    stop = gr.Button("Arrêter", variant="stop", interactive=False)
                message = gr.Markdown("Prêt.")
                resultats = gr.Markdown()
                barres = gr.HTML(graphique)
        gr.Markdown("## Historique\nLu dans `resultats/mesures.csv`, partagé avec `scripts/carte.py`. "
                    "Les temps « émulé » ne se comparent pas à ceux de la carte.")
        histo = gr.Dataframe(tableau, interactive=False, wrap=True)

        # Réactions de la page.
        type_cible.change(lambda t: (gr.update(visible=t == REELLE), ""), type_cible, [hote, etat])
        verifier.click(voir_etat, [type_cible, hote], etat)
        gr.on([bin_present.change, bin_envoye.change], voir_binaire, [bin_envoye, bin_present], info_bin)
        choix_jeu = [type_cible, img, jeu, maximum, iterations, echauffement]
        gr.on([type_cible.change, img.change, jeu.change, maximum.release, iterations.release, echauffement.release],
              voir_jeu, choix_jeu, info_jeu)
        # concurrency_limit : le verrou par cible refuse le second essai, avec un message
        go.click(lancer, [type_cible, hote, bin_envoye, bin_present, img, jeu, maximum, onnx_envoye, onnx_present, nom,
                          iterations, echauffement, delai],
                 [message, resultats, histo, barres, go, stop], concurrency_limit=4, show_progress="hidden", api_visibility="private")
        stop.click(arreter, [type_cible, hote], None)
        page.load(recharger, None, [bin_present, onnx_present, jeu, histo, barres])
    return page


def acces():
    """(identifiant, mot de passe) lus dans AIDGE_BOARD_ACCES, ou None ; obligatoires avec un lien public."""
    identifiant, _, mdp = os.environ.get("AIDGE_BOARD_ACCES", "").partition(":")
    if identifiant and len(mdp) >= 12:
        return identifiant, mdp
    if LIEN or identifiant:
        raise SystemExit("AIDGE_BOARD_ACCES doit valoir identifiant:motdepasse, avec 12 caractères au moins pour le mot de passe.")
    return None


def main():
    """Lance le serveur ; avec un lien public, écrit aussi son adresse dans resultats/lien_distant.txt."""
    page = construire()
    _, _, lien = page.launch(server_name=os.environ.get("AIDGE_BOARD_ECOUTE", "127.0.0.1"),
                             server_port=int(os.environ.get("AIDGE_BOARD_PORT", "7870")), auth=acces(), share=LIEN,
                             prevent_thread_lock=True, max_file_size="200mb", theme=gr.themes.Soft(primary_hue="indigo"),
                             show_error=True)
    if LIEN:
        RESULTATS.mkdir(exist_ok=True)
        (RESULTATS / "lien_distant.txt").write_text(f"{lien or 'échec du lien public'}\n", encoding="utf-8")
    page.block_thread()


if __name__ == "__main__":
    main()
