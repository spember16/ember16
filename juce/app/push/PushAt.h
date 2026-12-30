// [pushlook2] AFTERTOUCH SETTING on Push (a display mode; Setup, then upper 8): everything the SP-16's page can do (pages/AtSettingPage.h),
// on Push's own screen. Plain C++, through push::Host.
//   WHAT (upper 1)  the project's 8 PARAMETER slots, one per encoder: turn = TOP VALUE, Shift + turn = BOTTOM VALUE. An empty slot
//                   turned, or PARAMETER (upper 4) for the slot touched last = the list of parameters. RELEASE (upper 5, on / off):
//                   the encoders turn each slot's own RELEASE (PAGE = AT RELEASE). CLEAR (upper 8) or Delete + touch = the slot empty
//   FEEL (upper 2)  AT SENSITIVITY, CURVE, THRESHOLD, ATTACK (this SP-16, every project) and AT RELEASE (this project) on encoders 1-5,
//                   the curve they make and the finger on it. RESET (upper 8) = the defaults
// The values move with the pressure on the selected track's pads, Push's and the SP-16's.
#pragma once
#include "PushDisplayModes.h"

namespace push
{
class AtDisplay : public DisplayMode
{
public:
    AtDisplay (Host& h, const Config& c) : host (h), cfg (c) {}
    const char* name() const override { return "AFTERTOUCH"; }
    Page page() const override { return Page::TrackMenu; }
    bool feel = false, releases = false;
    int cur = 0;
    bool button (int c, bool down, const Mods& m) override
    {
        if (c >= cc::LowerFirst && c <= cc::LowerLast)
        {
            if (! down) return true;
            const int t = host.selectedTrack() / 8 * 8 + c - cc::LowerFirst;
            if (m.mute) { host.setTrackMuted (t, ! host.trackMuted (t)); act ("mute track %d", t + 1); }
            else if (m.solo) { host.toggleSolo (t); act ("solo track %d", t + 1); }
            else { host.selectTrack (t); act ("select track %d", t + 1); }
            return true;
        }
        if (c < cc::UpperFirst || c > cc::UpperLast) return false;
        if (! down) return true;
        switch (c - cc::UpperFirst)
        {
            case 0: feel = false; act ("AFTERTOUCH: WHAT"); break;
            case 1: feel = true; act ("AFTERTOUCH: FEEL"); break;
            case 3: if (feel) act ("not used"); else { host.atPick (cur); act ("AFTERTOUCH slot %d: PARAMETER", cur + 1); } break;
            case 4: if (feel) act ("not used"); else { releases = ! releases; act (releases ? "AFTERTOUCH: the encoders turn each slot's RELEASE" : "AFTERTOUCH: the encoders turn TOP / BOTTOM"); } break;
            case 7: if (feel) { host.atFeelReset(); act ("AFTERTOUCH FEEL: defaults"); } else { host.atClear (cur); act ("AFTERTOUCH slot %d empty", cur + 1); } break;
            default: act ("not used"); break;
        }
        return true;
    }
    void encoder (int i, int ticks, bool fine, const Mods& m) override
    {
        AtSlotInfo s;
        const bool used = ! feel && host.atSlot (i, s) && s.dest != 0;
        const int n = acc[i & 7].take (ticks, feel || releases || ! used ? cfg.ticksPerDetent : cfg.stepTicks() * (fine && ! m.shift ? 4 : 1));
        if (n == 0) return;
        if (feel) { if (i < 5) { host.atFeelNudge (i, n); dirty = true; act ("AFTERTOUCH FEEL %d", i + 1); } else act ("not used"); return; }
        cur = i;
        if (! used) { host.atPick (i); act ("AFTERTOUCH slot %d: PARAMETER", i + 1); return; }
        host.atNudge (i, releases ? 2 : m.shift ? 1 : 0, n);
        act ("AFTERTOUCH slot %d %s", i + 1, releases ? "RELEASE" : m.shift ? "BOTTOM" : "TOP");
    }
    void touch (int i, bool on, const Mods& m) override
    {
        DisplayMode::touch (i, on, m);
        if (on && ! feel) { cur = i & 7; if (m.del) { host.atClear (cur); act ("AFTERTOUCH slot %d empty", cur + 1); } }
        if (! on && dirty) { dirty = false; host.atFeelSave(); }
    }
    void paint (Surface& s) override
    {
        for (int i = 0; i < 8; ++i)
        {
            const bool lit = i == (feel ? 1 : 0) || (i == 4 && ! feel && releases), there = i < 2 || i == 7 || (! feel && (i == 3 || i == 4));
            s.setCc (cc::UpperFirst + i, ! there ? col::Off : lit ? col::White : col::WhiteDim);
            const int t = host.selectedTrack() / 8 * 8 + i, tc = host.trackColour (t);
            s.setCc (cc::LowerFirst + i, host.trackMuted (t) ? col::Muted : t == host.selectedTrack() ? col::track (tc) : col::trackDim (tc));
        }
        s.setCc (cc::Master, col::WDark);
    }
    void view (View& v, double) override
    {
        const int t = host.selectedTrack(), b = t / 8 * 8;
        std::snprintf (v.mode, sizeof v.mode, "AFTERTOUCH . %s", feel ? "FEEL" : "WHAT");
        std::snprintf (v.context, sizeof v.context, feel ? "ENCODERS 1-4 THIS SP-16 . 5 THIS PROJECT" : "THIS PROJECT . SHIFT + ENCODER = BOTTOM VALUE");
        PUSH_SET (v.upper[0].label, "WHAT"); PUSH_SET (v.upper[1].label, "FEEL"); v.upper[feel ? 1 : 0].lit = true;
        if (! feel) { PUSH_SET (v.upper[3].label, "PARAMETER"); PUSH_SET (v.upper[4].label, "RELEASE"); v.upper[4].lit = releases; }
        PUSH_SET (v.upper[7].label, feel ? "RESET" : "CLEAR");
        auto& p = v.at;
        p.on = true; p.feel = feel; p.releases = releases; p.cur = (int8_t) cur; p.base = (int8_t) b;
        for (int i = 0; i < 8; ++i) trackButton (v.lower[i], host, b + i, b + i == t);
        if (feel)
        {
            static const char* n[5] = { "SENSITIVITY", "CURVE", "THRESHOLD", "ATTACK", "RELEASE" };
            for (int i = 0; i < 5; ++i)
            {
                auto& c = v.col[i];
                PUSH_SET (c.name, n[i]); host.atFeel (i, c.value, sizeof c.value, c.pos); c.touched = touched[i];
            }
            int dead = 0; host.atFeelCurve (p.curve, 65, dead); p.dead = (int16_t) dead;
            p.raw = (int16_t) std::min (1000, host.atRaw (t)); p.out = (int16_t) std::min (1000, host.atNow (t));
            return;
        }
        const int now = host.atNow (t);
        for (int i = 0; i < 16; ++i) if (host.atDest (i)) p.dest = (uint16_t) (p.dest | 1u << i);
        for (int i = 0; i < 8; ++i)
        {
            AtSlotInfo s; auto& q = p.slot[i];
            if (! host.atSlot (i, s) || s.dest == 0) continue;
            q.used = true;
            const int x = s.bottom + (int) std::lround ((s.top - s.bottom) * now / 1000.0), span = std::max (1, s.hi - s.lo);
            PUSH_SET (q.name, s.name);
            std::snprintf (q.value, sizeof q.value, "%d%s", x, s.unit);
            std::snprintf (q.range, sizeof q.range, "%d \xe2\x80\xba %d%s", s.bottom, s.top, s.unit);
            PUSH_SET (q.release, s.release);
            q.lo = (int16_t) ((s.bottom - s.lo) * 1000 / span); q.hi = (int16_t) ((s.top - s.lo) * 1000 / span); q.now = (int16_t) ((x - s.lo) * 1000 / span);
        }
    }
private:
    Host& host;
    const Config& cfg;
    TickAcc acc[8];
    bool dirty = false;
};
} // namespace push
