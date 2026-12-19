#!/bin/sh
# Builds djscap for the unit: ARM armel (soft-float calling convention), linked against glibc 2.13 or older, as the
# unit's 3.0.101 userland needs (a static modern glibc refuses kernels older than 3.2). Any such cross compiler works;
# No _FORTIFY_SOURCE: it turns open() into __open_2 (GLIBC_2.7), which the emulator's shim does not interpose.
# this script uses EMBER16's toolchain image (toolchain/Dockerfile.native) when it is there, else a local armel GCC
# with a warning.
# Output: tools/djs_capture/kit/ = apps/djscap/{djscap,djs_capture.sh,app.ini}, bootmenu.conf, djs_capture.conf - copy
# the contents of kit/ to the stick's root, next to the boot menu's autoexec.bin.
set -e
cd "$(dirname "$0")"
mkdir -p kit/apps/djscap
cp djs_capture.sh app.ini kit/apps/djscap/
printf 'timeout=0\n' > kit/bootmenu.conf                     # the menu waits for a choice: the kit never starts twice
printf 'panel_seconds=150\npanel_setup=0\naudio=0\n' > kit/djs_capture.conf
FLAGS="-std=gnu99 -O2 -Wall -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -march=armv7-a -mfloat-abi=softfp -mfpu=vfpv3"
if docker image inspect sp16-app-tc:native >/dev/null 2>&1; then     # EMBER16's toolchain (toolchain/Dockerfile.native)
  docker run --rm -v "$PWD":/w sp16-app-tc:native sh -c \
    "cd /w && arm-linux-gnueabi-gcc $FLAGS -o kit/apps/djscap/djscap djscap.c -lrt && arm-linux-gnueabi-strip kit/apps/djscap/djscap && arm-linux-gnueabi-objdump -T kit/apps/djscap/djscap | grep -o 'GLIBC_[0-9.]*' | sort -u -V | tail -1"
elif docker image inspect sp16-juce-gcc46:latest >/dev/null 2>&1; then
  docker run --platform linux/amd64 --rm -v "$PWD":/w sp16-juce-gcc46:latest sh -c \
    "cd /w && arm-linux-gnueabi-gcc-4.6 $FLAGS -o kit/apps/djscap/djscap djscap.c -lrt && arm-linux-gnueabi-strip kit/apps/djscap/djscap && arm-linux-gnueabi-objdump -T kit/apps/djscap/djscap | grep -o 'GLIBC_[0-9.]*' | sort -u -V | tail -1" \
    2>&1 | grep -v "WARNING: The requested image"
elif command -v arm-linux-gnueabi-gcc >/dev/null 2>&1; then
  echo "note: a current Debian/Ubuntu armel GCC links against a new glibc; check the GLIBC_ version printed below is <= 2.13"
  arm-linux-gnueabi-gcc $FLAGS -o kit/apps/djscap/djscap djscap.c -lrt
  arm-linux-gnueabi-objdump -T kit/apps/djscap/djscap | grep -o 'GLIBC_[0-9.]*' | sort -u -V | tail -1
else
  echo "no armel cross compiler found (sp16-juce-gcc46 image or arm-linux-gnueabi-gcc)" >&2; exit 1
fi
file kit/apps/djscap/djscap 2>/dev/null || true
