#!/bin/sh
# Compile un export Aidge C++ avec le banc embarqué.
# Usage : scripts/build.sh build/ft74_fp32 [arm|host]
#   arm  : compilateur croisé (SDK PetaLinux si sourcé, sinon arm-linux-gnueabihf-g++), lien statique
#   host : g++ du PC, pour vérifier avant de passer sur la carte
set -eu
EXPORT=$(cd "$1" && pwd); TARGET=${2:-arm}
HARNESS=$(cd "$(dirname "$0")/../harness" && pwd)
# Tailles lues dans le manifeste de l'export
eval "$(python3 - "$EXPORT" <<'PY'
import json, sys, math
m = json.load(open(sys.argv[1] + "/.aidge-export.json"))
man = m.get("manifest", m)
i, o = man["inputs"][0], man["outputs"][0]
print(f"N_IN={math.prod(i['dims'])} N_OUT={math.prod(o['dims'])}")
PY
)"
case "$TARGET" in
  arm)  CXX_BIN=${CXX:-arm-linux-gnueabihf-g++}
        FLAGS="-O3 -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -static" ; OUT="$EXPORT/encodeur_arm" ;;
  host) CXX_BIN=g++ ; FLAGS="-O3" ; OUT="$EXPORT/encodeur_host" ;;
  *) echo "cible inconnue : $TARGET" >&2; exit 1 ;;
esac
SOURCES=$(cd "$EXPORT" && find dnn -name '*.cpp')
cd "$EXPORT"
# shellcheck disable=SC2086
$CXX_BIN $FLAGS -std=c++17 -Wno-psabi -DN_IN=$N_IN -DN_OUT=$N_OUT -Idnn/include -I. -o "$OUT" "$HARNESS/bench_main.cpp" $SOURCES
echo "$OUT (N_IN=$N_IN, N_OUT=$N_OUT)"
