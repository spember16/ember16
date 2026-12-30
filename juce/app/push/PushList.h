// [push2flow] The Push LIST BROWSER (PUSH2_MAPPING 2.13): whenever the SP-16 shows a list, drop-down or picker
// (Host::listOpen: TRACK TYPE, SELECT CH, SELECT FX, SELECT PLUGIN, BROWSE, the MOD lists ...), Push shows and drives
// THAT list, ahead of the display mode (as STEP DETAIL). Every move goes to the SP-16 list (Host::listMove), so both
// screens always show the same cursor; a pick / cancel is the list's own (Host::listChoose / listCancel).
//  - upper 1 = "< BACK" (the list closes, nothing picked); upper 2-8 = a window of 7 rows, the cursor row lit:
//    press = that row picked (the cursor goes there, then the list's own pick)
//  - encoder 1 and encoder 8 (SELECTOR) = the cursor (header / disabled rows skipped); Select = pick the cursor row
//  - lower 1 / 8 = the previous / next 7 rows; the other controls of the display mode are off (dark) while it shows
//  - display: the list's title and "ROW n/m" on the status line, the cursor row large in the middle (View::message),
//    the window on the top line. Uses only existing View fields (the screen drawing can restyle it).
// Plain C++, everything through push::Host.
#pragma once
#include <algorithm>
#include <cstdio>
#include "PushDisplayModes.h"
#include "PushHost.h"
#include "PushSurface.h"
#include "PushView.h"

namespace push
{
class ListBrowser
{
public:
    explicit ListBrowser (Host& h) : host (h) {}
    static constexpr int kWin = 7;                             // rows on upper 2-8
    bool shown (ListInfo& i) const { return host.listOpen (i); }
    bool shown() const { ListInfo i; return host.listOpen (i); }

