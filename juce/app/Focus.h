// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [bigknob] The big knob (SELECTOR) focus walk, one mechanism for every page (docs/SELECTOR_AUDIT.md).
// A page that lets the selector walk its controls right now fills a focus::List (Page::focusList): the items in walk
// order with their screen boxes, and how stock walks (wrap or clamp, reversed). The Shell (Walker below) then owns the
// selector turn and push on that page:
//   turn  = the focus moves one item per detent. pageDraws = the page draws stock's own focus look and moves its own
//           state (Page::focusMoved: TRACK MENU tiles + their docks); else the Shell draws ours (a 2 px white frame,
//           the width of stock's focus edge) once the selector was turned on that page
//   push  = Page::focusPush (stock's own push) or, by default, a tap at the item's centre through the Shell's touch
//           path (the same as a finger: Button targets light and fire on the lift)
//   touch = a tap inside an item moves our focus there (touch and selector share one focus)
// A page whose selector has a stock meaning (value edit, list cursor, BROWSE, scrolling, a popup) returns false and
// keeps the selector. UI thread only; the list is built on a turn / push / touch, never per paint or tick.
#pragma once

namespace focus
{
struct Box { int x = 0, y = 0, w = 0, h = 0; bool contains (int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; } };
struct Item { Box r; int id = 0; };

struct List
{
    static constexpr int kMax = 48;
    Item item[kMax];
    int n = 0;
    bool wrap = true;
    bool reversed = false;     // stock UTILITY: fwd = (delta < 0)
    bool pageDraws = false;    // the page draws the focus (stock look) and keeps it (cur below)
    int cur = -1;              // pageDraws: the page's focused id (-1 none)
    bool shiftWalks = false;   // SHIFT + selector walks too (stock's walk reads no SHIFT); else SHIFT turns go to the page
    void add (int x, int y, int w, int h, int id) { if (n < kMax) { item[n].r = { x, y, w, h }; item[n].id = id; ++n; } }
    // reading order (ours, where stock has no walk): rows top to bottom (items whose tops are within 12 px share a row),
    // left to right in a row
    void sortReading()
    {
        for (int i = 1; i < n; ++i)
            for (int j = i; j > 0; --j)
            {
                const Box& a = item[j - 1].r; const Box& b = item[j].r;
                const bool sameRow = a.y - b.y < 12 && b.y - a.y < 12;
                if (sameRow ? b.x < a.x : b.y < a.y) { const Item t = item[j]; item[j] = item[j - 1]; item[j - 1] = t; } else break;
            }
    }
    int indexOf (int id) const { for (int i = 0; i < n; ++i) if (item[i].id == id) return i; return -1; }
    int at (int x, int y) const { for (int i = 0; i < n; ++i) if (item[i].r.contains (x, y)) return i; return -1; }
};

// one step of a walk over n items from index at (-1 = no focus yet: the first item turning forward, the last turning
// back), dir > 0 forward; wrap as stock's selectNext, else clamped at the ends
inline int step (int n, int at, int dir, bool wrap)
{
    if (n <= 0) return -1;
    if (at < 0 || at >= n) return dir > 0 ? 0 : n - 1;
    int i = at + (dir > 0 ? 1 : -1);
    if (i < 0) i = wrap ? n - 1 : 0;
    if (i >= n) i = wrap ? 0 : n - 1;
    return i;
}

// the Shell's side: our focus per page (ids, so a list rebuilt later finds it again) and whether it is shown
struct Walker
{
    static constexpr int kPages = 96;
    int cur[kPages];
    bool shown = false;        // our frame is drawn (the selector was turned on the shown page)
    Box drawn {};              // where it is drawn (repaint on a move / hide)
    Walker() { for (auto& c : cur) c = -1; }
    int& of (int page) { static int none = -1; return page >= 0 && page < kPages ? cur[page] : none; }

    // a turn of d detents on page `page` with list l: the id now focused (-1 none). Moves d items (each detent).
    int turn (int page, const List& l, int d)
    {
        if (l.n <= 0 || d == 0) return -1;
        const int dir = (d > 0) != l.reversed ? 1 : -1;
        int at = l.pageDraws ? l.indexOf (l.cur) : l.indexOf (of (page));
        if (! l.pageDraws && ! shown && at >= 0) d = d > 0 ? d - 1 : d + 1;    // first turn: show where it is
        if (at < 0) { at = step (l.n, -1, dir, l.wrap); d = d > 0 ? d - 1 : d + 1; }
        for (int k = d < 0 ? -d : d; k > 0; --k) at = step (l.n, at, dir, l.wrap);
        if (! l.pageDraws) { of (page) = l.item[at].id; shown = true; drawn = l.item[at].r; }
        return l.item[at].id;
    }
    // a touch at x, y: our focus follows when it lands on an item (true = moved)
    bool touch (int page, const List& l, int x, int y)
    {
        if (l.pageDraws) return false;
        const int i = l.at (x, y);
        if (i < 0 || l.item[i].id == of (page)) return false;
        of (page) = l.item[i].id;
        if (shown) drawn = l.item[i].r;
        return shown;
    }
    // the focused item to push (-1 = none shown: the push only shows the focus)
    int pushIndex (int page, const List& l) const
    {
        if (l.pageDraws) return l.indexOf (l.cur);
        return shown ? l.indexOf (const_cast<Walker*> (this)->of (page)) : -1;
    }
    void hide() { shown = false; }
};
}
