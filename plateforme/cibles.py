"""Pilotage d'une cible par ssh et scp : le même code sert à la carte réelle et à la carte simulée.

Sur la cible, tout se passe dans /tmp/aidge-board/<identifiant>, avec des noms de fichiers fixes. Les commandes
distantes ne contiennent que des constantes, des entiers et cet identifiant.
"""
import json
import os
import re
import shutil
import subprocess
import tempfile
import threading
import time
import uuid
from dataclasses import dataclass
from pathlib import Path

from .donnees import Refus
from .mesures import MESURES

RACINE = Path(os.environ.get("AIDGE_BOARD_RACINE", Path(__file__).resolve().parent.parent))
DOSSIER = "/tmp/aidge-board"
HOTE_REEL = os.environ.get("AIDGE_CARTE_HOTE", "root@192.168.0.13")
FORME_HOTE = re.compile(r"[a-z_][a-z0-9_-]*@[A-Za-z0-9]([A-Za-z0-9.-]*[A-Za-z0-9])?")
ETAT = r"""
echo "arch=$(uname -m)"; echo "noyau=$(uname -r)"; echo "coeurs=$(grep -c '^processor' /proc/cpuinfo)"
echo "ram_ko=$(awk '/^MemTotal/{print $2}' /proc/meminfo)"; echo "libre_ko=$(awk '/^MemAvailable/{print $2}' /proc/meminfo)"
echo "fpga=$(cat /sys/class/fpga_manager/fpga0/state 2>/dev/null)"; echo "emulateur=$(command -v qemu-arm-static)"
echo "cpu_max=$(cat /sys/fs/cgroup/cpu.max 2>/dev/null)"; echo "ram_max=$(cat /sys/fs/cgroup/memory.max 2>/dev/null)"
"""


@dataclass(frozen=True)
class Cible:
    nom: str
    hote: str
    simulee: bool
    port: int = 22
    cle: Path | None = None
    hotes_connus: Path | None = None


def cible(simulee, hote=HOTE_REEL):
    e = os.environ.get
    chemin = lambda v: Path(v) if v else None                 # noqa: E731
    if simulee:
        return Cible("carte simulée (émulé)", e("AIDGE_SIM_HOTE", "root@carte-simulee"), True,
                     int(e("AIDGE_SIM_PORT", "22")), Path(e("AIDGE_SIM_CLES", "/cles-simulation")) / "cle",
                     Path(e("AIDGE_SIM_CLES", "/cles-simulation")) / "known_hosts")
    hote = (hote or "").strip()
    if not FORME_HOTE.fullmatch(hote):
        raise Refus("Adresse invalide : attendu utilisateur@adresse, par exemple root@192.168.0.13.")
    return Cible("carte réelle", hote, False, 22, Path(e("AIDGE_CARTE_CLE", RACINE / "build" / "cle_carte")),
                 chemin(e("AIDGE_CARTE_HOTES_CONNUS")))


_prive = None


