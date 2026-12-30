#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# [bootmenu] Assemble the files for a USB stick that starts EMBER16 through our own launcher, Ember16 boot
# (boot/, 2026-12-08: replaces the freesp16 boot menu). Writes into a folder on this computer, never onto a stick: the
# user copies the folder's contents to the stick.
#
#   usage: tools/make_stick.sh OUT_DIR [BINARY]      (BINARY default: build/sp16-juce-app, built by juce/build_app.sh)
#          AUTOEXEC=<image> (default build/e16img/autoexec.bin, built by boot/build_image.sh)
#
# OUT_DIR/
#   autoexec.bin              Ember16 boot (the encrypted launcher image stock runs from a stick)
#   bootmenu.conf             default=sp16app (EMBER16 starts at once; hold MODE at the boot screen for the menu)
#   apps/sp16app/sp16app      the program (name, version and icon inside it: tools/gen_appinfo.py)
#   apps/sp16app/app.ini      name EMBER16, description, version, run_from=ram, kernel=stock, splash=splash.bmp,
#                             data=sp16app-data (its data folder since the start; the shared default is data/<id>)
#   apps/sp16app/splash.bmp   the boot menu's picture for EMBER16 (a still of its own start-up splash)
#   apps/sp16app/own_assets/  EMBER16's own skin (assets.pak + font; tools/package_assets.sh), apps/sp16app/LICENSES/
#   apps/sp16app/Engines/<name>/   [instruments] the INSTRUMENT engines (tools/package_engines.sh; ENGINES="names", "" = none)
#   README-STICK.txt          the steps for the user
# Never in it: the telnet flag, ssh keys, a debug / test-drive build, the unit key.
set -e
cd "$(dirname "$0")/.."
OUT=$1
BIN=${2:-build/sp16-juce-app}
ID=sp16app
[ -n "$OUT" ] || { echo "usage: $0 OUT_DIR [BINARY]" >&2; exit 2; }
case "$OUT" in
  /Volumes/*|/media/*|/mnt/*|/run/media/*) echo "refused: $OUT looks like a mounted disk; give a folder on this computer" >&2; exit 2;;
esac
[ -f "$BIN" ] || { echo "no $BIN: run ./juce/build_app.sh first" >&2; exit 1; }
AE=${AUTOEXEC:-build/e16img/autoexec.bin}
[ -f "$AE" ] || { echo "no $AE: run boot/build.sh then boot/build_image.sh first" >&2; exit 1; }
python3 -I tools/check_appinfo.py "$BIN" > /dev/null || { echo "$BIN: not a boot-menu-ready ARM program" >&2; exit 1; }
if [ -d "$OUT" ] && [ -n "$(ls -A "$OUT" 2>/dev/null)" ] && [ ! -f "$OUT/README-STICK.txt" ]; then
  echo "refused: $OUT is not empty and is not one of ours" >&2; exit 2
fi
mkdir -p "$OUT/apps/$ID"
cp "$AE" "$OUT/autoexec.bin"
printf 'default=sp16app\nshow_official=1\n' > "$OUT/bootmenu.conf"
cp "$BIN" "$OUT/apps/$ID/$ID"
chmod 0755 "$OUT/apps/$ID/$ID"
VERSION=$(python3 -I tools/check_appinfo.py "$BIN" | sed -n "s/.* version '\([^']*\)'.*/\1/p")

tools/package_assets.sh "$OUT/apps/$ID"          # [assetspack] own_assets/ (pack + font) + LICENSES/
[ "${ENGINES-x}" = "" ] || tools/package_engines.sh "$OUT/apps/$ID" softfp ${ENGINES:-}   # [instruments] Engines/<name>/ next to the app
for f in DISCLAIMER.md TRADEMARKS.md THIRD_PARTY.md; do      # [protect] the public tree has them at the top, this repo in docs/public/
  if [ -f "$f" ]; then cp "$f" "$OUT/apps/$ID/LICENSES/"; elif [ -f "docs/public/$f" ]; then cp "docs/public/$f" "$OUT/apps/$ID/LICENSES/"; fi
done

