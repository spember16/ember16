#!/bin/sh
# Builds the DJS-1000 test kit (docs/DJS_TEST.md) into build/djs_test/stick/:
#   apps/djscap/        the read-only capture kit (tools/djs_capture)   - step 1
#   apps/ember16djs/    EMBER16 DJS-1000 smoke-test build + app.ini      - step 2
#   djs_capture.conf, djs_test.conf, bootmenu.conf (timeout=0: the menu waits for a choice)
#   DJS_TEST.md, CAPTURE_README.md (the capture kit's steps and button checklist)
#   SHA256SUMS
# The boot menu's autoexec.bin is NOT included: the tester downloads it from the freesp16 boot menu's releases.
# Needs the toolchain image sp16-app-tc:native and the JUCE / FreeType / Link checkouts juce/build_app.sh uses.
set -e
cd "$(dirname "$0")/../.."
SP16_UNIT=djs1000 sh juce/build_app.sh
sh tools/djs_capture/build.sh
OUT=build/djs_test/stick
rm -rf build/djs_test
mkdir -p "$OUT/apps/ember16djs"
cp -R tools/djs_capture/kit/apps/djscap "$OUT/apps/"
cp tools/djs_capture/kit/djs_capture.conf "$OUT/"
cp build/ember16-djs1000 "$OUT/apps/ember16djs/"
cp tools/djs_test/app.ini "$OUT/apps/ember16djs/"
printf 'minutes=10\n' > "$OUT/djs_test.conf"
printf 'timeout=0\n' > "$OUT/bootmenu.conf"
cp docs/DJS_TEST.md "$OUT/DJS_TEST.md"
cp tools/djs_capture/README.md "$OUT/CAPTURE_README.md"
( cd "$OUT" && find . -type f ! -name SHA256SUMS | LC_ALL=C sort | sed 's#^\./##' | while read -r f; do shasum -a 256 "$f"; done > SHA256SUMS )
cat "$OUT/SHA256SUMS"
echo "kit: $OUT (add the boot menu's autoexec.bin to the stick root)"
