#!/bin/sh
# Ember16 boot: cross-build the menu program for the SP-16 (armv7-a softfp, the app's toolchain image), plus the Mac
# test build. usage: boot/build.sh   -> build/ember16boot (unit), build/ember16boot_host (Mac)
set -e
cd "$(dirname "$0")/.."
FT="-I/opt/homebrew/include/freetype2"
cc -O2 -Wall -Wno-unused-variable -Wno-unused-function -DE16_HOST $FT -o build/ember16boot_host boot/ember16boot.c src/gfx.c src/png.c src/text.c -L/opt/homebrew/lib -lfreetype -lz
[ -f build/ft/lib/libfreetype.a ] || { echo "build the app once first (juce/build_app.sh builds FreeType)"; exit 1; }
docker run --rm -v "$PWD":/w sp16-app-tc:native sh -c '
set -e
cd /w
CC=arm-linux-gnueabi-gcc
F="-march=armv7-a -mtune=cortex-a9 -mfpu=neon -mfloat-abi=softfp -O2 -std=gnu11 -Wall -Wno-unused-function -I/w/src -I/w/build/ft/include/freetype2"
$CC $F -o build/ember16boot boot/ember16boot.c src/gfx.c src/png.c src/text.c src/panel.c src/threads.c src/gpufb.c src/gles.c src/skin.c \
    /w/build/ft/lib/libfreetype.a /sysroot/usr/lib/arm-linux-gnueabi/libz.a -lpthread -ldl -lrt -lm
arm-linux-gnueabi-strip build/ember16boot
echo "glibc: $(arm-linux-gnueabi-objdump -T build/ember16boot | grep -o "GLIBC_[0-9.]*" | sort -u -V | tr "\n" " ")"
'
ls -la build/ember16boot build/ember16boot_host
