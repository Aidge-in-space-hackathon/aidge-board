"""Contrôle des fichiers reçus (binaire ARM, images, zip) et découpage en tuiles."""
import hashlib
import io
import struct
import zipfile
from pathlib import Path, PurePosixPath

import numpy as np
from PIL import Image

TUILE = (3, 64, 64)  # canaux, hauteur, largeur
EXTENSIONS = {".png", ".jpg", ".jpeg"}  # formats d'image acceptés
MAX_BINAIRE = 64 * 2**20  # 64 Mo
MAX_FICHIERS = 500  # images par essai
MAX_DECOMPRESSE = 200 * 2**20  # 200 Mo une fois décompressé
MAX_PIXELS = 50_000_000  # par image


class Refus(ValueError):
    """Entrée refusée : le message est affiché tel quel dans l'interface."""


def controler_elf(chemin):
    """Vérifie que le fichier est un exécutable ELF ARM 32 bits ; renvoie (empreinte, lien statique)."""
    chemin = Path(chemin)
    if chemin.stat().st_size > MAX_BINAIRE:
        raise Refus(f"Binaire trop gros (maximum {MAX_BINAIRE // 2**20} Mo).")
    d = chemin.read_bytes()
    if len(d) < 52 or d[:4] != b"\x7fELF":  # taille d'un en-tête ELF 32 bits
        raise Refus("Ce fichier n'est pas un exécutable ELF.")
    # octet 4 : 32 bits ; octet 5 : petit-boutiste ; champ machine : 40 = ARM
    if d[4] != 1 or d[5] != 1 or struct.unpack_from("<H", d, 18)[0] != 40:
        raise Refus("Ce binaire n'est pas compilé pour ARM 32 bits (la carte est une Cortex-A9).")
    if struct.unpack_from("<H", d, 16)[0] not in (2, 3):  # 2 : exécutable, 3 : exécutable relogeable
        raise Refus("Ce fichier ELF n'est pas un exécutable (bibliothèque ou objet ?).")
    debut, = struct.unpack_from("<I", d, 28)  # position de la table des segments
    taille, nombre = struct.unpack_from("<HH", d, 42)  # taille et nombre de ses entrées
    if taille < 32 or debut + taille * nombre > len(d):
        raise Refus("En-tête ELF incohérent (fichier tronqué ?).")
    types = [struct.unpack_from("<I", d, debut + i * taille)[0] for i in range(nombre)]  # type de chaque segment
    return hashlib.sha256(d).hexdigest(), 3 not in types      # 3 = PT_INTERP : lien dynamique


def lire_zip(chemin):
    """Images d'un zip, lues en mémoire (rien n'est extrait sur le disque)."""
    images, total = [], 0  # images lues ; octets décompressés jusqu'ici
    try:
        with zipfile.ZipFile(chemin) as z:
            infos = [i for i in z.infolist() if not i.is_dir()]
            if len(infos) > MAX_FICHIERS:
                raise Refus(f"Zip trop fourni : {len(infos)} fichiers (maximum {MAX_FICHIERS}).")
            for i in infos:
                p = PurePosixPath(i.filename.replace("\\", "/"))  # certains zips utilisent des barres inverses
                if p.is_absolute() or ".." in p.parts or ":" in i.filename:  # chemin qui sortirait du dossier
                    raise Refus(f"Chemin interdit dans le zip : {i.filename}")
                # ignore les autres fichiers et ceux que macOS ajoute
                if p.suffix.lower() not in EXTENSIONS or p.name.startswith(".") or "__MACOSX" in p.parts:
                    continue
                with z.open(i) as f:                          # taille réelle, pas celle annoncée
                    contenu = f.read(MAX_DECOMPRESSE - total + 1)
                total += len(contenu)
                if total > MAX_DECOMPRESSE:  # arrêt dès le dépassement : protège des zips piégés
                    raise Refus(f"Zip trop gros une fois décompressé (maximum {MAX_DECOMPRESSE // 2**20} Mo).")
                images.append((str(p), contenu))
    except (zipfile.BadZipFile, NotImplementedError, RuntimeError, EOFError) as e:
        raise Refus(f"Zip illisible : {e}") from e
    return images


