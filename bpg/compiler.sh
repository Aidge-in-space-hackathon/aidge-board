#!/bin/bash
# Télécharge et compile BPG pour la comparaison : version carte avec NEON, version PC et décodeur.
# usage : compiler.sh [dossier=../build/bpg_banc]   Demande curl, git, cmake, make, g++ et g++-arm-linux-gnueabihf.
# Produit banc_arm (à copier sur la carte), banc_pc et decodeur. Rien de BPG ni de x265 n'est copié dans ce dépôt.
set -e  # arrêt à la première erreur
ICI=$(cd "$(dirname "$0")" && pwd)
D=${1:-$ICI/../build/bpg_banc}
mkdir -p "$D"
cd "$D"

# libbpg 0.9.8, version officielle, contrôlée par son empreinte.
if [ ! -d libbpg-0.9.8 ]; then
    curl -fsSL -o libbpg.tgz https://bellard.org/bpg/libbpg-0.9.8.tar.gz
    echo "c0788e23bdf1a7d36cb4424ccb2fae4c7789ac94949563c4ad0e2569d3bf0095  libbpg.tgz" | sha256sum -c -
    tar xzf libbpg.tgz
fi
# x265 de décembre 2020 : celui fourni avec libbpg n'a pas de routines NEON pour ARM.
if [ ! -d x265 ]; then
    git clone -q https://github.com/videolan/x265 x265
    git -C x265 checkout -q 419182243fb2e2dfbe91dfc45a51778cf704f849
fi
# x265 cherche NEON sur la machine de compilation : on l'impose, avec les réglages du Cortex-A9.
sed -i -e '/find_package(Neon)/d' -e 's/if(CPU_HAS_NEON)/if(1)/' \
    -e 's/-mcpu=native -mfloat-abi=hard -mfpu=neon -marm -fPIC/-mcpu=cortex-a9 -mfloat-abi=hard -mfpu=neon -marm/' x265/source/CMakeLists.txt

# Compile la bibliothèque x265 dans le dossier $1, avec les options cmake qui suivent.
x265() {
    dossier=$1
    shift
    mkdir -p "$dossier"
    (
        cd "$dossier"
        cmake ../x265/source -DENABLE_SHARED=OFF -DENABLE_CLI=OFF -DENABLE_LIBNUMA=OFF -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_POLICY_VERSION_MINIMUM=3.5 "$@" >cmake.log 2>&1
        make -j"$(nproc)" >make.log 2>&1
    ) || {
        tail -n 5 "$dossier"/*.log
        exit 1
    }
}
P=arm-linux-gnueabihf-
x265 x265_arm -DENABLE_ASSEMBLY=ON -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=armv7l \
    -DCMAKE_C_COMPILER=${P}gcc -DCMAKE_CXX_COMPILER=${P}g++ -DCMAKE_ASM_COMPILER=${P}gcc
x265 x265_pc -DENABLE_ASSEMBLY=OFF

cd libbpg-0.9.8
# Encodeur : bpgenc.c sans la lecture PNG et JPEG (lignes 919 à 1465) ni son programme principal (à partir de 2595), puis banc.c.
sed -e '32,33d' -e '919,1465d' -e '2595,$d' bpgenc.c | cat - "$ICI/banc.c" >banc_bpg.c
# Une image à la fois : les fils de calcul de x265 ne feraient que ralentir.
grep -q numaPools x265_glue.c ||
    sed -i '/param_default_preset(p, /a p->numaPools = strdup("none"); p->frameNumThreads = 1; p->bEnableWavefront = 0;' x265_glue.c
grep -q numaPools x265_glue.c
# banc nom prefixe drapeaux : relie le banc à la bibliothèque x265_nom.
banc() {
    ${2}gcc -O3 $3 -std=gnu99 -fcommon -w -D_FILE_OFFSET_BITS=64 -D_GNU_SOURCE -DUSE_X265 '-DCONFIG_BPG_VERSION="0.9.8"' -I. -c banc_bpg.c -o banc_$1.o
    ${2}gcc -O3 $3 -std=gnu99 -w -D_GNU_SOURCE -I. -I../x265/source -I../x265_$1 -c x265_glue.c -o glue_$1.o
    ${2}g++ $3 -o ../banc_$1 banc_$1.o glue_$1.o ../x265_$1/libx265.a -lpthread -lm -ldl
}
banc arm $P "-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -static"
banc pc "" ""
make libbpg.a >../decodeur.log 2>&1
gcc -O2 -I. -o ../decodeur "$ICI/decodeur.c" libbpg.a -lm
ls -l ../banc_arm ../banc_pc ../decodeur
