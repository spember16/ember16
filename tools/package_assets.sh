#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# [assetspack] Put EMBER16's own asset set into an app folder (docs/ASSETS_PLAN.md "Packaging"). Called by
# tools/make_stick.sh, tools/package_612.sh, tools/package_612gpu.sh and tools/make_sp16appown.sh.
#
#   usage: tools/package_assets.sh <app folder>        e.g. build/stick/apps/sp16app
#
# Adds:
#   <app>/own_assets/assets.pak         every picture, layout and colour list, dark + DAY sets, ONE file (src/ownpack.inc)
#   <app>/own_assets/font/ember16.ttf   Ember16 Sans (a real file: FreeType / JUCE open it by path)
#   <app>/LICENSES/EMBER16-ASSETS.txt   which licence covers what
#   <app>/LICENSES/CC-BY-SA-4.0.txt     the artwork (pictures, layouts, palette)
#   <app>/LICENSES/OFL-1.1-Ember16Sans.txt   the font (Jost's copyright line + the SIL OFL 1.1)
# The app finds the set at <BOOTMENU_APP_DIR>/own_assets (juce/app/Main.cpp), whatever folder the binary runs from.
#
# The set is built first when build/own_assets is missing or older than assets/ (tools/assets_build.sh, Mac).
# Gate (fails the package): tools/assets_pack.py's checks, plus nothing in the whole app folder named like a Pioneer
# file (LS_* / PP_* / decker* / *.UPD) and, when the private stock copy is on this Mac, no file of the app folder
# byte-identical to a stock skin file or the stock font (strict: none allowed).
set -e
cd "$(dirname "$0")/.."
A=$1
[ -n "$A" ] && [ -d "$A" ] || { echo "usage: $0 <app folder> (must exist)" >&2; exit 2; }
SET=build/own_assets
if [ ! -f $SET/colors.csv ] || [ -n "$(find assets tools/assets_build.py tools/assets_render.cpp -newer $SET/colors.csv -type f 2>/dev/null | head -1)" ]; then
  echo "--- building the asset set (tools/assets_build.sh)"
  tools/assets_build.sh > build/assets_build.log 2>&1 || { tail -20 build/assets_build.log >&2; exit 1; }
  grep "^own assets" build/assets_build.log
fi
PRIV=${PRIV:-$HOME/code/sp16-app/private}
STOCK=$PRIV/rootfs2/root/gui/Resource/skin16
SFONT=$PRIV/decker.ttf
GATE=""
if [ -d "$STOCK/picture" ] && [ -f "$SFONT" ]; then GATE="--stock $STOCK --stock-font $SFONT"; else echo "note: no private stock copy on this Mac: byte check against stock skipped" >&2; fi
mkdir -p "$A/own_assets/font" "$A/LICENSES"
rm -f "$A/own_assets/assets.pak"
python3 -I tools/assets_pack.py --set $SET --out "$A/own_assets/assets.pak" $GATE
cp $SET/font/ember16.ttf "$A/own_assets/font/ember16.ttf"
cp assets/licenses/CC-BY-SA-4.0.txt "$A/LICENSES/CC-BY-SA-4.0.txt"
cp assets/font/OFL.txt "$A/LICENSES/OFL-1.1-Ember16Sans.txt"
cat > "$A/LICENSES/EMBER16-ASSETS.txt" <<'EOF'
EMBER16's own screen assets (own_assets/)
=========================================

own_assets/assets.pak   pictures, layouts and colour palette of EMBER16's own skin (dark and DAY sets)
  Licence: Creative Commons Attribution-ShareAlike 4.0 International (CC BY-SA 4.0), text in CC-BY-SA-4.0.txt
  Attribution: "EMBER16 UI assets, the EMBER16 project".
  Every picture was drawn new for EMBER16 (SVG + palette, rendered by the project's own tool). The layouts keep the
  SP-16 screen geometry (positions and sizes) so the workflow stays the same; no picture, layout file, colour value
  or font of Pioneer DJ is included.

own_assets/font/ember16.ttf   "Ember16 Sans"
  A Modified Version of Jost by The Jost Project Authors (Indestructible Type): the weight-500 instance, 94 % width,
  compact vertical metrics, renamed. Licence: SIL Open Font License 1.1, text in OFL-1.1-Ember16Sans.txt.
  The font stays under the OFL; CC BY-SA does not apply to it.

The EMBER16 program itself embeds bitmaps of Ember16 Sans (ASCII, two sizes; src/emergency_font.h) for its
emergency screen (shown when own_assets is missing or damaged). Those bitmaps are part of the same font software:
SIL Open Font License 1.1, text in OFL-1.1-Ember16Sans.txt.

Source: the assets/ folder of the EMBER16 source code (SVG drawings, palette.json, layouts, the font script).
EOF
# gate: nothing of Pioneer's in the app folder
bad=$(find "$A" -type f \( -iname 'LS_*' -o -iname 'PP_*' -o -iname 'decker*' -o -iname '*.UPD' \) | head -5)
[ -z "$bad" ] || { echo "GATE FAILED: Pioneer-named files in $A: $bad" >&2; exit 1; }
if [ -n "$GATE" ]; then
  python3 -I - "$A" "$STOCK" "$SFONT" <<'PY'
import hashlib, os, sys
a, stock, font = sys.argv[1:]
h = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest()
st = {h(os.path.join(d, f)) for d, _, fs in os.walk(stock) for f in fs} | {h(font)}
hit = [os.path.join(d, f) for d, _, fs in os.walk(a) for f in fs if h(os.path.join(d, f)) in st]
if hit:
    sys.exit("GATE FAILED: stock files in the app folder: " + ", ".join(hit[:5]))
PY
fi
P=$(wc -c < "$A/own_assets/assets.pak" | tr -d ' '); F=$(wc -c < "$A/own_assets/font/ember16.ttf" | tr -d ' ')
L=$(cat "$A"/LICENSES/EMBER16-ASSETS.txt "$A"/LICENSES/CC-BY-SA-4.0.txt "$A"/LICENSES/OFL-1.1-Ember16Sans.txt | wc -c | tr -d ' ')
echo "own assets in $A: assets.pak $P B + font $F B + licences $L B = $((P + F + L)) bytes, 6 files"
