// [modmatrix] HOME > XY (ours; PageId::Xy, the header's XY icon between ARRANGER and UTILITY). The ONE global XY pad:
//   - left, the pad (18,106 420x280): a field of dots that light up round the finger, the finger ring + glow and a
//     fading trail; X right, Y up, the centre = 0 (mod::mx::Pad: X / Y -100..+100 from the centre, DIST, CIRCLE);
//   - right, WHO'S LISTENING: the 16 tracks as the 4x4 pads; a lit tile = the track has MOD rows with an XY source (or
//     an XY VIA), its first one written out ("X> 1FltCut", the 7-letter destination names of the LFO pages) and a live
//     bar = how hard that row pushes now; a tap opens that track's TRACK MENU > MOD page;
//   - knobs: 1 X, 2 Y (move the pad and keep it there: HOLD goes on), 3 RELEASE (the glide home when the finger lifts),
//     4 HOLD (OFF / ON: the pad stays where the finger left it), 5 GROUP (ALL / A / B: the tracks the pad moves),
//     6 EDIT (OFF / A / B: tile taps put tracks in that group).
//   - [xyroute] tiles (user 2026-12-14): tap = that track listens / not (its MOD rows stay), SHIFT + tap = SOLO (only
//     that track; again = off), the arrow at the top right = its TRACK MENU > MOD page; with EDIT A / B a tap puts the
//     track in / out of that group. Kept in the project (mod/XyRoute.h).
// Released, the pad glides back to the centre over RELEASE (engine side, mx::Pad::advance). The pad position is not saved
// (a performance surface); RELEASE / HOLD live for the session (MachineSettings: later).
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../VoiceTree.h"
#include "../mod/ModMatrix.h"
#include "../mod/XyRoute.h"                                // [xyroute]
#include "TrackShared.h"
extern "C" {
#include "../../../src/project.h"
#include "../../../src/miditrack.h"
}

class XyPage final : public Page
{
public:
    explicit XyPage (AppContext& c) : Page (c) {}
    const char* title() const override { return "XY"; }
    void enter() override { readRows(); lastRows = app.nowSec(); loadRoute(); editGroup = 0; repaintAll(); }
    void leave() override { auto& p = app.engine.xy(); if (p.touch.load()) p.touch.store (false); app.xyFrom = PageId::Home; }   // [modmatrix] BACK target is one visit only

