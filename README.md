# aidge-board : compression d'images par réseau de neurones sur PYNQ-Z2

Projet étudiant pour le **Challenge Aidge**, sujet « AIDGE IN SPACE » (Viveris et CNES) : réduire le volume d'images envoyé par un rover lunaire, en les compressant à bord avec un réseau de neurones, sur une carte CPU + FPGA.

**Résultat : la carte compresse 79 images par seconde, en fichiers 25 fois plus petits que l'original.**

![Images originales et décodées depuis le fichier produit par la carte](docs/avant_apres.png)

*Huit images du jeu Viveris (64x64 pixels), compressées sur la carte puis décodées sur PC.*

## Résultats mesurés sur la carte

1 248 images de test Viveris, 29 décembre 2026, codage entropique compris. Détail par image : [`mesures_viveris_1248.csv`](docs/resultats/mesures_viveris_1248.csv).

| Mesure | Valeur |
| :- | :- |
| Temps par image | **12,7 ms** (FPGA à 90,9 MHz) |
| Débit | 0,936 bit par pixel, contre 24 pour l'original |
| Qualité moyenne (PSNR) | **34,8 dB** ; 53 % des images à 35 dB ou plus |
| Face à BPG, à qualité égale | environ 10 fois plus rapide, pour 2 à 3 % de bits en plus que son meilleur réglage |
| Mémoire partagée avec le FPGA | 42 Mo |
| Ressources du FPGA | 13 % des LUT, 58 % des DSP, 69 % des blocs mémoire |

### De 1 551 à 12,7 ms

| Étape | ms par image | Gain |
| :- | -: | -: |
| Export C++ d'Aidge, flottant, 1 cœur * | 1 551 | 1 |
| Deux convolutions sur FPGA, écrites en C et converties par les outils de LoCod, à 40 MHz * | 128 | 12 |
| Entiers 8 bits et NEON, 2 cœurs, sans FPGA | 96,3 | 16 |
| **Moteur FPGA et 2 cœurs en parallèle** | **12,7** | **122** |

\* Mesuré sur 8 images, sans le codage entropique. La ligne à 128 ms utilise un modèle précédent, de même architecture (ft98). Compilé avec GCC 11 au lieu de 13, l'export d'Aidge prend environ 1 900 ms.

### Comparaison avec BPG, sur la même carte

Mêmes 1 248 images, 2 cœurs, à qualité égale (34,8 dB) :

| Encodeur | ms par image | bits par pixel |
| :- | -: | -: |
| **Le nôtre, avec le FPGA** | **12,7** | **0,936** |
| Le nôtre, processeur seul | 96 | 0,936 |
| BPG 4:4:4, niveau 9 (son meilleur réglage) | 123 | 0,912 |
| BPG 4:2:0, niveau 9 | 104 | 0,977 |
| BPG 4:4:4, niveau 1 | 44 | 0,997 |
| BPG 4:2:0, niveau 0 (le plus rapide) | 14 | 1,367 |

À vitesse comparable, BPG demande donc 46 % de bits de plus. Sans le FPGA, notre encodeur n'a pas d'avantage net.

BPG est mesuré avec libbpg 0.9.8 et un x265 récent, qui contient des routines NEON pour ARM. La lecture des fichiers et le démarrage ne sont pas comptés. Code et mode d'emploi : [`bpg/`](bpg/). Aux niveaux 0 et 1, les bits par pixel sont ceux du code C de x265, un peu meilleurs que ceux obtenus avec NEON sur la carte.

## Comment ça marche

Le modèle est celui de Ballé et al. (2018), factorisé, 128 canaux. Seul l'encodeur tourne à bord ; le décodage se fait au sol.

```mermaid
flowchart LR
  I[Image 64x64] --> P[Préparation]
  subgraph PS[Processeur, 2 cœurs]
    P
    D[Fin des GDN]
    E[Codage entropique]
  end
  subgraph PL[FPGA]
    C[4 convolutions et sommes des 3 GDN<br/>256 multiplications par cycle]
  end
  P --> C
  C <--> D
  C --> E
  E --> F[Fichier compressé]
```

Le processeur et le FPGA travaillent en même temps, sur des lots d'images différents. Le FPGA lit et écrit directement dans les caches du processeur (port ACP), donc aucune donnée n'est copiée entre les deux.

## Essayer

### Sur la carte, sans rien compiler

La carte doit tourner sous Linux (testé avec PetaLinux 2024.1) et accepter une connexion SSH en `root`. Remplacer l'adresse par la sienne :

```sh
scp -r pret_a_tester/fpga root@192.168.0.13:/home/root/aidge
ssh root@192.168.0.13 "sh /home/root/aidge/lancer.sh"
```

Les 8 images d'exemple sont compressées dans `/tmp/sortie.ais`, puis comparées à `reference.ais`. Le script doit finir par **« VÉRIFIÉ : résultat identique à la référence »**. Sinon, il dit pourquoi. Si le résultat diffère, la carte supporte peut-être moins bien la fréquence que la nôtre : relancer avec `DIVISEUR=13 sh lancer.sh` (76,9 MHz au lieu de 90,9).

La configuration du FPGA est chargée à chaque lancement, et le système de la carte n'est pas modifié.

### Sur PC, sans carte

```sh
docker build -t aidge-board .
docker run --rm -v "${PWD}:/w" -w /w aidge-board python3 -m pytest tests/test_encodeur.py
```

L'encodeur ARM tourne alors dans un émulateur, avec un moteur FPGA simulé. Les résultats sont exacts, les temps ne veulent rien dire.

### Avec l'interface web

```sh
docker compose up --build        # puis http://localhost:7870
```

