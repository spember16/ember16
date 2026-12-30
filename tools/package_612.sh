#!/bin/sh
# [ember16-612] The Linux 6.12 app folder of EMBER16 (stage B4 of docs/PORT_6_12_PLAN.md), ready to copy to the
# session folder's apps/ on the eMMC (or a stick):
#   apps/sp16app612/app.ini          kernel=6.12, exe=run.sh, data=sp16app-data (EMBER16's own data folder)
#   apps/sp16app612/run.sh           puts glibc's loader where the program looks for it (RAM only), then runs it
#   apps/sp16app612/bin/sp16-juce-app   SP16_PLAT=mainline build (softfp, eglibc 2.13 ABI; RPATH $ORIGIN/../lib)
#   apps/sp16app612/lib/             the glibc 2.13 runtime + alsa-lib from the toolchain's Debian wheezy sysroot
#                                    (LGPL; the 6.12 initramfs is musl/BusyBox and has no glibc)
#   apps/sp16app612/share/alsa/      alsa.conf (alsa-lib needs it even for hw:CARD,DEV names)
#   apps/sp16app612/splash.bmp       800x480 24-bit (optional: SPLASH=<file>, default build/e16splash.bmp)
# No Pioneer file is ever packed: EMBER16's own skin is own_assets/ (tools/package_assets.sh); the stock skin pictures and font come from the unit itself (stock EMBER16 copies them into
# its data folder: juce/app/UnitMirror.h).
# usage: tools/package_612.sh [OUT_DIR]   (default build/pkg612; builds the binary first unless NOBUILD=1)
set -e
cd "$(dirname "$0")/.."
OUT=${1:-build/pkg612}
ID=${APP_ID:-sp16app612}                        # [assetspack] another folder name: APP_ID=...
[ "${NOBUILD:-0}" = 1 ] || SP16_PLAT=mainline ./juce/build_app.sh
BIN=build/sp16-juce-app-612
[ -f "$BIN" ] || { echo "no $BIN (SP16_PLAT=mainline ./juce/build_app.sh)" >&2; exit 1; }
A=$OUT/apps/$ID
rm -rf "$A"; mkdir -p "$A/bin" "$A/lib" "$A/share/alsa"
cp "$BIN" "$A/bin/sp16-juce-app"
[ "${ENGINES-x}" = "" ] || tools/package_engines.sh "$A" softfp ${ENGINES:-}   # [instruments] $A/Engines/<name>/ (softfp builds)
# glibc + alsa-lib from the sysroot, dereferenced (FAT has no symlinks), under their SONAMEs
docker run --rm -v "$PWD/$A":/o sp16-app-tc:native sh -c '
set -e
L=/sysroot/lib/arm-linux-gnueabi U=/sysroot/usr/lib/arm-linux-gnueabi
for f in ld-linux.so.3 libc.so.6 libpthread.so.0 libdl.so.2 librt.so.1 libm.so.6 libgcc_s.so.1 libnss_files.so.2 libnss_dns.so.2 libresolv.so.2; do
  cp -L $L/$f /o/lib/$f
done
cp -L $U/libasound.so.2 /o/lib/libasound.so.2
cp -L /sysroot/usr/share/alsa/alsa.conf /o/share/alsa/alsa.conf
arm-linux-gnueabi-readelf -d /o/bin/sp16-juce-app | grep -E "NEEDED|RPATH|RUNPATH"
arm-linux-gnueabi-readelf -l /o/bin/sp16-juce-app | grep -o "interpreter: [^]]*"
for f in /o/lib/*.so*; do arm-linux-gnueabi-readelf -d $f | sed -n "s/.*NEEDED.*\[\(.*\)\]/\1/p"; done | sort -u | while read n; do [ -f /o/lib/$n ] || echo "MISSING dependency: $n"; done
'
tools/package_assets.sh "$A"                      # [assetspack] own_assets/ + LICENSES/ (the app looks in BOOTMENU_APP_DIR)
cat > "$A/run.sh" <<'EOF'
#!/bin/sh
# EMBER16 on Linux 6.12: started by the 6.12 init (boot contract 6.4) with HOME = the data folder.
# The program is a glibc (softfp, eglibc 2.13 ABI) binary; the 6.12 initramfs has no glibc, so its loader comes from
# lib/ here: linked to /lib/ld-linux.so.3 (the program's interpreter; RAM root, gone at the next restart). The program
# finds lib/ by its RPATH ($ORIGIN/../lib); no LD_LIBRARY_PATH, so BusyBox commands it runs are not affected.
D=$(cd "$(dirname "$0")" && pwd)
export ALSA_CONFIG_PATH="$D/share/alsa/alsa.conf"
if [ ! -e /lib/ld-linux.so.3 ]; then mkdir -p /lib 2>/dev/null; ln -s "$D/lib/ld-linux.so.3" /lib/ld-linux.so.3 2>/dev/null; fi
if [ "$(readlink /lib/ld-linux.so.3 2>/dev/null)" = "$D/lib/ld-linux.so.3" ]; then
    exec "$D/bin/sp16-juce-app" "$@"
fi
echo "run.sh: /lib/ld-linux.so.3 is not ours: starting through the loader directly" >&2
exec "$D/lib/ld-linux.so.3" --library-path "$D/lib" "$D/bin/sp16-juce-app" "$@"
EOF
chmod 0755 "$A/run.sh" "$A/bin/sp16-juce-app"
VERSION=$(python3 -I tools/check_appinfo.py "$BIN" | sed -n "s/.* version '\([^']*\)'.*/\1/p")
SPLASH=${SPLASH:-build/e16splash.bmp}
{
  echo "name=EMBER16 (Linux 6.12)"
  echo "description=EMBER16 on the new kernel: test build (CPU drawing)"
  [ -n "$VERSION" ] && echo "version=$VERSION"
  echo "exe=run.sh"
  echo "kernel=6.12"
  echo "data=sp16app-data"
  echo "needs=audio,panel,display,midi-din,filter"
} > "$A/app.ini"
if [ -f "$SPLASH" ]; then cp "$SPLASH" "$A/splash.bmp"; echo "splash=splash.bmp" >> "$A/app.ini"; else echo "no splash ($SPLASH): app.ini without splash=" >&2; fi
echo "--- $A"; (cd "$A" && find . -type f | sort | xargs ls -la | awk '{print $5, $9}')
cat "$A/app.ini"
