"""Tests de la plateforme sans carte ni réseau : contrôle des fichiers, découpage en tuiles, historique, adresses.

Lancement : python -m pytest tests
"""
import io
import struct
import sys
import zipfile
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

# permet de lancer pytest depuis n'importe quel dossier
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from plateforme import cibles, donnees, mesures  # noqa: E402
from plateforme.donnees import Refus  # noqa: E402


def elf(classe=1, machine=40, type_=2, segment=1):
    """Plus petit exécutable ELF accepté. Chaque argument change un champ : 32 bits, ARM, exécutable, type du
    segment.
    """
    d = bytearray(52 + 32)
    d[:7] = b"\x7fELF" + bytes([classe, 1, 1])
    struct.pack_into("<HH", d, 16, type_, machine)
    struct.pack_into("<I", d, 28, 52)
    struct.pack_into("<HH", d, 42, 32, 1)
    struct.pack_into("<I", d, 52, segment)
    return bytes(d)


def png(w, h, valeur=100):
    """Image PNG unie de w x h pixels, en octets."""
    b = io.BytesIO()
    Image.fromarray(np.full((h, w, 3), valeur, np.uint8)).save(b, "PNG")
    return b.getvalue()


def fichier(tmp_path, contenu, nom="f"):
    """Écrit contenu dans un fichier temporaire et renvoie son chemin."""
    p = tmp_path / nom
    p.write_bytes(contenu)
    return p


def faire_zip(tmp_path, contenu):
    """Zip temporaire à partir d'un dictionnaire {nom: octets}."""
    p = tmp_path / "jeu.zip"
    with zipfile.ZipFile(p, "w", zipfile.ZIP_DEFLATED) as z:
        for n, o in contenu.items():
            z.writestr(n, o)
    return p


def test_elf_accepte(tmp_path):
    """Un ELF ARM est accepté, et le lien statique est distingué du lien dynamique."""
    assert donnees.controler_elf(fichier(tmp_path, elf()))[1] is True
    assert donnees.controler_elf(fichier(tmp_path, elf(segment=3)))[1] is False


@pytest.mark.parametrize("contenu", [b"", b"MZ" * 40, elf(classe=2), elf(machine=62), elf(type_=1), elf()[:60]])
def test_elf_refuse(tmp_path, contenu):
    """Fichier vide, Windows, 64 bits, x86-64, objet non lié, fichier tronqué : tous refusés."""
    with pytest.raises(Refus):
        donnees.controler_elf(fichier(tmp_path, contenu))


def test_zip_ne_garde_que_les_images(tmp_path):
    """Les autres fichiers et ceux ajoutés par macOS sont ignorés."""
    p = faire_zip(tmp_path, {"a/x.png": png(64, 64), "lisez.txt": b"non", "__MACOSX/a/._x.png": b"non"})
    assert [n for n, _ in donnees.lire_images([p])] == ["a/x.png"]


@pytest.mark.parametrize("nom", ["../x.png", "/x.png", "a\\..\\..\\x.png", "C:\\x.png"])
def test_zip_chemins_interdits(tmp_path, nom):
    """Un zip ne peut pas désigner un fichier hors de son dossier."""
    with pytest.raises(Refus, match="interdit"):
        donnees.lire_zip(faire_zip(tmp_path, {nom: b"x"}))


def test_zip_limites(tmp_path, monkeypatch):
    """Limites de taille décompressée et de nombre de fichiers."""
    p = faire_zip(tmp_path, {f"{i}.png": b"\0" * 1000 for i in range(5)})
    monkeypatch.setattr(donnees, "MAX_DECOMPRESSE", 3000)
    with pytest.raises(Refus, match="décompressé"):
        donnees.lire_zip(p)
    monkeypatch.setattr(donnees, "MAX_FICHIERS", 4)
    with pytest.raises(Refus, match="fourni"):
        donnees.lire_zip(p)


def test_fichiers_refuses(tmp_path):
    """Un faux zip et une fausse image donnent un message clair."""
    with pytest.raises(Refus, match="illisible"):
        donnees.lire_images([fichier(tmp_path, b"pas un zip", "a.zip")])
    with pytest.raises(Refus, match="illisible"):
        donnees.compter(donnees.lire_images([fichier(tmp_path, b"pas une image", "a.png")]))


