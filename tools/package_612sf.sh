#!/bin/sh
# [softfp612] The Linux 6.12 GPU app folder of the SOFTFP build (SP16_ABI=sf612): as tools/package_612gpu.sh, but the
# program, Mesa, glibc and the engines all use the softfp calling convention, so the SP-16's softfp plug-ins load.
#   usage: tools/package_612sf.sh [OUT_DIR]   (default build/pkg612sf; NOBUILD=1 = use what is built)
#   APP_ID (default sp16app612sf): its OWN folder, never one that is installed. The data folder is the shared one.
set -e
cd "$(dirname "$0")/.."
OUT=${1:-build/pkg612sf}; ID=${APP_ID:-sp16app612sf}; G=build/sf612/gfx; BIN=build/sp16-juce-app-612sf
if [ "${NOBUILD:-0}" != 1 ]; then tools/sf612/build_gfx.sh; SP16_PLAT=mainline SP16_ABI=sf612 ./juce/build_app.sh; fi
[ -f "$BIN" ] && [ -f "$G/lib/gbm/dri_gbm.so" ] || { echo "build first (no NOBUILD=1)" >&2; exit 1; }
A=$OUT/apps/$ID; rm -rf "$A"; mkdir -p "$A/bin"
cp "$BIN" "$A/bin/sp16-juce-app"; cp -R "$G/lib" "$G/share" "$G/LICENSES" "$G/VERSIONS.txt" "$A/"
# [plugin-libs] glibc 2.39 has these inside libc.so.6, but a plug-in built for the SP-16's own old glibc still asks for the files by name
docker run --rm -v "$PWD/$A/lib":/o sp16-app-sf612:local sh -c 'for f in librt.so.1 libpthread.so.0 libdl.so.2 libutil.so.1; do cp -L /opt/sf612/sysroot/lib/$f /o/ && arm-linux-gnueabi-strip --strip-unneeded /o/$f; done; chmod 0755 /o/lib*.so.*'
tools/package_engines.sh "$A" softfp
tools/package_assets.sh "$A"
sed -e 's/ld-linux-armhf\.so\.3/ld-linux.so.3/g' -e 's/hard-float glibc/softfp glibc/' -e 's#/tmp/sp16app612gpu#/tmp/sp16app612sf#' > "$A/run.sh" <<EOF
$(sed -n "/^cat > \"\$A\/run.sh\" <<'EOF'\$/,/^EOF\$/p" tools/package_612gpu.sh | sed '1d;$d')
EOF
chmod 0755 "$A/run.sh" "$A/bin/sp16-juce-app" "$A/lib/ld-linux.so.3"
V=$(python3 -I tools/check_appinfo.py "$BIN" | sed -n "s/.* version '\([^']*\)'.*/\1/p")
echo "app $V  EMBER16 softfp glibc 2.39 build (SP16_ABI=sf612), AGPL-3.0" >> "$A/VERSIONS.txt"
{ echo "name=EMBER16 plug-in test (Linux 6.12)"; echo "description=TEST: the softfp build, loads the SP-16's plug-ins"; echo "version=$V"; echo "exe=run.sh"; echo "kernel=6.12"; echo "data=sp16app-data"; echo "needs=audio,panel,display,midi-din,filter"; } > "$A/app.ini"
[ -f build/e16splash.bmp ] && cp build/e16splash.bmp "$A/splash.bmp" && echo "splash=splash.bmp" >> "$A/app.ini"
docker run --rm -v "$PWD/$A":/o sp16-app-sf612:local sh -c '
for f in $(find /o -name "*.so*" -o -name "*.e16" -o -name "*.e16fx" -o -name sp16-juce-app); do
  arm-linux-gnueabi-readelf -h $f | grep -q hard-float && { echo "HARD-FLOAT $f"; exit 1; }
  for n in $(arm-linux-gnueabi-readelf -d $f | sed -n "s/.*NEEDED.*\[\(.*\)\]/\1/p"); do [ -f /o/lib/$n ] || { echo "$f needs $n"; echo MISSING > /tmp/m; }; done
done; [ ! -f /tmp/m ] && echo "all softfp, every NEEDED library is in lib/"'
if find "$A" -type l | grep -q .; then echo "FAT: links in the package" >&2; exit 1; fi
if [ -n "$(find "$A" | tr 'A-Z' 'a-z' | sort | uniq -d)" ]; then echo "FAT: names that differ only in case" >&2; exit 1; fi
(cd "$OUT" && COPYFILE_DISABLE=1 tar --no-xattrs --no-mac-metadata -cf "$ID-$V.tar" apps && shasum -a 256 "$ID-$V.tar" | tee "$ID-$V.tar.sha256")
du -sk "$A"; cat "$A/app.ini"; md5 "$A/bin/sp16-juce-app" "$A"/Engines/*/*.e16*
