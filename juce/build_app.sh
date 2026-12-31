#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# Cross-build the JUCE 9 app (HOME) for the SP-16 (armv7-a, softfp, eglibc 2.13 sysroot, static libstdc++/libgcc).
set -e
cd "$(dirname "$0")/.."
./tools/gen_registry.sh                     # [fxapps] one-file FX / app include lists
# [gpu612] SP16_ABI=hf (with SP16_PLAT=mainline only): the Linux 6.12 GPU build. Mesa's open GPU stack for the unit
# (etnaviv, ~/code/third_party/nk-gfx) is hard-float glibc 2.39; one process has one float ABI and one glibc, so this
# build is hard-float against that glibc (image sp16-app-hf:local, tools/docker/sp16-app-hf.Dockerfile), with its own
# objects in build/hf/ and src/gpufb_gbm.c (EGL on GBM / KMS) in place of the Vivante gpufb.c. Default softfp = as before.
SP16_ABI=${SP16_ABI:-softfp}; IMG=sp16-app-tc:native
if [ "$SP16_ABI" = hf ]; then
  [ "${SP16_PLAT:-stock}" = mainline ] || { echo "SP16_ABI=hf needs SP16_PLAT=mainline" >&2; exit 1; }
  IMG=sp16-app-hf:local
  docker image inspect $IMG >/dev/null 2>&1 || docker build -t $IMG -f tools/docker/sp16-app-hf.Dockerfile tools/docker
elif [ "$SP16_ABI" = sf612 ]; then
  # [softfp612] the 6.12 GPU build with the softfp calling convention: same sources and Mesa as hf, its own glibc 2.39
  # runtime (tools/docker/sp16-app-sf612.Dockerfile), objects in build/sf612/. It loads the SP-16's softfp plug-ins.
  [ "${SP16_PLAT:-stock}" = mainline ] || { echo "SP16_ABI=sf612 needs SP16_PLAT=mainline" >&2; exit 1; }
  IMG=sp16-app-sf612:local
  docker image inspect $IMG >/dev/null 2>&1 || docker build -t $IMG -f tools/docker/sp16-app-sf612.Dockerfile tools/docker
elif [ "$SP16_ABI" != softfp ]; then echo "SP16_ABI: softfp, hf or sf612" >&2; exit 1; fi
E16_VERSION="2.0.4+$(git rev-parse --short HEAD 2>/dev/null || echo dev)"      # [protect] also shown on UTILITY > SYSTEM > APPS > ABOUT
mkdir -p build && python3 -I tools/gen_appinfo.py build/appinfo.c "$E16_VERSION"   # [bootmenu]
docker run --rm -e E16_VERSION="$E16_VERSION" -e EXTRA_DEFS="${EXTRA_DEFS:-}" -e SP16_PLAT="${SP16_PLAT:-stock}" -e SP16_ABI="$SP16_ABI" -v "$PWD":/w -v "$HOME/code/juce-9/modules":/juce:ro -v "$HOME/code/freetype-2.13.3":/ftsrc:ro -v "$HOME/code/ableton-link":/link:ro $IMG sh -c '
set -e
# [gpu612] T = target triplet, FL = float ABI, B = object / output folder, ZA = static zlib
T=arm-linux-gnueabi FL=softfp B=/w/build ZA=/sysroot/usr/lib/arm-linux-gnueabi/libz.a ABIDEFS=
if [ "$SP16_ABI" = hf ]; then T=arm-linux-gnueabihf FL=hard B=/w/build/hf ZA=/usr/lib/arm-linux-gnueabihf/libz.a ABIDEFS=-DSP16_GPU_GBM=1; fi
if [ "$SP16_ABI" = sf612 ]; then B=/w/build/sf612 ZA=/opt/sf612/sysroot/usr/lib/libz.a ABIDEFS=-DSP16_GPU_GBM=1; fi
CXX=$T-g++
# FreeType 2.13.3, static, nothing optional (the unit FreeType is too old for JUCE 9)
if [ ! -f $B/ft/lib/libfreetype.a ]; then
  mkdir -p $B/ft-build && cd $B/ft-build
  cmake -G Ninja /ftsrc -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=arm -DCMAKE_C_COMPILER=$T-gcc \
    -DCMAKE_C_FLAGS="-march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=$FL -fPIC -O2" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DCMAKE_INSTALL_PREFIX=$B/ft \
    -DFT_DISABLE_ZLIB=ON -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON > /dev/null
  ninja > /dev/null && ninja install > /dev/null
