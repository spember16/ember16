#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# Assemble the USB stick folder that starts EMBER16 on Linux 6.12, with EMBER16 on the unit's own system (3.0) beside it.
#   usage: KERNEL=<zImage-sp16-dtb> LOADER=<kexec_ram.ko> [MENU612=<menu app folder>] tools/make_stick_612.sh OUT_DIR
# Needs: build/sp16-juce-app (3.0), build/sp16-juce-app-612hf (6.12), both engine sets, build/e16img/autoexec.bin.
# KERNEL must be the PUBLIC image: built without dropbear and without SSH keys (checked here).
# OUT_DIR = make_stick.sh's folder plus: apps/sp16app612/ (the default), kernel/zImage-sp16-dtb + kexec_ram.ko (.sha256).
# After 3 starts of 6.12 in a row that did not work the menu waits, with EMBER16 on 3.0 in its list.
set -e
cd "$(dirname "$0")/.."
OUT=$1
[ -n "$OUT" ] && [ -f "$KERNEL" ] && [ -f "$LOADER" ] || { sed -n 5,6p "$0" >&2; exit 2; }
python3 -I - "$KERNEL" <<'P'
import sys, zlib, lzma, re
def inside(d, least):                                   # every gzip / xz stream in d that unpacks to at least `least` bytes
    for magic, new in ((b"\x1f\x8b\x08", lambda: zlib.decompressobj(31)), (b"\xfd7zXZ\0", lzma.LZMADecompressor)):
        i = d.find(magic)
        while i >= 0:
            try:
                r = new().decompress(d[i:])
                if len(r) >= least: yield r
            except (zlib.error, lzma.LZMAError, EOFError): pass
            i = d.find(magic, i + 1)
roots = 0
for im in inside(open(sys.argv[1], "rb").read(), 1 << 20):
    for root in [im] + list(inside(im, 1 << 16)):
        if b"etc/sp16-app-init.sh\0" not in root: continue
        roots += 1                                      # the start files of the image
        if re.search(rb"(ssh-(rsa|ed25519)|ecdsa-sha2-\S+) AAAA|usr/sbin/dropbear\0|authorized_keys\0", root):
            sys.exit("KERNEL: a test image with remote access: refused")
if not roots: sys.exit("KERNEL: its start files were not found, cannot check it: refused")
P
# the picture of the start, drawn with EMBER16's own font (never the stock one)
F=$(mktemp -d "${TMPDIR:-/tmp}/font.XXXXXX"); cp build/own_assets/font/ember16.ttf "$F/decker.ttf"
PRIV=$F sh tools/splash_still.sh build/e16splash.bmp "" > /dev/null; rm -rf "$F"
export SPLASH=$PWD/build/e16splash.bmp
tools/make_stick.sh "$OUT" > /dev/null
W=build/s612pkg; rm -rf "$W"; mkdir -p "$W"       # inside the repo: package_612gpu.sh mounts it by a relative path
APP_ID=sp16app612 NOBUILD=1 sh tools/package_612gpu.sh "$W" > /dev/null
rm -rf "$OUT/apps/sp16app612"; cp -R "$W/apps/sp16app612" "$OUT/apps/"; rm -rf "$W"
A=$OUT/apps/sp16app612
tools/package_engines.sh "$A" hf > /dev/null
for f in DISCLAIMER.md TRADEMARKS.md THIRD_PARTY.md; do cp "$OUT/apps/sp16app/LICENSES/$f" "$A/LICENSES/"; done
sed -i.bak -e 's/^name=.*/name=EMBER16/' -e 's/^description=.*/description=EMBER16 on Linux 6.12/' "$A/app.ini"; rm -f "$A/app.ini.bak"
echo 'cmdline=imx_ipu_v3.boot_display_hold_ms=4000 loglevel=5' >> "$A/app.ini"     # the splash stays up through the kernel start
sed -i.bak -e 's/^name=.*/name=EMBER16 (Linux 3.0)/' -e 's/^description=.*/description=EMBER16 on the unit'"'"'s own system/' "$OUT/apps/sp16app/app.ini"; rm -f "$OUT/apps/sp16app/app.ini.bak"
grep -q '^data=' "$OUT/apps/sp16app/app.ini" || echo 'data=sp16app-data' >> "$OUT/apps/sp16app/app.ini"    # one set of settings and projects for both
mkdir -p "$OUT/kernel"
cp "$KERNEL" "$OUT/kernel/zImage-sp16-dtb"; cp "$LOADER" "$OUT/kernel/kexec_ram.ko"
(cd "$OUT/kernel" && for f in zImage-sp16-dtb kexec_ram.ko; do shasum -a 256 $f > $f.sha256; done)
[ -z "$MENU612" ] || cp -R "$MENU612" "$OUT/apps/"
sed -i.bak 's/^default=.*/default=sp16app612/' "$OUT/bootmenu.conf"; rm -f "$OUT/bootmenu.conf.bak"
rm -f "$OUT/devaccess" "$OUT/devaccess.conf"
if grep -rlE "$(id -un)|/Us""ers/|ssh-ed25519 AA""AA|sp16_dr""ive" "$OUT" | grep .; then echo "private text in the files above: refused" >&2; exit 1; fi
echo "$OUT: $(du -sm "$OUT" | cut -f1) MB, default $(sed -n 's/^default=//p' "$OUT/bootmenu.conf"), $(sed -n 's/^version=//p' "$A/app.ini")"
