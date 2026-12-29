# Encodeur embarqué

| Fichier | Rôle |
| :- | :- |
| `encodeur_fpga.c` | Version rapide : FPGA et deux cœurs en parallèle, 12,7 ms par image |
| `encodeur_cpu.c` | Référence sans FPGA : INT8 et NEON sur deux cœurs, 96,3 ms par image |
| `codage.h` | Codeur arithmétique, même flux que `aidge_in_space/entropy.py`, bit pour bit |
| `compiler.sh` | Compile les deux versions pour la carte, et la version émulée pour les tests |
| `outils/exporter.py` | Modèle entraîné vers `params.bin` et `tables.bin` |
| `outils/images.py` | Dossier d'images vers `images.bin` |
| `outils/bilan.py` | Décodage sur PC, qualité, CSV et planche avant/après |

```sh
sh compiler.sh                                    # dans build/bin, avec arm-linux-gnueabihf-gcc
./encodeur_fpga params.bin tables.bin images.bin sortie.ais [coeurs=2] [images par lot=4] [lots=3] [latents.bin|-] [passages=1]
./encodeur_cpu  params.bin tables.bin images.bin sortie.ais [coeurs=2] [images par lot=32] [latents.bin]
```

Les deux versions n'ont pas le même `params.bin` : l'exporter avec `--cible fpga` ou `--cible cpu`. Pour le FPGA, passer par `pret_a_tester/fpga/lancer.sh`, qui charge le moteur et règle l'horloge avant de lancer l'encodeur.

## Quantification

- Poids et activations sur 8 bits, avec une échelle par canal. Calibration sur 8 images Kodak.
- Version FPGA : somme des GDN en entiers (y² sur 14 bits, gamma sur 8 bits) et biais corrigés.
- Coût sur les 1 248 images : 34,79 dB à 0,936 bpp sur la carte, contre 34,95 dB à 0,932 bpp en flottant.

## Fichier `.ais`

`AIS1`, nombre de tuiles (uint32), longueur de chaque flux (uint16), puis les flux à la suite. Petit-boutiste.
