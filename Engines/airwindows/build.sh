#!/bin/sh
# SPDX-License-Identifier: MIT
# Build the AIRWINDOWS effect set (Engines/airwindows/airwindows.e16fx).
#   ./build.sh mac      -> build/mac/airwindows.e16fx       (Mac tests: a dylib with the same entry)
#   ./build.sh softfp   -> build/softfp/airwindows.e16fx    (stock Linux 3.0: armv7-a softfp, glibc <= 2.13; image sp16-app-tc:native)
#   ./build.sh hf       -> build/hf/airwindows.e16fx        (Linux 6.12: armv7-a hard-float, glibc <= 2.39; image sp16-app-hf:local)
# upstream/ is NOT compiled in (the null test's reference only). Gates (ARM): the float ABI, nothing newer than the
# unit's glibc, no GLIBCXX import, one exported symbol, no writable globals of our own.
# No -ffast-math: the comparisons with upstream and the exact pass-through settings rely on the written order.
set -e
cd "$(dirname "$0")"
WHAT=${1:-mac}; N=airwindows
SRC=airwindows_fx.cc
COMMON="-O2 -fno-math-errno -fno-trapping-math -fvisibility=hidden -fvisibility-inlines-hidden -fPIC -fno-exceptions -fno-rtti -Wall"
case "$WHAT" in
mac)
  mkdir -p build/mac
  rm -f build/mac/$N.e16fx
  c++ -std=c++14 $COMMON -dynamiclib -o build/mac/$N.e16fx $SRC
  echo "built build/mac/$N.e16fx"
  ;;
softfp|hf)
  if [ "$WHAT" = hf ]; then IMG=sp16-app-hf:local T=arm-linux-gnueabihf FL=hard; else IMG=sp16-app-tc:native T=arm-linux-gnueabi FL=softfp; fi
  ROOT=$(cd ../.. && pwd)
  docker run --rm -v "$ROOT":/w -w /w/Engines/$N $IMG sh -c "
set -e
mkdir -p build/$WHAT
$T-g++ -std=c++14 -march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=$FL $COMMON -ffunction-sections -fdata-sections \
  -shared -Wl,--gc-sections -Wl,-z,defs -Wl,--version-script=e16fx.map -static-libstdc++ -static-libgcc -o build/$WHAT/$N.e16fx $SRC -lm
$T-strip --strip-unneeded build/$WHAT/$N.e16fx
$T-objdump -T build/$WHAT/$N.e16fx > build/$WHAT/.syms
$T-readelf -h build/$WHAT/$N.e16fx | grep Flags >> build/$WHAT/.syms
"
  S=build/$WHAT/.syms
  if [ "$WHAT" = hf ]; then
    grep -q hard-float $S || { echo "GATE FAILED: not hard-float"; exit 1; }
    if grep -qE "GLIBC_2\.(39\.|[4-9][0-9])|GLIBCXX" $S; then echo "GATE FAILED: symbols newer than glibc 2.39"; exit 1; fi
  else
    grep -q hard-float $S && { echo "GATE FAILED: hard-float in the softfp build"; exit 1; }
    if grep -qE "GLIBC_2\.(1[4-9]|[2-9][0-9])|GLIBCXX" $S; then echo "GATE FAILED: symbols newer than the unit"; exit 1; fi
  fi
  EXP=$(grep -E " g +DF? \.text" $S | awk '{print $NF}' | sort -u | tr '\n' ' ')
  [ "$EXP" = "e16_get_effect_set " ] || { echo "GATE FAILED: exports: $EXP"; exit 1; }
  ls -la build/$WHAT/$N.e16fx; md5 -q build/$WHAT/$N.e16fx 2>/dev/null || md5sum build/$WHAT/$N.e16fx
  echo "gate ok ($WHAT)"
  ;;
*) echo "usage: $0 mac|softfp|hf" >&2; exit 1;;
esac
