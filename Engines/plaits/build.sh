#!/bin/sh
# SPDX-License-Identifier: MIT
# Build the PLAITS engine (Engines/plaits/plaits.e16).
#   ./build.sh mac      -> build/mac/plaits.e16       (Mac tests: a dylib with the same entry)
#   ./build.sh softfp   -> build/softfp/plaits.e16    (stock Linux 3.0: armv7-a softfp, glibc <= 2.13; image sp16-app-tc:native)
#   ./build.sh hf       -> build/hf/plaits.e16        (Linux 6.12: armv7-a hard-float, glibc <= 2.39; image sp16-app-hf:local)
# Gates (ARM): the float ABI, nothing newer than the unit's glibc, no GLIBCXX import, one exported e16_ symbol, no
# _init / _fini exports.
set -e
cd "$(dirname "$0")"
WHAT=${1:-mac}
SRC="plaits_e16.cc $(find screen -name '*.cc' | sort | tr '\n' ' ') $(cd upstream && find plaits/dsp -name '*.cc' | sort | sed 's|^|upstream/|' | tr '\n' ' ') upstream/plaits/resources.cc upstream/stmlib/utils/random.cc upstream/stmlib/dsp/units.cc"
COMMON="-DTEST -include cstdio -Iupstream -I../../lib/dsp -O2 -ffast-math -fno-math-errno -fvisibility=hidden -fvisibility-inlines-hidden -fPIC -fno-exceptions -fno-rtti -Wno-unused-variable -Wno-unused-local-typedefs"
case "$WHAT" in
mac)
  mkdir -p build/mac
  c++ -std=c++14 $COMMON -dynamiclib -o build/mac/plaits.e16 $SRC
  # the static library form for the Mac tests' null test (upstream Voice rendered directly)
  rm -f build/mac/*.o; (cd build/mac && for f in $SRC; do c++ -std=c++14 $COMMON -I.. -I../../upstream -I../../../../lib/dsp -c ../../$f -o $(echo $f | tr / _).o; done; ar rcs libplaits_mac.a *.o; rm -f *.o)
  echo "built build/mac/plaits.e16 + libplaits_mac.a"
  ;;
softfp|hf)
  if [ "$WHAT" = hf ]; then IMG=sp16-app-hf:local T=arm-linux-gnueabihf FL=hard; else IMG=sp16-app-tc:native T=arm-linux-gnueabi FL=softfp; fi
  ROOT=$(cd ../.. && pwd)
  docker run --rm -v "$ROOT":/w -w /w/Engines/plaits $IMG sh -c "
set -e
mkdir -p build/$WHAT
$T-g++ -std=c++14 -march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=$FL $COMMON -ffunction-sections -fdata-sections \
  -shared -Wl,--gc-sections -Wl,-z,defs -Wl,--version-script=e16.map -static-libstdc++ -static-libgcc -o build/$WHAT/plaits.e16 $SRC -lm
$T-strip --strip-unneeded build/$WHAT/plaits.e16
$T-objdump -T build/$WHAT/plaits.e16 > build/$WHAT/.syms
$T-readelf -h build/$WHAT/plaits.e16 | grep Flags >> build/$WHAT/.syms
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
  [ "$EXP" = "e16_get_engine " ] || { echo "GATE FAILED: exports: $EXP"; exit 1; }
  ls -la build/$WHAT/plaits.e16; md5 -q build/$WHAT/plaits.e16 2>/dev/null || md5sum build/$WHAT/plaits.e16
  echo "gate ok ($WHAT)"
  ;;
*) echo "usage: $0 mac|softfp|hf" >&2; exit 1;;
esac