    // ---- layout
    static constexpr int PX = 18, PY = 106, PW = 420, PH = 280;            // the pad
    static constexpr int TX = 452, TY = 124, TW = 78, TH = 62, TG = 6, TGY = 4;   // the 4x4 tiles
    static constexpr int kCols = 22, kRowsD = 14;                           // the dot field

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            fill (e, c, 0, 0, SCREEN_W, SCREEN_H, 0xff000000u);
            header_walk_icon_page (&app.model, "XY", e, c);
            walkPad (e, c);
            walkTiles (e, c);
            knob_view_t kv[6] {};
            auto& p = app.engine.xy();
            const float sx = p.shownX.load(), sy = p.shownY.load();
            val (kv[0], juce::String ((int) std::lround ((2.0f * sx - 1.0f) * 100.0f)));
            val (kv[1], juce::String ((int) std::lround ((2.0f * sy - 1.0f) * 100.0f)));
            val (kv[2], juce::String ((int) std::lround (p.releaseMs.load())) + " ms");
            val (kv[3], p.hold.load() ? "ON" : "OFF");
            static const char* gn[3] = { "ALL", "A", "B" };
            static const char* en[3] = { "OFF", "A", "B" };
            val (kv[4], route.solo >= 0 ? juce::String ("SOLO ") + juce::String (route.solo + 1) : juce::String (gn[route.sel]));
            val (kv[5], en[editGroup]);
            trackmenu_walk_dock (kv, nullptr, e, c);
            midi_walk_dock_tab ("XY", e, c);
            static const char* lb[6] = { "X", "Y", "RELEASE", "HOLD", "GROUP", "EDIT" };
            for (int i = 0; i < 6; ++i) dock_text_label (e, c, lb[i], i, 0, 0);
        });
    }

    // [modmatrix] BACK: to the MOD table when it opened XY (its XY PAD button), else HOME as before
    bool button (const char* n, bool down) override
    {
        if (! down || std::strcmp (n, "back") != 0 || app.xyFrom != PageId::ModFull) return false;
        app.xyFrom = PageId::Home;
        app.go (PageId::ModFull);
        return true;
    }
    bool touch (int x, int y) override
    {
        if (inPad (x, y)) { padTo (x, y, true); return true; }
        if (const int t = tileAt (x, y); t >= 0)
        {
            if (arrowRect (t).contains (x, y))
            {   // the arrow: this track's MOD page
                app.model.selected = t;
                app.modFrom = PageId::Xy;                  // BACK from the table = here
                app.xyFrom = PageId::Home;
                app.go (PageId::ModFull);
                return true;
            }
            if (app.held ("shift")) route.solo = route.solo == t ? -1 : t;          // [xyroute] SOLO
            else if (editGroup > 0) route.grp[t] = route.grp[t] == editGroup ? 0 : (uint8_t) editGroup;
            else { route.on ^= (uint16_t) (1u << t); if (route.solo == t) route.solo = -1; }
            saveRoute();
            logLine ("XY: track " + juce::String (t + 1) + " " + (route.listens (t) ? "listens" : "does not listen") + " (" + xyroute::text (route) + ")");
            repaint ({ TX, TY - 20, 4 * TW + 3 * TG, 4 * TH + 3 * TGY + 20 }); repaint ({ 0, 391, SCREEN_W, 89 });
            return true;
        }
        return y > 100 && y < 391;
    }
    bool touchFluid (int x, int y) override { return inPad (x, y); }      // [touchtap] the pad follows from the first pixel
    bool touchDrag (int x, int y) override
    {
        if (! dragging) return false;
        padTo (juce::jlimit (PX, PX + PW - 1, x), juce::jlimit (PY, PY + PH - 1, y), true);
        return true;
    }
    void touchUp() override
    {
        if (! dragging) return;
        dragging = false;
        app.engine.xy().touch.store (false);
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (const int t = tileAt (x, y); t >= 0) return TouchTarget::button (tileRect (t), 0.113f);
        return {};                                                     // the pad: on the down (Down)
    }

    void encoders (const panel_state_t& ps) override
    {
        auto& p = app.engine.xy();
        bool any = false;
        for (int k = 0; k < 2; ++k)
            if (const int d = ps.enc_delta[k]; d != 0)
            {
                auto& a = k == 0 ? p.x : p.y;
                a.store (juce::jlimit (0.0f, 1.0f, (float) (std::lround ((a.load() * 2.0f - 1.0f) * 100.0f) + d) / 200.0f + 0.5f));
                p.hold.store (true);                                     // a knob places the pad and keeps it there
                any = true;
            }
        if (const int d = ps.enc_delta[2]; d != 0)
        {
            static const int ms[] = { 0, 20, 50, 100, 200, 300, 500, 750, 1000, 1500, 2000, 3000, 4000 };
            int i = 0; const int now = (int) std::lround (p.releaseMs.load());
            for (int j = 0; j < (int) std::size (ms); ++j) if (std::abs (ms[j] - now) < std::abs (ms[i] - now)) i = j;
            p.releaseMs.store ((float) ms[juce::jlimit (0, (int) std::size (ms) - 1, i + (d > 0 ? 1 : -1))]);
            any = true;
        }
        if (const int d = ps.enc_delta[3]; d != 0) { p.hold.store (d > 0); any = true; }
        if (const int d = ps.enc_delta[4]; d != 0)                       // [xyroute] GROUP: ALL / A / B (clears a SOLO)
        { route.sel = juce::jlimit (0, 2, route.sel + (d > 0 ? 1 : -1)); route.solo = -1; saveRoute(); any = true; }
        if (const int d = ps.enc_delta[5]; d != 0) { editGroup = juce::jlimit (0, 2, editGroup + (d > 0 ? 1 : -1)); any = true; }
        if (any) repaintAll();
    }

    void tick() override
    {
        const double now = app.nowSec();
        if (now - lastRows > 0.5) { lastRows = now; if (readRows()) repaint ({ TX, TY - 20, 4 * TW + 3 * TG, 4 * TH + 3 * TGY + 20 }); }
        if (now - lastFrame < 1.0 / 40.0) return;                        // the pad redraws at 40 Hz while it moves
        auto& p = app.engine.xy();
        const float sx = p.shownX.load(), sy = p.shownY.load();
        const bool moved = std::fabs (sx - lastX) > 1.0e-4f || std::fabs (sy - lastY) > 1.0e-4f;
        if (! moved && ! trailLive()) return;
        lastFrame = now;
        pushTrail (sx, sy, moved);
        lastX = sx; lastY = sy;
        repaint ({ PX, PY, PW, PH });
        repaint ({ TX, TY, 4 * TW + 3 * TG, 4 * TH + 3 * TGY });           // the live bars
        repaint ({ 0, 391, SCREEN_W, 89 });                               // X / Y values
    }

    static juce::Rectangle<int> tileBox (int t) { return tileRect (t); }   // [uisweep]
