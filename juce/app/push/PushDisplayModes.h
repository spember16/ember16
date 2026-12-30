// [push2] The DISPLAY layer (spec 3.0): DEVICE (3.5), MIX (3.6) and the STEP DETAIL overlay (3.7). A display mode owns
// encoders 1-8, the upper / lower display buttons, Page < >, Master and (DEVICE) Up / Down while it is shown, and fills
// the Push display's View. With no display mode the pad mode keeps the upper / lower buttons (as before).
// Plain C++: everything goes through push::Host, the SP-16 knobs through push::Panel.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include "PushConfig.h"
#include "PushHost.h"
#include "PushModes.h"
#include "PushPanel.h"
#include "PushPlug.h"
#include "PushSurface.h"
#include "PushView.h"

namespace push
{
// Encoder ticks -> value steps: one step per `per` ticks, the remainder kept (direction change starts over)
struct TickAcc
{
    int acc = 0;
    int take (int ticks, int per)
    {
        if ((acc > 0 && ticks < 0) || (acc < 0 && ticks > 0)) acc = 0;
        acc += ticks;
        const int n = acc / per;
        acc -= n * per;
        return n;
    }
};

class DisplayMode
{
public:
    virtual ~DisplayMode() = default;
    virtual const char* name() const = 0;
    virtual Page page() const = 0;
    virtual bool button (int cc, bool down, const Mods&) = 0;
    virtual void encoder (int i, int ticks, bool fine, const Mods&) = 0;     // i 0..7
    virtual void touch (int i, bool on, const Mods&) { touched[i & 7] = on; }
    virtual void paint (Surface&) = 0;
    virtual void view (View&, double now) = 0;
    bool touched[8] {};
};

// ---- DEVICE (3.5) = [push2nav] the PAGE NAVIGATOR ----------------------------------------------------------------------
// The SP-16 hierarchy as a Push device chain (spec 2.9). DEVICE follows whatever SP-16 page is shown (any source).
//  - upper 1-8 = the selected track's TRACK MENU blocks (Host::navBlocks, read from the TRACK MENU model; MIXER last).
//    Press = that block's dock (the SP-16's own tile tap); the block shown pressed again = its FULL page. Inside a full
//    page / sub-page upper 1 = "< BACK" (the SP-16 BACK, up one level). More blocks than slots: Up / Down scroll the
//    row ("<" / ">" mark the ends). Shift + block = SP-16 SHIFT + tile (MOTION, PLUGIN FX, MIDI FX freeze); Mute + block
//    = BYPASS.
//    [push2flow] a block keeps its button on the hub, its dock and its full page (no BACK slot shifting them): the way
//    UP is the lit Device button (a full page -> its dock, a dock -> the hub, the hub -> HOME), named on the status line
//    ("DEVICE = BACK / HOME / TRACK MENU"). On HOME: upper 1-8 = tracks 1-8, lower = 9-16 (the HOME tiles), encoders =
//    HOME's dock.
//  - lower 1-8 = tracks 1-8 / 9-16 (Left / Right): select; with Mute / Solo / Stop Clip held: mute / solo / stop.
//  - encoders 1-6 = the shown page's dock knobs 1-6 (labels / values = the dock as drawn, PushDockTap.h), 7 = the
//    selected track's VOLUME, 8 = the SP-16 SELECTOR (its push = Select). Page < > = the SHIFT layer / sub-pages (Core).
//  - Master = MASTER / SEND FX.
class DeviceMode : public DisplayMode
{
public:
    DeviceMode (Host& h, Panel& p, const Config& c) : plug (h), host (h), panel (p), cfg (c) {}
    const char* name() const override { return "DEVICE"; }
    Page page() const override { return Page::TrackMenu; }
    int off = 0;                                               // first block in the upper row
    int lastShown = -1;
    int tbank = 0;                                             // lower row: 0 = tracks 1-8, 1 = 9-16
    enum SlotKind { None, Back, Block };
    struct Slot { SlotKind kind = None; int block = -1; };
    bool atHome() const { return host.navShown (Nav::Home); }                // [push2flow]
    // [modsize] Canvas::listPx of a host list in the 108 px value cell, measured once per list
    std::vector<std::pair<const std::vector<std::string>*, int>> listPxCache;
    int listPx (const std::vector<std::string>& l)
    {
        for (const auto& e : listPxCache) if (e.first == &l) return e.second;
        const int px = std::min (look::M, Canvas::listPx (l, look::kTextW));
        listPxCache.push_back ({ &l, px });
        return px;
    }
    // the upper row now: a window of blocks ([push2flow]: the same buttons at every level; HOME: none)
    int layout (Slot* sl, NavBlock* b, int& n)
    {
        n = host.navBlocks (b, 16);
        const bool home = atHome();
        const int first = home ? 8 : 0, cap = 8 - first;
        const int shown = host.navBlockShown();
        if (shown != lastShown && cap > 0)                     // [push2flow] a NEW shown block: the home window (blocks 1-8 on
        {                                                      // upper 1-8, always the same buttons), or the end for a block
            lastShown = shown;                                 // past 8 (MIXER); Up / Down scroll in between
            off = shown >= 0 ? shown / 8 * 8 : 0;              // nothing shown (the hub, another page): page 1
        }
        off = std::max (0, std::min (off, n > 0 ? (n - 1) / 8 * 8 : 0));   // [push2flow] pages of 8: block k is always on upper k % 8 + 1
        for (int i = 0; i < 8; ++i) sl[i] = {};
        if (home) return 0;
        for (int i = first; i < 8 && off + i - first < n; ++i) { sl[i].kind = Block; sl[i].block = off + i - first; }
        return cap;
    }
    // [pushctl] a full effect page (FX1-FX3, MIDI FX, MASTER / SEND FX, MASTER) is shown: the upper row = that page's own
    // buttons, by name (SELECT FX always the last). Leaving the page (Device) gives the blocks back
    int pageRow (PageButton* p, char* notice = nullptr, int n = 0) const { return atHome() ? 0 : host.pageButtons (p, 8, notice, n); }
    void pressPage (const PageButton& p, int i, const Mods& m)
    {
        if (m.mute)
        {   // Mute + any of them = BYPASS of this effect (its block button is not there now)
            const int b = host.navBlockShown();
            if (b < 0) { act ("not used (no BYPASS on this page)"); return; }
            host.toggleBypass (b); act ("bypass this effect");
            return;
        }
        if (! p.name[0]) { act ("not used"); return; }
        if (p.dim) { act ("%s: not available now", p.name); return; }
        host.pressPageButton (i, m.shift);
        PageButton now[8]; const int n = pageRow (now);
        if (p.list || i >= n || std::strcmp (now[i].name, p.name) != 0) act ("%s%s", m.shift ? "SP-16 SHIFT + " : "", p.name);
        else act ("%s%s %s", m.shift ? "SP-16 SHIFT + " : "", p.name, now[i].lit ? "ON" : "off");
    }
    bool button (int c, bool down, const Mods& m) override
    {
        if (c >= cc::UpperFirst && c <= cc::UpperLast)
        {
            if (! down) return true;
            { PageButton p[8]; if (pageRow (p) > 0) { pressPage (p[c - cc::UpperFirst], c - cc::UpperFirst, m); return true; } }   // [pushctl]
            Slot sl[8]; NavBlock b[16]; int n = 0; layout (sl, b, n);
            const Slot& x = sl[c - cc::UpperFirst];
            if (atHome()) return pressTrack (c - cc::UpperFirst, m);       // [push2flow] HOME: upper = tracks 1-8
            if (x.kind == Back)
            {   // never with Shift: SP-16 SHIFT + BACK (held) = QUIT
                if (m.shift) { act ("not mapped (SHIFT + BACK = quit)"); return true; }
                host.navBack(); act ("BACK (up one level)");
                return true;
            }
            if (x.kind != Block) { act ("not used"); return true; }
            if (m.mute) { host.toggleBypass (x.block); act ("bypass block %s", b[x.block].name); return true; }
            const bool again = host.navBlockShown() == x.block && host.navDepth() == 0 && ! host.navShown (Nav::TrackMenu);   // [push2flow] a hub focus = a first tap
            host.navPress (x.block, m.shift);
            act ("%s%s%s", m.shift ? "SP-16 SHIFT + tile " : "open block ", b[x.block].name, again && ! m.shift ? " (full page)" : "");
            return true;
        }
        if (c >= cc::LowerFirst && c <= cc::LowerLast)
        {
            if (! down) return true;
            return pressTrack ((atHome() ? 8 : 8 * tbank) + c - cc::LowerFirst, m);
        }
        switch (c)
        {
            case cc::Left: if (down) { if (atHome()) act ("not used (HOME shows tracks 1-16)"); else { tbank = 0; act ("tracks 1-8"); } } return true;
            case cc::Right: if (down) { if (atHome()) act ("not used (HOME shows tracks 1-16)"); else { tbank = 1; act ("tracks 9-16"); } } return true;
            case cc::Up: case cc::Down:
                if (down && atHome()) act ("not used (HOME)");
                else if (PageButton p[8]; pageRow (p) > 0) { if (down) act ("not used (the page's own buttons)"); }   // [pushctl]
                else if (down)
                {
                    Slot sl[8]; NavBlock b[16]; int n = 0; const int cap = layout (sl, b, n);
                    // [push2flow] a whole page of 8 (never by 1: a block keeps its button, block k on upper k % 8 + 1)
                    const int no = std::max (0, std::min (n > 0 ? (n - 1) / 8 * 8 : 0, off + (c == cc::Down ? 8 : -8)));
                    if (no != off) { off = no; act ("blocks %d-%d", off + 1, std::min (n, off + cap)); }
                    else act ("no more blocks");
                }
                return true;
            case cc::Master: if (down) { host.openBlock (-1, false); act ("MASTER / SEND FX page"); } return true;
            default: return false;
        }
    }
    // a track button (lower row; on HOME the upper row too): select, or with Mute / Solo / Stop Clip held: mute / solo / stop
    bool pressTrack (int t, const Mods& m)
    {
        if (m.mute) { host.setTrackMuted (t, ! host.trackMuted (t)); act ("mute track %d", t + 1); }
        else if (m.solo) { host.toggleSolo (t); act ("solo track %d", t + 1); }
        else if (m.stopClip) act (host.launchTrack (t, Host::kStopClip) ? "stop track %d" : "not available (stop track %d)", t + 1);
        else if (host.selectedTrack() == t) act ("track %d already selected", t + 1);
        else { host.selectTrack (t); act ("select track %d", t + 1); }
        return true;
    }
    // [push2plug] a plug-in's block shown (SCREEN / KNOBS / PLUGIN FX, plug-in up): encoders 1-8 = its parameter bank
    // (PushPlug.h), Page < > = banks (Core asks plugPage), Delete + touch = default. Never the SP-16 dock knobs then (the
    // PLUGIN page's own Knobs::turn would move the same parameter a second time).
    // An encoder held while the meaning flips (a selector walk lands on SCREEN / KNOBS, the plug-in goes down) stays
    // inert until it is let go: the rest of that turn never edits what it did not start on.
    bool plugOn()
    {
        const bool on = plug.refresh();
        if (on != wasPlug) { for (int i = 0; i < 8; ++i) inert[i] = touched[i]; wasPlug = on; }
        return on;
    }
    bool plugPage (int c, bool down, const Mods& m)
    {
        if (! plugOn()) return false;
        if (! down) return true;
        const int dir = c == cc::PageLeft ? -1 : 1;
        if (plug.page (dir, m.shift)) act ("plug-in bank %d/%d", plug.bank() + 1, plug.bankCount());
        else act (dir < 0 ? "plug-in bank 1/%d (first)" : "plug-in bank %d/%d (last)", plug.bankCount(), plug.bankCount());
        return true;
    }
    void touch (int i, bool on, const Mods& m) override
    {
        DisplayMode::touch (i, on, m);
        if (! on) inert[i & 7] = false;
        if (on && m.del && plugOn())
        {
            const PlugParamInfo* p = plug.param (i);
            if (plug.reset (i) && p != nullptr) act ("plug-in parameter %s = default", p->name);
            else act ("not available (no writable parameter on encoder %d)", i + 1);
        }
    }
    void encoder (int i, int ticks, bool fine, const Mods& m) override
    {
        const bool pl = plugOn();
        if (inert[i & 7]) return;                                          // [push2plug] its meaning changed mid-turn
        if (pl) { plug.turn (i, ticks, fine, cfg.stepTicks()); return; }
        if (i < 6) { panel.encoder (i, ticks, fine, m.shift && ! cfg.shiftIsSp16Shift); return; }
        if (i == 7) { panel.encoder (6, ticks, fine); return; }
        const int t = host.selectedTrack();
        const int n = vol.take (ticks, cfg.stepTicks() * (fine ? 4 : 1));   // [push2flow] the encoder feel
        if (n == 0) return;
        const MixRange r = host.mixRange (MixParam::Volume);
        host.setMixValue (t, MixParam::Volume, std::clamp (host.mixValue (t, MixParam::Volume) + n, r.lo, r.hi));
    }
    void paint (Surface& s) override
    {
        Slot sl[8]; NavBlock b[16]; int n = 0; const int cap = layout (sl, b, n);
        const int cur = host.navBlockShown();
        PageButton pb[8]; const bool own = pageRow (pb) > 0;                  // [pushctl]
        if (atHome())                                                         // [push2flow] HOME: the 16 track tiles
        {
            for (int i = 0; i < 16; ++i)
            {
                const int tc = host.trackColour (i);
                s.setCc ((i < 8 ? cc::UpperFirst : cc::LowerFirst - 8) + i, host.trackSoloed (i) ? col::Solo : host.trackMuted (i) ? col::Muted
                                                                      : i == host.selectedTrack() ? col::track (tc) : col::trackDim (tc));
            }
            for (int c : { cc::Left, cc::Right, cc::Up, cc::Down }) s.setCc (c, col::WOff);
            s.setCc (cc::Master, col::WDark);
            return;
        }
        for (int i = 0; i < 8; ++i)
        {
            const auto& x = sl[i];
            if (own) s.setCc (cc::UpperFirst + i, ! pb[i].name[0] ? col::Off : pb[i].dim ? col::PushDarkGrey : pb[i].lit ? col::White : pb[i].list ? col::CyanDim : col::WhiteDim);
            else s.setCc (cc::UpperFirst + i, x.kind == Back ? col::Orange : x.kind != Block ? col::Off
                                         : b[x.block].bypassed ? col::RecDim : x.block == cur ? col::White : col::WhiteDim);
            const int t = 8 * tbank + i, tc = host.trackColour (t);
            s.setCc (cc::LowerFirst + i, host.trackSoloed (t) ? col::Solo : host.trackMuted (t) ? col::Muted
                                         : t == host.selectedTrack() ? col::track (tc) : col::trackDim (tc));
        }
        s.setCc (cc::Left, tbank ? col::WDark : col::WOff);
        s.setCc (cc::Right, tbank ? col::WOff : col::WDark);
        s.setCc (cc::Up, ! own && off > 0 ? col::WDark : col::WOff);
        s.setCc (cc::Down, ! own && off + cap < n ? col::WDark : col::WOff);
        s.setCc (cc::Master, col::WDark);
    }
    void view (View& v, double) override
    {
        const int t = host.selectedTrack();
        const bool pl = ! atHome() && plugOn();                                  // [push2plug]
        Dock d; const bool has = ! pl && host.dock (d);
        char crumb[64]; host.navCrumb (crumb, sizeof crumb);
        PUSH_SET (v.mode, crumb);
        char tn[24]; host.trackName (t, tn, sizeof tn);
        // [push2flow] what the lit Device button does now (the way up)
        const char* up = host.navShown (Nav::TrackMenu) ? "HOME" : host.navTrackPage() && host.navDepth() >= 1 ? "BACK" : "TRACK MENU";
        std::snprintf (v.context, sizeof v.context, "%s . DEVICE = %s", tn, up);
        if (pl)
        {   // [push2plug] the plug-in's bank on encoders 1-8; the upper / lower rows stay the navigator's
            plug.view (v, touched);
            blockRows (v, t);
            return;
        }
        for (int i = 0; i < 6; ++i)
        {
            auto& c = v.col[i];
            if (! has) { PUSH_SET (c.name, i == 0 ? "NO DOCK" : ""); continue; }
            PUSH_SET (c.name, d.name[i]); PUSH_SET (c.value, d.value[i]);
            c.pos = d.pos[i]; c.centred = d.centred[i]; c.dim = d.dim[i]; c.lock = d.lock[i]; c.fx = true;
            c.valueColour = d.lock[i] ? ink::Lock : ink::Text;
            c.touched = touched[i];
            if (const auto* l = host.valueList (i)) c.listPx = listPx (*l);   // [modsize] one size for the whole list
        }
        auto& vc = v.col[6];
        PUSH_SET (vc.name, "VOLUME");
        host.mixText (t, MixParam::Volume, vc.value, sizeof vc.value);
        const MixRange r = host.mixRange (MixParam::Volume);
        vc.pos = (host.mixValue (t, MixParam::Volume) - r.lo) * 1000 / std::max (1, r.hi - r.lo);
        vc.meter = host.meterLevel (t); vc.gaugeColour = trackInk (host, t); vc.touched = touched[6];
        {   // [pushlook2] column 8 (the selector): what is shown: the block and its page, on an effect its name (Core::liveState)
            const char* a = std::strstr (crumb, " > ");
            char part[2][24] {};
            for (int k = 0; k < 2 && a != nullptr; ++k) { const char* e = std::strstr (a + 3, " > "); std::snprintf (part[k], sizeof part[k], "%.*s", e != nullptr ? (int) (e - a - 3) : 23, a + 3); a = e; }
            if (a != nullptr) { const char* e = nullptr; for (const char* q = a; (q = std::strstr (q, " > ")) != nullptr; q += 3) e = q; std::snprintf (part[1], sizeof part[1], "%s", (e != nullptr ? e : a) + 3); }
            PUSH_SET (v.col[7].name, part[0][0] ? part[0] : crumb); PUSH_SET (v.col[7].value, part[1]);
        }
        if (atHome())                                                         // [push2flow] HOME: 16 track tiles, Device = TRACK MENU
        {
            std::snprintf (v.context, sizeof v.context, "%s . DEVICE = TRACK MENU", tn);
            for (int i = 0; i < 16; ++i) { auto& b = i < 8 ? v.upper[i] : v.lower[i - 8]; trackButton (b, host, i, i == t); b.level = (int16_t) host.meterLevel (i); }
            v.home = true;
            for (int i = 0; i < 7; ++i)
            {   // [pushlook2] HOME's own knobs: a touched one shows itself large (the tiles have the screen)
                if (! touched[i] || ! v.col[i].value[0]) continue;
                PUSH_SET (v.popName, v.col[i].name); PUSH_SET (v.popValue, v.col[i].value); v.popPos = v.col[i].pos;
            }
            return;
        }
        blockRows (v, t);
    }
    // the upper row (blocks) and the lower row (tracks) of a track page
    void blockRows (View& v, int t)
    {
        Slot sl[8]; NavBlock b[16]; int n = 0; const int cap = layout (sl, b, n);
        const int cur = host.navBlockShown();
        PageButton pb[8]; char notice[40]; const bool own = pageRow (pb, notice, sizeof notice) > 0;   // [pushctl]
        if (own && notice[0]) PUSH_SET (v.message, notice);
        for (int i = 0; i < 8; ++i)
        {
            const auto& x = sl[i];
            auto& u = v.upper[i];
            if (own)
            {
                PUSH_SET (u.label, pb[i].name); u.lit = pb[i].lit; u.dim = pb[i].dim;
                if (pb[i].list) PUSH_SET (u.name, pb[i].value);
                continue;
            }
            if (x.kind == Back) { PUSH_SET (u.label, "< BACK"); u.colour = ink::Ember; continue; }
            if (x.kind != Block) continue;
            char lb[16];
            const bool leftMore = off > 0 && x.block == off, rightMore = off + cap < n && x.block == off + cap - 1;
            std::snprintf (lb, sizeof lb, "%s%s%s", leftMore ? "<" : "", b[x.block].name, rightMore ? ">" : "");
            PUSH_SET (u.label, lb);
            u.lit = x.block == cur; u.dim = b[x.block].bypassed;
        }
        for (int i = 0; i < 8; ++i)
        {
            const int k = 8 * tbank + i;
            trackButton (v.lower[i], host, k, k == t);
            v.col[i].bar = true; v.col[i].barColour = host.trackMuted (k) ? ink::Dim : trackInk (host, k);
        }
    }
    PlugDevice plug;                                           // [push2plug]
private:
    bool wasPlug = false, inert[8] {};
    Host& host;
    Panel& panel;
    const Config& cfg;
    TickAcc vol;
};

// ---- [push2nav] ARRANGER (Shift + Note): the SP-16 SONG / ARRANGER on the encoders --------------------------------------
// Encoder 1 = POSITION (the section cursor, shared with the SP-16 page), 2-5 = SCENE / PATTERN / REPEAT / BPM of the
// section at the cursor and 6-7 = HEADPHONES / MASTER: the ARRANGER dock's knobs 1-6 (panel detents, only while the
// SP-16 shows ARRANGER, so they can never turn another page's knobs). Upper 1 = ARRANGEMENT on / off, 2 = INSERT (the
// SP-16 selector push). Lower 1-8 = the sections of the pad window (press = jump there).
class ArrangerDisplay : public DisplayMode
{
public:
    ArrangerDisplay (Host& h, Panel& p) : host (h), panel (p) {}
    const char* name() const override { return "ARRANGER"; }
    Page page() const override { return Page::Arranger; }
    const int* window = nullptr;                               // SongMode::c0 (the pads' first section)
    int stepTicks = 3;                                         // [push2flow] Config::stepTicks (Core sets it)
    bool shown() const { return std::strcmp (host.pageTitle(), "ARRANGER") == 0; }
    int first() const { return window != nullptr ? *window : 0; }
    bool button (int c, bool down, const Mods&) override
    {
        if (c >= cc::UpperFirst && c <= cc::UpperLast)
        {
            const int i = c - cc::UpperFirst;
            if (i == 0) { if (down) { host.songToggle(); act ("ARRANGEMENT %s", host.songOn() ? "on" : "off"); } return true; }
            if (i == 1) { if (shown()) { panel.button ("selector", down); if (down) act ("INSERT (selector push)"); } else if (down) act ("not available (ARRANGER not shown)"); return true; }
            if (down) act ("not used");
            return true;
        }
        if (c >= cc::LowerFirst && c <= cc::LowerLast)
        {
            if (! down) return true;
            const int i = first() + c - cc::LowerFirst;
            if (i < host.songSize()) { host.songJump (i); act ("section %d", i + 1); } else act ("no section %d", i + 1);
            return true;
        }
        if (c == cc::PageLeft || c == cc::PageRight || c == cc::Master) { if (down) act ("not used"); return true; }   // (Master: PushCore opens the MASTER page; Shift + Master lands here)
        return false;
    }
    void encoder (int i, int ticks, bool fine, const Mods&) override
    {
        if (i == 0)
        {
            const int n = pos.take (ticks, stepTicks * (fine ? 4 : 1));   // [push2flow] the encoder feel
            if (n) host.setSongCursor (std::max (0, std::min (host.songSize(), host.songCursor() + n)));
            return;
        }
        if (i >= 1 && i <= 6 && shown()) panel.encoder (i - 1, ticks, fine);
    }
    void paint (Surface& s) override
    {
        for (int i = 0; i < 8; ++i)
        {
            s.setCc (cc::UpperFirst + i, i == 0 ? (host.songOn() ? col::Orange : col::WhiteDim) : i == 1 ? (shown() ? col::WhiteDim : col::Off) : col::Off);
            const int k = first() + i;
            s.setCc (cc::LowerFirst + i, k >= host.songSize() ? col::Off : k == host.songPlaying() ? col::Play : k == host.songCursor() ? col::White : col::WhiteDim);
        }
        s.setCc (cc::PageLeft, col::WOff); s.setCc (cc::PageRight, col::WOff); s.setCc (cc::Master, col::WDark);   // [masterpage]
    }
    void view (View& v, double) override
    {
        const int n = host.songSize(), cur = host.songCursor();
        PUSH_SET (v.mode, "ARRANGER");
        std::snprintf (v.context, sizeof v.context, "%s . %d SECTIONS%s", host.songOn() ? "ARRANGEMENT ON" : "ARRANGEMENT OFF", n,
                       host.songPlaying() >= 0 ? " . PLAYING" : "");
        static const char* names[7] = { "POSITION", "SCENE", "PATTERN", "REPEAT", "BPM", "HEADPHONES", "MASTER" };
        for (int i = 0; i < 7; ++i) PUSH_SET (v.col[i].name, names[i]);
        if (cur < n) std::snprintf (v.col[0].value, sizeof v.col[0].value, "%d/%d", cur + 1, n);
        else PUSH_SET (v.col[0].value, "END");
        v.col[0].pos = n > 0 ? cur * 1000 / n : 0;
        if (cur < n)
        {
            const SongEntry e = host.songEntry (cur);
            std::snprintf (v.col[1].value, sizeof v.col[1].value, "%d", e.scene + 1);
            std::snprintf (v.col[2].value, sizeof v.col[2].value, "%c%d", 'A' + e.pattern / 16, e.pattern % 16 + 1);
            std::snprintf (v.col[3].value, sizeof v.col[3].value, "x%d", e.repeat);
            if (e.bpm > 0.0f) std::snprintf (v.col[4].value, sizeof v.col[4].value, "%.1f", (double) e.bpm);
            else PUSH_SET (v.col[4].value, "--");
        }
        Dock d;
        if (shown() && host.dock (d)) { PUSH_SET (v.col[5].value, d.value[4]); PUSH_SET (v.col[6].value, d.value[5]); }
        for (int i = 1; i <= 6; ++i) v.col[i].dim = ! shown();
        PUSH_SET (v.upper[0].label, "ARRANGEMENT"); v.upper[0].lit = host.songOn();
        if (shown()) PUSH_SET (v.upper[1].label, "INSERT");
        for (int i = 0; i < 8; ++i)
        {
            const int k = first() + i;
            if (k >= n) continue;
            std::snprintf (v.lower[i].label, sizeof v.lower[i].label, "%d", k + 1);
            v.lower[i].lit = k == cur;
            const SongEntry e = host.songEntry (k);                            // [pushlook2] the 8 sections as a line
            auto& q = v.song; q.scene[i] = (uint8_t) e.scene; q.pattern[i] = (uint8_t) e.pattern; q.repeat[i] = (uint8_t) std::min (99, e.repeat); q.n = (uint8_t) (i + 1);
            if (k == cur) q.cur = (int8_t) i;
            if (k == host.songPlaying()) q.play = (int8_t) i;
        }
        v.song.on = true;
    }
private:
    Host& host;
    Panel& panel;
    TickAcc pos;
};

// ---- MIX (3.6) -------------------------------------------------------------------------------------------------------
// Upper = tabs (VOLUMES PANS SENDS OUTPUTS PRE/POST COLOR, 7 dark (the ANALOG FILTER tab: not built), 8 BANK 1-8 / 9-16);
// encoder i = that tab's value of track bank + i (native Host::setMixValue, any track). Lower = select track; with Mute /
// Solo / Stop Clip held = mute / solo / stop. Delete + touch = the default. Master = the master strip.
class MixMode : public DisplayMode
{
public:
    MixMode (Host& h, const Config& c) : host (h), cfg (c) {}
    const char* name() const override { return "MIX"; }
    Page page() const override { return Page::Mixer; }
    static constexpr int kTabs = 6;
    MixParam tab = MixParam::Volume;
    int bank = 0;                                       // 0 = tracks 1-8, 1 = 9-16
    int first = -1;                                     // [push2nav] >= 0: the Session view's track window (Core)
    int base() const { return first >= 0 ? first : 8 * bank; }
    bool master = false;