cat > "$OUT/apps/$ID/app.ini" <<'EOF'
name=EMBER16
description=For the TORAIZ SP-16: the stock look and workflow, plus ours
run_from=ram
kernel=stock
data=sp16app-data
EOF
[ -n "$VERSION" ] && echo "version=$VERSION" >> "$OUT/apps/$ID/app.ini"
# the boot menu's splash for EMBER16 = a STILL of the app's own start-up splash (Splash.h, its first frame), so the
# menu's picture hands over to the app's animation without a jump (tools/splash_still.sh; JUCE on the Mac)
SPL=${SPLASH:-build/ember16_splash.bmp}
if [ ! -f "$SPL" ] || [ "$BIN" -nt "$SPL" ]; then
  sh tools/splash_still.sh "$SPL" "build $(date -r "$BIN" '+%b %e %Y' | tr -s ' ')" > /dev/null 2>&1 || rm -f "$SPL"
fi
if [ -f "$SPL" ]; then cp "$SPL" "$OUT/apps/$ID/splash.bmp"; echo "splash=splash.bmp" >> "$OUT/apps/$ID/app.ini"
else echo "note: no boot-menu splash (tools/splash_still.sh failed): the menu shows a plain Starting screen" >&2; fi

# [gpu] the GPU test program as its own boot-menu app (built by tools/build_gputest.sh), when it is there
GT=${GPUTEST:-build/sp16-gputest}
if [ -f "$GT" ]; then
  python3 -I tools/check_appinfo.py "$GT" > /dev/null || { echo "$GT: not a boot-menu-ready ARM program" >&2; exit 1; }
  mkdir -p "$OUT/apps/sp16gputest"
  cp "$GT" "$OUT/apps/sp16gputest/sp16gputest"
  chmod 0755 "$OUT/apps/sp16gputest/sp16gputest"
  cat > "$OUT/apps/sp16gputest/app.ini" <<'EOF2'
name=GPU TEST
description=Tests our GPU drawing (about 1 minute, the screen flashes our pages); writes gputest.log on the stick
run_from=ram
EOF2
fi

cat > "$OUT/README-STICK.txt" <<EOF
EMBER16 ($VERSION) on a USB stick, started by Ember16 boot
==========================================================

Nothing is installed on the SP-16 and nothing is flashed. Pull the stick and the unit's own software comes back.

1. Use a FAT32 USB stick. Copy everything in this folder to the ROOT of the stick, so it holds:
     autoexec.bin            Ember16 boot (our launcher)
     bootmenu.conf
     apps/sp16app/sp16app
     apps/sp16app/app.ini
     apps/sp16app/own_assets/   (EMBER16's own screen pictures and font)
     apps/sp16app/LICENSES/
     apps/sp16app/Engines/      (the INSTRUMENT engines, one folder each)
   If the stick has an older boot menu (freesp16), our autoexec.bin replaces it. Eject the stick properly.

2. Switch the SP-16 on WITHOUT the stick and wait for the Pioneer HOME screen. Then plug the stick in. The Ember16
   boot screen appears and EMBER16 starts by itself (no countdown).
   For the menu instead: hold MODE while plugging the stick in, until the Ember16 boot screen shows.
   In the menu: turn the big knob to choose, push it (or PLAY) to start, BACK twice = the Pioneer software.

3. The first time, if the unit was never calibrated, TOUCH PANEL CALIBRATION opens by itself: touch the four
   targets in turn. It is kept on the stick and not asked again.

4. Quit back to the menu: hold SHIFT + BACK for 2 seconds (asks first if the project changed).
   Back to the unit's own software: pull the stick out, or BACK twice in the menu.

What is written, all on the stick (never inside the unit):
  sp16app-data/            our settings, calibration and last project (the app's /root/data while it runs)
  sp16app-data/sp16app.log our log (1 MB, three older copies sp16app.log.1 .. .3, .1 newest)
  bootmenu.log             the launcher's log (capped at 4 MB, one older copy), with everything the app prints
Projects: the internal storage and PIONEER DJ SAMPLER on the stick, as usual.
When reporting a problem, send sp16app-data/sp16app.log, sp16app-data/sp16app.log.1 (.2, .3) and bootmenu.log.

GPU TEST (only when apps/sp16gputest/ is on the stick): choose "GPU TEST" in the menu. For about a minute the screen
shows our pages drawn by the graphics chip; then the menu comes back. Nothing is changed on the unit. Send gputest.log
(root of the stick) back.
EOF
echo "stick folder ready: $OUT (copy its contents to the root of the stick)"
find "$OUT" -type f | sort
