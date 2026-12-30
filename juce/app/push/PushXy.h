// [push2xy] XY = Push as a Kaoss pad (docs/PUSH2_MAPPING.md 3.15, user-approved design 2026-12-20). The ONE global XY
// pad of EMBER16 (mod/ModMatrix.h mx::Pad, the SP-16 HOME > XY page shows the same point) played from the 8 x 8 grid:
//  - pads = the field (X = column, Y = row, up = +; colours: hue along X, brighter up). A pad moves the point to its
//    centre with a short glide (kPadGlideMs); several held = their centroid (positions between pads). Pad pressure =
//    DEPTH, the third axis: how much of the point's offset from the centre the MOD rows get (a multiplier on X / Y /
//    DIST / CIRCLE in the engine; XyRoute has no sources of its own, so DEPTH is not a MOD source). The press velocity
//    starts it, pressure moves it. All pads up = let go: the point glides home over RELEASE, or stays with HOLD (the
//    XY page's own settings).
//  - scene buttons = 8 snapshots (this session; the pad position is never saved, as on the SP-16): tap = recall (the
//    point goes there and STAYS, the button lit; tap it again = let go), Duplicate + scene (Live: duplicate into a slot)
//    or Shift + scene = store where the point is now, Delete + scene = clear. Hold two or more = a morph: the point sits
//    between them (their centroid), gliding over kMorphMs.
//  - encoders: 1 X, 2 Y (fine, -100..+100, HOLD goes on, as the SP-16 knobs 1 / 2), 3 RELEASE, 4 HOLD, 5 GROUP
//    (ALL / A / B), 6 EDIT (OFF / A / B: what a tile tap does); 7 / 8 not used.
//  - upper / lower buttons = WHO'S LISTENING tiles of tracks 1-8 / 9-16 (number + the first XY row's destination):
//    tap = listens on / off, Shift + tap = SOLO, with EDIT A / B a tap puts the track in / out of that group, Select +
//    tap = that track's MOD matrix (the MOD mode). Lit = listening and has XY rows.
//  - display: the field over columns 1-4 with the point (its halo = DEPTH), a short trail and the target; X / Y /
//    RELEASE / HOLD under it; GROUP / EDIT / DEPTH / TARGETS over columns 5-8.
// Undo: none (the SP-16 has none for the XY pad or WHO'S LISTENING). Plain C++.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include "PushDisplayModes.h"
#include "PushModes.h"

namespace push
{
class XyPads : public Mode
{
public:
    static constexpr int kPadGlideMs = 60, kMorphMs = 250;
    explicit XyPads (Host& h) : host (h) {}
    const char* name() const override { return "XY"; }
    Page page() const override { return Page::TrackMenu; }
    struct Snap { bool set = false; float x = 0.5f, y = 0.5f; };
    Snap snap[8];
    bool held[64] {};
    int press[64] {};                                          // the held pad's velocity / pressure 0..127
    uint8_t scenesHeld = 0;
    int latched = -1;                                          // the snapshot recalled and kept, -1 none
    float tx = 0.5f, ty = 0.5f, depth = 1.0f;                  // the target the Push asks for
    bool touching = false;

