"""Tests de l'encodeur FPGA sans carte : le moteur est simulé en C et le programme ARM tourne sous qemu.

Demande gcc croisé ARM et qemu (présents dans l'image Docker du dépôt) ; sinon les tests sont ignorés.
"""
import shutil
import struct
import subprocess
from pathlib import Path

import pytest

RACINE = Path(__file__).resolve().parents[1]
PRET = RACINE / "pret_a_tester" / "fpga"  # modèle, images et flux de référence
pytestmark = pytest.mark.skipif(not (shutil.which("arm-linux-gnueabihf-gcc") and shutil.which("qemu-arm-static")),
                                reason="gcc croisé ARM ou qemu absent (voir Dockerfile)")


@pytest.fixture(scope="module")
def binaires(tmp_path_factory):
    """Compile les encodeurs une seule fois pour tout le fichier."""
    d = tmp_path_factory.mktemp("bin")
    subprocess.run(["sh", str(RACINE / "encodeur" / "compiler.sh"), str(d)], check=True, capture_output=True)
    return d


@pytest.mark.parametrize("lot,lots", [(8, 1), (3, 2), (1, 3)])
def test_flux_identique_a_la_reference(binaires, tmp_path, lot, lots):
    """Le découpage en lots ne doit rien changer au fichier produit."""
    s = tmp_path / "s.ais"
    subprocess.run(["qemu-arm-static", str(binaires / "encodeur_fpga_emul"), str(PRET / "params.bin"), str(PRET / "tables.bin"),
                    str(PRET / "images.bin"), str(s), "2", str(lot), str(lots)], check=True, capture_output=True)
    assert s.read_bytes() == (PRET / "reference.ais").read_bytes()


def test_format_ais():
    """Le fichier de référence a la bonne structure : signature, nombre d'images, longueurs qui couvrent tout le
    fichier.
    """
    d = (PRET / "reference.ais").read_bytes()
    n = struct.unpack("<I", d[4:8])[0]
    assert d[:4] == b"AIS1" and n == 8 and 8 + 2 * n + sum(struct.unpack(f"<{n}H", d[8:8 + 2 * n])) == len(d)