private:
    xyroute::Route route;                                              // [xyroute]
    int editGroup = 0;                                                 // 0 OFF, 1 A, 2 B (page only)
    void loadRoute() { route = app.project != nullptr ? xyroute::read (app.project->tree) : xyroute::Route {}; app.engine.setXyMask (route.mask()); }
    void saveRoute() { if (app.project != nullptr) xyroute::write (app.project->tree, route); app.engine.setXyMask (route.mask()); }
    static juce::Rectangle<int> arrowRect (int t) { const auto r = tileRect (t); return { r.getRight() - 24, r.getY(), 24, 22 }; }
    bool dragging = false;
    double lastRows = 0, lastFrame = 0;
    float lastX = 0.5f, lastY = 0.5f;
    struct Tr { float x, y; float age; };
    Tr trail[18] {};
    int ntrail = 0;
    mod::mx::Table rows[16] {};

    // ---- the pad
    static bool inPad (int x, int y) { return x >= PX && x < PX + PW && y >= PY && y < PY + PH; }
    void padTo (int x, int y, bool down)
    {
        auto& p = app.engine.xy();
        p.x.store ((float) (x - PX) / (float) (PW - 1));
        p.y.store (1.0f - (float) (y - PY) / (float) (PH - 1));
        p.touch.store (down);
        dragging = down;
    }
    bool trailLive() const { for (int i = 0; i < ntrail; ++i) if (trail[i].age < 1.0f) return true; return false; }
    void pushTrail (float x, float y, bool moved)
    {
        for (int i = 0; i < ntrail; ++i) trail[i].age += 0.06f;
        if (! moved) return;
        if (ntrail < (int) std::size (trail)) ++ntrail;
        for (int i = ntrail - 1; i > 0; --i) trail[i] = trail[i - 1];
        trail[0] = { x, y, 0.0f };
    }
    static const image_t* dot (int i)                                  // anti-aliased white dots, radius 1.0 .. 5.0
    {
        static const float rad[] = { 0.9f, 1.3f, 1.8f, 2.4f, 3.1f, 4.5f };
        static image_t im[std::size (rad)];
        i = juce::jlimit (0, (int) std::size (rad) - 1, i);
        if (im[i].px == nullptr)
        {
            const float r = rad[i]; const int n = (int) std::ceil (r * 2.0f + 2.0f);
            im[i].w = im[i].h = n; im[i].px = (uint32_t*) std::calloc ((size_t) n * (size_t) n, sizeof (uint32_t));
            for (int y = 0; y < n && im[i].px; ++y) for (int x = 0; x < n; ++x)
            {
                const float dx = x + 0.5f - n * 0.5f, dy = y + 0.5f - n * 0.5f, a = juce::jlimit (0.0f, 1.0f, r + 0.5f - std::sqrt (dx * dx + dy * dy));
                if (a > 0.003f) im[i].px[y * n + x] = ((uint32_t) (a * 255.0f + 0.5f) << 24) | 0xffffffu;
            }
        }
        return &im[i];
    }
    static const image_t* ring()                                       // the finger ring, 38 px, 2 px line
    {
        static image_t im;
        if (im.px == nullptr)
        {
            const int n = 40; im.w = im.h = n; im.px = (uint32_t*) std::calloc ((size_t) n * n, sizeof (uint32_t));
            for (int y = 0; y < n && im.px; ++y) for (int x = 0; x < n; ++x)
            {
                const float d = std::sqrt ((x + 0.5f - 20.0f) * (x + 0.5f - 20.0f) + (y + 0.5f - 20.0f) * (y + 0.5f - 20.0f));
                const float a = juce::jlimit (0.0f, 1.0f, 1.25f - std::fabs (d - 17.0f));
                if (a > 0.003f) im.px[y * n + x] = ((uint32_t) (a * 255.0f + 0.5f) << 24) | 0xffffffu;
            }
        }
        return &im;
    }
    static const image_t* glow()                                       // the warm haze under the finger, 96 px
    {
        static image_t im;
        if (im.px == nullptr)
        {
            const int n = 96; im.w = im.h = n; im.px = (uint32_t*) std::calloc ((size_t) n * n, sizeof (uint32_t));
            for (int y = 0; y < n && im.px; ++y) for (int x = 0; x < n; ++x)
            {
                const float dx = (x + 0.5f - 48.0f) / 48.0f, dy = (y + 0.5f - 48.0f) / 48.0f, q = 1.0f - (dx * dx + dy * dy);
                if (q > 0) im.px[y * n + x] = ((uint32_t) (q * q * 0.55f * 255.0f) << 24) | 0xff7a1au;
            }
        }
        return &im;
    }
    void walkPad (emit_fn e, void* c)
    {
        fill (e, c, PX - 1, PY - 1, PW + 2, PH + 2, 0xff1d1a18u);
        fill (e, c, PX, PY, PW, PH, 0xff050505u);
        auto& p = app.engine.xy();
        const float fx = PX + p.shownX.load() * (PW - 1), fy = PY + (1.0f - p.shownY.load()) * (PH - 1);
        const bool live = p.touch.load() || p.hold.load() || std::fabs (p.shownX.load() - 0.5f) + std::fabs (p.shownY.load() - 0.5f) > 1.0e-3f;
        if (live) { const auto* gl = glow(); img (e, c, gl, (int) fx - 48, (int) fy - 48, 0, 100); }
        for (int i = 0; i < kCols; ++i)
            for (int j = 0; j < kRowsD; ++j)
            {
                const float dx = PX + PW * (i + 0.5f) / kCols, dy = PY + PH * (j + 0.5f) / kRowsD;
                const float k = live ? juce::jmax (0.0f, 1.0f - std::hypot (dx - fx, dy - fy) / 110.0f) : 0.0f;
                const auto* d = dot ((int) std::lround (k * k * 4.0f));
                img (e, c, d, (int) std::lround (dx - d->w * 0.5f), (int) std::lround (dy - d->h * 0.5f),
                     k > 0.05f ? 0xffff7a1au : 0xff3b3430u, (int) (35 + 65 * k));
            }
        for (int i = ntrail - 1; i >= 1; --i)                          // the trail: older = smaller, fainter
        {
            const float a = 1.0f - juce::jlimit (0.0f, 1.0f, trail[i].age);
            if (a <= 0.02f) continue;
            const auto* d = dot (1 + (int) (a * 2.0f));
            img (e, c, d, (int) (PX + trail[i].x * (PW - 1) - d->w * 0.5f), (int) (PY + (1.0f - trail[i].y) * (PH - 1) - d->h * 0.5f),
                 0xffffd6a3u, (int) (8 + 40 * a));
        }
        if (live)
        {
            const auto* rg = ring(); img (e, c, rg, (int) fx - 20, (int) fy - 20, 0xffff7a1au, 100);
            const auto* d = dot (5); img (e, c, d, (int) (fx - d->w * 0.5f), (int) (fy - d->h * 0.5f), 0xffffffffu, 100);
        }
        else
        {
            const auto* d = dot (2); img (e, c, d, (int) (fx - d->w * 0.5f), (int) (fy - d->h * 0.5f), 0xff8b8079u, 100);
        }
    }

    // ---- WHO'S LISTENING
    static juce::Rectangle<int> tileRect (int t)
    {
        const int i = t % 4, row = 3 - t / 4;                          // the pads: 13..16 on top, 1..4 at the bottom
        return { TX + i * (TW + TG), TY + row * (TH + TGY), TW, TH };
    }
    static int tileAt (int x, int y) { for (int t = 0; t < 16; ++t) if (tileRect (t).contains (x, y)) return t; return -1; }
    static bool padSrc (int s) { return s >= mod::mx::PadX && s <= mod::mx::PadCircle; }
    bool readRows()                                                    // the tracks' saved rows (true = something changed)
    {
        bool changed = false;
        for (int t = 0; t < 16; ++t)
        {
            mod::mx::Table tb;
            if (app.project != nullptr)
                tb = mod::mx::fromText (vtree::node (*app.project, t, "LfoData").getProperty ("sp16appMod").toString().toRawUTF8());
            if (std::memcmp (&tb, &rows[t], sizeof tb) != 0) { rows[t] = tb; changed = true; }
        }
        return changed;
    }
    void walkTiles (emit_fn e, void* c)
    {
        auto& p = app.engine.xy();
        const float X = 2.0f * p.shownX.load() - 1.0f, Y = 2.0f * p.shownY.load() - 1.0f, D = juce::jmin (1.0f, std::hypot (X, Y));
        const float C = D > 1.0e-6f ? (D >= 0.15f ? 1.0f : D / 0.15f) * 0.5f * (1.0f - X / std::hypot (X, Y)) : 0.0f;
        const float sv[4] = { X, Y, D, C };
        int listening = 0;
        for (int t = 0; t < 16; ++t)
        {
            const auto rc = tileRect (t);
            int first = -1, n = 0;
            for (int i = 0; i < mod::mx::kRows; ++i)
            {
                const auto& r = rows[t].r[i];
                if (r.dest == mod::None) continue;
                if (padSrc (r.src) || padSrc (r.via)) { ++n; if (first < 0) first = i; }
            }
            const bool has = n > 0;
            const bool on = has && route.listens (t);                   // [xyroute] rows AND routed
            listening += on;
            float level = 0;
            if (on)
            {
                const auto& r = rows[t].r[first];
                level = padSrc (r.src) ? std::fabs (sv[r.src] * r.amount) : std::fabs (r.amount) * 0.5f * (sv[r.via] + 1.0f);
            }
            fill (e, c, rc.getX(), rc.getY(), rc.getWidth(), rc.getHeight(), on ? (level > 0.6f ? 0xffff7a1au : 0xff3a2a1fu) : 0xff1d1a18u);
            fill (e, c, rc.getX() + 1, rc.getY() + 1, rc.getWidth() - 2, rc.getHeight() - 2, on ? 0xff1c120bu : 0xff0b0b0bu);
            const uint32_t num = on ? 0xffffd6a3u : 0xff4a423du;
            text (e, c, juce::String (t + 1), rc.getX() + 7, rc.getY() + 16, 16, 10, num);
            const auto& tv = app.model.track[t];
            text (e, c, juce::String (tv.name[0] ? tv.name : "").toUpperCase(), rc.getX() + 22, rc.getY() + 16, rc.getWidth() - 56, 10,
                  on ? 0xfff3ede7u : 0xff4a423du);
            // [xyroute] the arrow (MOD page), group letter, SOLO / OFF marks
            text (e, c, ">", rc.getRight() - 16, rc.getY() + 16, 10, 10, 0xff8b8079u, 1);
            if (route.grp[t] > 0) text (e, c, route.grp[t] == 1 ? "A" : "B", rc.getRight() - 30, rc.getY() + 16, 12, 10,
                                        route.sel == route.grp[t] ? 0xffffb070u : 0xff8b8079u, 1);
            if (route.solo == t) { fill (e, c, rc.getX(), rc.getY(), rc.getWidth(), 2, 0xffffffffu); fill (e, c, rc.getX(), rc.getBottom() - 2, rc.getWidth(), 2, 0xffffffffu); }
            if (has && ! on)
            {
                const char* why = route.solo >= 0 ? "SOLO ELSEWHERE" : ! (route.on >> t & 1u) ? "OFF" : "OTHER GROUP";
                text (e, c, why, rc.getX() + 7, rc.getY() + 37, rc.getWidth() - 12, 10, 0xff8b8079u);
                continue;
            }
            if (! on) { text (e, c, ! (route.on >> t & 1u) ? "OFF" : "-", rc.getX() + 7, rc.getY() + 37, 30, 11, 0xff4a423du); continue; }
            const auto& r = rows[t].r[first];
            char ln[24], sn[16];
            mod::destNames (r.dest, ln, sizeof ln, sn, sizeof sn);
            const juce::String what = padSrc (r.src) ? juce::String (mod::mx::srcName (r.src)) + "> " + juce::String (sn)
                                                     : juce::String ("VIA ") + mod::mx::srcName (r.via);
            text (e, c, what, rc.getX() + 7, rc.getY() + 37, rc.getWidth() - (n > 1 ? 26 : 12), 11, 0xfff3ede7u);
            if (n > 1) text (e, c, "x" + juce::String (n), rc.getRight() - 22, rc.getY() + 37, 16, 9, 0xff8b8079u, 2);   // rows on the pad
            const int bw = rc.getWidth() - 14;
            fill (e, c, rc.getX() + 7, rc.getY() + 47, bw, 3, 0xff2a211bu);
            fill (e, c, rc.getX() + 7, rc.getY() + 47, (int) std::lround (bw * juce::jlimit (0.0f, 1.0f, level)), 3, 0xffff7a1au);
        }
        text (e, c, "WHO'S LISTENING", TX, TY - 7, 200, 10, 0xff8b8079u);
        text (e, c, juce::String (listening) + " OF 16", TX + 4 * TW + 3 * TG - 80, TY - 7, 80, 10, 0xff8b8079u, 2);
    }

    // ---- drawing helpers (as MotionPage)
    static void fill (emit_fn e, void* c, int x, int y, int w, int h, uint32_t argb)
    {
        draw_op_t o {}; o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb; e (c, &o);
    }
    static void text (emit_fn e, void* c, const juce::String& s, int x, int base, int w, int size, uint32_t argb, int align = 0)
    {
        draw_op_t o {}; o.kind = OP_TEXT; o.text = s.toRawUTF8(); o.x = x; o.y = base; o.w = w; o.h = size + 4; o.size = size; o.xscale = 90;
        o.argb = argb; o.align = align; o.ellipsis = 1; o.clip_y = base - size; e (c, &o);
    }
    static void img (emit_fn e, void* c, const image_t* im, int x, int y, uint32_t tint, int opacity)
    {
        if (im == nullptr || im->px == nullptr) return;
        draw_op_t o {}; o.kind = OP_IMAGE; o.im = im; o.x = x; o.y = y; o.w = im->w; o.h = im->h; o.tint = tint; o.opacity = opacity; e (c, &o);
    }
    static void val (knob_view_t& k, const juce::String& v) { k.label = nullptr; std::snprintf (k.value, sizeof k.value, "%s", v.toRawUTF8()); }
};