def _cle_utilisable(cle):
    """ssh refuse une clé lisible par d'autres (cas d'un dossier Windows monté) : copie temporaire en 600."""
    global _prive
    if os.name != "posix" or cle.stat().st_mode & 0o077 == 0:
        return cle
    if _prive is None:
        _prive = tempfile.TemporaryDirectory(prefix="aidge-board-cle-")
    copie = Path(_prive.name) / uuid.uuid5(uuid.NAMESPACE_URL, str(cle)).hex
    if not copie.exists() or copie.stat().st_mtime < cle.stat().st_mtime:
        copie.unlink(missing_ok=True)
        with open(os.open(copie, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as f:
            f.write(cle.read_bytes())
    return copie


def options(c):
    o = ["-o", "BatchMode=yes", "-o", "ConnectTimeout=6", "-o", "ServerAliveInterval=5",
         "-o", "ServerAliveCountMax=3", "-o", "LogLevel=ERROR"]
    if c.simulee:      # la clé d'hôte est publiée par le simulateur dans le volume partagé
        o += ["-o", "StrictHostKeyChecking=yes", "-o", "HostKeyAlias=carte-simulee"]
    else:
        o += ["-o", "StrictHostKeyChecking=accept-new"]
    if c.hotes_connus:
        o += ["-o", f"UserKnownHostsFile={c.hotes_connus.as_posix()}"]
    if c.cle and c.cle.is_file():
        o += ["-o", "IdentitiesOnly=yes", "-i", str(_cle_utilisable(c.cle))]
    return o


def _commande_ssh(c, distante):
    return ["ssh", *options(c), "-p", str(c.port), c.hote, distante]


def _expliquer(c, erreur):
    e = erreur.strip()[-400:]
    if "Permission denied" in e:
        manque = "" if c.cle and c.cle.is_file() else f" Clé absente : {c.cle}."
        return f"Connexion refusée par {c.hote} : clé SSH non autorisée.{manque}"
    if "Host key verification failed" in e or "IDENTIFICATION HAS CHANGED" in e:
        return f"La clé d'hôte de {c.hote} n'est pas celle attendue. Vérifiez que c'est la bonne machine. {e}"
    if c.simulee and ("resolve" in e or "refused" in e or "timed out" in e):
        return "Carte simulée injoignable : lancez docker compose up."
    return e or "erreur inconnue"


def _appel(commande, c, delai=30, **kw):
    try:
        r = subprocess.run(commande, capture_output=True, text=True, errors="replace", timeout=delai,
                           stdin=subprocess.DEVNULL, **kw)
    except subprocess.TimeoutExpired as e:
        raise Refus(f"{c.hote} ne répond pas (délai de {delai} s dépassé).") from e
    except FileNotFoundError as e:
        raise Refus("Le client OpenSSH (ssh, scp) est introuvable.") from e
    if r.returncode:
        raise Refus(_expliquer(c, r.stderr))
    return r.stdout


def etat(c):
    """Interroge la cible et vérifie que sa nature correspond à ce qui est affiché."""
    infos = dict(l.split("=", 1) for l in _appel(_commande_ssh(c, ETAT), c).splitlines() if "=" in l)
    if c.simulee:
        if not infos.get("emulateur"):
            raise Refus("La carte simulée n'a pas d'émulateur qemu-arm-static.")
        quota, _, periode = infos.get("cpu_max", "").partition(" ")
        if quota.isdigit() and periode.isdigit():
            infos["coeurs"] = f"{int(quota) / int(periode):g}"
        if infos.get("ram_max", "").isdigit():
            infos["ram_ko"] = str(int(infos["ram_max"]) // 1024)
            infos["libre_ko"] = ""
    elif infos.get("arch") != "armv7l" or infos.get("emulateur"):
        raise Refus(f"{c.hote} n'est pas une carte ARM 32 bits ({infos.get('arch', 'inconnue')}).")
    return infos


_verrous, _garde = {}, threading.Lock()


def _verrou(c):
    with _garde:
        return _verrous.setdefault((c.hote.split("@")[1], c.port), (threading.Lock(), threading.Event()))


def demander_arret(c):
    """Demande l'arrêt de l'essai en cours sur cette cible ; renvoie False s'il n'y en a pas."""
    verrou, arret = _verrou(c)
    if verrou.locked():
        arret.set()
        return True
    return False


def lire_mesures(texte):
    """JSON de la dernière ligne du banc, réduit aux champs attendus."""
    try:
        d = json.loads(texte.strip().splitlines()[-1])
        return {k: float(d[k]) if isinstance(d[k], float) else int(d[k]) for k in MESURES}
    except (IndexError, KeyError, TypeError, ValueError) as e:
        raise Refus("Le binaire n'a pas affiché les mesures attendues (dernière ligne JSON de bench_main.cpp). "
                    f"Fin de la sortie : {texte.strip()[-200:] or 'vide'}") from e


def executer(c, binaire, tuiles, iterations, echauffement, delai, ms_estimees):
    """Générateur : produit (avancement 0..1, message), puis renvoie (mesures, latents en octets).

    L'arrêt, le dépassement de délai et la fermeture de la page tuent le processus lancé ici, et lui seul.
    """
    verrou, arret = _verrou(c)
    if not verrou.acquire(blocking=False):
        raise Refus(f"Un essai est déjà en cours sur {c.nom}.")
    arret.clear()
    ident, processus, cree = uuid.uuid4().hex, None, False
    distant = f"{DOSSIER}/{ident}"
    try:
        with tempfile.TemporaryDirectory(prefix="aidge-board-") as local:
            local = Path(local)
            shutil.copyfile(binaire, local / "encodeur_arm")
            tuiles.tofile(local / "tuiles.bin")
            yield 0.0, "Connexion à la cible"
            etat(c)
            yield 0.02, "Envoi du binaire et des tuiles"
            _appel(_commande_ssh(c, f"umask 077 && mkdir -p {distant}"), c)
            cree = True
            _appel(["scp", "-q", *options(c), "-P", str(c.port), "encodeur_arm", "tuiles.bin", f"{c.hote}:{distant}/"],
                   c, delai=180, cwd=local)
            if arret.is_set():
                raise Refus("Essai arrêté.")
            # exec : le PID écrit est celui du banc, donc l'arrêt ne vise que lui
            lancer = (f"cd {distant} && chmod 700 encodeur_arm && echo $$ > pid && "
                      f"exec $(command -v qemu-arm-static) ./encodeur_arm tuiles.bin sortie.bin "
                      f"{int(iterations)} {int(echauffement)}")
            prevu = max(ms_estimees * (len(tuiles) * int(iterations) + int(echauffement)) / 1000, 0.1)
            with open(local / "sortie.txt", "wb") as so, open(local / "erreurs.txt", "wb") as se:
                debut = time.monotonic()
                processus = subprocess.Popen(_commande_ssh(c, lancer), stdout=so, stderr=se, stdin=subprocess.DEVNULL)
                while processus.poll() is None:
                    ecoule = time.monotonic() - debut
                    if arret.is_set():
                        raise Refus(f"Essai arrêté après {ecoule:.0f} s.")
                    if ecoule > delai:
                        raise Refus(f"Délai maximal de {delai:.0f} s dépassé : essai arrêté.")
                    yield 0.05 + 0.85 * min(ecoule / prevu, 1), f"Inférence : {ecoule:.0f} s (environ {prevu:.0f} s prévues)"
                    time.sleep(0.3)
            sortie = (local / "sortie.txt").read_bytes()[-65536:].decode(errors="replace")
            if processus.returncode:
                erreurs = (local / "erreurs.txt").read_bytes()[-2000:].decode(errors="replace")
                raise Refus(f"Le binaire a échoué (code {processus.returncode}). {_expliquer(c, erreurs)}")
            mesures = lire_mesures(sortie)
            yield 0.92, "Récupération des latents"
            _appel(["scp", "-q", *options(c), "-P", str(c.port), f"{c.hote}:{distant}/sortie.bin", "sortie.bin"],
                   c, delai=180, cwd=local)
            return mesures, (local / "sortie.bin").read_bytes()
    finally:
        try:
            if cree:
                _nettoyer(c, distant, processus)
        finally:
            if processus and processus.poll() is None:
                processus.kill()
                processus.wait()
            verrou.release()


def _nettoyer(c, distant, processus):
    tuer = ""
    if processus and processus.poll() is None:                # le dossier courant prouve que le PID est le nôtre
        tuer = ('p=$(cat pid) && nous() { [ "$(readlink /proc/$p/cwd)" = "$(pwd -P)" ]; }; '
                "nous && kill $p; sleep 1; nous && kill -9 $p; ")
    try:
        _appel(_commande_ssh(c, f"cd {distant} && {{ {tuer} cd /; rm -rf {distant}; }}"), c)
    except Refus:
        pass                                                  # cible perdue : /tmp est vidé à son redémarrage
