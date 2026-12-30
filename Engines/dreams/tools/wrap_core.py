#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# DREAMS engine (EMBER16): make Mutable Dreams' engine (upstream/app/dsp/dreams.cpp, file-static state, one instance
# per process) into ONE C++ class, `MdCore`, so that every EMBER16 instrument has its own Dreams in its engine state
# memory (several DREAMS tracks, buffers in host-given memory, nothing global). Mechanical, no hand edits:
#   - the .inc files dreams.cpp includes are inlined;
#   - the anonymous namespace and the extern "C" blocks are dissolved: every file-scope variable and function becomes
#     a member (static dropped); constexpr constants stay static constexpr; initialised const tables become
#     `inline static const` (shared, read only);
#   - forward declarations of functions defined later are dropped (a member may not be redeclared);
#   - prototypes of functions defined elsewhere (the Mutable Instruments units' md_ram_* entry points) move out of
#     the class, as extern "C";
#   - `md_far(&f)(...)` (the FM-1's "call through a volatile pointer" helper) becomes a plain call `f(...)`;
#   - md_clap_seq_off / md_clap_note_out / md_clap_block (the CLAP glue's) become members the engine defines
#     (dreams_e16_members.inc, included at the end of the class).
# The arithmetic is untouched, so the sound is the CLAP port's (tools/dreams_null_test.cpp checks it).
# usage: wrap_core.py upstream/app/dsp/dreams.cpp gen/md_core_class.h
import re, sys, os

src, dst = sys.argv[1], sys.argv[2]
d = os.path.dirname(src)

def inline(path, seen):
    out = []
    for line in open(path, encoding='utf-8'):
        m = re.match(r'\s*#include\s+"([^"]+\.inc|grids_map\.h)"', line)
        if m and os.path.exists(os.path.join(d, m.group(1))):
            out.append('/* ---- %s ---- */\n' % m.group(1))
            out.append(inline(os.path.join(d, m.group(1)), seen))
            out.append('/* ---- end %s ---- */\n' % m.group(1))
        else:
            out.append(line)
    return ''.join(out)

text = inline(src, set())
# resolve the build configuration's conditionals first (the CLAP port's: PLAT_HOST, MD_CLAP_NOTES, the engine unions,
# MD_EMBER16_OPT; no FM-1 device paths, workers, profiler, test hooks). The NEON conditions stay (per target).
import subprocess
UNIFDEF = ('-DPLAT_HOST -DMD_CLAP_NOTES -DMD_ENGINE_UNION -DMD_ELEMENTS_BODY_UNION -DMD_EMBER16_OPT -DTEST '
           '-UMD_MIX_DEVICE -UMD_CPU2_FX_DEVICE -UMD_CPU2_FX -UMD_SOURCE_MIX_PIPELINE -UMD_MIX_PIPELINE -UMD_PROFILE '
           '-UFM1B_UAC_CH -UMD_DSP_RAM -UMD_DSP_IN_RAM -UMD_PORT_PERFORMANCE -UMD_FX_PROBE -UMD_MIX_POISON '
           '-UMD_MELLOW_SOURCE_PIPELINE -UMD_MIX_DEVICE_TEST -UMD_SOURCE_READY_HOST_TEST -UMD_CPU2_FAULT_TEST '
           '-UMD_UNION_POISON_TEST -UMD_FX_NEGATIVE').split()
text = subprocess.run(['unifdef', '-b'] + UNIFDEF, input=text, capture_output=True, text=True).stdout
i = text.index('\nnamespace {\n')
pre, body = text[:i + 1], text[i + len('\nnamespace {\n'):]

# ---- split the body into top-level items (depth 0), dissolving extern "C" { } and the namespace's closing brace ----
items = []          # (kind, text, in_extern_c)
cur = []
depth = 0
dissolve = []       # stack: depth at which a dissolved brace was opened
k = 0
n = len(body)
extc = 0
def flush(kind='item'):
    global cur
    t = ''.join(cur)
    if t.strip():
        items.append((kind, t, extc > 0))
    elif t:
        items.append(('ws', t, False))
    cur = []
