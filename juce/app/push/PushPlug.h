// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [push2plug] A plug-in's parameters on the Push encoders, Live device-style (docs/PUSH2_MAPPING.md "Plug-in
// parameters"). DEVICE on a plug-in's SCREEN / KNOBS block (PLUGIN track, plug-in up) or on PLUGIN FX (effect up):
//  - banks of 8: first the plug-in's own favourites (its clap.remote-controls pages, 8 slots each; or the screen/1 knob
//    bank, 6), then every other parameter of the SP-16 pager's list (SPEC 6.2: automatable, visible, writable) in
//    groups of 8, in the plug-in's order. A bank's name = its page name, else the group's module (CLAP module path), else
//    PARAMETERS.
//  - encoders 1-8 = the bank's parameters: continuous = 128 steps a sweep (Config::stepTicks ticks a step), stepped =
//    one value per step (lists of <= 16 values slower, as MIX); fine (Shift held, touch-and-hold, Select) = 4x finer.
//  - Page < > = previous / next bank (Shift + Page = first / last); Delete + touch = the parameter's default.
//  - touched: the status line shows the full module / name and value (the columns cut long names with U+2026 at one
//    fixed size each: name 12 px, value 18 px, never shrunk per name).
// Values are read from the plug-in at every page build (Core::tick: every 33 ms busy, 250 ms idle), so a change made on
// the SP-16, by the plug-in itself or by our own edit shows within a frame; the View is compared bytewise, so an idle
// page sends nothing. Plain C++: everything through push::Host (UI thread = the CLAP main thread).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "PushHost.h"
#include "PushView.h"

