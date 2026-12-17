# aidge-board : de l'ONNX à la PYNQ-Z2

Première version (17 décembre 2026). Ce dépôt prend un encodeur ONNX produit par EdgeTrain (`aidge-train`), le transforme
en code C/C++ avec Aidge, le compile pour la carte, l'envoie par Ethernet et mesure sa vitesse. EdgeTrain reste l'endroit
où l'on entraîne et où l'on optimise ; ici, on génère, on compile, on déploie et on qualifie.

## État de la v1

| Étape | État |
| :- | :- |
| Export Aidge C++ de l'encodeur ft74 (bmshj2018 factorisé, N=128, M=192), tuile 3×64×64 | fait |
| Binaire ARM Cortex-A9, lien statique (pas de souci de glibc avec PetaLinux) | fait, 6,6 Mo |
| Justesse face à onnxruntime, 8 tuiles du test | 100 % de symboles identiques (PC et ARM émulé) |
| Exécution sur la vraie carte | à faire : `pret_a_tester/` |
| Recette mixte INT8 + LoCod (convolutions en PL) | v2 |

Tout tourne sur le processeur (PS) en flottant. C'est la référence à laquelle comparer chaque optimisation.

## Démarrage rapide

```sh
# 1. Chaîne complète dans Docker (Windows ou Linux)
docker build -t aidge-board .
docker run --rm -v "${PWD}:/w" -w /w aidge-board sh scripts/pipeline.sh models/ft74_encodeur.onnx ft74_fp32

# 2. Sur la carte, depuis le PC (Python + OpenSSH)
python scripts/carte.py run build/ft74_fp32/encodeur_arm build/tuiles.bin --nom ft74_fp32
python scripts/carte.py comparer resultats/ft74_fp32/sortie.bin build/ft74_fp32.ref.bin
```

Les mesures s'ajoutent à `resultats/mesures.csv` (une ligne par essai) : temps moyen, médian, p95 par tuile,
tuiles par seconde, charge CPU, mémoire résidente maximale, taille du binaire.

## Liaison avec la carte

Tout passe par **Ethernet** (ssh et scp) : la carte est en `192.168.0.10` avec l'image LoCod, le PC en IP fixe
`192.168.0.2/24`. Le micro-USB de la PYNQ-Z2 ne sert qu'à la console série (115 200 bauds, environ 11 Ko/s) et au JTAG :
il reste utile pour dépanner quand le réseau ne répond pas.

## Contenu

| Chemin | Rôle |
| :- | :- |
| `scripts/export_aidge.py` | ONNX vers export C++ Aidge, taille de tuile figée |
| `scripts/build.sh` | compile l'export avec le banc, pour le PC (`host`) ou la carte (`arm`) |
| `scripts/pipeline.sh` | export, compilation PC et ARM, référence, vérification |
| `scripts/carte.py` | `tuiles`, `ref`, `run` (déploie et mesure), `comparer` |
| `harness/bench_main.cpp` | banc embarqué : lit K tuiles, chronomètre chaque inférence, écrit les latents et un JSON |
| `pret_a_tester/` | binaire ARM, 8 tuiles, référence et script PowerShell pour un premier test sans rien compiler |
| `Dockerfile` | Aidge 0.11.2, g++ croisé ARM, qemu pour tester l'ARM sur PC |

## Feuille de route

1. **v1 PS flottant** : mesure de référence sur la carte (ici).
2. **v2 PS mixte** : graphe quantifié par EdgeTrain (onglet 5), `main.c` du générateur C, compilé avec `-DAIDGE_C_NATIVE`.
3. **v3 PS + PL** : la même `main.c` passée à LoCod, convolutions en `FPGA()`, bitstream chargé par Ethernet.
4. **v4 optimisations PL** : déroulage, DSP, N=64, transferts PS/PL ; chaque variante mesurée par `carte.py run`.
5. **Retour dans EdgeTrain** : un onglet « Carte » qui lit `mesures.csv`.