at_line_start = True
while k < n:
    c = body[k]
    # preprocessor line at depth 0 = its own item (inside a function it stays in the text)
    if depth == 0 and c == '#' and body[body.rfind('\n', 0, k) + 1:k].strip() == '':
        m = True
        if m:
            e = k
            while True:
                e2 = body.find('\n', e)
                if e2 < 0: e2 = n
                if body[e2 - 1] == '\\': e = e2 + 1; continue
                break
            flush()
            items.append(('pp', body[k:e2 + 1], extc > 0))
            k = e2 + 1
            at_line_start = True
            continue
    if depth == 0:
        m = re.match(r'extern "C"\s*\{', body[k:k + 40])
        if m:
            flush()
            dissolve.append(depth); extc += 1
            k += m.end()
            continue
    if body.startswith('//', k):
        e = body.find('\n', k); e = n if e < 0 else e
        cur.append(body[k:e]); k = e; continue
    if body.startswith('/*', k):
        e = body.find('*/', k) + 2
        cur.append(body[k:e]); k = e; continue
    if c == '"' or c == "'":
        e = k + 1
        while body[e] != c:
            e += 2 if body[e] == '\\' else 1
        cur.append(body[k:e + 1]); k = e + 1; at_line_start = False; continue
    if c == '{':
        depth += 1
    elif c == '}':
        if depth == 0 or (dissolve and dissolve[-1] == depth - 0 and depth == dissolve[-1] and False):
            pass
        if depth == 0:
            # closes a dissolved brace (extern "C" block) or the namespace
            flush()
            if dissolve: dissolve.pop(); extc -= 1
            k += 1
            continue
        depth -= 1
        cur.append(c); k += 1
        if depth == 0:
            # end of a function / struct body: a following ';' belongs to it
            m = re.match(r'[ \t]*;', body[k:k + 20])
            if m: cur.append(body[k:k + m.end()]); k += m.end()
            flush()
        at_line_start = False
        continue
    elif c == ';' and depth == 0:
        cur.append(c); k += 1; flush(); at_line_start = False; continue
    cur.append(c)
    at_line_start = (c == '\n') or (at_line_start and c in ' \t')
    k += 1
flush()

def head_of(t):
    s = re.sub(r'//[^\n]*', '', t)
    s = re.sub(r'/\*.*?\*/', '', s, flags=re.S)
    return s.strip()

defined = set()
for kind, t, _ in items:
    if kind != 'item': continue
    h = re.sub(r'__attribute__\(\(.*?\)\)\s*', '', head_of(t))
    h = re.sub(r'\bMD_HOT_RAM\s*', '', h)
    if '{' in h:
        m = re.match(r'([^({=;]*?)\b(\w+)\s*\(', h)
        if m and '=' not in m.group(1): defined.add(m.group(2))

