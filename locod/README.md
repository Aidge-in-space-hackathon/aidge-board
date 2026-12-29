# LoCod sur la PYNQ-Z2, sans Vivado

Essais du 29 décembre 2026 : l'architecture et l'API LoCod (Viveris, CNES) compilées avec des outils libres, puis exécutées sur la carte.
Ces essais ont conduit au moteur final, écrit à la main dans `../fpga`.

## Résultats mesurés sur la carte

| Essai | Résultat |
| :- | :- |
| Démo LoCod `table-mul` | juste, 100 MHz |
| Échanges PS/PL (`transfert/`), 100 MHz | lecture 40,3 cycles par mot de 32 bits (9,9 Mo/s), écriture 36,1 cycles (11,1 Mo/s) |
| Bloc de la conv 2 de ft98 (`conv2_bloc/`), INT8, 16 entrées x 16 sorties, 50 MHz | 4 096 valeurs sur 4 096 exactes, 10,98 ms dans l'accélérateur |
| Même bloc sur le processeur, INT8, 1 cœur | 3,31 ms |

Le bloc utilise 10 % des LUT, 32 DSP (14 %) et 48 RAMB18 (17 %). Il est **juste mais 3,3 fois plus lent que le processeur** :
environ la moitié du temps part en échanges avec la DDR (un seul mot de 32 bits à la fois), l'autre moitié en calcul (estimation
d'après la simulation).

`couche/` corrige une partie de ces limites : poids gardés en mémoire du FPGA et contrôleur en rafales, à 4 cycles par mot au lieu de 40.
Dans l'encodeur complet, à 40 MHz, la conv 2 prend 62 ms, contre 39 ms sur les deux cœurs du processeur. Le C vers FPGA y consomme environ
440 LUT par multiplication, ce qui limite le parallélisme : d'où le moteur en Verilog.

## Outils (dossier `$FPGA`)

- `LoCod/` avec le sous-module `submodules/locod-fpga` : https://github.com/viveris/LoCod
- `b098/` : Bambu **0.9.8**, la version de LoCod (AppImage de https://release.bambuhls.eu, extraite). La 2024.03 change le
  protocole mémoire et donne des adresses nulles. `bambu.sh` : lanceur qui définit `APPDIR`, `ARGV0=bambu`, `OWD`, et ajoute
  verilator au `PATH`.
- `oss-cad-suite/` (yosys, ghdl, verilator) : https://github.com/YosysHQ/oss-cad-suite-build
- `ox/` : paquet openXC7 0.8.2 extrait (base prjxray) : https://github.com/openXC7/openXC7-snap ; `xc7frames2bit.sh` : son lanceur
- `nx/` : nextpnr-xilinx 0.8.2 recompilé avec `outils/nextpnr-xilinx-webwe.patch`
- `xc7z020.bin` : base de la puce, produite par `bbaexport.py --device xc7z020clg400-1` puis `bbasm -l`

Pour le moteur de `../fpga`, ajouter aussi `../fpga/nextpnr-xilinx-dsp-bram.patch`.

Le correctif `webwe` répare un vrai défaut : en mode double port 18 bits, les écritures par octet du port B des RAMB18 étaient mal
câblées, ce qui écrasait un octet sur deux. À proposer au projet openXC7.

## Utilisation

```sh
export FPGA=/chemin/des/outils
outils/assembler.sh conv2_bloc            # C -> Verilog (étapes 2 et 3 de locod.sh)
outils/simuler.sh conv2_bloc              # simulation du système complet
outils/synthese.sh conv2_bloc 50          # placement et routage, fréquence visée en MHz
outils/bitstream.sh conv2_bloc            # fpga.bin
LOCOD_CFLAGS=-DFREQ_MHZ=50 outils/cpu.sh conv2_bloc
# copier fpga.bin et locod-cpu dans build/locod/<nom>/, puis :
CLE=~/.ssh/cle_carte outils/lancer_locod.sh <nom> 50
```

Après l'assemblage, les fichiers `gen/*.mem` doivent aussi être visibles depuis le dossier de l'application (liens), et
`gen/array.mem` doit exister (un `0` suffit).

`essai.sh` arme le chien de garde matériel de la carte (10 s) avant l'essai et le désarme après. Avec `50`, il abaisse l'horloge
du FPGA à 50 MHz le temps de l'essai. Un redémarrage remet la carte dans son état d'origine.

## Points à signaler à Viveris

- Le noyau de la carte ignore la zone réservée à `0x10000000` (« unsupported node format ») : LoCod écrit dans de la mémoire que
  Linux peut attribuer. Elle était libre pendant ces essais.
- `axil_axi_adapter.vhd` annonce des transferts de taille `100` (16 octets) sur un bus de 32 bits. `top_libre.v` force 4 octets.
- Rien n'empêche de rappeler `FPGA()` en boucle, mais `next_addr` avance à chaque appel sans jamais revenir.

Limite : le top libre ne reprend ni les LED ni les GPIO de LoCod.

Licence : `assembler.sh` reprend des étapes de `locod.sh` (GPL-3.0), il suit donc cette licence, contrairement au reste du dépôt.
