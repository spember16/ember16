#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# [menu612] Ember16 boot: the menu for Linux 6.12 (docs/BOOT_612_MENU.md). The same boot/ember16boot.c as the stock
# menu, built with the 6.12 hardware backend (SP16_PLAT=mainline: panel over spidev, CPU drawing to fb0) and E16_612,
# hard-float and STATIC (the 6.12 RAM root has no glibc; nothing to pack beside it). No GPU code.
#   usage: boot/build612.sh           -> build/ember16boot-612
# Toolchain: the hf image of the 6.12 app (sp16-app-hf:local, tools/docker/sp16-app-hf.Dockerfile). FreeType is built
# once into build/hf/ft (as juce/build_app.sh does for SP16_ABI=hf).
set -e
cd "$(dirname "$0")/.."
IMG=sp16-app-hf:local
docker image inspect $IMG >/dev/null 2>&1 || docker build -t $IMG -f tools/docker/sp16-app-hf.Dockerfile tools/docker
mkdir -p build
docker run --rm -e E16_INTERNAL_START -v "$PWD":/w -v "$HOME/code/freetype-2.13.3":/ftsrc:ro $IMG sh -c '
set -e
T=arm-linux-gnueabihf B=/w/build/hf
if [ ! -f $B/ft/lib/libfreetype.a ]; then
  mkdir -p $B/ft-build && cd $B/ft-build
  cmake -G Ninja /ftsrc -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=arm -DCMAKE_C_COMPILER=$T-gcc \
    -DCMAKE_C_FLAGS="-march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=hard -fPIC -O2" \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DCMAKE_INSTALL_PREFIX=$B/ft \
    -DFT_DISABLE_ZLIB=ON -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON > /dev/null
  ninja > /dev/null && ninja install > /dev/null
fi
cd /w
# as in boot/build.sh: the internal start is offered only with E16_INTERNAL_START=1
[ "${E16_INTERNAL_START:-0}" = 1 ] && NOUPD= || NOUPD=-DE16_NO_UPD
F="$NOUPD -march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=hard -O2 -std=gnu11 -Wall -Wno-unused-function -DE16_612 -DSP16_PLAT=mainline -I/w/src -I$B/ft/include/freetype2"
$T-gcc $F -static -o build/ember16boot-612 boot/ember16boot.c boot/e16install.c boot/e16upd.c src/gfx.c src/png.c src/text.c \
    src/panel.c src/threads.c src/plat/panel_spidev.c src/plat/panel_spidev_core.c src/plat/strip_spidev.c src/plat/strip_spidev_core.c \
    $B/ft/lib/libfreetype.a /usr/lib/arm-linux-gnueabihf/libz.a -lpthread -lm
$T-strip build/ember16boot-612
$T-readelf -h build/ember16boot-612 | grep -E "Flags|Machine"
if $T-readelf -l build/ember16boot-612 | grep -q "interpreter"; then echo "not static" >&2; exit 1; fi
echo "static: no interpreter, no NEEDED"
'
ls -la build/ember16boot-612