MEMBERIZE = {'md_clap_note_out', 'md_clap_block', 'md_clap_seq_off'}
out_items, moved, local_statics = [], [], []
for kind, t, ext in items:
    if kind == 'ws':
        out_items.append(t); continue
    if kind == 'pp':
        if re.match(r'\s*#include\s*<(arm_neon|sanitizer)', t): continue
        out_items.append(t); continue
    h = head_of(t)
    lead = t[:len(t) - len(t.lstrip())]
    if not h:
        out_items.append(t); continue
    # prototypes
    proto = not h.startswith('static_assert') and '{' not in h and h.endswith(');') and '(' in h and '=' not in h.split('(')[0]
    if proto or re.match(r'extern\s+\w', h):
        names = re.findall(r'\b(\w+)\s*\(', h)
        name = names[0] if names else ''
        if 'extern int md_clap_seq_off' in h:
            out_items.append(lead + 'int md_clap_seq_off=0;\n'); continue
        if proto:
            # several prototypes on one line: drop those defined here or memberized, keep the rest outside
            keep = []
            for p in re.findall(r'[^;]*\)\s*;', h):
                nm = re.findall(r'\b(\w+)\s*\(', p)
                nm = nm[0] if nm else ''
                if nm in defined or nm in MEMBERIZE: continue
                keep.append(p.strip())
            for p in keep:
                p = re.sub(r'^static\s+', '', p)
                moved.append(('extern "C" ' if ext and not p.startswith('extern') else '') + p)
            continue
    # function-local non-const statics: reported (they would be shared by every instance)
    for m in re.finditer(r'[{;]\s*static\s+(?!const\b|constexpr\b)([^;=(]*)', h):
        if '{' in h: local_statics.append(m.group(0)[:80])
    t2 = t
    body_start = len(t) - len(t.lstrip())
    rest = t[body_start:]
    # leading comments stay; operate on the declaration head after them
    m = re.match(r'((?:\s*(?://[^\n]*\n|/\*.*?\*/))*\s*)', rest, flags=re.S)
    cpre, decl = rest[:m.end()], rest[m.end():]
    decl = re.sub(r'^extern\s+"C"\s+', '', decl)
    if re.match(r'constexpr\b', decl): decl = 'static ' + decl
    elif re.match(r'static\s+constexpr\s+[A-Z]\w*\s+\w+\s*\[', decl): decl = re.sub(r'^static\s+constexpr', 'inline static const', decl)
    elif re.match(r'static\s+constexpr\b', decl): pass
    elif re.match(r'static\s+const\s+char\s*\*\s*\w+\s*\[\w*\]\s*=', decl): decl = 'inline ' + decl
    elif re.match(r'static\s+const\b', decl) and '(' not in decl.split('=')[0] and '=' in decl and not re.match(r'static\s+const\s+[\w:<>]+\s*\*', decl):
        decl = 'inline ' + decl
    else:
        decl = re.sub(r'^static\s+', '', decl)
        decl = re.sub(r'^(alignas\([^)]*\))\s+static\s+', r'\1 ', decl)
        decl = re.sub(r'^(template\s*<[^>]*>)\s*static\s+', r'\1 ', decl)
    out_items.append(t[:body_start] + cpre + decl)

body2 = ''.join(out_items)
body2 = re.sub(r'md_far\(&(\w+)\)', r'\1', body2)
# room_decay_for's one-entry cache (function-local statics would be shared by every instance): recompute instead (the
# same value: a pure function of its argument)
body2 = body2.replace('static int last=-1;static float value;', 'int last=-1;float value;')
# Dreams' own voices never play in the instrument (EMBER16 voices do, hv_start does fire()'s work): the sequencer's
# fire() / kit_fire() become the engine's (no-ops, dreams_e16_members.inc); the originals stay, renamed
for a, b in (('void fire(unsigned i,float note,float velocity) {', 'void fire_dreams(unsigned i,float note,float velocity) {'),
             ('void kit_fire(unsigned pad,float velocity){', 'void kit_fire_dreams(unsigned pad,float velocity){')):
    assert body2.count(a) == 1, a
    body2 = body2.replace(a, b)

pre += '\n#if defined(__ARM_NEON) || defined(__ARM_NEON__)\n#include <arm_neon.h>\n#endif\n'
pre += '\n'.join(moved) + '\n'
hdr = ('/* GENERATED by Engines/dreams/tools/wrap_core.py from upstream/app/dsp/dreams.cpp: do not edit. GPL-3.0-only. */\n'
       '#pragma once\n')
open(dst, 'w', encoding='utf-8').write(hdr + pre + '\nstruct MdCore {\n' + body2 +
                                       '\n#include "dreams_e16_members.inc"\n};\n')
sys.stderr.write('wrap_core: %d items, %d prototypes moved out, defined %d\n' % (len(items), len(moved), len(defined)))
for s in local_statics: sys.stderr.write('  local static: %s\n' % s.replace('\n', ' '))
