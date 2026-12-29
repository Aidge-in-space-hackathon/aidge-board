# Moteur de calcul FPGA

Il calcule les convolutions et les sommes des GDN de l'encodeur, avec des résultats exacts sur 32 bits.

- 256 multiplications 8x8 par cycle avec 128 DSP, soit deux produits par DSP.
- Noyaux 5x5 au pas de 2 et 1x1. Un mode « deux octets » traite les y² des GDN sur 14 bits.
- Lecture et écriture par le port ACP, cohérent avec les caches du processeur.

| Fichier | Rôle |
| :- | :- |
| `moteur.v` | Boucles, mémoires, multiplieurs, accès à la DDR |
| `registres.v` | Registres de commande à `0x43C00000`, même convention que LoCod |
| `top_acp.v` | Liaison avec le processeur de la Zynq |
| `simuler.sh` | Vérifie toutes les formes de couche, avec un bus régulier puis perturbé (verilator, numpy) |
| `synthese.sh` | Synthèse, placement, routage et bitstream, sans Vivado |
| `nextpnr-xilinx-dsp-bram.patch` | Correctif indispensable du placeur : sans lui, un DSP sur deux est inutilisable |

```sh
./simuler.sh                              # doit afficher deux fois TOUT EXACT
FPGA=/chemin/des/outils ./synthese.sh     # outils : voir ../locod/README.md, avec les deux correctifs nextpnr
```

Ressources : 13 766 LUT (13 %), 10 684 bascules (10 %), 97 RAMB36 (69 %), 128 DSP (58 %).

**Ne pas dépasser 100 MHz.** L'outil annonce 117 MHz, mais les résultats sont faux à 111 MHz sur notre carte. Réglage retenu : 90,9 MHz.
