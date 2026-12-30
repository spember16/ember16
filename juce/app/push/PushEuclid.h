// [push2euclid] EUCLID = GENERATE on Push (docs/PUSH2_MAPPING.md 3.8, user-approved design 2026-12-20). The SP-16 page
// GENERATE (pages/GeneratePage.h) works the same Sequencer model (Sequencer.h euclid*), so both stay in step.
//  - display: 8 rings = the 8 tracks of the bank (the selected track's), turning with each track's own loop under the
//    strike line at 12 o'clock; "HITS / STEPS  R ROTATE" (or the rhythm) under each.
//  - encoders 1-8 = HITS of tracks 1-8 of the bank; Shift + encoder = MUTATE of that track.
//  - hold a track's upper button = the encoders work that track: 1 HITS 2 STEPS 3 ROTATE 4 ACCENT 5 GHOST 6 ROLL
//    (+ Shift: 4 RESET (the pattern's), 5 MUTATE, 6 SEED), as the SP-16 knobs; its ring drawn large over columns 7-8.
//  - lower buttons = generation on / off per track; Shift + lower = EUCLID <-> RHYTHM; Duplicate + lower = WRITE STEPS
//    (LIVE only; asks on the display, Duplicate + the same lower button again = write).
//  - pads = the DRUMS LANES layout with the LIVE generated hits on them (Host::genStep, PushModes.h stepPadColour).
// Undo: one Push undo point (Sequencer::editUndoPoint, the whole pattern) per gesture: a touched encoder's first tick,
// an on / off, a source change, WRITE STEPS. Plain C++.
#pragma once
#include <algorithm>
#include <cstdio>
#include "PushDisplayModes.h"
#include "PushModes.h"