def lire_images(chemins):
    """Liste (nom, octets) à partir de fichiers image et de zips."""
    images = []
    for c in map(Path, chemins):
        if c.suffix.lower() == ".zip":
            images += lire_zip(c)
        elif c.suffix.lower() in EXTENSIONS:
            images.append((c.name, c.read_bytes()))
        else:
            raise Refus(f"Format non pris en charge : {c.name} (PNG, JPG ou zip).")
        if len(images) > MAX_FICHIERS or sum(len(o) for _, o in images) > MAX_DECOMPRESSE:
            raise Refus(f"Jeu trop gros (maximum {MAX_FICHIERS} images et {MAX_DECOMPRESSE // 2**20} Mo).")
    if not images:
        raise Refus("Aucune image PNG ou JPG trouvée.")
    return sorted(images)  # ordre stable, donc essais comparables


def _ouvrir(nom, octets):
    """Image Pillow, sans décoder les pixels ; refuse une image illisible ou démesurée."""
    try:
        im = Image.open(io.BytesIO(octets))
        if im.width * im.height > MAX_PIXELS:
            raise Refus(f"Image trop grande : {nom}")
        return im
    except (OSError, Image.DecompressionBombError) as e:
        raise Refus(f"Image illisible : {nom}") from e


def _rgb(nom, im):
    """Image en float32 HWC 0..1 ; le 16 bits est ramené sur son maximum, comme dans Aidge-train."""
    try:
        if im.mode.startswith("I") or im.mode == "F":  # image 16 bits ou flottante, en niveaux de gris
            x = np.asarray(im, np.float32)
            return np.repeat((x / max(float(x.max()), 1.0))[..., None], 3, axis=2)
        return np.asarray(im.convert("RGB"), np.float32) / 255
    except (OSError, SyntaxError) as e:
        raise Refus(f"Image illisible : {nom}") from e


def compter(images):
    """Nombre de tuiles par image (les bords incomplets comptent pour une tuile)."""
    _, h, w = TUILE
    tailles = [_ouvrir(n, o).size for n, o in images]  # (largeur, hauteur)
    return [-(-H // h) * -(-W // w) for W, H in tailles]  # division arrondie au-dessus


def decouper(images, maximum):
    """Tuiles float32 NCHW 0..1, réparties sur tout le jeu si `maximum` est dépassé.

    Une image 64x64 donne exactement la tuile de scripts/carte.py. Les bords incomplets sont prolongés.
    """
    c, h, w = TUILE
    comptes = compter(images)  # tuiles par image
    total = sum(comptes)
    # numéros des tuiles retenues, à intervalles réguliers
    choix = np.unique(np.linspace(0, total - 1, min(int(maximum), total)).round().astype(int))
    tuiles, noms, debut = [], [], 0  # debut : numéro de la première tuile de l'image courante
    for (nom, octets), n in zip(images, comptes):
        ici = choix[(choix >= debut) & (choix < debut + n)] - debut  # tuiles retenues dans cette image
        debut += n
        if not len(ici):  # aucune : l'image n'est même pas décodée
            continue
        x = _rgb(nom, _ouvrir(nom, octets))
        H, W = x.shape[:2]
        # complète les bords en répétant le dernier pixel
        x = np.pad(x, ((0, -H % h), (0, -W % w), (0, 0)), mode="edge")
        colonnes = x.shape[1] // w
        for k in ici:
            i, j = divmod(int(k), colonnes)  # ligne et colonne de la tuile
            tuiles.append(x[i * h:(i + 1) * h, j * w:(j + 1) * w].transpose(2, 0, 1))
            noms.append(f"{nom} [{i},{j}]")
    return np.stack(tuiles).astype(np.float32), noms, total


def justesse(tuiles, sortie, onnx):
    """% de latents arrondis identiques à onnxruntime, et écart maximal avant arrondi."""
    import onnxruntime as ort  # chargé seulement si une référence est demandée
    try:
        s = ort.InferenceSession(str(onnx), providers=["CPUExecutionProvider"])
        nom = s.get_inputs()[0].name
        # une tuile à la fois, comme le banc de la carte
        ref = np.concatenate([s.run(None, {nom: t[None]})[0] for t in tuiles]).astype(np.float32).ravel()
    except Exception as e:                                    # onnxruntime n'expose pas d'erreur commune
        raise Refus(f"Référence ONNX inutilisable : {str(e)[:200]}") from e
    if ref.size != sortie.size:
        raise Refus(f"La référence ONNX donne {ref.size} valeurs, le binaire {sortie.size} : ce n'est pas le même modèle.")
    return float(np.mean(np.round(ref) == np.round(sortie)) * 100), float(np.abs(ref - sortie).max())