namespace push
{
// plug-in text -> what Ember16 Sans draws (ASCII + a few marks): degree / micro / minus / plus-minus spelled out, other
// non-ASCII as '?'; upper = uppercase (names, as the SP-16 dock)
inline void plugText (const char* in, char* out, int n, bool upper)
{
    if (n <= 0) return;
    int o = 0;
    auto put = [&] (const char* s) { for (; *s && o < n - 1; ++s) out[o++] = *s; };
    for (const unsigned char* p = (const unsigned char*) (in != nullptr ? in : ""); *p && o < n - 1;)
    {
        const unsigned char c = *p;
        if (c < 0x80)
        {
            char ch = c >= 32 && c <= 126 ? (char) c : ' ';
            if (upper && ch >= 'a' && ch <= 'z') ch = (char) (ch - 32);
            out[o++] = ch; ++p; continue;
        }
        int cp = 0, k = 0;
        if ((c & 0xe0) == 0xc0) { cp = c & 0x1f; k = 1; } else if ((c & 0xf0) == 0xe0) { cp = c & 0x0f; k = 2; } else if ((c & 0xf8) == 0xf0) { cp = c & 0x07; k = 3; }
        ++p;
        for (int i = 0; i < k && (*p & 0xc0) == 0x80; ++i, ++p) cp = cp << 6 | (*p & 0x3f);
        switch (cp)
        {
            case 0x00b0: put (upper ? "DEG" : "deg"); break;
            case 0x00b5: case 0x03bc: put (upper ? "U" : "u"); break;
            case 0x2212: case 0x2013: case 0x2014: put ("-"); break;
            case 0x00b1: put ("+-"); break;
            case 0x00d7: put ("x"); break;
            case 0x00a0: put (" "); break;
            case 0x2026: put ("..."); break;
            default: put ("?"); break;
        }
    }
    out[o] = 0;
}

class PlugDevice
{
public:
    explicit PlugDevice (Host& h) : host (h) {}
    struct Bank { char name[48] {}; uint32_t ids[8]; int idx[8]; };
    // ---- the parameter list + banks, rebuilt when the instance / its list / its pages change ----
    bool refresh()
    {
        PlugShown s;
        if (! host.plugShown (s)) { on = false; return false; }
        on = true;
        const bool same = s.track == shown.track && s.fx == shown.fx && s.instance == shown.instance && s.serial == shown.serial && built;
        const bool newInstance = ! built || s.track != shown.track || s.fx != shown.fx || s.instance != shown.instance;
        shown = s;
        if (same) return true;
        rebuild();
        built = true;
        int& b = bankOf();
        if (newInstance && seen[shown.fx ? 1 : 0][shown.track & 15] != shown.instance) { b = 0; seen[shown.fx ? 1 : 0][shown.track & 15] = shown.instance; }
        b = std::max (0, std::min (b, (int) banks.size() - 1));
        for (auto& a : acc) a = 0;
        return true;
    }
    bool active() const { return on; }
    int bankCount() const { return (int) banks.size(); }
    int bank() const { return on ? std::max (0, std::min (bankRef(), (int) banks.size() - 1)) : 0; }
    const Bank* current() const { return on && ! banks.empty() ? &banks[(size_t) bank()] : nullptr; }
    const PlugParamInfo* param (int slot) const
    {
        const Bank* b = current();
        if (b == nullptr || slot < 0 || slot > 7 || b->idx[slot] < 0) return nullptr;
        return &params[(size_t) b->idx[slot]];
    }
    // Page < >: dir -1 / +1, Shift = the first / last bank; true when the bank moved
    bool page (int dir, bool toEnd)
    {
        if (! on || banks.empty()) return false;
        int& b = bankOf();
        const int was = b, last = (int) banks.size() - 1;
        b = toEnd ? (dir < 0 ? 0 : last) : std::max (0, std::min (last, b + dir));
        if (b != was) for (auto& a : acc) a = 0;
        return b != was;
    }
    bool canPage (int dir) const { return on && (dir < 0 ? bank() > 0 : bank() < (int) banks.size() - 1); }
    // encoder slot turned (ticks already shaped by Core); stepTicks = Config::stepTicks
    bool turn (int slot, int ticks, bool fine, int stepTicks)
    {
        const PlugParamInfo* p = param (slot);
        if (p == nullptr || p->readonly || ticks == 0) return false;
        const double span = p->max - p->min;
        if (! (span > 0.0) || ! std::isfinite (span)) return false;
        double v = host.plugValue (p->id);
        if (! std::isfinite (v)) v = p->def;
        if (p->stepped)
        {
            const int per = (span <= 16.0 ? stepTicks * 7 : stepTicks) * (fine ? 4 : 1);
            if ((acc[slot] > 0 && ticks < 0) || (acc[slot] < 0 && ticks > 0)) acc[slot] = 0;
            acc[slot] += ticks;
            const int n = acc[slot] / std::max (1, per);
            acc[slot] -= n * std::max (1, per);
            if (n == 0) return false;
            v = std::round (v) + n;
        }
        else v += ticks * span / (128.0 * std::max (1, stepTicks) * (fine ? 4.0 : 1.0));
        v = std::max (p->min, std::min (p->max, v));
        host.plugSetValue (p->id, v);
        return true;
    }
    bool reset (int slot)
    {
        const PlugParamInfo* p = param (slot);
        if (p == nullptr || p->readonly) return false;
        host.plugSetValue (p->id, std::max (p->min, std::min (p->max, p->def)));
        return true;
    }
    // the 8 columns + the status line (touched: the hint row = the full name and value)
    void view (View& v, const bool* touched) const
    {
        const Bank* b = current();
        char nm[48]; plugText (shown.name, nm, sizeof nm, true);
        char bn[48]; plugText (b != nullptr ? b->name : "", bn, sizeof bn, true);
        // the bank first: the context holds 63 bytes and the status line cuts from the end (the pad mode's context follows)
        char bk[16] = "";
        if (banks.size() > 1) std::snprintf (bk, sizeof bk, "BANK %d/%d . ", bank() + 1, (int) banks.size());
        std::snprintf (v.context, sizeof v.context, "%s%.22s . %.18s", bk, bn, nm);
        std::snprintf (v.note, sizeof v.note, "%s%s . %s", bk, bn, nm);      // [pushlook2] under the bars; a touched one: its whole name
        for (int i = 0; i < 8; ++i)
        {
            auto& c = v.col[i];
            c.plug = true;
            c.touched = touched[i];
            const PlugParamInfo* p = param (i);
            if (p == nullptr) { if (i == 0 && b == nullptr) PUSH_SET (c.pname, "NO PARAMETERS"); continue; }
            plugText (p->name, c.pname, sizeof c.pname, true);
            double x = host.plugValue (p->id);
            if (! std::isfinite (x)) x = p->def;
            char raw[64]; host.plugValueText (p->id, x, raw, sizeof raw);
            plugText (raw, c.pvalue, sizeof c.pvalue, false);
            const double span = p->max - p->min;
            c.pos = span > 0.0 && std::isfinite (span) ? (int) std::lround (std::max (0.0, std::min (1.0, (x - p->min) / span)) * 1000.0) : -1;
            c.centred = p->min < 0.0 && p->max > 0.0;
            c.dim = p->readonly;
            if (touched[i])
            {
                char md[64], full[64], val[64];
                plugText (p->module, md, sizeof md, true); plugText (p->name, full, sizeof full, true); plugText (raw, val, sizeof val, false);
                std::snprintf (v.note, sizeof v.note, "%s%s%s%s  =  %s%s", bk, md, md[0] ? " > " : "", full, val, p->readonly ? "  (READ ONLY)" : "");
            }
        }
    }
    const PlugShown& info() const { return shown; }
    int paramCount() const { return (int) params.size(); }

private:
    int& bankOf() { return bankIdx[shown.fx ? 1 : 0][shown.track & 15]; }
    int bankRef() const { return bankIdx[shown.fx ? 1 : 0][shown.track & 15]; }
    int indexOf (uint32_t id) const { for (size_t i = 0; i < params.size(); ++i) if (params[i].id == id) return (int) i; return -1; }
    void rebuild()
    {
        params.clear(); banks.clear();
        const int n = host.plugParamCount();
        for (int i = 0; i < n; ++i) { PlugParamInfo p; if (host.plugParamInfo (i, p) && p.id != kNoParam) params.push_back (p); }
        std::vector<char> used (params.size(), 0);
        const int np = host.plugPageCount();
        for (int i = 0; i < np; ++i)
        {
            PlugPage pg;
            if (! host.plugPage (i, pg)) continue;
            Bank b; int any = 0;
            std::snprintf (b.name, sizeof b.name, "%s", pg.name[0] ? pg.name : "PAGE");
            for (int k = 0; k < 8; ++k)
            {
                b.ids[k] = pg.ids[k]; b.idx[k] = pg.ids[k] == kNoParam ? -1 : indexOf (pg.ids[k]);
                if (b.idx[k] < 0) { b.ids[k] = kNoParam; continue; }
                used[(size_t) b.idx[k]] = 1; ++any;
            }
            if (any > 0) banks.push_back (b);
        }
        // the rest of the pager's list (none listed: every writable visible one, as the SP-16 pager)
        std::vector<int> rest;
        for (size_t i = 0; i < params.size(); ++i) if (! used[i] && params[i].listed) rest.push_back ((int) i);
        for (size_t s = 0; s < rest.size(); s += 8)
        {
            Bank b;
            for (int k = 0; k < 8; ++k) { b.ids[k] = kNoParam; b.idx[k] = -1; }
            bool sameModule = true;
            for (int k = 0; k < 8 && s + (size_t) k < rest.size(); ++k)
            {
                const auto& p = params[(size_t) rest[s + (size_t) k]];
                b.ids[k] = p.id; b.idx[k] = rest[s + (size_t) k];
                sameModule = sameModule && std::strcmp (p.module, params[(size_t) rest[s]].module) == 0;
            }
            const char* m = params[(size_t) rest[s]].module;
            const char* l = params[(size_t) rest[std::min (rest.size() - 1, s + 7)]].module;
            if (sameModule && m[0]) std::snprintf (b.name, sizeof b.name, "%s", m);
            else if (m[0] && l[0]) std::snprintf (b.name, sizeof b.name, "%.20s - %.20s", m, l);   // the modules it spans
            else std::snprintf (b.name, sizeof b.name, "PARAMETERS");
            banks.push_back (b);
        }
    }
    Host& host;
    PlugShown shown;
    bool on = false, built = false;
    std::vector<PlugParamInfo> params;
    std::vector<Bank> banks;
    int bankIdx[2][16] {};
    uint32_t seen[2][16] {};
    int acc[8] {};
};
} // namespace push