    // the first row of the window: the cursor always inside, the window moves only when the cursor leaves it
    int first (const ListInfo& i)
    {
        if (i.cursor < top) top = i.cursor;
        if (i.cursor >= top + kWin) top = i.cursor - kWin + 1;
        top = std::max (0, std::min (top, std::max (0, i.n - kWin)));
        return top;
    }
    bool pickable (int r) const { char t[64]; bool p = false; host.listRow (r, t, sizeof t, p); return p; }
    // the pickable row d steps (pickable rows) from `at`, clamped at the ends
    int step (const ListInfo& i, int at, int d) const
    {
        int c = at;
        for (int k = 0; k < std::abs (d); ++k)
        {
            int n = c;
            do n += d > 0 ? 1 : -1; while (n >= 0 && n < i.n && ! pickable (n));
            if (n < 0 || n >= i.n) break;
            c = n;
        }
        return c;
    }
    void moveTo (const ListInfo& i, int r)
    {
        if (r < 0 || r >= i.n || r == i.cursor) return;
        host.listMove (r);
    }
    // buttons while the list shows: true = taken (every upper / lower button, the arrows, Page < >, Master)
    bool button (int c, bool down, const Mods&)
    {
        ListInfo i;
        if (! shown (i)) return false;
        if (c >= cc::UpperFirst && c <= cc::UpperLast)
        {
            if (! down) return true;
            const int k = c - cc::UpperFirst;
            if (k == 0) { host.listCancel(); act ("list %s closed (BACK)", i.title); return true; }
            const int r = first (i) + k - 1;
            if (r >= i.n) { act ("not used (end of the list)"); return true; }
            if (! pickable (r)) { act ("not pickable (row %d)", r + 1); return true; }
            char t[64]; bool p = false; host.listRow (r, t, sizeof t, p);
            moveTo (i, r);
            host.listChoose();
            act ("list %s picked %d \"%s\"", i.title, r + 1, t);
            return true;
        }
        if (c >= cc::LowerFirst && c <= cc::LowerLast)
        {
            if (! down) return true;
            const int k = c - cc::LowerFirst;
            if (k == 0 || k == 7)
            {
                const int to = step (i, i.cursor, k == 0 ? -kWin : kWin);
                if (to != i.cursor) { moveTo (i, to); act ("list %s rows %s", i.title, k == 0 ? "back" : "on"); }
                else act ("list %s: no more rows", i.title);
            }
            else act ("not used (a list is open)");
            return true;
        }
        switch (c)
        {
            case cc::Up: case cc::Down: case cc::Left: case cc::Right: case cc::PageLeft: case cc::PageRight: case cc::Master:
                if (down) act ("not used (a list is open)");
                return true;
            default: return false;
        }
    }
    // encoder 1 / 8 (i 0 / 7): the cursor; the others do nothing while the list shows
    void encoder (int e, int ticks, bool fine, int ticksPerDetent)
    {
        ListInfo i;
        if (! shown (i) || (e != 0 && e != 7)) return;
        const int n = acc.take (ticks, fine ? ticksPerDetent * 3 : ticksPerDetent);
        if (n != 0) moveTo (i, step (i, i.cursor, n));
    }
    void choose()
    {
        ListInfo i;
        if (! shown (i)) return;
        char t[64]; bool p = false; host.listRow (i.cursor, t, sizeof t, p);
        if (! p) { act ("not pickable (row %d)", i.cursor + 1); return; }
        host.listChoose();
        act ("list %s picked %d \"%s\"", i.title, i.cursor + 1, t);
    }
    void paint (Surface& s)
    {
        ListInfo i;
        if (! shown (i)) return;
        const int f = first (i);
        s.setCc (cc::UpperFirst, col::Orange);
        for (int k = 1; k < 8; ++k)
        {
            const int r = f + k - 1;
            s.setCc (cc::UpperFirst + k, r >= i.n || ! pickable (r) ? col::Off : r == i.cursor ? col::White : col::WhiteDim);
        }
        for (int k = 0; k < 8; ++k) s.setCc (cc::LowerFirst + k, col::Off);
        if (step (i, i.cursor, -1) != i.cursor) s.setCc (cc::LowerFirst, col::WhiteDim);
        if (step (i, i.cursor, 1) != i.cursor) s.setCc (cc::LowerFirst + 7, col::WhiteDim);
        for (int c : { cc::Up, cc::Down, cc::Left, cc::Right, cc::PageLeft, cc::PageRight, cc::Master }) s.setCc (c, col::WOff);
    }
    void view (View& v)
    {
        ListInfo i;
        if (! shown (i)) return;
        zeroInit (v);                                            // [push2fix] not View {}: padding stays zero
        const int f = first (i);
        PUSH_SET (v.mode, i.title);
        std::snprintf (v.context, sizeof v.context, "ROW %d/%d . SELECT = PICK . < BACK = CLOSE", i.n > 0 ? i.cursor + 1 : 0, i.n);
        PUSH_SET (v.upper[0].label, "< BACK");
        for (int k = 1; k < 8; ++k)
        {
            const int r = f + k - 1;
            if (r >= i.n) continue;
            bool p = false; host.listRow (r, v.upper[k].label, sizeof v.upper[k].label, p);
            v.upper[k].lit = r == i.cursor; v.upper[k].dim = ! p;
        }
        // [pushlook2] the title, where it belongs, row n of m; the rows as a scrolling list (View::ListPic)
        PUSH_SET (v.head.big, i.title); v.head.hot = v.head.wide = true;
        char crumb[64]; host.navCrumb (crumb, sizeof crumb);
        if (std::strstr (crumb, "popup") != nullptr) { const int t = host.selectedTrack(); char tn[24]; host.trackName (t, tn, sizeof tn); std::snprintf (crumb, sizeof crumb, "TRACK %d . %s", t + 1, tn); } look::prettify (crumb, v.head.line[0], sizeof v.head.line[0]);
        std::snprintf (v.head.line[2], sizeof v.head.line[2], "%d / %d", i.n > 0 ? i.cursor + 1 : 0, i.n);
        auto& L = v.list;
        L.on = true; L.n = i.n; L.cursor = i.cursor; L.scroll = i.cursor * 100;
        for (int k = 0; k < 7; ++k)
        {
            const int r = i.cursor - 3 + k;
            if (r >= 0 && r < i.n) host.listRow (r, L.row[k], sizeof L.row[k], L.pick[k]);
        }
        if (step (i, i.cursor, -1) != i.cursor) PUSH_SET (v.lower[0].label, "< ROWS");
        if (step (i, i.cursor, 1) != i.cursor) PUSH_SET (v.lower[7].label, "ROWS >");
    }
private:
    Host& host;
    TickAcc acc;
    int top = 0;
};
} // namespace push
