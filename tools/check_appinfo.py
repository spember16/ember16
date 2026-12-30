#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
# [bootmenu] Check a built binary the way the community boot menu lists it (our own reading of its docs/apps.md):
# 32-bit little-endian ARM executable, EABI 4/5, not hard-float, and a PT_NOTE segment holding the APPINFO note
# ("AINF" v1, square power-of-two RGBA icon). Prints name / version / id / icon size; optional: writes the icon as a
# PPM over a grey background for a look.  usage: tools/check_appinfo.py BINARY [icon.ppm]
import struct
import sys


def main():
    # [gpu612] --hf: the Linux 6.12 GPU build (SP16_ABI=hf, glibc 2.39 armhf, started by run.sh through its own loader;
    # never listed or run by the stock-kernel boot menu)
    hf = "--hf" in sys.argv[1:]
    if hf:
        sys.argv.remove("--hf")
    data = open(sys.argv[1], "rb").read()
    assert data[:4] == b"\x7fELF", "not an ELF file"
    assert data[4] == 1 and data[5] == 1, "not 32-bit little-endian"
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    assert e_machine == 40, "not ARM"
    assert e_type in (2, 3), "not an executable"
    e_flags, = struct.unpack_from("<I", data, 36)
    assert hf or not e_flags & 0x400, "hard-float (armhf)"
    assert not hf or e_flags & 0x400, "--hf: not hard-float"
    assert e_flags & 0xff000000 in (0x05000000, 0x04000000), "not EABI 4/5 (e_flags 0x%08x)" % e_flags
    phoff, = struct.unpack_from("<I", data, 28)
    phentsize, phnum = struct.unpack_from("<HH", data, 42)
    interp, found = "", None
    for i in range(phnum):
        p_type, p_off, _, _, p_filesz = struct.unpack_from("<IIIII", data, phoff + i * phentsize)
        if p_type == 3:
            interp = data[p_off:p_off + p_filesz].rstrip(b"\0").decode()
        if p_type != 4:
            continue
        pos, end = p_off, p_off + p_filesz
        while pos + 12 <= end and found is None:
            namesz, descsz, ntype = struct.unpack_from("<III", data, pos)
            desc = pos + 12 + ((namesz + 3) & ~3)
            if namesz == 8 and ntype == 1 and data[pos + 12:pos + 20] == b"APPINFO\0" and desc + descsz <= end:
                found = (desc, descsz)
            pos = desc + ((descsz + 3) & ~3)
    assert hf or "armhf" not in interp, "armhf interpreter"
    assert found, "no APPINFO note in a PT_NOTE segment"
    desc, descsz = found
    d = data[desc:desc + descsz]
    assert d[:4] == b"AINF" and struct.unpack_from("<H", d, 4)[0] == 1, "bad AINF header"
    hdr, = struct.unpack_from("<H", d, 6)
    s = lambda o, n: d[o:o + n].split(b"\0")[0].decode()
    w, h, fmt = struct.unpack_from("<HHI", d, 120)
    assert w == h and 16 <= w <= 256 and not w & (w - 1) and fmt == 1 and hdr + w * h * 4 <= descsz, "bad icon"
    print("ok: e_flags 0x%08x interp %s name '%s' version '%s' id '%s' icon %dx%d" % (
        e_flags, interp, s(8, 48), s(56, 24), s(80, 40), w, h))
    if len(sys.argv) > 2:
        px = d[hdr:hdr + w * h * 4]
        out = bytearray()
        for i in range(w * h):
            r, g, b, a = px[4 * i:4 * i + 4]
            out += bytes(round((c * a + 128 * (255 - a)) / 255) for c in (r, g, b))
        open(sys.argv[2], "wb").write(b"P6 %d %d 255\n" % (w, h) + bytes(out))


main()
