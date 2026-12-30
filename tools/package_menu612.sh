#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# [menu612] The boot menu for Linux 6.12 as a session-folder app (docs/BOOT_612_MENU.md, newkernel boot contract 0.3).
# Ready to copy into the session folder (the eMMC's sp16boot/ or the stick root; FAT: no exec bits needed):
#   apps/bootmenu612/app.ini           kernel=6.12, hidden=1 (no menu lists it), exe=ember16boot-612, data=none
#   apps/bootmenu612/ember16boot-612   static hard-float build (boot/build612.sh)
#   apps/bootmenu612/font.ttf          Ember16 Sans Medium (SIL OFL 1.1, OFL.txt beside it)
#   apps/bootmenu612/VERSIONS.txt      the commit and the sha256 of the program
#   k612.menu                          "bootmenu612": the opt-in the 6.12 init reads (no file = restart after a quit)
# Needs a newkernel image whose init speaks contract 0.3 (branch tristan/menu-after-quit); an older init ignores both.
# usage: tools/package_menu612.sh [OUT_DIR]   (default build/pkgmenu612; builds first unless NOBUILD=1)
set -e
cd "$(dirname "$0")/.."
OUT=${1:-build/pkgmenu612}
ID=bootmenu612
[ "${NOBUILD:-0}" = 1 ] || ./boot/build612.sh
BIN=build/ember16boot-612
[ -f "$BIN" ] || { echo "no $BIN (boot/build612.sh)" >&2; exit 1; }
A=$OUT/apps/$ID
rm -rf "$A"; mkdir -p "$A"
cp "$BIN" "$A/ember16boot-612"
cp assets/font/Ember16Sans-Medium.ttf "$A/font.ttf"
cp assets/font/OFL.txt "$A/OFL.txt"
cat > "$A/app.ini" <<'EOF'
# The boot menu on Linux 6.12 (newkernel boot contract 0.3): run by the 6.12 init after a deliberate quit, when
# k612.menu in the session folder names this folder. Not listed in any menu (hidden=1).
name=BOOT MENU (LINUX 6.12)
description=The boot menu after a quit on Linux 6.12
exe=ember16boot-612
args=menu612 --font font.ttf
kernel=6.12
data=none
hidden=1
EOF
printf '%s\n' "$ID" > "$OUT/k612.menu"
sha=$(shasum -a 256 "$A/ember16boot-612" | cut -d' ' -f1)
{ echo "ember16boot-612  $(git rev-parse --short HEAD 2>/dev/null || echo dev)$(git diff --quiet 2>/dev/null || echo '+dirty')  sha256 $sha"
  echo "font.ttf         Ember16 Sans Medium, SIL Open Font License 1.1 (OFL.txt)"; } > "$A/VERSIONS.txt"
echo "packaged: $OUT (apps/$ID + k612.menu)"