fi
F="-march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=$FL -O2 -std=c++17 -fPIC -ffunction-sections -fdata-sections \
   -I/juce -I/w/juce/linkfix -I/link/include -I/link/modules/asio-standalone/asio/include -DLINK_PLATFORM_LINUX=1 -I/w/juce/spike -I/w/src -I$B/ft/include/freetype2 \
   -DNDEBUG=1 -DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DJUCE_STANDALONE_APPLICATION=1 \
   -DJUCE_USE_CURL=0 -DJUCE_WEB_BROWSER=0 -DJUCE_USE_XCURSOR=0 -DJUCE_USE_XINERAMA=0 -DJUCE_USE_XINPUT=0 \
   -DJUCE_USE_FONTCONFIG=0 -DJUCE_JACK=0 -DJUCE_USE_XSHM=1 -DJUCE_USE_XRANDR=1 -DJUCE_USE_XRENDER=1 \
   -DJUCE_MODULE_AVAILABLE_juce_core=1 -DJUCE_MODULE_AVAILABLE_juce_events=1 -DJUCE_MODULE_AVAILABLE_juce_graphics=1 \
   -DJUCE_MODULE_AVAILABLE_juce_gui_basics=1 -DJUCE_MODULE_AVAILABLE_juce_data_structures=1 -DJUCE_MODULE_AVAILABLE_juce_audio_basics=1 -DJUCE_MODULE_AVAILABLE_juce_audio_formats=1 -DJUCE_USE_MP3AUDIOFORMAT=1 -DJUCE_USE_FLAC=1 -DJUCE_USE_OGGVORBIS=0 -DJUCE_USE_OPUS=0 -DJUCE_USE_LAME_AUDIO_FORMAT=0 -DJUCE_USE_WINDOWS_MEDIA_FORMAT=0"
