#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# The EMBER16 2.0 download: ONE folder + zip for both ways, USB and internal storage. Linux 6.12 only, the softfp build (it loads the SP-16's
# plug-ins). Writes to a folder on this computer, never onto a stick, never anywhere public.
#   usage: VERSION=2.0.4 KERNEL=<zImage-sp16-dtb> LOADER=<kexec_ram.ko> KERNEL_SOURCE=<url of the exact source> GUIDES=<MIDI/Guides> tools/make_release.sh OUT_DIR
#   LAUNCHER=<sp16-bootloader checkout> (default ~/code/sp16-bootloader): the shared start menu, its autoexec.bin as released
# Needs: build/sp16-juce-app-612sf + build/sf612/gfx (tools/package_612sf.sh), softfp engines,
# build/own_assets. The layout has NO folder "PIONEER DJ SAMPLER": "Replace" in Finder would take a user's projects with it.
set -e
cd "$(dirname "$0")/.."
OUT=$1; ID=ember16; V=${VERSION:-2.0.4}
[ -n "$OUT" ] && [ -f "$KERNEL" ] && [ -f "$LOADER" ] && [ -d "$GUIDES" ] || { sed -n 6p "$0" >&2; exit 2; }
# the whole midi.guide library, or nothing: from 2026-12-26 to 12-30 seven files went out as "the library" and nobody saw it
NG=$(find "$GUIDES" -name '*.csv' | wc -l | tr -d ' '); [ "$NG" -ge 400 ] && [ -f "$GUIDES/LICENSE-midi.guide.txt" ] || { echo "refused: only $NG synth guides in $GUIDES (the library has 477, with its licence)" >&2; exit 2; }
case "$OUT" in /Volumes/*|/media/*|/mnt/*) echo "refused: $OUT looks like a mounted disk" >&2; exit 2;; esac
[ ! -e "$OUT" ] || [ -f "$OUT/apps/$ID/app.ini" ] || { echo "refused: $OUT exists and is not one of ours" >&2; exit 2; }
LB=${LAUNCHER:-$HOME/code/sp16-bootloader}; AE=$LB/autoexec.bin; [ -f "$AE" ] || { echo "no $AE" >&2; exit 1; }
git -C "$LB" diff --quiet HEAD -- autoexec.bin src || { echo "refused: $LB is changed. Nobody ships a changed launcher under its name" >&2; exit 2; }
LN=$(sed -n 's/^#define LAUNCHER "\(.*\)"$/\1/p' "$LB/src/boot.h") LV=$(sed -n 's/^#define LAUNCHER_VERSION \([0-9]*\).*/\1/p' "$LB/src/boot.h"); [ -n "$LN" ] && [ -n "$LV" ] || { echo "no launcher name and number in $LB/src/boot.h" >&2; exit 1; }
[ -f build/e16splash.bmp ] || { echo "no build/e16splash.bmp (tools/splash_still.sh): the start picture would be missing" >&2; exit 1; }
W=build/relpkg; mkdir -p "$W"; NOBUILD=1 APP_ID=$ID tools/package_612sf.sh "$W" > build/relpkg.log 2>&1 || { tail -5 build/relpkg.log >&2; exit 1; }
if [ -e "$OUT" ]; then mv "$OUT" "$OUT.old.$$"; echo "the folder that was there: $OUT.old.$$"; fi
A=$OUT/apps/$ID; mkdir -p "$OUT/apps" "$OUT/kernel/LICENSES"; cp -R "$W/apps/$ID" "$A"
BUILD=$(sed -n 's/^version=//p' "$A/app.ini"); C=${BUILD#*+}
cat > "$A/app.ini" <<INI
name=EMBER16
description=Sampler and groovebox for the TORAIZ SP-16
version=$V
exe=run.sh
kernel=6.12
data=data/ember16
needs=audio,panel,display,midi-din,filter
splash=splash.bmp
cmdline=imx_ipu_v3.boot_display_hold_ms=4000 loglevel=5
INI
mkdir -p "$A/MIDI"; cp -R "$GUIDES" "$A/MIDI/Guides"                                # read there too (GuideLib.h)
L=docs/public; [ -f $L/DISCLAIMER.md ] || L=.                 # the public source has them at the top
for f in DISCLAIMER.md TRADEMARKS.md THIRD_PARTY.md; do cp "$L/$f" "$A/LICENSES/"; done
cp LICENSE "$A/LICENSES/LICENSE-AGPL-3.0.txt" 2>/dev/null || cp docs/public/LICENSE "$A/LICENSES/LICENSE-AGPL-3.0.txt"
cp boot/stick_setup.sh "$A/"
python3 -I - "$A/bin/sp16-juce-app" "$A/icon.png" <<'PY'
# the icon for the start menu: the one in the program's own app-info note (run.sh is what the menu starts, and has none)
import struct, sys, zlib
d = open(sys.argv[1], "rb").read(); i = d.find(b"AINF"); head = struct.unpack_from("<H", d, i + 6)[0]; w, h = struct.unpack_from("<HH", d, i + 120)
assert i > 0 and 16 <= w == h <= 256; p = d[i + head:i + head + w * h * 4]
c = lambda k, x: struct.pack(">I", len(x)) + k + x + struct.pack(">I", zlib.crc32(k + x))
open(sys.argv[2], "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + c(b"IDAT", zlib.compress(b"".join(b"\0" + p[y * w * 4:(y + 1) * w * 4] for y in range(h)), 9)) + c(b"IEND", b""))
PY
cp "$AE" "$OUT/autoexec.bin"                                   # no bootmenu.conf, bootmenu.version, k612.menu: a release never brings the player's choices
# the folder of 2.0.0 and 2.0.1: a program of that name that is not listed and starts the new one, so a stick has one EMBER16
B=$OUT/apps/sp16app612; mkdir -p "$B"
printf 'name=EMBER16\ndescription=EMBER16 is in apps/ember16 now\nversion=%s\nexe=run.sh\nkernel=6.12\ndata=data/ember16\nhidden=1\n' "$V" > "$B/app.ini"
cat > "$B/run.sh" <<'RUN'
#!/bin/sh
D=$(cd "$(dirname "$0")/.." && pwd)/ember16
export BOOTMENU_APP_ID=ember16 BOOTMENU_APP_DIR="$D"; cd "$D" && exec sh "$D/run.sh" "$@"
RUN
cp "$KERNEL" "$OUT/kernel/zImage-sp16-dtb"; cp "$LOADER" "$OUT/kernel/kexec_ram.ko"
(cd "$OUT/kernel" && for f in zImage-sp16-dtb kexec_ram.ko; do shasum -a 256 $f > $f.sha256; done)
cp docs/release/GPL-2.0.txt "$OUT/kernel/LICENSES/"
# the menu after a quit, on Linux 6.12 itself (docs/BOOT_612_MENU.md): no restart. Needs a kernel with boot contract 0.3 (newkernel tristan/ember16-2.0-menu)
NOBUILD=1 tools/package_menu612.sh build/pkgmenu612 > build/relmenu.log 2>&1 || { tail -5 build/relmenu.log >&2; exit 1; }
cp -R build/pkgmenu612/apps/bootmenu612 "$OUT/apps/"
{ echo "Linux 6.12 for the TORAIZ SP-16, with BusyBox and the loader kexec_ram.ko: GNU General Public License, version 2 (LICENSES/GPL-2.0.txt)."; echo "Source of exactly this build: ${KERNEL_SOURCE:-NOT SET}"; } > "$OUT/kernel/SOURCE.txt"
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
echo "Start menu: sp16-bootloader $LV by hdslave and contributors, AGPL-3.0. Source: https://github.com/hdslave/sp16-bootloader/tree/$(git -C "$LB" rev-parse HEAD)" > "$A/LICENSES/START-MENU.txt"
(cd "$A" && find . -type f ! -name files.sha256 | LC_ALL=C sort | while IFS= read -r f; do shasum -a 256 "$f"; done > files.sha256)
# package.txt: the list that the start menu checks an update against (hdslave's docs/release-zip.md)
{ printf 'type=app\nid=%s\nname=EMBER16\nversion=%s\nlauncher=%s %s\n' "$ID" "$V" "$LN" "$LV"
  (cd "$OUT" && find . -type f ! -name package.txt | sed 's|^\./||' | LC_ALL=C sort | while IFS= read -r f; do echo "file $(shasum -a 256 "$f" | cut -c1-64) $(wc -c < "$f" | tr -d ' ') $f"; done)
  echo end; } > "$OUT/package.txt"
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
