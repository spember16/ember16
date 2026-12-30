#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
"""[assetspack] Pack EMBER16's own asset set (build/own_assets, made by tools/assets_build.sh) into ONE file,
assets.pak, the form the unit builds ship (src/ownpack.inc reads it; docs/ASSETS_PLAN.md "Packaging").

    tools/assets_pack.py [--set build/own_assets] --out <file.pak> [--stock <skin16 dir>] [--stock-font <decker.ttf>]

Layout (little-endian): b"E16PAK02", u32 count, u32 index bytes, count x {u32 offset, u32 length, u16 name length,
name}, sorted by name (bytes), then the data, then u32 CRC-32 (zlib) of every byte before it ([emergency]: a damaged
pack is refused as a whole and the app shows its emergency screen). Names are relative to the set: picture/<id>.png, layout/<id>.lay,
colors.csv, tokens.csv, and the same under day/. The font is NOT packed (it ships as font/ember16.ttf beside it).

Gate (exit 1 on any failure), so nothing of Pioneer's can reach a package:
  - only the names above; nothing named LS_*, PP_*, *.ttf, decker*;
  - every picture is listed in its set's manifest_out.csv (= rendered by tools/assets_render.cpp from our SVG / text);
  - with --stock: no packed file is byte-identical to any file of the stock skin folder (pictures, layouts, lists);
  - with --stock-font: our font is not the stock font.
Prints the counts and sizes. No counts are hard-coded (the set grows).
"""
import argparse, hashlib, os, re, struct, sys

ALLOWED = re.compile(r"^(day/)?(picture/[^/]+\.png|layout/[^/]+\.lay|colors\.csv|tokens\.csv)$")   # ids may hold non-ASCII (stock's own ids)
BANNED = re.compile(r"(^|/)(LS_|PP_)|decker|\.ttf$|\.otf$", re.I)


def uniform_png(path):
    """True when a PNG is one colour everywhere (8-bit, not interlaced): a plain fill tile has no drawing in it, and a
    tiny one can come out byte-identical to anyone's (two encoders, same pixels)."""
    import zlib
    d = open(path, "rb").read()
    if d[:8] != b"\x89PNG\r\n\x1a\n":
        return False
    w, h, depth, ct, _, _, il = struct.unpack(">IIBBBBB", d[16:29])
    if depth != 8 or il or ct not in (0, 2, 4, 6):
        return False
    bpp = {0: 1, 2: 3, 4: 2, 6: 4}[ct]
    idat, o = b"", 8
    while o + 8 <= len(d):
        n, t = struct.unpack(">I4s", d[o:o + 8])
        if t == b"IDAT":
            idat += d[o + 8:o + 8 + n]
        o += 12 + n
    raw, st, prev, px = zlib.decompress(idat), w * bpp, bytearray(w * bpp), set()
    for y in range(h):
        f, row = raw[y * (st + 1)], bytearray(raw[y * (st + 1) + 1:(y + 1) * (st + 1)])
        for i in range(st):
            a = row[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1: row[i] = (row[i] + a) & 255
            elif f == 2: row[i] = (row[i] + b) & 255
            elif f == 3: row[i] = (row[i] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                row[i] = (row[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        px.update(bytes(row[i:i + bpp]) for i in range(0, st, bpp))
        prev = row
    return len(px) == 1


def sha(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def main():
    ap = argparse.ArgumentParser()
    root = os.path.normpath(os.path.join(os.path.dirname(__file__), ".."))
    ap.add_argument("--set", default=os.path.join(root, "build", "own_assets"))
    ap.add_argument("--out", required=True)
    ap.add_argument("--stock", help="a stock skin16 folder to prove nothing of it is packed")
    ap.add_argument("--stock-font", help="the stock font, to prove ours is not it")
    a = ap.parse_args()
    S = a.set
    if not os.path.isfile(os.path.join(S, "colors.csv")):
        sys.exit(f"no asset set in {S}: run tools/assets_build.sh")
    files, bad = [], []
    for dp, dn, fn in os.walk(S):
        dn.sort()
        for f in sorted(fn):
            rel = os.path.relpath(os.path.join(dp, f), S).replace(os.sep, "/")
            if rel in ("manifest_out.csv", "day/manifest_out.csv") or rel.startswith(("font/", "day/font/")):
                continue                                    # the manifest = build record; the font ships beside the pack
            if f.startswith("."):
                continue
            if BANNED.search(rel) or not ALLOWED.match(rel):
                bad.append(f"not an own-set file: {rel}")
                continue
            files.append(rel)
    # every picture was rendered by our tool (its set's manifest_out.csv lists it)
    for pre in ("", "day/"):
        man = os.path.join(S, pre, "manifest_out.csv")
        pics = [r for r in files if r.startswith(pre + "picture/") and (pre or not r.startswith("day/"))]
        if not pics:
            continue
        if not os.path.isfile(man):
            bad.append(f"no {pre}manifest_out.csv for {len(pics)} pictures")
            continue
        ids = {ln.split(",", 1)[0] for ln in open(man, encoding="utf-8").read().splitlines()[1:] if ln}
        for r in pics:
            if os.path.basename(r)[:-4] not in ids:
                bad.append(f"picture not in {pre}manifest_out.csv: {r}")
    stock_note = "no stock folder given: byte check skipped"
    if a.stock:
        st = set()
        for dp, dn, fn in os.walk(a.stock):
            for f in fn:
                st.add(sha(os.path.join(dp, f)))
        # [overnight] strict: 0 allowed (one-colour tiles are written by assets_build.py's own encoder)
        hits = [r for r in files if sha(os.path.join(S, r)) in st]
        bad += [f"byte-identical to a stock skin file: {r}" for r in hits]
        stock_note = f"no file matches any of {len(st)} stock skin files (0 allowed)" if not hits else f"{len(hits)} match stock"
    font = os.path.join(S, "font", "ember16.ttf")
    if a.stock_font and os.path.isfile(font) and sha(font) == sha(a.stock_font):
        bad.append("font/ember16.ttf is the stock font")
    if bad:
        print("\n".join(bad[:40]), file=sys.stderr)
        sys.exit(f"assets_pack: GATE FAILED ({len(bad)} problems)")
    files.sort(key=lambda r: r.encode())
    blobs = [open(os.path.join(S, r), "rb").read() for r in files]
    names = [r.encode() for r in files]
    ixb = sum(10 + len(n) for n in names)
    off = 16 + ixb
    index = bytearray()
    for n, b in zip(names, blobs):
        index += struct.pack("<IIH", off, len(b), len(n)) + n
        off += len(b)
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    tmp = a.out + ".tmp"
    import zlib
    body = b"E16PAK01"[:0] + b"E16PAK02" + struct.pack("<II", len(files), ixb) + bytes(index) + b"".join(blobs)
    with open(tmp, "wb") as f:
        f.write(body + struct.pack("<I", zlib.crc32(body) & 0xffffffff))
    os.replace(tmp, a.out)
    npic = sum(1 for r in files if "/picture/" in "/" + r)
    nlay = sum(1 for r in files if "/layout/" in "/" + r)
    print(f"assets.pak: {len(files)} files ({npic} pictures, {nlay} layouts, both sets), {os.path.getsize(a.out)} bytes; {stock_note}")


if __name__ == "__main__":
    main()
