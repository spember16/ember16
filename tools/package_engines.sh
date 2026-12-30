#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# [instruments] Put EMBER16 engines next to the app in a package (docs/ENGINES.md "Packaging"):
#   tools/package_engines.sh <app folder> <softfp|hf> [engine names...]     (default: every Engines/<name>/ with a build.sh)
# Writes <app folder>/Engines/<name>/<name>.e16 (+ LICENSE, COPYING (a GPL engine's full text), CREDITS.txt, COST.md) built for that float ABI: softfp for the
# stock app (apps/sp16app, apps/sp16app612), hf for the 6.12 GPU app (apps/sp16app612gpu). The app scans
# <app>/Engines (BOOTMENU_APP_DIR), the stick's /Engines and the shared data folder's /Engines. Engines are never
# compiled into the app. Effect sets (Engines/<name>/<name>.e16fx) are packed the same way. ENGINES="" (empty) packs none; NOBUILD=1 uses what Engines/<name>/build/<abi>/ holds.
set -e
cd "$(dirname "$0")/.."
APP=$1; ABI=$2; shift 2 || true
[ -n "$APP" ] && [ "$ABI" = softfp -o "$ABI" = hf ] || { echo "usage: $0 <app folder> <softfp|hf> [names...]" >&2; exit 2; }
NAMES="$*"
[ -n "$NAMES" ] || NAMES=$(for d in Engines/*/; do n=$(basename "$d"); [ -x "$d/build.sh" ] && echo "$n"; done)
for n in $NAMES; do
  [ "${NOBUILD:-0}" = 1 ] || Engines/$n/build.sh $ABI > /dev/null
  X=e16; [ -f "Engines/$n/e16fx.map" ] && X=e16fx          # [airwindows] an EFFECT set (docs/AIRWINDOWS.md), not an instrument
  E=Engines/$n/build/$ABI/$n.$X
  [ -f "$E" ] || { echo "no $E" >&2; exit 1; }
  mkdir -p "$APP/Engines/$n"
  cp "$E" "$APP/Engines/$n/$n.$X"
  for f in LICENSE COPYING CREDITS.txt COST.md; do [ -f "Engines/$n/$f" ] && cp "Engines/$n/$f" "$APP/Engines/$n/"; done
  echo "engine $n ($ABI): $APP/Engines/$n/$n.$X $(md5 -q "$E" 2>/dev/null || md5sum "$E" | cut -d' ' -f1)"
done
