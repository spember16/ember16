#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# Cross-build the JUCE 9 spike for the SP-16 (armv7-a, softfp, eglibc 2.13 sysroot, static libstdc++/libgcc).
set -e
cd "$(dirname "$0")/.."
docker run --rm -v "$PWD":/w -v "$HOME/code/juce-9/modules":/juce:ro -v "$HOME/code/freetype-2.13.3":/ftsrc:ro sp16-app-tc:native sh -c '
set -e
CXX=arm-linux-gnueabi-g++
# FreeType 2.13.3, static, nothing optional (the unit FreeType is too old for JUCE 9)
if [ ! -f /w/build/ft/lib/libfreetype.a ]; then
  mkdir -p /w/build/ft-build && cd /w/build/ft-build
  cmake -G Ninja /ftsrc -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=arm -DCMAKE_C_COMPILER=arm-linux-gnueabi-gcc \
    -DCMAKE_C_FLAGS="-march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=softfp -fPIC -O2" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DCMAKE_INSTALL_PREFIX=/w/build/ft \
    -DFT_DISABLE_ZLIB=ON -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON > /dev/null
  ninja > /dev/null && ninja install > /dev/null
fi
F="-march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=softfp -O2 -std=c++17 -fPIC \
   -I/juce -I/w/juce/spike -I/w/build/ft/include/freetype2 \
   -DNDEBUG=1 -DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DJUCE_STANDALONE_APPLICATION=1 \
   -DJUCE_USE_CURL=0 -DJUCE_WEB_BROWSER=0 -DJUCE_USE_XCURSOR=0 -DJUCE_USE_XINERAMA=0 -DJUCE_USE_XINPUT=0 \
   -DJUCE_USE_FONTCONFIG=0 -DJUCE_JACK=0 -DJUCE_USE_XSHM=1 -DJUCE_USE_XRANDR=1 -DJUCE_USE_XRENDER=1 \
   -DJUCE_MODULE_AVAILABLE_juce_core=1 -DJUCE_MODULE_AVAILABLE_juce_events=1 -DJUCE_MODULE_AVAILABLE_juce_graphics=1 \
   -DJUCE_MODULE_AVAILABLE_juce_gui_basics=1 -DJUCE_MODULE_AVAILABLE_juce_data_structures=1"
mkdir -p /w/build/juce && cd /w/build/juce
CC=arm-linux-gnueabi-gcc
FC=$(echo "$F" | sed "s/-std=c++17/-std=gnu11/")
for m in juce_core juce_events juce_data_structures juce_graphics juce_gui_basics; do
  for src in /juce/$m/*.cpp /juce/$m/*.c; do
    [ -f "$src" ] || continue
    case "$src" in *avx2*|*sse41*) continue;; esac
    o=$(basename "$src" | sed "s/\.[a-z]*$/.o/")
    [ -f "$o" -a "$o" -nt "$src" ] && continue
    echo "compile $(basename $src)"
    case "$src" in *.c) $CC $FC -c "$src" -o "$o";; *) $CXX $F -c "$src" -o "$o";; esac
  done
done
$CXX $F -c /w/juce/spike/Main.cpp -o spike_main.o
$CXX $F -c /w/juce/spike/futex_shim.cpp -o futex_shim.o
$CXX -march=armv7-a -mfloat-abi=softfp -o /w/build/sp16-juce-spike spike_main.o futex_shim.o juce_*.o \
   -static-libstdc++ -static-libgcc -Wl,--as-needed /w/build/ft/lib/libfreetype.a -lasound -lpthread -ldl -lrt -lm -rdynamic
arm-linux-gnueabi-strip /w/build/sp16-juce-spike
echo "--- glibc versions used:"; arm-linux-gnueabi-objdump -T /w/build/sp16-juce-spike | grep -o "GLIBC_[0-9.]*" | sort -u -V | tr "\n" " "; echo
echo "--- GLIBCXX imports: $(arm-linux-gnueabi-objdump -T /w/build/sp16-juce-spike | grep -c GLIBCXX || true)"
echo "--- NEEDED:"; arm-linux-gnueabi-readelf -d /w/build/sp16-juce-spike | grep NEEDED
ls -la /w/build/sp16-juce-spike
'