def test_tuile_identique_a_carte_py():
    """La plateforme et scripts/carte.py doivent envoyer exactement la même tuile."""
    octets = (Path(__file__).parent.parent / "data/tuiles/0300724_000.png").read_bytes()
    attendu = np.asarray(Image.open(io.BytesIO(octets)).convert("RGB").resize((64, 64)), np.float32).transpose(2, 0, 1) / 255
    x, _, total = donnees.decouper([("a.png", octets)], 8)
    assert total == 1 and x.dtype == np.float32 and np.array_equal(x[0], attendu)


def test_decoupage_et_repartition():
    """Bords incomplets comptés, tuiles réparties sur tout le jeu, valeurs conservées."""
    images = [("a.png", png(130, 64, 10)), ("b.png", png(64, 65, 20))]      # 3 tuiles puis 2
    assert donnees.compter(images) == [3, 2]
    x, noms, total = donnees.decouper(images, 100)
    assert x.shape == (5, 3, 64, 64) and total == 5
    assert noms == ["a.png [0,0]", "a.png [0,1]", "a.png [0,2]", "b.png [0,0]", "b.png [1,0]"]
    x, noms, _ = donnees.decouper(images, 2)
    assert noms == ["a.png [0,0]", "b.png [1,0]"] and np.allclose(x[1], 20 / 255)


def ligne(colonnes, **kw):
    """Ligne d'historique : 1 partout, sauf les valeurs données."""
    return {k: kw.get(k, 1) for k in colonnes}


def test_csv_neuf_et_ancien(tmp_path):
    """L'historique reste lisible quand la plateforme et scripts/carte.py y écrivent tour à tour."""
    p = tmp_path / "r" / "mesures.csv"
    mesures.ajouter(p, ligne(mesures.COLONNES, cible="carte réelle"))
    assert mesures.lire(p)[0]["cible"] == "carte réelle"
    p.write_text(",".join(mesures.COLONNES_CARTE) + "\n" + ",".join(["7"] * 13) + "\n", encoding="utf-8")
    mesures.ajouter(p, ligne(mesures.COLONNES, cible="carte réelle"))
    with p.open("a") as f:                                                   # scripts/carte.py ajoute 13 valeurs
        f.write(",".join(["9"] * 13) + "\r\n")
    l = mesures.lire(p)
    assert [x["cible"] for x in l] == ["carte (script)", "carte réelle", "carte (script)"]
    assert [x["taille_binaire_o"] for x in l] == ["7", "1", "9"]


def test_csv_inconnu_intact(tmp_path):
    """Un fichier d'une autre forme n'est pas modifié."""
    p = fichier(tmp_path, b"a,b\n1,2\n")
    with pytest.raises(ValueError):
        mesures.ajouter(p, {})
    assert p.read_bytes() == b"a,b\n1,2\n"


@pytest.mark.parametrize("hote", ["-oProxyCommand=x@y", "root@-x", "root@a b", "root@a;id", "192.168.0.13", "root@a\n", ""])
def test_hote_refuse(hote):
    """Les adresses qui cacheraient une option ou une commande sont refusées."""
    if hote.endswith("\n"):  # le retour à la ligne final est retiré, pas transmis
        assert cibles.cible(False, hote).hote == "root@a"
        return
    with pytest.raises(Refus):
        cibles.cible(False, hote)


def test_lire_mesures():
    """Seuls les champs attendus sont gardés ; une sortie sans mesures est refusée."""
    json_ = '{"tuiles": 8, "iterations": 5, "ms_moyen": 1.5, "ms_min": 1, "ms_median": 1, "ms_p95": 1, "ms_max": 1, ' \
            '"tuiles_par_s": 1, "charge_cpu": 1, "rss_max_ko": 1, "autre": "x"}'
    assert list(cibles.lire_mesures("bruit\n" + json_ + "\n")) == mesures.MESURES
    for mauvais in ("", "bonjour", "{}", "[1]"):
        with pytest.raises(Refus):
            cibles.lire_mesures(mauvais)
