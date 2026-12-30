#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 the EMBER16 authors
"""[ownassets] Build EMBER16's own asset set from assets/ into build/own_assets/ (docs/ASSETS_PLAN.md).

usage (through tools/assets_build.sh): assets_build.py --render <assets_render binary> [--check-stock <skin16 dir>] [--out DIR]

assets/palette.json          tokens + the colour numbers -> colors.csv
assets/manifest/text.json    words / digits drawn as text in our font (tools/assets_measure.py)
assets/manifest/frames.json  9-slice frames and 3-slice bars, one drawing per state cut into pieces
assets/manifest/svg.json     SVG drawings (assets/svg/*.svg, {{token}} slots) with optional text over them; "fxicon" entries
                             = an effect icon from src/fxicon_data.h (tools/fx_icons_gen.py), "lit" = the current tile
assets/layout/*.lay          our layouts, copied
assets/font/Jost-500.ttf     -> font/ember16.ttf
Writes manifest_out.csv (id, our name, kind, w, h) and fails if a picture's size differs from the manifest, or from the
stock picture of the same id when --check-stock is given (a bigger op box would tile the picture).
"""
import argparse, csv, json, os, re, shutil, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
A = os.path.join(ROOT, "assets")


def hexa(tokens, v, alpha=None):
    c = tokens.get(v, v)
    if not re.match(r"^#[0-9a-fA-F]{6}$", c): raise SystemExit(f"unknown colour {v}")
    return c if alpha is None else "#%02x%s" % (int(round(alpha * 255)), c[1:])


def fill_svg(text, tokens, vars_):
    def sub(m):
        k = m.group(1)
        v = vars_.get(k, k)
        return tokens.get(v, v)
    out = re.sub(r"\{\{([^}]+)\}\}", sub, text)
    if "{{" in out or re.search(r'"\{[a-z.]+\}"', out): raise SystemExit("unfilled slot in svg")
    return out


def rect_path(x, y, w, h, r):
    r = max(0.0, min(r, w / 2, h / 2))
    return f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}"/>'


def frame_svg(W, H, st, tokens, round_=("tl", "tr", "bl", "br")):
    r, lw = st.get("r", 0), st.get("lw", 1)
    parts = []
    full = len(round_) == 4
    def shape(inset, fill=None, stroke=None, sw=1, fo=None):
        x, y, w, h = inset, inset, W - 2 * inset, H - 2 * inset
        rr = max(0.0, r - inset)
        attrs = f'fill="{fill or "none"}"' + (f' fill-opacity="{fo}"' if fo is not None else "") + (f' stroke="{stroke}" stroke-width="{sw}"' if stroke else "")
        if full:
            return f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{rr}" {attrs}/>'
        # rounded only on some corners (bars): a path
        k = {c: (rr if c in round_ else 0) for c in ("tl", "tr", "bl", "br")}
        d = (f"M{x + k['tl']} {y} H{x + w - k['tr']} " + (f"A{k['tr']} {k['tr']} 0 0 1 {x + w} {y + k['tr']} " if k['tr'] else "")
             + f"V{y + h - k['br']} " + (f"A{k['br']} {k['br']} 0 0 1 {x + w - k['br']} {y + h} " if k['br'] else "")
             + f"H{x + k['bl']} " + (f"A{k['bl']} {k['bl']} 0 0 1 {x} {y + h - k['bl']} " if k['bl'] else "")
             + f"V{y + k['tl']} " + (f"A{k['tl']} {k['tl']} 0 0 1 {x + k['tl']} {y} " if k['tl'] else "") + "Z")
        return f'<path d="{d}" {attrs}/>'
    if st.get("fill"): parts.append(shape(0, fill=hexa(tokens, st["fill"]), fo=st.get("fill_opacity")))
    if st.get("band"):                                         # a title band across the top (popups)
        bh, rr = st["band"]["h"], r
        parts.append(f'<path d="M0 {bh} V{rr} A{rr} {rr} 0 0 1 {rr} 0 H{W - rr} A{rr} {rr} 0 0 1 {W} {rr} V{bh} Z" fill="{hexa(tokens, st["band"]["fill"])}"/>')
    if st.get("gap"): parts.append(shape(lw + 0.5, stroke=hexa(tokens, st["gap"]), sw=1))
    if st.get("line"): parts.append(shape(lw / 2, stroke=hexa(tokens, st["line"]), sw=lw))
    return f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">' + "".join(parts) + "</svg>"


def _chunk(t, d):
    import struct, zlib
    return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)