mkdir -p $B/juce && cd $B/juce
# [integrate] the objects below are reused while newer than their source: a change of $F (e.g. JUCE_USE_FLAC 0 -> 1)
# must rebuild them, or the old objects link silently without it
echo "$F" > /tmp/juce_flags.txt
if ! cmp -s /tmp/juce_flags.txt flags.txt; then echo "JUCE flags changed: rebuilding the JUCE objects"; rm -f juce_*.o; cp /tmp/juce_flags.txt flags.txt; fi
CC=$T-gcc
FC=$(echo "$F" | sed "s/-std=c++17/-std=gnu11/")
for m in juce_core juce_events juce_data_structures juce_graphics juce_gui_basics juce_audio_basics juce_audio_formats; do
  for src in /juce/$m/*.cpp /juce/$m/*.c; do
    [ -f "$src" ] || continue
    case "$src" in *avx2*|*sse41*|*ogg*|*opus*) continue;; esac      # [integrate] FLAC + MP3 read (flac_1/2.c compiled), no Ogg / Opus
    o=$(basename "$src" | sed "s/\.[a-z]*$/.o/")
    [ -f "$o" -a "$o" -nt "$src" ] && continue
    echo "compile $(basename $src)"
    case "$src" in *.c) $CC $FC -c "$src" -o "$o";; *) $CXX $F -c "$src" -o "$o";; esac
  done
done
# [plat] SP16_PLAT=stock (default) | mainline: the hardware backend of src/plat/ (app sources only, not $F: the JUCE objects
# do not depend on it)
echo "--- hardware backend (src/plat/): $SP16_PLAT"
# [emureels] emux (emulator screen copy), [abcapture] abtap (A/B capture tap), [system] touchcal, [sampling] sampling, [trackmenu] trackmenu mixer tracksetting, [sequencer] tmseq, [project] project browse, [midi] midi_out, [voice] voicepage, [fxframe] fxpage, [fxanim] fxanim, [tracktypes] miditrack, [song] arranger songpages, [pretest] threads frametime, [gpu] gles gpufb text (GPU GRAPHICS), [chop] chop
# [ember16-612] app objects are rebuilt every run anyway: clear them first, so a mainline-only object never reaches a
# stock link (or the other way round); midi_raw = the 6.12 raw MIDI path (empty on stock)
rm -f app_*.o
GPUFB=gpufb; if [ "$SP16_ABI" = hf -o "$SP16_ABI" = sf612 ]; then GPUFB=gpufb_gbm; fi                  # [gpu612] EGL on GBM / KMS (Mesa) instead of Vivante fb
for c in skin png home utility project browse panel audio threads frametime midi_in midi_out midi_raw trackmenu fxanim mixer tracksetting tmseq voicepage fxpage pbdetail touchcal sampling miditrack arranger songpages gles gfx $GPUFB text wavelook chop abtap emux; do $CC $FC $EXTRA_DEFS $ABIDEFS -DSP16_PLAT=$SP16_PLAT -std=gnu99 -Wall -c /w/src/$c.c -o app_$c.o; done
if [ "$SP16_PLAT" = mainline ]; then                     # [ember16-612] the 6.12 panel module (spidev); [hwpins] + the touch strip (AD7147)
  for c in panel_spidev panel_spidev_core strip_spidev strip_spidev_core; do $CC $FC $EXTRA_DEFS $ABIDEFS -DSP16_PLAT=$SP16_PLAT -std=gnu99 -Wall -c /w/src/plat/$c.c -o app_$c.o; done
fi
# [driftread] The DriftOS project reader + exporter (lib/driftos) and ours around it: C++20, so only with the 6.12 toolchain. Kept
# while newer than every source
if [ "$SP16_ABI" = sf612 ]; then
  EXTRA_DEFS="$EXTRA_DEFS -DSP16_DRIFTREAD=1"; mkdir -p $B/drift
  DF="-march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=$FL -Os -std=c++20 -fPIC -ffunction-sections -fdata-sections -DNDEBUG=1 -I/w/lib/driftos -I/w/lib"
  if [ ! -f $B/drift/done ] || [ -n "$(find /w/lib/driftos /w/lib/driftread -newer $B/drift/done -type f | head -1)" ]; then
    echo "compile lib/driftos, lib/driftread"; rm -f $B/drift/*
    (cd /w/lib && find driftos driftread -name "*.cpp") | sort | xargs -P 6 -I {} sh -c "$CXX $DF -c /w/lib/{} -o $B/drift/\$(echo {} | tr / _).o || exit 255"
    touch $B/drift/done
  fi
  cp $B/drift/*.o .; for o in driftos_*.o driftread_*.o; do mv $o app_$o; done
fi
$CC $FC -c /w/build/appinfo.c -o app_appinfo.o                       # [bootmenu] the boot menu app-info note
$CXX $F $EXTRA_DEFS $ABIDEFS -DSP16_PLAT=$SP16_PLAT "-DE16_VERSION=\"$E16_VERSION\"" -Wall -c /w/juce/app/Main.cpp -o app_main.o
# [ember16-612] mainline: its own name, and an RPATH to the glibc runtime packed beside it (tools/package_612.sh)
OUT=/w/build/sp16-juce-app; LDX=""
if [ "$SP16_PLAT" = mainline ]; then OUT=/w/build/sp16-juce-app-612; LDX="-Wl,-rpath,\$ORIGIN/../lib -Wl,--disable-new-dtags"; fi
[ "$SP16_ABI" = hf ] && OUT=/w/build/sp16-juce-app-612hf                  # [gpu612] glibc 2.39 hard-float
[ "$SP16_ABI" = sf612 ] && OUT=/w/build/sp16-juce-app-612sf               # [softfp612] glibc 2.39 softfp
$CXX -march=armv7-a -mfloat-abi=$FL -o $OUT app_*.o juce_*.o $LDX \
   -static-libstdc++ -static-libgcc -Wl,--wrap=dlsym -Wl,--gc-sections -Wl,--as-needed $B/ft/lib/libfreetype.a $ZA -lasound -lpthread -ldl -lrt -lm
cp $OUT $OUT.sym; $T-strip $OUT
echo "--- glibc versions used:"; $T-objdump -T $OUT | grep -o "GLIBC_[0-9.]*" | sort -u -V | tr "\n" " "; echo
echo "--- GLIBCXX imports: $($T-objdump -T $OUT | grep -c GLIBCXX || true)"
echo "--- NEEDED:"; $T-readelf -d $OUT | grep NEEDED
ls -la $OUT
'

# gate: nothing newer than the unit's glibc 2.13, no shared libstdc++
BIN=build/sp16-juce-app; [ "${SP16_PLAT:-stock}" = mainline ] && BIN=build/sp16-juce-app-612   # [ember16-612]
if [ "$SP16_ABI" = hf ]; then                    # [gpu612] gate: nothing newer than the glibc 2.39 packed beside it
  BIN=build/sp16-juce-app-612hf
  docker run --rm -v "$PWD":/w $IMG sh -c "arm-linux-gnueabihf-objdump -T /w/$BIN; arm-linux-gnueabihf-readelf -h /w/$BIN | grep Flags" > build/.syms
  grep -q "hard-float" build/.syms || { echo "GATE FAILED: not a hard-float binary"; exit 1; }
  if grep -qE "GLIBC_2\.(39\.|[4-9][0-9])|GLIBCXX" build/.syms; then echo "GATE FAILED: symbols newer than glibc 2.39"; exit 1; fi
elif [ "$SP16_ABI" = sf612 ]; then               # [softfp612] gate: softfp, nothing newer than its glibc 2.39
  BIN=build/sp16-juce-app-612sf
  docker run --rm -v "$PWD":/w $IMG sh -c "arm-linux-gnueabi-objdump -T /w/$BIN; arm-linux-gnueabi-readelf -h /w/$BIN | grep Flags; arm-linux-gnueabi-readelf -A /w/$BIN | grep VFP_args || true" > build/.syms
  if grep -qE "hard-float|VFP_args" build/.syms; then echo "GATE FAILED: not a softfp binary"; exit 1; fi
  if grep -qE "GLIBC_2\.(39\.|[4-9][0-9])|GLIBCXX" build/.syms; then echo "GATE FAILED: symbols newer than glibc 2.39"; exit 1; fi
else
docker run --rm -v "$PWD":/w sp16-app-tc:native sh -c "arm-linux-gnueabi-objdump -T /w/$BIN" > build/.syms
if grep -qE "GLIBC_2\.(1[4-9]|[2-9][0-9])|GLIBCXX" build/.syms; then echo "GATE FAILED: symbols newer than the unit"; exit 1; fi
fi
HFARG=; [ "$SP16_ABI" = hf ] && HFARG=--hf                                    # [gpu612]
python3 -I tools/check_appinfo.py $BIN $HFARG || { echo "GATE FAILED: boot menu app-info note"; exit 1; }   # [bootmenu]
echo "gate ok"
