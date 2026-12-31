#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# The EMBER16 2.0 download: ONE folder + zip for both ways, USB and internal storage. Linux 6.12 only, the softfp build (it loads the SP-16's
# plug-ins). Writes to a folder on this computer, never onto a stick, never anywhere public.
#   usage: VERSION=2.0.0 KERNEL=<zImage-sp16-dtb> LOADER=<kexec_ram.ko> KERNEL_SOURCE=<url of the exact source> GUIDES=<MIDI/Guides> tools/make_release.sh OUT_DIR
# Needs: build/sp16-juce-app-612sf + build/sf612/gfx (tools/package_612sf.sh), softfp engines, build/e16img/autoexec.bin (boot/build_image.sh),
# build/own_assets. The layout has NO folder "PIONEER DJ SAMPLER": "Replace" in Finder would take a user's projects with it.
set -e
cd "$(dirname "$0")/.."
OUT=$1; ID=sp16app612; V=${VERSION:-2.0.0}
[ -n "$OUT" ] && [ -f "$KERNEL" ] && [ -f "$LOADER" ] && [ -d "$GUIDES" ] || { sed -n 6p "$0" >&2; exit 2; }
# the whole midi.guide library, or nothing: from 2026-12-26 to 12-30 seven files went out as "the library" and nobody saw it
NG=$(find "$GUIDES" -name '*.csv' | wc -l | tr -d ' '); [ "$NG" -ge 400 ] && [ -f "$GUIDES/LICENSE-midi.guide.txt" ] || { echo "refused: only $NG synth guides in $GUIDES (the library has 477, with its licence)" >&2; exit 2; }
case "$OUT" in /Volumes/*|/media/*|/mnt/*) echo "refused: $OUT looks like a mounted disk" >&2; exit 2;; esac
[ ! -e "$OUT" ] || [ -f "$OUT/apps/$ID/app.ini" ] || { echo "refused: $OUT exists and is not one of ours" >&2; exit 2; }
AE=build/e16img/autoexec.bin; [ -f "$AE" ] || { echo "no $AE" >&2; exit 1; }
for f in boot/*.c boot/*.h boot/*.sh; do [ "$f" -nt "$AE" ] && { echo "$f is newer than $AE: boot/build.sh + boot/build_image.sh" >&2; exit 1; }; done
[ -f build/e16splash.bmp ] || { echo "no build/e16splash.bmp (tools/splash_still.sh): the start picture would be missing" >&2; exit 1; }
W=build/relpkg; mkdir -p "$W"; NOBUILD=1 APP_ID=$ID tools/package_612sf.sh "$W" > build/relpkg.log 2>&1 || { tail -5 build/relpkg.log >&2; exit 1; }
if [ -e "$OUT" ]; then mv "$OUT" "$OUT.old.$$"; echo "the folder that was there: $OUT.old.$$"; fi
A=$OUT/apps/$ID; mkdir -p "$OUT/apps" "$OUT/kernel/LICENSES" "$OUT/Plugins"; cp -R "$W/apps/$ID" "$A"
BUILD=$(sed -n 's/^version=//p' "$A/app.ini"); C=${BUILD#*+}
cat > "$A/app.ini" <<INI
name=EMBER16
description=For the TORAIZ SP-16, on Linux 6.12
version=$V
exe=run.sh
kernel=6.12
data=sp16app-data
needs=audio,panel,display,midi-din,filter
splash=splash.bmp
cmdline=imx_ipu_v3.boot_display_hold_ms=4000 loglevel=5
INI
mkdir -p "$A/MIDI"; cp -R "$GUIDES" "$A/MIDI/Guides"                                # read there too (GuideLib.h)
L=docs/public; [ -f $L/DISCLAIMER.md ] || L=.                 # the public source has them at the top
for f in DISCLAIMER.md TRADEMARKS.md THIRD_PARTY.md; do cp "$L/$f" "$A/LICENSES/"; done
cp LICENSE "$A/LICENSES/LICENSE-AGPL-3.0.txt" 2>/dev/null || cp docs/public/LICENSE "$A/LICENSES/LICENSE-AGPL-3.0.txt"
cp "$AE" "$OUT/autoexec.bin"; cp boot/bootmenu.version "$OUT/"; printf 'default=none\ntimeout=3\nshow_official=1\n' > "$OUT/bootmenu.conf"   # the menu; SET DEFAULT in it changes that
cp "$KERNEL" "$OUT/kernel/zImage-sp16-dtb"; cp "$LOADER" "$OUT/kernel/kexec_ram.ko"
(cd "$OUT/kernel" && for f in zImage-sp16-dtb kexec_ram.ko; do shasum -a 256 $f > $f.sha256; done)
cp docs/release/GPL-2.0.txt "$OUT/kernel/LICENSES/"
# the menu after a quit, on Linux 6.12 itself (docs/BOOT_612_MENU.md): no restart. Needs a kernel with boot contract 0.3 (newkernel tristan/ember16-2.0-menu)
NOBUILD=1 tools/package_menu612.sh build/pkgmenu612 > build/relmenu.log 2>&1 || { tail -5 build/relmenu.log >&2; exit 1; }
cp -R build/pkgmenu612/apps/bootmenu612 "$OUT/apps/"; cp build/pkgmenu612/k612.menu "$OUT/"
{ echo "Linux 6.12 for the TORAIZ SP-16, with BusyBox and the loader kexec_ram.ko: GNU General Public License, version 2 (LICENSES/GPL-2.0.txt)."; echo "Source of exactly this build: ${KERNEL_SOURCE:-NOT SET}"; } > "$OUT/kernel/SOURCE.txt"
echo "Put .clap plug-ins for the SP-16 here. EMBER16 finds them by itself." > "$OUT/Plugins/PUT PLUG-INS HERE.txt"
sed -e "s/{VERSION}/$V/g" -e "s/{COMMIT}/$C/g" -e "s/{DATE}/$(date '+%Y-%m-%d')/g" docs/release/README_2.0.txt > "$OUT/README.txt"
# ---- what must never leave the house
bad=0; say() { echo "REFUSED: $*" >&2; bad=1; }
find "$OUT" -name '._*' -o -name .DS_Store | while read -r f; do rm -f "$f"; done
if grep -rlaE "$(id -un)|/Us""ers/|ssh-(rsa|ed25519) AA""AA|BEGIN .*PRIVATE KEY" "$OUT" | grep .; then say "private text in the files above"; fi
if grep -rlaiE "ZE""N-1|ember16\.ze""n1" "$OUT" | grep .; then say "a private plug-in is named in the files above"; fi
[ -z "$(find "$OUT" -iname '*.UPD' -o -iname '*.key' -o -name 'EP085*' -o -name decker.ttf)" ] || say "a file of Pioneer DJ's or a key"
[ ! -d "$OUT/PIONEER DJ SAMPLER" ] || say "PIONEER DJ SAMPLER in the package"
[ -z "$(find "$OUT" -type l)" ] || say "links (FAT has none)"
[ -z "$(find "$OUT" | tr 'A-Z' 'a-z' | sort | uniq -d)" ] || say "names that differ only in case"
[ $bad = 0 ] || exit 1
(cd "$A" && find . -type f ! -name files.sha256 | LC_ALL=C sort | while IFS= read -r f; do shasum -a 256 "$f"; done > files.sha256)
Z="$(cd "$(dirname "$OUT")" && pwd)/EMBER16-$V.zip"; [ ! -f "$Z" ] || mv "$Z" "$Z.old.$$"
# (python's zip marks names as UTF-8: "Instruō" and "Mäander" stay right on Windows; macOS' zip does not)
python3 - "$OUT" "$Z" <<'PY'
import os, sys, zipfile
root, out = sys.argv[1:]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for d, ds, fs in os.walk(root):
        ds.sort()
        for n in sorted(ds + fs):
            p = os.path.join(d, n); z.write(p, os.path.relpath(p, root))
    assert z.testzip() is None
PY
(cd "$(dirname "$Z")" && shasum -a 256 "$(basename "$Z")" | tee "$(basename "$Z").sha256")
echo "synth guides: $(unzip -l "$Z" | grep -c "[.]csv$")"; echo "$OUT: $(du -sm "$OUT" | cut -f1) MB, $(find "$OUT" -type f | wc -l | tr -d ' ') files; app $BUILD"
[ -n "$KERNEL_SOURCE" ] || echo "NOT FOR THE PUBLIC YET: KERNEL_SOURCE is not set (GPL: the source of this very kernel must be public)"