def own_flat_png(path):
    """When the PNG at path is one colour everywhere, write it again with our own encoder: the same size, colour
    type and pixel (from the palette, as rendered), a "Software: EMBER16" tEXt chunk, no filter, zlib level 9.
    Returns 1 when rewritten."""
    import struct, zlib
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from assets_pack import uniform_png
    if not uniform_png(path):
        return 0
    d = open(path, "rb").read()
    w, h, depth, ct = struct.unpack(">IIBB", d[16:26])
    bpp = {0: 1, 2: 3, 4: 2, 6: 4}[ct]
    idat, o = b"", 8
    while o + 8 <= len(d):
        n, t = struct.unpack(">I4s", d[o:o + 8])
        if t == b"IDAT": idat += d[o + 8:o + 8 + n]
        o += 12 + n
    raw = zlib.decompress(idat)
    px = bytes(raw[1:1 + bpp])                                 # row 0's first pixel: every filter type leaves it as is
    rows = b"".join(b"\x00" + px * w for _ in range(h))
    out = (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, ct, 0, 0, 0))
           + _chunk(b"tEXt", b"Software\x00EMBER16 assets_build.py") + _chunk(b"IDAT", zlib.compress(rows, 9)) + _chunk(b"IEND", b""))
    open(path, "wb").write(out)
    return 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--render", required=True)
    ap.add_argument("--check-stock")
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "own_assets"))
    ap.add_argument("--variant", default="", help="day = the THEME DAY values of the palette (a full set of its own)")
    a = ap.parse_args()
    out = a.out
    pal = json.load(open(os.path.join(A, "palette.json")))
    tokens = dict(pal["tokens"])
    if a.variant: tokens.update(pal[a.variant])
    if os.path.isdir(out): shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "picture")); os.makedirs(os.path.join(out, "layout")); os.makedirs(os.path.join(out, "font"))
    # colours
    with open(os.path.join(out, "colors.csv"), "w") as f:
        f.write("# EMBER16 colours: id,#rrggbb,opacity  (from assets/palette.json)\n")
        # [day2] DAY: an id in day_ids shows that token's DAY value (the look the second mapping gave, palette.json _doc).
        # skin_op_color keeps a DAY value as it is unless it is also some token's night value: then 1 off in blue.
        alias = pal.get(a.variant + "_ids", {}) if a.variant else {}
        nights = {v.lower() for k, v in pal["tokens"].items() if k not in ("paper", "ink", "text.ink")}
        for cid, (tok, op) in pal["ids"].items():
            c = hexa(tokens, alias.get(cid, tok))
            if cid in alias and c.lower() in nights: c = "#%06x" % (int(c[1:], 16) ^ 1)
            f.write(f"{cid},{c},{op}\n")
    # token pairs (night value -> this set's value): code-drawn colours follow the palette in a variant (skin_op_color)
    with open(os.path.join(out, "tokens.csv"), "w") as f:
        f.write("# token,#dark,#this-set\n")
        for k, v in pal["tokens"].items(): f.write(f"{k},{v},{tokens[k]}\n")
    # layouts + font
    for n in sorted(os.listdir(os.path.join(A, "layout"))):
        if n.endswith(".lay"): shutil.copy(os.path.join(A, "layout", n), os.path.join(out, "layout", n))
    shutil.copy(os.path.join(A, "font", "Ember16Sans-Medium.ttf"), os.path.join(out, "font", "ember16.ttf"))

    jobs, made = [], []          # made: (id, name, kind, w, h)
    pic = lambda i: os.path.join(out, "picture", i + ".png")
    svg_ids = {e["id"] for e in json.load(open(os.path.join(A, "manifest", "svg.json")))["pictures"]}
    # text (an SVG entry of the same id wins: words on a drawn shape)
    for e in json.load(open(os.path.join(A, "manifest", "text.json"))):
        if e["id"] in svg_ids: continue
        col = hexa(tokens, e["color"])
        jobs.append({"out": pic(e["id"]), "w": e["w"], "h": e["h"], "texts": [dict(t, color=col) for t in e["texts"]]})
        made.append((e["id"], e.get("name", ""), "text", e["w"], e["h"]))
    # svg (+ text)
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import fx_icons_gen as fxi
    fxicons, fxtones = fxi.load()
    for e in json.load(open(os.path.join(A, "manifest", "svg.json")))["pictures"]:
        if e.get("fxicon"):                                    # [fxicons3] the same maps and tones as the app draws
            fxi.png(pic(e["id"]), e["w"], e["h"], fxi.rgba(fxicons[e["fxicon"]][e["w"]], fxtones[1 if a.variant == "day" else 0][e["lit"]]))
            made.append((e["id"], e.get("name", ""), "fxicon", e["w"], e["h"])); continue
        j = {"out": pic(e["id"]), "w": e["w"], "h": e["h"]}
        if e.get("svg"): j["svg"] = fill_svg(open(os.path.join(A, "svg", e["svg"])).read(), tokens, e.get("vars", {}))
        if e.get("texts"): j["texts"] = [dict(t, color=hexa(tokens, t["color"])) for t in e["texts"]]
        jobs.append(j); made.append((e["id"], e.get("name", ""), "svg", e["w"], e["h"]))
    # frames: (corner + mid + corner) square drawing, cut into 9 pieces
    fr = json.load(open(os.path.join(A, "manifest", "frames.json")))
    for f in fr["frames"]:
        (cw, ch), (mw0, mh0) = f["corner"], f["mid"]
        for state, style in f["states"].items():
            ov = f.get("sizes", {}).get(state, {})          # odd stock piece sizes ("cl": [16, 16]) the code tiles
            mw = max([mw0] + [v[0] for k, v in ov.items() if k[1] == "c"])
            mh = max([mh0] + [v[1] for k, v in ov.items() if k[0] == "c"])
            W, H = 2 * cw + mw, 2 * ch + mh
            base = f["base"] + ("_" + state if state else "")
            xs = {"l": (0, cw), "c": (cw, mw0), "r": (cw + mw, cw)}
            ys = {"t": (0, ch), "c": (ch, mh0), "b": (ch + mh, ch)}
            crops = []
            for yk, (y, h0) in ys.items():
                for xk, (x, w0) in xs.items():
                    pid = f"{base}_{yk}{xk}"
                    w, h = ov.get(yk + xk, (w0, h0))
                    crops.append({"out": pic(pid), "x": x, "y": y, "w": w, "h": h})
                    made.append((pid, f["name"] + (("." + state) if state else "") + f".{yk}{xk}", "frame", w, h))
            jobs.append({"out": "", "w": W, "h": H, "svg": frame_svg(W, H, fr["styles"][style], tokens), "crops": crops})
    for b in fr["bars"]:
        e, m, L = b["end"], b["mid"], b["len"]
        rnd = {"both": ("tl", "tr", "bl", "br"), "left": ("tl", "bl"), "right": ("tr", "br"), "none": ()}[b["round"]]
        if b["dir"] == "v": rnd = {"both": ("tl", "tr", "bl", "br"), "none": ()}.get(b["round"], ())
        for state, style in b["states"].items():
            base = b["base"] + ("_" + state if state else "")
            if b["dir"] == "h":
                W, H = 2 * e + m, L
                segs = {"l": (0, 0, e, L), "c": (e, 0, m, L), "r": (e + m, 0, e, L)}
            else:
                W, H = L, 2 * e + m
                segs = {"t": (0, 0, L, e), "c": (0, e, L, m), "b": (0, e + m, L, e)}
            crops = []
            for k, (x, y, w, h) in segs.items():
                crops.append({"out": pic(f"{base}_{k}"), "x": x, "y": y, "w": w, "h": h})
                made.append((f"{base}_{k}", b["name"] + (("." + state) if state else "") + "." + k, "bar", w, h))
            st = dict(fr["styles"][style])
            jobs.append({"out": "", "w": W, "h": H, "svg": frame_svg(W, H, st, tokens, rnd), "crops": crops})
    jf = os.path.join(out, "jobs.json")
    json.dump(jobs, open(jf, "w"))
    r = subprocess.run([a.render, jf, os.path.join(A, "font", "Ember16Sans-Medium.ttf")], capture_output=True, text=True)
    print(r.stdout.strip() or r.stderr.strip())
    os.remove(jf)
    if r.returncode != 0: raise SystemExit("render failed")
    # [overnight] one-colour tiles (a frame's flat crops): written by our own encoder below, so none can come out
    # byte-identical to a file of the stock skin (a plain tile from any libpng is the same bytes for the same pixels)
    nflat = sum(own_flat_png(pic(m[0])) for m in made)
    print(f"own one-colour tiles: {nflat} written by assets_build.py's encoder")
    # checks: our size, and the stock picture's size (when given)
    bad = 0
    ids = {}
    for pid, name, kind, w, h in made:
        if pid in ids: print("duplicate id", pid); bad += 1
        ids[pid] = (name, kind, w, h)
        got = subprocess.run(["magick", "identify", "-format", "%w %h", pic(pid)], capture_output=True, text=True).stdout.split()
        if got != [str(w), str(h)]: print("size", pid, got, "want", w, h); bad += 1
        if a.check_stock:
            sp = os.path.join(a.check_stock, "picture", pid + ".png")
            if os.path.exists(sp):
                s = subprocess.run(["magick", "identify", "-format", "%w %h", sp], capture_output=True, text=True).stdout.split()
                if s != [str(w), str(h)]: print("stock size differs", pid, "ours", w, h, "stock", s); bad += 1
            else:
                print("not a stock picture id (never asked for):", pid); bad += 1
    with open(os.path.join(out, "manifest_out.csv"), "w", newline="") as f:
        wr = csv.writer(f); wr.writerow(["id", "name", "kind", "w", "h"])
        for pid in sorted(ids): wr.writerow([pid, *ids[pid]])
    print(f"own assets: {len(ids)} pictures, {len(os.listdir(os.path.join(out, 'layout')))} layouts, {len(pal['ids'])} colours -> {out}")
    if bad: raise SystemExit(f"{bad} problems")


if __name__ == "__main__":
    main()
