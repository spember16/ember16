// [push2mod] MOD = the selected track's MOD matrix on Push (docs/PUSH2_MAPPING.md 3.15, user-approved design 2026-12-20).
// The SP-16 MOD pages (pages/ModPages.h) show the same table and re-read it when Push changes it.
//  - display: the 8 rows as 8 columns, "SOURCE ›" over the DESTINATION short name (CHO1 RATE, AFTTCH ...: one fixed
//    size per list, never shrunk per name), the AMOUNT arc (centred), the VIA chip, a live NOW bar.
//  - encoders 1-8 = AMOUNT of rows 1-8; Shift + encoder = VIA DEPTH.
//  - upper button i = select row i (again = back to the 8 rows): encoders 1 SOURCE, 2 DESTINATION, 3 AMOUNT, 4 VIA,
//    5 VIA DEPTH. SOURCE / DESTINATION / VIA open the SP-16 page's own drop-down, driven by the Push list browser
//    (encoders / Select pick, as every list). Delete + upper = clear the row.
//  - lower buttons = tracks 1-8 / 9-16 (the table follows the selected track).
//  - QUICK ASSIGN (Core, any Device page): hold Select + touch encoder 1-6 = that dock knob becomes the DESTINATION of
//    the next free row, then its SOURCE list opens; cancelled = the row goes again.
// Undo: none (the SP-16 has none for MOD edits). Plain C++.
#pragma once
#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "PushDisplayModes.h"
#include "PushModes.h"

