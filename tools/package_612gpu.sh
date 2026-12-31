#!/bin/sh
# [gpu612] The Linux 6.12 GPU app folder of EMBER16: the hard-float build (SP16_PLAT=mainline SP16_ABI=hf) with Mesa's
# open GPU stack (etnaviv + GBM + EGL + GLES 2) packed beside it. Ready to copy to the session folder's apps/ on the
# eMMC or a stick (FAT: no symlinks, exec bits not needed):
#   apps/sp16app612gpu/app.ini         kernel=6.12, exe=run.sh, data=sp16app-data (the same data folder as sp16app612)
#   apps/sp16app612gpu/run.sh          the glibc 2.39 loader linked where the program looks for it (RAM root), env, start
#   apps/sp16app612gpu/bin/sp16-juce-app   hard-float glibc 2.39 build; interpreter /lib/ld-linux-armhf.so.3, RPATH $ORIGIN/../lib
#   apps/sp16app612gpu/lib/            glibc 2.39 + libstdc++ / libgcc_s / zlib + Mesa 26.2.8 (libEGL, libGLESv2, libgbm,
#                                      libgallium) + libdrm, all from the sp16-gfx package (MESA_TAR); alsa-lib 1.2.11
#   apps/sp16app612gpu/lib/gbm/dri_gbm.so   GBM's back end (run.sh: GBM_BACKENDS_PATH)
#   apps/sp16app612gpu/share/alsa/     alsa.conf
#   apps/sp16app612gpu/LICENSES/, VERSIONS.txt   the sp16-gfx licence texts + versions, alsa-lib added
# The GPU is used when EGL / GBM come up (GPU GRAPHICS AUTO probe, or ON); else the CPU path as sp16app612.
# SP16_GPU=0 in the environment forces the CPU path, SP16_GPU=1 the GPU without the probe.
# usage: tools/package_612gpu.sh [OUT_DIR]   (default build/pkg612gpu; builds the binary first unless NOBUILD=1)
#        MESA_TAR=... (default ~/code/third_party/nk-gfx/out/sp16-gfx-26.2.8.tar)
set -e
cd "$(dirname "$0")/.."
OUT=${1:-build/pkg612gpu}
ID=${APP_ID:-sp16app612gpu}                     # [assetspack] APP_ID=sp16app612main etc.
MESA_TAR=${MESA_TAR:-$HOME/code/third_party/nk-gfx/out/sp16-gfx-26.2.8.tar}
IMG=sp16-app-hf:local
[ -f "$MESA_TAR" ] || { echo "no Mesa package $MESA_TAR (~/code/third_party/nk-gfx: ./build.sh)" >&2; exit 1; }
if [ -f "$MESA_TAR.sha256" ]; then
  want=$(cut -d' ' -f1 < "$MESA_TAR.sha256"); have=$(shasum -a 256 "$MESA_TAR" | cut -d' ' -f1)
  [ "$want" = "$have" ] || { echo "Mesa package sha256 mismatch: $have != $want" >&2; exit 1; }