    static float padX (int c) { return (c + 0.5f) / 8.0f; }
    static float padY (int row) { return (7 - row + 0.5f) / 8.0f; }
    int heldCount() const { int n = 0; for (bool b : held) n += b; return n; }
    uint64_t heldMask() const { uint64_t m = 0; for (int i = 0; i < 64; ++i) if (held[i]) m |= 1ull << i; return m; }   // bit row * 8 + col
    bool pad (int note, bool down, int vel, const Mods&, double) override
    {
        if (! isPad (note)) return false;
        const int i = padRow (note) * 8 + padCol (note);
        held[i] = down; press[i] = down ? std::max (1, vel) : 0;
        if (down) latched = -1;                                // a pad takes over from a kept snapshot
        apply ("pad");
        return true;
    }
    bool pressure (int note, int v) override
    {
        if (! isPad (note)) return false;
        const int i = padRow (note) * 8 + padCol (note);
        if (! held[i]) return true;
        press[i] = std::max (1, v);
        apply (nullptr);
        return true;
    }
    // the point from what is held now (pads first, then scene buttons, then a kept snapshot); nothing = let go
    void apply (const char* why)
    {
        float sx = 0, sy = 0; int n = 0, top = 0;
        for (int i = 0; i < 64; ++i) if (held[i]) { sx += padX (i % 8); sy += padY (i / 8); ++n; top = std::max (top, press[i]); }
        int glide = kPadGlideMs;
        if (n > 0) depth = (float) top / 127.0f;
        else
        {
            for (int s = 0; s < 8; ++s) if ((scenesHeld >> s & 1) && snap[s].set) { sx += snap[s].x; sy += snap[s].y; ++n; }
            if (n == 0 && latched >= 0 && snap[latched].set) { sx = snap[latched].x; sy = snap[latched].y; n = 1; }
            glide = kMorphMs; depth = 1.0f;
        }
        if (n > 0)
        {
            tx = sx / (float) n; ty = sy / (float) n; touching = true;
            host.xyTouch (tx, ty, true, depth, glide);
            if (why) act ("XY %s: X %+d Y %+d%s", why, (int) std::lround ((tx * 2 - 1) * 100), (int) std::lround ((ty * 2 - 1) * 100), n > 1 ? " (between)" : "");
        }
        else if (touching)
        {
            touching = false;
            host.xyTouch (tx, ty, false, depth, glide);
            if (why) act ("XY let go (RELEASE / HOLD)");
        }
    }
    void allUp()
    {
        for (int i = 0; i < 64; ++i) { held[i] = false; press[i] = 0; }
        scenesHeld = 0; latched = -1;
        apply (nullptr);
    }
    bool button (int c, bool down, const Mods& m) override
    {
        if (isScene (c))
        {
            const int s = cc::SceneTop - c;                    // scene 1 = the top button
            if (! down)
            {
                scenesHeld = (uint8_t) (scenesHeld & ~(1u << s));
                if (scenesHeld == 0 && latched < 0) apply (nullptr);
                return true;
            }
            if (m.duplicate || m.shift)
            {
                XyState st; host.xyState (st);
                snap[s] = { true, st.shownX, st.shownY };
                act ("XY snapshot %d stored (X %+d Y %+d)", s + 1, (int) std::lround ((st.shownX * 2 - 1) * 100), (int) std::lround ((st.shownY * 2 - 1) * 100));
                return true;
            }
            if (m.del) { snap[s] = Snap {}; if (latched == s) { latched = -1; apply (nullptr); } act ("XY snapshot %d cleared", s + 1); return true; }
            if (! snap[s].set) { act ("XY snapshot %d empty (Duplicate + scene stores)", s + 1); return true; }
            const bool other = (scenesHeld & ~(1u << s)) != 0;
            scenesHeld = (uint8_t) (scenesHeld | 1u << s);
            if (! other && latched == s && heldCount() == 0) { scenesHeld = 0; latched = -1; apply (nullptr); act ("XY snapshot %d let go", s + 1); return true; }
            latched = other ? -1 : s;
            if (heldCount() == 0) apply (other ? "morph" : "snapshot");
            if (other) { int a = -1; for (int k = 0; k < 8; ++k) if ((scenesHeld >> k & 1) && k != s) a = k; act ("XY morph snapshots %d + %d", a + 1, s + 1); }
            else act ("XY snapshot %d recalled (tap again: let go)", s + 1);
            return true;
        }
        switch (c)
        {
            case cc::Left: case cc::Right: case cc::Up: case cc::Down: case cc::OctaveUp: case cc::OctaveDown: case cc::Layout:
                if (down) act ("not used (XY)"); return true;
            default: return false;
        }
    }
    void paint (Surface& s, double) override
    {
        XyState st; host.xyState (st);
        const int pc = std::max (0, std::min (7, (int) (st.shownX * 8.0f))), pr = 7 - std::max (0, std::min (7, (int) (st.shownY * 8.0f)));
        for (int row = 0; row < 8; ++row)
            for (int cl = 0; cl < 8; ++cl)
            {
                const int i = row * 8 + cl;
                int v = row < 4 ? col::track (cl * 2) : col::trackDim (cl * 2);     // the field: hue along X, brighter up
                if ((row == 3 || row == 4) && (cl == 3 || cl == 4)) v = col::WhiteDim;   // the centre
                for (int k = 0; k < trailN; ++k) if (trail[k] == i) v = col::Blue;
                if (row == pr && cl == pc) v = st.touch || st.hold ? col::White : col::Orange;
                if (held[i]) v = col::White;
                s.setNote (padNote (row, cl), v);
            }
        for (int k = 0; k < 8; ++k)
            s.setCc (sceneCc (k), (scenesHeld >> k & 1) || latched == k ? col::White : snap[k].set ? col::Blue : col::Off);
        for (int c : { cc::Left, cc::Right, cc::Up, cc::Down, cc::OctaveUp, cc::OctaveDown, cc::Layout }) s.setCc (c, col::WOff);
        // the pads the point crossed lately (Blue), newest first
        const int cur = pr * 8 + pc;
        if (trailN == 0 || trail[0] != cur) { for (int k = std::min (kTrailPads - 1, trailN); k > 0; --k) trail[k] = trail[k - 1]; trail[0] = cur; trailN = std::min (kTrailPads, trailN + 1); }
    }
private:
    Host& host;
    static constexpr int kTrailPads = 4;
    int trail[kTrailPads] {}, trailN = 0;
};

class XyDisplay : public DisplayMode
{
public:
    XyDisplay (Host& h, XyPads& p) : host (h), pads (p) {}
    const char* name() const override { return "XY"; }
    Page page() const override { return Page::TrackMenu; }
    std::function<void (int)> openMod;                         // Core: Select + tile = that track's MOD matrix
    int editGroup = 0;                                         // 0 OFF, 1 A, 2 B (Push only, as the SP-16 page's EDIT)
    bool button (int c, bool down, const Mods& m) override
    {
        const bool up = c >= cc::UpperFirst && c <= cc::UpperLast, lo = c >= cc::LowerFirst && c <= cc::LowerLast;
        if (! up && ! lo) return false;
        if (! down) return true;
        const int t = up ? c - cc::UpperFirst : 8 + c - cc::LowerFirst;
        if (m.select) { if (openMod) openMod (t); return true; }
        XyRouteInfo r;
        if (! host.xyRoute (r)) { act ("not available (XY)"); return true; }
        if (m.shift) { r.solo = r.solo == t ? -1 : t; act (r.solo == t ? "XY: track %d SOLO" : "XY: track %d SOLO off", t + 1); }
        else if (editGroup > 0)
        {
            r.grp[t] = r.grp[t] == editGroup ? 0 : (uint8_t) editGroup;
            act ("XY: track %d %s group %c", t + 1, r.grp[t] ? "in" : "out of", editGroup == 1 ? 'A' : 'B');
        }
        else
        {
            r.on ^= (uint16_t) (1u << t);
            if (r.solo == t) r.solo = -1;
            act ("XY: track %d %s", t + 1, r.listens (t) ? "listens" : "does not listen");
        }
        host.xySetRoute (r);
        return true;
    }
    void encoder (int i, int ticks, bool fine, const Mods&) override
    {
        switch (i)
        {
            case 0: case 1: host.xyNudge (i, fine ? ticks : ticks * 2); act ("XY %s (HOLD on)", i == 0 ? "X" : "Y"); break;
            case 2: if (const int n = rel.take (ticks, 3); n != 0) { host.xyNudgeRelease (n); act ("XY RELEASE"); } break;
            case 3: { XyState st; host.xyState (st); if ((ticks > 0) != st.hold) { host.xySetHold (ticks > 0); act ("XY HOLD %s", ticks > 0 ? "ON" : "OFF"); } } break;
            case 4:
                if (const int n = grp.take (ticks, 4); n != 0)
                {
                    XyRouteInfo r;
                    if (host.xyRoute (r)) { r.sel = std::max (0, std::min (2, r.sel + (n > 0 ? 1 : -1))); r.solo = -1; host.xySetRoute (r); act ("XY GROUP %s", r.sel == 0 ? "ALL" : r.sel == 1 ? "A" : "B"); }
                }
                break;
            case 5: if (const int n = edg.take (ticks, 4); n != 0) { editGroup = std::max (0, std::min (2, editGroup + (n > 0 ? 1 : -1))); act ("XY EDIT %s", editGroup == 0 ? "OFF" : editGroup == 1 ? "A" : "B"); } break;
            default: act ("not used (XY)"); break;
        }
    }
    void paint (Surface& s) override
    {
        XyRouteInfo r; const bool ok = host.xyRoute (r);
        for (int k = 0; k < 16; ++k)
        {
            char first[16]; int level = 0;
            const int rows = host.xyRows (k, first, sizeof first, level);
            const int c = host.trackColour (k);
            const int v = ! ok ? col::Off : rows > 0 && r.listens (k) ? (level > 60 ? col::White : col::track (c)) : r.listens (k) ? col::trackDim (c) : col::Off;
            s.setCc (k < 8 ? cc::UpperFirst + k : cc::LowerFirst + k - 8, v);
        }
    }
    void view (View& v, double now) override
    {
        XyState st; host.xyState (st);
        XyRouteInfo r; const bool ok = host.xyRoute (r);
        v.style = View::Style::Knobs;
        PUSH_SET (v.mode, "XY");
        int listening = 0;
        for (int k = 0; k < 16; ++k)
        {
            auto& b = k < 8 ? v.upper[k] : v.lower[k - 8];
            char first[12]; int level = 0;
            const int rows = host.xyRows (k, first, sizeof first, level);
            const bool on = ok && rows > 0 && r.listens (k);
            listening += on;
            if (k < 8) std::snprintf (b.label, sizeof b.label, "%d %s", k + 1, rows > 0 ? first : "-");   // an upper button draws its label only
            else { std::snprintf (b.label, sizeof b.label, "%d", k + 1); PUSH_SET (b.name, rows > 0 ? first : "-"); }
            b.track = true; b.lit = on; b.colour = trackInk (host, k); b.dim = ! (ok && r.listens (k));
            if (ok && r.solo == k) { PUSH_SET (b.chip, "S"); b.chipColour = ink::Cyan; }
            else if (ok && r.grp[k]) { PUSH_SET (b.chip, r.grp[k] == 1 ? "A" : "B"); b.chipColour = r.sel == r.grp[k] ? ink::Ember : ink::Dim; }
            else if (ok && ! (r.on >> k & 1u)) { PUSH_SET (b.chip, "OFF"); b.chipColour = ink::Dim; }
        }
        std::snprintf (v.context, sizeof v.context, ok ? "PRESSURE = DEPTH · SCENES = SNAPSHOTS" : "not available");
        auto knob = [&] (int i, const char* n, const char* val, int pos) { PUSH_SET (v.col[i].name, n); PUSH_SET (v.col[i].value, val); v.col[i].pos = pos; v.col[i].touched = touched[i]; };
        char b[16];
        std::snprintf (b, sizeof b, "%s", r.solo >= 0 ? "" : r.sel == 0 ? "ALL" : r.sel == 1 ? "A" : "B");
        if (r.solo >= 0) std::snprintf (b, sizeof b, "SOLO %d", r.solo + 1);
        knob (4, "GROUP", ok ? b : "--", -1);
        knob (5, "EDIT", editGroup == 0 ? "OFF" : editGroup == 1 ? "A" : "B", -1);
        std::snprintf (b, sizeof b, "%d %%", (int) std::lround (st.depth * 100.0f));
        knob (6, "DEPTH", b, (int) std::lround (st.depth * 1000.0f));
        std::snprintf (b, sizeof b, "%d OF 16", listening);
        knob (7, "TARGETS", b, -1);
        auto& p = v.pic;
        p.kind = PicData::Xy; p.firstCol = 4;
        for (int k = 0, first = host.selectedTrack(); k < 16 && p.nrow < 3; ++k)
        {   // [pushlook2] what it moves: Push's track first, then the others that listen
            const int t = (first + k) % 16; char d[16]; int level = 0;
            if (! ok || ! r.listens (t) || host.xyRows (t, d, sizeof d, level) <= 0) continue;
            auto& q = p.row[p.nrow++];
            char tn[16]; host.trackName (t, tn, sizeof tn);
            std::snprintf (q.track, sizeof q.track, "%d %s", t + 1, tn); std::snprintf (q.dest, sizeof q.dest, "%s", d); q.level = (int16_t) level; q.colour = trackInk (host, t);
        }
        p.px = (int16_t) std::lround ((st.shownX * 2.0f - 1.0f) * 1000.0f);
        p.py = (int16_t) std::lround ((st.shownY * 2.0f - 1.0f) * 1000.0f);
        p.tx = (int16_t) std::lround ((pads.tx * 2.0f - 1.0f) * 1000.0f);
        p.ty = (int16_t) std::lround ((pads.ty * 2.0f - 1.0f) * 1000.0f);
        p.depth = (uint16_t) std::lround (std::max (0.0f, std::min (1.0f, st.depth)) * 1000.0f);
        p.touch = st.touch; p.hold = st.hold;
        p.held = pads.heldMask();
        std::snprintf (p.cap[0], sizeof p.cap[0], "%+d", (int) std::lround ((st.shownX * 2 - 1) * 100));
        std::snprintf (p.cap[1], sizeof p.cap[1], "%+d", (int) std::lround ((st.shownY * 2 - 1) * 100));
        std::snprintf (p.cap[2], sizeof p.cap[2], "%d MS", st.releaseMs);
        std::snprintf (p.cap[3], sizeof p.cap[3], "%s", st.hold ? "ON" : "OFF");
        // the trail: a new position every 1/30 s while it moves; the oldest drops every 80 ms
        const bool moved = p.px != lastX || p.py != lastY;
        if (moved && lastX == kNone) { lastX = p.px; lastY = p.py; }
        else if (moved && now - pushedAt >= 1.0 / 30.0)
        {
            for (int k = std::min (PicData::kTrail - 1, ntrail); k > 0; --k) { trX[k] = trX[k - 1]; trY[k] = trY[k - 1]; }
            trX[0] = lastX; trY[0] = lastY; ntrail = std::min (PicData::kTrail, ntrail + 1);
            lastX = p.px; lastY = p.py; pushedAt = now; dropAt = now;
        }
        else if (! moved && ntrail > 0 && now - dropAt >= 0.08) { --ntrail; dropAt = now; }
        p.ntrail = (uint8_t) ntrail;
        for (int k = 0; k < ntrail; ++k) { p.trailX[k] = trX[k]; p.trailY[k] = trY[k]; }
        p.moving = moved || ntrail > 0 || pads.touching;
    }
private:
    Host& host;
    XyPads& pads;
    TickAcc rel, grp, edg;
    static constexpr int16_t kNone = -32768;
    int16_t trX[PicData::kTrail] {}, trY[PicData::kTrail] {}, lastX = kNone, lastY = kNone;
    int ntrail = 0;
    double pushedAt = -1e9, dropAt = -1e9;
};
} // namespace push