namespace push
{
class ModDisplay : public DisplayMode
{
public:
    explicit ModDisplay (Host& h) : host (h) {}
    const char* name() const override { return "MOD"; }
    Page page() const override { return Page::TrackMenu; }
    int row = -1;                                              // the row being edited, -1 = the 8 rows
    std::function<void()> openXy;                              // Core: Shift + upper 8 = XY (the SP-16 page's XY PAD button)
    bool button (int c, bool down, const Mods& m) override
    {
        const bool up = c >= cc::UpperFirst && c <= cc::UpperLast, lo = c >= cc::LowerFirst && c <= cc::LowerLast;
        if (! up && ! lo) return false;
        if (! down) return true;
        const int i = c - (up ? cc::UpperFirst : cc::LowerFirst);
        if (lo)
        {
            const int t = host.selectedTrack() / 8 * 8 + i;
            host.selectTrack (t); row = -1;
            act ("MOD track %d%s", t + 1, host.modAvailable (t) ? "" : " (no MOD table on this track)");
            return true;
        }
        const int t = host.selectedTrack();
        if (! host.modAvailable (t)) { act ("not available (track %d has no MOD table)", t + 1); return true; }
        if (m.shift && i == 7) { if (openXy) openXy(); return true; }
        if (m.del) { host.modClear (t, i); act ("MOD row %d cleared", i + 1); return true; }
        row = row == i ? -1 : i;
        act (row < 0 ? "MOD: the 8 rows" : "MOD row %d: SOURCE / DESTINATION / AMOUNT / VIA / VIA DEPTH", i + 1);
        return true;
    }
    void encoder (int i, int ticks, bool fine, const Mods& m) override
    {
        const int t = host.selectedTrack();
        if (! host.modAvailable (t)) { act ("not available (track %d has no MOD table)", t + 1); return; }
        int r = i, what = m.shift ? 1 : 0;
        if (row >= 0)
        {
            r = row;
            static const char* nm[5] = { "SOURCE", "DESTINATION", "AMOUNT", "VIA", "VIA DEPTH" };
            if (i == 0 || i == 1 || i == 3)
            {   // a list: the SP-16 page's drop-down, the Push list browser takes over
                const int kind = i == 0 ? 1 : i == 1 ? 3 : 2;
                if (host.modOpenList (t, r, kind)) act ("MOD row %d %s list", r + 1, nm[i]); else act ("not available (MOD list)");
                return;
            }
            if (i > 4) { act ("not used (MOD row)"); return; }
            what = i == 4 ? 1 : 0;
        }
        ModRowInfo ri;
        if (! host.modRow (t, r, ri) || ri.src < 0) { act ("MOD row %d empty (select it: upper %d, then SOURCE)", r + 1, r + 1); return; }
        if (what == 1 && ri.via < 0) { act ("MOD row %d has no VIA", r + 1); return; }
        const int n = acc[i & 7].take (ticks, fine ? 2 : 1);
        if (n == 0) return;
        host.modNudge (t, r, what, n);
        host.modRow (t, r, ri);
        act ("MOD row %d %s %d", r + 1, what ? "VIA DEPTH" : "AMOUNT", what ? ri.viaDepth : ri.amount);
    }
    void paint (Surface& s) override
    {
        const int t = host.selectedTrack(), b = t / 8 * 8;
        const bool ok = host.modAvailable (t);
        for (int i = 0; i < 8; ++i)
        {
            ModRowInfo ri; const bool used = ok && host.modRow (t, i, ri) && ri.src >= 0;
            s.setCc (cc::UpperFirst + i, ! ok ? col::Off : i == row ? col::White : used ? col::Orange : col::PushDarkGrey);
            const int c = host.trackColour (b + i);
            s.setCc (cc::LowerFirst + i, b + i == t ? col::track (c) : col::trackDim (c));
        }
    }
    const Mods* mods = nullptr;                                // [pushlook2] Core's held modifiers
    void view (View& v, double) override
    {
        const int t = host.selectedTrack(), b = t / 8 * 8;
        const bool ok = host.modAvailable (t);
        v.style = View::Style::Knobs;
        std::snprintf (v.mode, sizeof v.mode, "MOD · TRACK %d", t + 1);
        for (int i = 0; i < 8; ++i) trackButton (v.lower[i], host, b + i, b + i == t);
        if (! ok) { PUSH_SET (v.context, "no MOD table on this track"); return; }
        const int px = host.modDestNames() != nullptr ? listPx (*host.modDestNames()) : 0;
        v.pic.kind = PicData::Mod; v.pic.firstCol = 8; v.pic.sel = (int8_t) row;
        int used = 0;
        ModRowInfo rows[8];
        for (int i = 0; i < 8; ++i)
        {
            host.modRow (t, i, rows[i]);
            used += rows[i].src >= 0;
            auto& u = v.upper[i];
            std::snprintf (u.label, sizeof u.label, "ROW %d", i + 1);
            u.lit = i == row;
        }
        if (row >= 0)
        {
            const auto& r = rows[row];
            v.pic.single = true;
            const bool e = r.src < 0;
            auto knob = [&] (int i, const char* n, const char* val, int pos, bool dim) { auto& c = v.col[i]; PUSH_SET (c.name, n); PUSH_SET (c.value, val); c.pos = pos; c.dim = dim; c.touched = touched[i]; };
            char a[16], d[16];
            std::snprintf (a, sizeof a, "%+d", r.amount);
            std::snprintf (d, sizeof d, "%d %%", r.viaDepth);
            knob (0, "SOURCE", e ? "-" : r.srcName, -1, false);
            knob (1, "DESTINATION", r.dest ? r.destName : "-", -1, false);
            v.col[1].listPx = px;
            knob (2, "AMOUNT", e ? "-" : a, e ? -1 : 500 + r.amount * 5, e); v.col[2].centred = true;
            knob (3, "VIA", r.via < 0 ? "-" : r.viaName, -1, e);
            knob (4, "VIA DEPTH", r.via < 0 ? "-" : d, r.via < 0 ? -1 : r.viaDepth * 10, r.via < 0);
            std::snprintf (v.context, sizeof v.context, "ROW %d · ENC 1 2 4 = LISTS", row + 1);
            if (! e) { v.pic.nowOn[2] = true; v.pic.now[2] = (int16_t) r.now; }
            return;
        }
        for (int i = 0; i < 8; ++i)
        {
            const auto& r = rows[i];
            auto& c = v.col[i];
            c.touched = touched[i];
            if (r.src < 0) { std::snprintf (c.name, sizeof c.name, "ROW %d", i + 1); PUSH_SET (c.value, "-"); c.dim = true; continue; }
            if (r.via >= 0) std::snprintf (c.name, sizeof c.name, "%.4s\xc2\xb7%.5s \xe2\x80\xba", r.srcName, r.viaName);   // "LFO·DIST ›"
            else std::snprintf (c.name, sizeof c.name, "%s \xe2\x80\xba", r.srcName);           // "X ›"
            PUSH_SET (c.value, r.dest ? r.destName : "-");
            c.listPx = px;
            c.pos = 500 + r.amount * 5; c.centred = true;
            if (r.via >= 0 && mods != nullptr && mods->shift) std::snprintf (c.chip, sizeof c.chip, "VIA %d %%", r.viaDepth);   // Shift = what the encoders turn then
            else std::snprintf (c.chip, sizeof c.chip, "%+d %%", r.amount);
            v.pic.nowOn[i] = true; v.pic.now[i] = (int16_t) r.now;
        }
        std::snprintf (v.context, sizeof v.context, "%d OF 8 ROWS · SHIFT = VIA DEPTH", used);
    }
private:
    Host& host;
    TickAcc acc[8];
    std::vector<std::pair<const std::vector<std::string>*, int>> pxCache;
    int listPx (const std::vector<std::string>& l)
    {
        for (const auto& e : pxCache) if (e.first == &l) return e.second;
        const int p = std::min (look::M, Canvas::listPx (l, look::kTextW));
        pxCache.push_back ({ &l, p });
        return p;
    }
};
} // namespace push
