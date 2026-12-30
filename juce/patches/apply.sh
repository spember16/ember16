#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# Patches to JUCE 9.0.6 for the SP-16 (libX11 of 2009 has no XGetEventData/XFreeEventData; JUCE only needs them for
# XInput2 events, which we build without). Idempotent.
set -e
J=${1:-$HOME/code/juce-9}
F=$J/modules/juce_gui_basics/native/juce_XSymbols_linux.cpp
grep -q "SP16: event data optional" "$F" && { echo "already patched"; exit 0; }
python3 - "$F" <<'PY'
import sys, re
p = sys.argv[1]; s = open(p, newline='').read(); nl = '\r\n' if '\r\n' in s else '\n'
lines = s.split(nl)
out = []
moved = []
for l in lines:
    if re.search(r'makeSymbolBinding \(x(Get|Free)EventData,', l):
        moved.append(l.strip().rstrip(','))
        continue
    out.append(l)
s = nl.join(out)
anchor = '   #if JUCE_USE_XCURSOR'
assert anchor in s and len(moved) == 2, moved
s = s.replace(anchor, nl.join(['    // SP16: event data optional (only XInput2 uses it; old libX11 lacks it)', '    loadSymbols (xLib, xextLib,', '                 ' + (','+nl+'                 ').join(moved) + ');', '', anchor]), 1)
open(p, 'w', newline='').write(s)
PY
echo patched
