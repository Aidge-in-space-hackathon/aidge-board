# Comparaison avec BPG

[BPG](https://bellard.org/bpg/) est le format d'image classique auquel nous comparons notre encodeur, sur la même carte et les mêmes images. Les résultats sont dans le [README principal](../README.md#comparaison-avec-bpg-sur-la-même-carte).

| Fichier | Rôle |
| :- | :- |
| `compiler.sh` | Télécharge libbpg 0.9.8 et x265, puis compile les programmes pour la carte et le PC |
| `banc.c` | Compresse des images 64x64 déjà en mémoire et mesure le temps |
| `decodeur.c` | Décode le résultat, pour mesurer la qualité |
| `comparer.py` | Calcule le débit de BPG à la même qualité que notre encodeur |

## Refaire la comparaison

Depuis la racine du dépôt, dans l'image Docker du projet :

```sh
docker run --rm -v "${PWD}:/w" -w /w aidge-board bash -c "apt-get update && apt-get install -y curl git cmake make && bash bpg/compiler.sh"
```

**Temps, sur la carte** (QP 32, 4:4:4, niveau 9, 2 cœurs) :

```sh
scp build/bpg_banc/banc_arm pret_a_tester/fpga/images.bin root@192.168.0.13:/tmp/
ssh root@192.168.0.13 "/tmp/banc_arm /tmp/images.bin /tmp/sortie.bpgs 32 444 9 2"
```

**Débit à qualité égale, sur PC** (NumPy nécessaire). Donner le PSNR et le débit de notre encodeur sur les mêmes images, affichés par `encodeur/outils/bilan.py` :

```sh
python bpg/comparer.py images.bin --psnr 34.789 --bpp 0.9359
```

Nos chiffres portent sur les 1 248 images de `viveris-test`, un jeu privé. Les 8 images d'exemple suffisent pour vérifier que tout fonctionne, pas pour comparer les deux encodeurs.

## Conditions de mesure

- Les images sont déjà en mémoire : ni lecture de fichier ni démarrage ne sont comptés, ce qui favorise BPG.
- x265 date de décembre 2020 et contient des routines NEON pour ARM. Avec celui fourni par libbpg, BPG met 147 ms au lieu de 123.
- Aux niveaux 0 et 1, x265 avec NEON produit des fichiers un peu plus gros que son code C. Le tableau garde le débit du code C, plus favorable à BPG.

libbpg et x265 sont téléchargés, pas copiés ici. x265 est sous licence GPL-2.0.