namespace push
{
class EuclidDisplay : public DisplayMode
{
public:
    explicit EuclidDisplay (Host& h) : host (h) {}
    const char* name() const override { return "EUCLID"; }
    Page page() const override { return Page::SeqFull; }
    const Mods* mods = nullptr;                                // Core's held modifiers (the Shift layer labels)
    int heldTrack = -1, pendWrite = -1;
    int bank() const { return host.selectedTrack() / 8 * 8; }
    void reset() { heldTrack = pendWrite = -1; for (bool& a : armed) a = true; }
    bool button (int c, bool down, const Mods& m) override
    {
        const bool up = c >= cc::UpperFirst && c <= cc::UpperLast, lo = c >= cc::LowerFirst && c <= cc::LowerLast;
        if (! up && ! lo) return false;
        const int t = bank() + (up ? c - cc::UpperFirst : c - cc::LowerFirst);
        if (up)
        {
            if (down) { heldTrack = t; for (bool& a : armed) a = true; host.selectTrack (t); act ("EUCLID track %d: encoders = its settings while held", t + 1); }
            else if (heldTrack == t) heldTrack = -1;
            return true;
        }
        if (! down) return true;
        if (! host.genAvailable (t)) { act ("not available (track %d has no SEQUENCE)", t + 1); pendWrite = -1; return true; }
        GenInfo g; host.genInfo (t, g);
        if (m.duplicate)
        {
            if (! g.on || ! g.live) { act ("track %d: nothing to write (%s)", t + 1, g.on ? "LIVE off: the steps are written already" : "generation off"); pendWrite = -1; return true; }
            if (pendWrite != t) { pendWrite = t; act ("WRITE STEPS track %d? Duplicate + lower %d again", t + 1, t - bank() + 1); return true; }
            pendWrite = -1;
            host.genUndoPoint();
            host.genWrite (t);
            act ("WRITE STEPS track %d (Undo goes back)", t + 1);
            return true;
        }
        pendWrite = -1;
        host.genUndoPoint();
        if (m.shift) { host.genSetSource (t, g.on && g.source == 0 ? 1 : 0); host.genInfo (t, g); act ("track %d %s", t + 1, g.source ? "RHYTHM" : "EUCLID"); }
        else { host.genSetOn (t, ! g.on); act ("track %d generation %s", t + 1, g.on ? "off" : "on"); }
        return true;
    }
    void touch (int i, bool on, const Mods& m) override { DisplayMode::touch (i, on, m); if (on) armed[i & 7] = true; }
    void encoder (int i, int ticks, bool fine, const Mods& m) override
    {
        pendWrite = -1;
        int t = bank() + i, k = m.shift ? 6 : 0;
        if (heldTrack >= 0)
        {
            t = heldTrack;
            static const int plain[8] = { 0, 1, 2, 3, 4, 5, -1, -1 }, shifted[8] = { 0, 1, 2, 8, 6, 7, -1, -1 };
            k = (m.shift ? shifted : plain)[i & 7];
            if (k < 0) { act ("not used (EUCLID)"); return; }
        }
        GenInfo g;
        if (! host.genAvailable (t) || ! host.genInfo (t, g)) { act ("not available (track %d)", t + 1); return; }
        if (! g.on && k != 8) { act ("track %d: generation off (its lower button)", t + 1); return; }
        const int n = k == 7 ? ticks : acc[i & 7].take (ticks, fine ? 6 : 3);
        if (n == 0) return;
        if (armed[i & 7]) { host.genUndoPoint(); armed[i & 7] = false; }
        host.genKnob (t, k, k == 2 || k == 0 || k == 1 || k == 7 ? n : (n > 0 ? 1 : -1));
        host.genInfo (t, g);
        static const char* kn[9] = { "HITS", "STEPS", "ROTATE", "ACCENT", "GHOST", "ROLL", "MUTATE", "SEED", "RESET" };
        act ("track %d %s %s", t + 1, kn[k], valueText (g, k).c);
    }
    struct Txt { char c[16]; };
    static Txt valueText (const GenInfo& g, int k)
    {
        Txt o {};
        switch (k)
        {
            case 0: std::snprintf (o.c, sizeof o.c, g.source ? "RHYTHM" : "%d", g.hits); break;
            case 1: std::snprintf (o.c, sizeof o.c, "%d", g.steps); break;
            case 2: std::snprintf (o.c, sizeof o.c, "%d", g.rotate); break;
            case 3: std::snprintf (o.c, sizeof o.c, "%d", g.accent); break;
            case 4: std::snprintf (o.c, sizeof o.c, "%d", g.ghost); break;
            case 5: std::snprintf (o.c, sizeof o.c, "%s", g.rollName); break;
            case 6: std::snprintf (o.c, sizeof o.c, "%d %%", g.mutate); break;
            case 7: std::snprintf (o.c, sizeof o.c, "%04d", g.seed); break;
            default: std::snprintf (o.c, sizeof o.c, "%s", g.resetName); break;
        }
        return o;
    }
    void paint (Surface& s) override
    {
        const int b = bank(), sel = host.selectedTrack();
        for (int i = 0; i < 8; ++i)
        {
            const int t = b + i, c = host.trackColour (t);
            GenInfo g; const bool ok = host.genAvailable (t) && host.genInfo (t, g);
            s.setCc (cc::UpperFirst + i, t == heldTrack ? col::White : t == sel ? col::track (c) : col::trackDim (c));
            s.setCc (cc::LowerFirst + i, ! ok ? col::Off : pendWrite == t ? col::Orange : g.on ? (g.source ? col::Cyan : col::track (c)) : col::PushDarkGrey);
        }
    }
    void view (View& v, double) override
    {
        const int b = bank(), sel = host.selectedTrack();
        const bool shift = mods != nullptr && mods->shift;
        v.style = View::Style::Knobs;
        PUSH_SET (v.mode, "EUCLID");
        auto& p = v.pic;
        p.kind = PicData::Euclid;
        bool moving = false;
        for (int i = 0; i < 8; ++i)
        {
            const int t = b + i;
            trackButton (v.upper[i], host, t, t == sel || t == heldTrack);
            std::snprintf (v.upper[i].label, sizeof v.upper[i].label, "%d %s", t + 1, v.upper[i].name);   // the upper row draws the label only
            GenInfo g; const bool ok = host.genAvailable (t) && host.genInfo (t, g);
            auto& l = v.lower[i];
            PUSH_SET (l.label, ! ok ? "--" : ! g.on ? "OFF" : g.source ? "RHYTHM" : "EUCLID");
            l.lit = ok && g.on; l.colour = trackInk (host, t);
            if (ok && g.on && g.live) { PUSH_SET (l.chip, "LIVE"); l.chipColour = ink::Green; }
            auto& r = p.ring[i];
            r.on = ok && g.on; r.live = g.live; r.rhythm = g.source == 1; r.sel = t == sel;
            r.colour = trackInk (host, t);
            if (r.on)
            {
                r.n = (uint8_t) host.genCycle (t, r.cyc, 64);
                r.pos = (int16_t) host.genPosition (t);
                if (r.pos >= 0) moving = true;
                if (g.source) std::snprintf (r.text, sizeof r.text, "%.18s", g.rhythm);
                else { std::snprintf (r.text, sizeof r.text, "%d/%d", g.hits, g.steps); std::snprintf (r.sub, sizeof r.sub, "%+d", g.rotate); }
            }
            else PUSH_SET (r.text, ok ? "OFF" : "--");
        }
        p.moving = moving; p.firstCol = 8;
        if (heldTrack >= 0 && heldTrack / 8 * 8 == b)
        {
            p.big = (int8_t) (heldTrack - b); p.firstCol = 0;
            GenInfo g; host.genInfo (heldTrack, g);
            static const char* plain[6] = { "HITS", "STEPS", "ROTATE", "ACCENT", "GHOST", "ROLL" }, *shifted[6] = { "HITS", "STEPS", "ROTATE", "RESET", "MUTATE", "SEED" };
            static const int kp[6] = { 0, 1, 2, 3, 4, 5 }, ks[6] = { 0, 1, 2, 8, 6, 7 };
            for (int i = 0; i < 6; ++i)
            {
                auto& c = v.col[i];
                PUSH_SET (c.name, (shift ? shifted : plain)[i]);
                PUSH_SET (c.value, valueText (g, (shift ? ks : kp)[i]).c);
                c.dim = ! g.on; c.touched = touched[i];
                static const int top[10] = { 0, 0, 0, 100, 100, 0, 100, 0, 0, 0 };      // a gauge where the value is a percentage
                const int k = (shift ? ks : kp)[i], x = k == 3 ? g.accent : k == 4 ? g.ghost : k == 6 ? g.mutate : 0;
                if (top[k]) c.pos = x * 10; else if (k == 0 && g.steps > 0) c.pos = g.hits * 1000 / g.steps;
            }
            if (g.sqHits > 0 && ! shift) std::snprintf (v.context, sizeof v.context, "TRACK %d · SQUEEZE %d/%d", heldTrack + 1, g.sqHits, g.sqSteps);   // [eucsq]
            else std::snprintf (v.context, sizeof v.context, "TRACK %d%s", heldTrack + 1, shift ? " · SHIFT LAYER" : "");
        }
        else std::snprintf (v.context, sizeof v.context, "%s", shift ? "MUTATE · EUCLID / RHYTHM" : "HITS · HOLD UPPER = TRACK");
        if (pendWrite >= 0) std::snprintf (v.message, sizeof v.message, "WRITE STEPS T%d? DUPLICATE+LOWER AGAIN", pendWrite + 1);
    }
private:
    Host& host;
    TickAcc acc[8];
    bool armed[8] { true, true, true, true, true, true, true, true };
};
} // namespace push
