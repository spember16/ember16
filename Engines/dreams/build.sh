#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Build the DREAMS engine (Engines/dreams/dreams.e16).
#   ./build.sh mac      -> build/mac/dreams.e16       (Mac tests: a dylib with the same entry)
#   ./build.sh softfp   -> build/softfp/dreams.e16    (stock Linux 3.0: armv7-a softfp, glibc <= 2.13; image sp16-app-tc:native)
#   ./build.sh hf       -> build/hf/dreams.e16        (Linux 6.12: armv7-a hard-float, glibc <= 2.39; image sp16-app-hf:local)
# First (Mac, python3 + unifdef): gen/md_core_class.h and gen/md_voice_hv.inc from upstream/app/dsp/dreams.cpp
# (tools/wrap_core.py, tools/make_voice.py), when the sources are newer.
# Flags: the Mutable Dreams CLAP port's (its build.sh): -O3 -ffp-contract=off (no fused multiply-add), NO fast-math
# (its reassociation drifts the sound: the CLAP's null test), -fno-math-errno on ARM, MD_EMBER16_OPT (its NEON banks).
# Gates (ARM): the float ABI, nothing newer than the unit's glibc, no GLIBCXX import, one exported e16_ symbol.
set -e
cd "$(dirname "$0")"
WHAT=${1:-mac}
if [ ! -f gen/md_core_class.h ] || [ upstream/app/dsp/dreams.cpp -nt gen/md_core_class.h ] || [ tools/wrap_core.py -nt gen/md_core_class.h ] \
   || [ tools/make_voice.py -nt gen/md_voice_hv.inc ] || [ gen/md_core_class.h -nt gen/md_voice_hv.inc ]; then
  python3 tools/wrap_core.py upstream/app/dsp/dreams.cpp gen/md_core_class.h
  python3 tools/make_voice.py gen/md_core_class.h gen/md_voice_hv.inc
fi
T=upstream/app/third_party
SRC="dreams_e16.cc $T/elements/dsp/exciter.cc $T/elements/dsp/resonator.cc $T/elements/resources.cc
 $T/plaits/dsp/engine/additive_engine.cc $T/plaits/dsp/engine/fm_engine.cc $T/plaits/dsp/engine/virtual_analog_engine.cc
 $T/plaits/resources.cc $T/rings/dsp/resonator.cc $T/rings/resources.cc $T/stmlib/dsp/units.cc $T/stmlib/utils/random.cc
 screen/dreams_screen.cc"
# the screen's C units (the CLAP port's scene engine; fm1-base's text renderer with Mutable Dreams' fonts)
CSRC="upstream/screen/md_scene.c screen/dreams_text.c"
CFLAGS_S="-O2 -std=gnu99 -fvisibility=hidden -fPIC -w -Iupstream/screen -Iscreen"
DEFS="-DPLAT_HOST -DMD_CLAP_NOTES -DMD_ENGINE_UNION -DMD_ELEMENTS_BODY_UNION -DMD_EMBER16_OPT -DTEST"
INC="-I. -Iscreen -Iupstream/screen -Igen -Iupstream/app/dsp -Iupstream/app -I$T -Iupstream/src -I../../juce/app/engines -I../../lib/dsp"
COMMON="-std=c++17 -O3 -ffp-contract=off -fno-exceptions -fno-rtti -fno-threadsafe-statics -fvisibility=hidden -fvisibility-inlines-hidden -fPIC -w $DEFS $INC"
case "$WHAT" in
mac)
  mkdir -p build/mac
  for f in $CSRC; do cc $CFLAGS_S -c $f -o build/mac/$(basename $f .c).o; done
  c++ $COMMON -dynamiclib -o build/mac/dreams.e16 $SRC build/mac/md_scene.o build/mac/dreams_text.o
  echo "built build/mac/dreams.e16"
  ;;
softfp|hf)
  if [ "$WHAT" = hf ]; then IMG=sp16-app-hf:local T2=arm-linux-gnueabihf FL=hard; else IMG=sp16-app-tc:native T2=arm-linux-gnueabi FL=softfp; fi
  ROOT=$(cd ../.. && pwd)
  docker run --rm -v "$ROOT":/w -w /w/Engines/dreams $IMG sh -c "
set -e
mkdir -p build/$WHAT
for f in $CSRC; do $T2-gcc -march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=$FL $CFLAGS_S -ffunction-sections -fdata-sections -c \$f -o build/$WHAT/\$(basename \$f .c).o; done
$T2-g++ -march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=$FL $COMMON -fno-math-errno -ffunction-sections -fdata-sections \
  -shared -Wl,--gc-sections -Wl,-z,defs -Wl,--version-script=e16.map -static-libstdc++ -static-libgcc -o build/$WHAT/dreams.e16 $(echo $SRC) build/$WHAT/md_scene.o build/$WHAT/dreams_text.o -lm
$T2-strip --strip-unneeded build/$WHAT/dreams.e16
$T2-objdump -T build/$WHAT/dreams.e16 > build/$WHAT/.syms
$T2-readelf -h build/$WHAT/dreams.e16 | grep Flags >> build/$WHAT/.syms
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
  ls -la build/$WHAT/dreams.e16; md5 -q build/$WHAT/dreams.e16 2>/dev/null || md5sum build/$WHAT/dreams.e16
  echo "gate ok ($WHAT)"
  ;;
*) echo "usage: $0 mac|softfp|hf" >&2; exit 1;;
esac