    static const char* tabName (MixParam p)
    {
        static const char* n[] = { "VOLUMES", "PANS", "SENDS", "OUTPUTS", "PRE/POST", "COLOR" };
        return n[(int) p];
    }
    bool button (int c, bool down, const Mods& m) override
    {
        if (c >= cc::UpperFirst && c <= cc::UpperLast)
        {
            const int i = c - cc::UpperFirst;
            if (! down) return true;
            if (i < kTabs) { tab = (MixParam) i; master = false; act ("MIX tab %s", tabName (tab)); }
            else if (i == 7) { bank ^= 1; act ("MIX tracks %d-%d", 8 * bank + 1, 8 * bank + 8); }
            else act ("not used");
            return true;
        }
        if (c >= cc::LowerFirst && c <= cc::LowerLast)
        {
            if (! down) return true;
            const int t = base() + c - cc::LowerFirst;
            if (m.mute) { host.setTrackMuted (t, ! host.trackMuted (t)); act ("mute track %d", t + 1); }
            else if (m.solo) { host.toggleSolo (t); act ("solo track %d", t + 1); }
            else if (m.stopClip) act (host.launchTrack (t, Host::kStopClip) ? "stop track %d" : "not available (stop track %d)", t + 1);
            else { host.selectTrack (t); act ("select track %d", t + 1); }
            return true;
        }
        switch (c)
        {
            case cc::PageLeft: if (down) { act (bank == 0 ? "MIX tracks 1-8 (already)" : "MIX tracks 1-8"); bank = 0; } return true;   // [push2flow]
            case cc::PageRight: if (down) { act (bank == 1 ? "MIX tracks 9-16 (already)" : "MIX tracks 9-16"); bank = 1; } return true;
            case cc::Master: if (down) { master = ! master; act (master ? "MIX master strip" : "MIX tracks"); } return true;
            default: return false;
        }
    }
    void encoder (int i, int ticks, bool fine, const Mods&) override
    {
        const int per1 = cfg.stepTicks() * (fine ? 4 : 1);     // [push2flow] the encoder feel (Config)
        if (master) { if (i == 0) { const int n = acc[0].take (ticks, per1); if (n) host.nudgeMaster (n); } return; }
        const int t = base() + i;
        if (tab == MixParam::Send && host.sendsGreyed()) return;
        const MixRange r = host.mixRange (tab);
        const int per = r.hi - r.lo <= 16 ? per1 * 7 : per1;   // short lists step slower
        const int n = acc[i].take (ticks, per);
        if (n == 0) return;
        host.setMixValue (t, tab, std::clamp (host.mixValue (t, tab) + n, r.lo, r.hi));
    }
    void touch (int i, bool on, const Mods& m) override
    {
        DisplayMode::touch (i, on, m);
        if (on && m.del && ! master)
        {
            const int t = base() + i;
            const MixRange r = host.mixRange (tab);
            if (tab == MixParam::Volume || tab == MixParam::Pan || tab == MixParam::Send) host.setMixValue (t, tab, r.def);
        }
    }
    void paint (Surface& s) override
    {
        for (int i = 0; i < 8; ++i)
        {
            const int up = i < kTabs ? ((int) tab == i && ! master ? col::White : col::WhiteDim) : i == 7 ? (bank ? col::Blue : col::WhiteDim) : col::Off;
            s.setCc (cc::UpperFirst + i, up);
            const int t = base() + i, c = host.trackColour (t);
            s.setCc (cc::LowerFirst + i, host.trackSoloed (t) ? col::Solo : host.trackMuted (t) ? col::Muted
                                         : t == host.selectedTrack() ? col::track (c) : col::trackDim (c));
        }
        s.setCc (cc::PageLeft, bank ? col::WDark : col::WOff);       // [push2flow] lit = that way exists (was: lit = here)
        s.setCc (cc::PageRight, bank ? col::WOff : col::WDark);
        s.setCc (cc::Master, master ? col::WFull : col::WDark);
    }
    void view (View& v, double) override
    {
        std::snprintf (v.mode, sizeof v.mode, "EMBER16 . MIX . %s", master ? "MASTER" : tabName (tab));
        std::snprintf (v.context, sizeof v.context, "TRACKS %d-%d", base() + 1, base() + 8);
        v.style = View::Style::Mixer;
        for (int i = 0; i < kTabs; ++i) { PUSH_SET (v.upper[i].label, tabName ((MixParam) i)); v.upper[i].lit = (int) tab == i && ! master; }
        PUSH_SET (v.upper[7].label, bank ? "TRACKS 9-16" : "TRACKS 1-8");
        if (master)
        {
            PUSH_SET (v.col[0].name, "MASTER"); PUSH_SET (v.col[0].value, "TURN");
            v.col[0].meter = host.meterLevel (-1);
        }
        const MixRange r = host.mixRange (tab);
        for (int i = 0; i < 8; ++i)
        {
            const int t = base() + i;
            auto& c = v.col[i];
            if (! master)
            {
                host.trackName (t, c.name, sizeof c.name);
                host.mixText (t, tab, c.value, sizeof c.value);
                c.pos = (host.mixValue (t, tab) - r.lo) * 1000 / std::max (1, r.hi - r.lo);
                c.centred = r.centred;
                c.fader = tab == MixParam::Volume || tab == MixParam::Send;
                c.dim = tab == MixParam::Send && host.sendsGreyed();
                c.meter = host.meterLevel (t);
                c.gaugeColour = trackInk (host, t);
                c.touched = touched[i];
            }
            trackButton (v.lower[i], host, t, t == host.selectedTrack());
            c.bar = true; c.barColour = host.trackMuted (t) ? ink::Dim : trackInk (host, t);
        }
    }
private:
    Host& host;
    const Config& cfg;
    TickAcc acc[8];
};

// ---- STEP DETAIL (3.7), overlay while a step pad is held (DEVICE not shown) -------------------------------------------
// Encoders 1-8 = PITCH VELOCITY START LENGTH OFFSET RETRIG CNT RETRIG SPD PROBABILITY of the held step (native Host
// calls). Upper 7 = CLEAR LOCKS, 8 = STEP OFF. Locked values in red, the others grey.
class StepDetail
{
public:
    StepDetail (Host& h) : host (h) {}
    int track = -1, step = -1;
    int stepTicks = 3;                                         // [push2flow] Config::stepTicks (Core sets it)
    bool active() const { return step >= 0; }
    static const char* paramName (StepParam p)
    {
        static const char* n[] = { "PITCH", "VELOCITY", "START", "LENGTH", "OFFSET", "RTRG CNT", "RTRG SPD", "PROB" };
        return n[(int) p];
    }
    static const char* midiName (StepParam p)
    {
        static const char* n[] = { "NOTE", "VELOCITY", "CHORD", "GATE", "OFFSET", "RTRG CNT", "RTRG SPD", "PROB" };
        return n[(int) p];
    }
    bool encoder (int i, int ticks, bool fine)
    {
        if (! active() || i < 0 || i > 7) return false;
        if (! host.stepParamEditable ((StepParam) i)) return true;          // shown, not editable yet
        const int n = acc[i].take (ticks, stepTicks * (fine ? 4 : 1));   // [push2flow] the encoder feel
        if (n) { if (! undoTaken) { host.stepUndoPoint(); undoTaken = true; } host.nudgeStepParam (track, step, (StepParam) i, n); edited = true; }   // [push2lanes] one undo point per hold
        return true;
    }
    bool button (int c, bool down)
    {
        if (! active()) return false;
        if (c == cc::UpperFirst + 6) { if (down) { if (! undoTaken) { host.stepUndoPoint(); undoTaken = true; } host.clearStepLocks (track, step); edited = true; } return true; }
        if (c == cc::UpperFirst + 7) { if (down) { if (! undoTaken) { host.stepUndoPoint(); undoTaken = true; } host.setStepOff (track, step); edited = true; } return true; }
        return c >= cc::UpperFirst && c <= cc::UpperLast;
    }
    void paint (Surface& s)
    {
        for (int i = 0; i < 8; ++i) s.setCc (cc::UpperFirst + i, i == 6 || i == 7 ? col::WhiteDim : col::Off);
    }
    void view (View& v)
    {
        const bool midi = host.trackKind (track) == TrackKind::Midi || host.trackKind (track) == TrackKind::Plugin;   // [push2lanes] PLUGIN note steps
        std::snprintf (v.mode, sizeof v.mode, "EMBER16 . STEP %d", step + 1);
        char tn[24]; host.trackName (track, tn, sizeof tn);
        std::snprintf (v.context, sizeof v.context, "TRACK %02d . %s . BAR %d BEAT %d", track + 1, tn, step / 16 + 1, (step % 16) / 4 + 1);
        for (int i = 0; i < 8; ++i)
        {
            const StepParam p = (StepParam) i;
            auto& c = v.col[i];
            PUSH_SET (c.name, midi ? midiName (p) : paramName (p));
            host.stepParamText (track, step, p, c.value, sizeof c.value);
            c.lock = host.stepParamLocked (track, step, p);
            if (p == StepParam::Velocity) c.pos = std::max (0, host.stepVelocity (track, step)) * 1000 / 127;
            if (p == StepParam::Probability && std::strchr (c.value, '%') != nullptr) c.pos = std::atoi (c.value) * 10;   // [pushprob] a bar for percentages only (1:4 is not 1 %)
            c.dim = ! host.stepParamEditable (p);
        }
        v.style = View::Style::Bars;
        std::snprintf (v.upper[0].label, sizeof v.upper[0].label, "STEP %d", step + 1); v.upper[0].lit = true;
        PUSH_SET (v.upper[6].label, "CLEAR LOCKS");
        PUSH_SET (v.upper[7].label, "STEP OFF");
        v.col[0].bar = true; v.col[0].barColour = trackInk (host, track);
    }
    bool edited = false;
    bool undoTaken = false;                                    // [push2lanes] Core clears it with each new held step
private:
    Host& host;
    TickAcc acc[8];
};
} // namespace push