L'interface teste les encodeurs exportés par Aidge, sur la vraie carte ou sur une carte simulée. Elle ne lance pas encore l'encodeur FPGA. Réglages et accès à distance : [`plateforme/README.md`](plateforme/README.md).

## Reproduire nos résultats

Chaque étape se refait à partir de ce dépôt. Nous l'avons vérifié le 30 décembre 2026 depuis un clone neuf, avec l'image Docker du projet.

| Étape | Commande | Résultat attendu |
| :- | :- | :- |
| Compresser sur la carte | `sh lancer.sh` | « VÉRIFIÉ » |
| Recompiler l'encodeur | `sh encodeur/compiler.sh` | binaire identique à `pret_a_tester/fpga/encodeur_fpga` |
| Tester sans carte | `python3 -m pytest tests/test_encodeur.py` | 4 tests réussis |
| Exporter le modèle avec Aidge | `sh scripts/pipeline.sh pret_a_tester/modele/ft115_encodeur.onnx ft115` | au moins 99,99 % de symboles identiques à ONNX Runtime |
| Refaire les poids entiers | `python encodeur/outils/exporter.py pret_a_tester/modele/ft115.pt --sortie build/final` | `params.bin` et `tables.bin` identiques à ceux fournis |
| Décoder et mesurer la qualité | `python encodeur/outils/bilan.py pret_a_tester/modele/ft115.pt sortie.ais pret_a_tester/fpga/images.bin` | 34,9 dB et 0,917 bit par pixel sur les 8 images |
| Refaire la configuration du FPGA | `fpga/synthese.sh` (voir [`fpga/`](fpga/)) | fichier différent, à vérifier avec `lancer.sh` |

Les étapes 2 à 4 se lancent dans l'image Docker : `docker run --rm -v "${PWD}:/w" -w /w aidge-board <commande>`. Pour les étapes 5 et 6, voir la section suivante.

Les résultats sur 1 248 images demandent le jeu `viveris-test`, qui est privé : le convertir avec `encodeur/outils/images.py`, puis passer le fichier obtenu à `lancer.sh`.

## Utiliser un autre modèle ou d'autres images

Les modèles viennent d'`aidge-train`. Les outils Python ont besoin du dépôt [AIDGE-IN-SPACE](https://github.com/EmmanuelG-tech/AIDGE-IN-SPACE), cloné à côté de celui-ci, et des images Kodak dans `data/kodak` pour la calibration.

```sh
pip install -r encodeur/requirements.txt
python encodeur/outils/exporter.py modele.pt --sortie build/final        # poids entiers et tables
python encodeur/outils/images.py mes_images build/images.bin             # images découpées en 64x64
# copier params.bin, tables.bin et images.bin sur la carte, puis lancer.sh
python encodeur/outils/bilan.py modele.pt sortie.ais build/images.bin --planche avant_apres.png
```

Changer de modèle ne demande pas de refaire le FPGA, tant qu'il garde 128 canaux.

## Contenu du dépôt

| Dossier | Rôle |
| :- | :- |
| [`encodeur/`](encodeur/) | Encodeur complet en C (versions FPGA et processeur) et outils Python |
| [`fpga/`](fpga/) | Moteur de calcul en Verilog, simulation et synthèse avec des outils libres |
| [`locod/`](locod/) | Essais avec LoCod : démo, échanges mémoire, premières convolutions en C vers FPGA |
| [`bpg/`](bpg/) | Comparaison avec BPG : compilation, mesure sur la carte, calcul à qualité égale |
| `scripts/`, `harness/` | Chaîne Aidge : ONNX vers C++, compilation ARM, mesure sur la carte |
| [`plateforme/`](plateforme/) | Interface web de test et carte simulée |
| `pret_a_tester/` | Encodeur FPGA final, modèle ft115 (`modele/`) et export flottant d'Aidge d'un modèle précédent (`flottant_ft98/`) |
| `tests/` | Tests de l'encodeur émulé et de l'interface |

Les images Viveris forment un jeu privé : elles ne sont pas dans ce dépôt, à part les 8 exemples de `data/tuiles`.

## Ce qui vient d'Aidge, de LoCod et de nous

- **Aidge 0.11.2** importe le modèle ONNX et exporte l'encodeur en C++ flottant. Sur la carte, 24 575 symboles sur 24 576 sont identiques à ceux d'ONNX Runtime (8 images), le dernier tombant sur un arrondi. C'est notre point de départ : il valide le portage et donne la vitesse de référence.
- **LoCod** a servi aux premiers accélérateurs, écrits en C. Ils ont montré les deux limites à lever : les échanges mémoire et la fréquence.
- **Le moteur final et l'encodeur rapide sont écrits à la main**, en Verilog et en C. Le moteur garde la convention de registres de LoCod, mais LoCod ne l'a pas généré.

## Limites connues

- Le modèle est spécialisé sur les images Viveris. Sur des photos ordinaires (Kodak), BPG fait nettement mieux.
- Le FPGA est réglé à 90,9 MHz. Les résultats restent justes à 100 MHz, mais sont faux à 111 MHz, alors que l'outil de routage annonce 117 MHz.
- Une image seule prend 27 ms : le débit de 79 images par seconde vient du traitement par lots.
- Les essais ont été faits sur une seule carte PYNQ-Z2. Une autre carte peut supporter une fréquence un peu différente, d'où la vérification automatique de `lancer.sh`.
- La consommation électrique n'a pas été mesurée.

## Suite

1. Lancer l'encodeur FPGA depuis l'interface web.
2. Mesurer la consommation.
3. Tester des images de sol lunaire en niveaux de gris.
4. Proposer nos correctifs de `nextpnr-xilinx` au projet openXC7.

## Licence

MIT, voir [`LICENSE`](LICENSE), sauf `locod/outils/assembler.sh`, qui reprend des étapes de LoCod et suit sa licence GPL-3.0.