fi
[ "${NOBUILD:-0}" = 1 ] || SP16_PLAT=mainline SP16_ABI=hf ./juce/build_app.sh
BIN=build/sp16-juce-app-612hf
[ -f "$BIN" ] || { echo "no $BIN (SP16_PLAT=mainline SP16_ABI=hf ./juce/build_app.sh)" >&2; exit 1; }
A=$OUT/apps/$ID
rm -rf "$A"; mkdir -p "$A/bin" "$A/lib" "$A/share/alsa"
cp "$BIN" "$A/bin/sp16-juce-app"
[ "${ENGINES-x}" = "" ] || tools/package_engines.sh "$A" hf ${ENGINES:-}   # [instruments] $A/Engines/<name>/ (hf builds)
T=$(mktemp -d "${TMPDIR:-/tmp}/gfx.XXXXXX")
tar -xf "$MESA_TAR" -C "$T"
G=$T/gfx
[ -f "$G/lib/libEGL.so.1" ] && [ -f "$G/lib/gbm/dri_gbm.so" ] || { echo "unexpected Mesa package layout" >&2; rm -rf "$T"; exit 1; }
cp -R "$G/lib/." "$A/lib/"                      # regular files only (the package has no links)
cp -R "$G/LICENSES" "$A/LICENSES"
cp "$G/VERSIONS.txt" "$A/VERSIONS.txt"
rm -rf "$T"
# alsa-lib + alsa.conf from the image (Ubuntu 24.04 armhf, same release as the Mesa package's glibc); check every NEEDED
docker run --rm -v "$PWD/$A":/o $IMG sh -c '
set -e
cp -L /usr/lib/arm-linux-gnueabihf/libasound.so.2 /o/lib/libasound.so.2
cp -L /usr/share/alsa/alsa.conf /o/share/alsa/alsa.conf
cp -L /usr/share/doc/libasound2t64/copyright /o/LICENSES/alsa-lib-copyright
echo "alsa-lib  $(dpkg-query -W -f "\${Version}" libasound2t64:armhf)  Ubuntu 24.04 armhf libasound2t64 (LGPL-2.1, LICENSES/LGPL-2.1)" >> /o/VERSIONS.txt
glibc=$(dpkg-query -W -f "\${Version}" libc6:armhf)
grep -q "libc6 $glibc" /o/VERSIONS.txt || { echo "glibc of the image ($glibc) is not the Mesa package one:"; grep glibc /o/VERSIONS.txt; exit 1; }
arm-linux-gnueabihf-readelf -d /o/bin/sp16-juce-app | grep -E "NEEDED|RPATH|RUNPATH"
arm-linux-gnueabihf-readelf -l /o/bin/sp16-juce-app | grep -o "interpreter: [^]]*"
m=$(for f in /o/bin/sp16-juce-app /o/lib/*.so* /o/lib/gbm/*.so; do arm-linux-gnueabihf-readelf -d $f | sed -n "s/.*NEEDED.*\[\(.*\)\]/\1/p"; done | sort -u | while read n; do [ -f /o/lib/$n ] || echo "$n"; done)
[ -z "$m" ] || { echo "MISSING dependency: $m"; exit 1; }
echo "every NEEDED library is in lib/"
'
tools/package_assets.sh "$A"                      # [assetspack] own_assets/ + LICENSES/ (the app looks in BOOTMENU_APP_DIR)
echo "app       $(python3 -I tools/check_appinfo.py "$BIN" --hf | sed -n "s/.* version '\([^']*\)'.*/\1/p")  EMBER16 hard-float glibc 2.39 build (SP16_ABI=hf), AGPL-3.0" >> "$A/VERSIONS.txt"
cat > "$A/run.sh" <<'EOF'
#!/bin/sh
# EMBER16 on Linux 6.12 with the GPU (Mesa etnaviv): started by the 6.12 init (boot contract 6.4) with HOME = the data
# folder. The program is a hard-float glibc 2.39 binary; the initramfs has no glibc, so the loader comes from lib/ here,
# linked to /lib/ld-linux-armhf.so.3 (the program's interpreter; RAM root, gone at the next restart). The program finds
# lib/ by its RPATH ($ORIGIN/../lib), Mesa's libraries the same way; no LD_LIBRARY_PATH, so BusyBox commands it runs
# are not affected. Mesa: GBM's back end from lib/gbm, the shader cache in RAM (never on the FAT data folder).
# SP16_GPU=0 forces the CPU drawing, SP16_GPU=1 the GPU without the AUTO probe.
D=$(cd "$(dirname "$0")" && pwd)
[ -f "$D/stick_setup.sh" ] && . "$D/stick_setup.sh"      # [sharedmenu] settings of an older version, what starts by itself
LD="$D/lib/ld-linux-armhf.so.3"
if ! "$LD" --help >/dev/null 2>&1; then           # a noexec mount: run from a copy in RAM
  T=/tmp/sp16app612gpu
  if [ "$D" != "$T" ]; then
    echo "run.sh: cannot exec from $D (noexec?), copying to $T" >&2
    rm -rf "$T" && mkdir -p "$T" && cp -r "$D/." "$T/" && chmod 0755 "$T/lib/ld-linux-armhf.so.3" "$T/bin/sp16-juce-app" "$T/run.sh"
    exec sh "$T/run.sh" "$@"
  fi
  echo "run.sh: cannot exec $LD" >&2; exit 126
fi
export ALSA_CONFIG_PATH="$D/share/alsa/alsa.conf"
export GBM_BACKENDS_PATH="$D/lib/gbm"
export MESA_SHADER_CACHE_DIR="${MESA_SHADER_CACHE_DIR:-/tmp/mesa-shader-cache}"
L=/lib/ld-linux-armhf.so.3
if [ ! -e "$L" ] || [ -L "$L" ]; then mkdir -p /lib 2>/dev/null; ln -sfn "$LD" "$L" 2>/dev/null; fi
if [ "$(readlink "$L" 2>/dev/null)" = "$LD" ]; then
    exec "$D/bin/sp16-juce-app" "$@"
fi
# without the link /proc/self/exe is the loader: the GPU AUTO probe (a re-exec of the program) then fails -> CPU path
echo "run.sh: $L is not ours: starting through the loader directly" >&2
exec "$LD" --library-path "$D/lib" "$D/bin/sp16-juce-app" "$@"
EOF
chmod 0755 "$A/run.sh" "$A/bin/sp16-juce-app" "$A/lib/ld-linux-armhf.so.3"
VERSION=$(python3 -I tools/check_appinfo.py "$BIN" --hf | sed -n "s/.* version '\([^']*\)'.*/\1/p")
SPLASH=${SPLASH:-build/e16splash.bmp}
{
  echo "name=EMBER16 (Linux 6.12, GPU)"
  echo "description=EMBER16 on the new kernel: test build (GPU drawing with Mesa etnaviv, CPU fallback)"
  [ -n "$VERSION" ] && echo "version=$VERSION"
  echo "exe=run.sh"
  echo "kernel=6.12"
  echo "data=sp16app-data"
  echo "needs=audio,panel,display,midi-din,filter"
} > "$A/app.ini"
if [ -f "$SPLASH" ]; then cp "$SPLASH" "$A/splash.bmp"; echo "splash=splash.bmp" >> "$A/app.ini"; else echo "no splash ($SPLASH): app.ini without splash=" >&2; fi
# FAT checks: no links, no names that differ only in case
if find "$A" -type l | grep -q .; then echo "FAT: links in the package" >&2; exit 1; fi
if [ -n "$(find "$A" | tr 'A-Z' 'a-z' | sort | uniq -d)" ]; then echo "FAT: names that differ only in case" >&2; exit 1; fi
TAR=$OUT/$ID-${VERSION:-dev}.tar
(cd "$OUT" && COPYFILE_DISABLE=1 tar --no-xattrs --no-mac-metadata -cf "$(basename "$TAR")" apps)
shasum -a 256 "$TAR" | tee "$TAR.sha256"
echo "--- $A ($(du -sk "$A" | cut -f1) KB)"; (cd "$A" && find . -type f | sort | xargs ls -la | awk '{print $5, $9}')
cat "$A/app.ini"
