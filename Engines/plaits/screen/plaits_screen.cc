// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// PLAITS' "Night Lab" screen: what is drawn when, how a frame is put together, the touches.
//
// A FRAME: work = the kept background + the scene's moving parts; then the rows' touched spans (this frame's and the
// last one's) are compared with what the host shows, tile by tile, and only tiles that differ are copied
// and reported. So a scene never has to say what it changed, and a frame that changed nothing costs no drawing at all.
//
// AT REST (no note sounds, nothing turned): the creature's quiet pose, no clock, no redraw request: no frames.
//
// LEVELS (the host picks one from its load, e16_screen_state.level): 0 FULL all moves; 1 STILL the water stands (it is
// part of the kept background then); 2 POSES the creature jumps between three poses, 10 clock steps a second; 3 LIGHTS
// the creature stands still, only its lights come on and fade; 4 PAUSED nothing (a new model still shows).
#include "plaits_screen.h"
#include "scene.h"
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <new>

using namespace nl;

namespace
{
// tiles of 10 x 5 pixels (30 x 15 on the screen; at most 32 in a row: a bit each), at most 10 rectangles a frame: small
// tiles = less repainted area (tools/plaits_screen_test.sh); 10 leaves room under GpuView's 16 for the dock's
constexpr int TW = 10, TH = 5, MOST = 10, TC = (W + TW - 1) / TW, TR = (H + TH - 1) / TH;
static_assert (TC <= 32, "a row of tiles is one word");
constexpr uint32_t NAME_MS = 1200, TURN_FADE_MS = 700;  // the name lit after a change; the picture stays awake after a turn
constexpr float QUIET = 0.015f, SILENT = 0.003f;        // the envelope / the level (-50 dB) that count as "over"
}

struct PScreen
{
    const Shown* in; const e16_host* host; PScreenIds id;
    uint32_t bg[W * H], work[W * H];
    uint16_t p0[H], p1[H];                              // the last frame's touched spans
    // what bg holds
    int bgModel = -1, bgStill = -1;
    // the state the host told
    int level = 0, step = -1, turning = 0;
    float held[32]; bool haveHeld = false;
    // time
    uint32_t lastMs = 0, noteMs = 0, turnMs = 0, nameMs = 0, drawnMs = 0;
    uint32_t clock = 0;                                 // the picture's clock (ms): runs only while something moves
    uint32_t notes = 0; bool noteOn = false, turned = false, started = false;
    int shownModel = -1, shownStep = -1;
    // a finger
    bool down = false, moved = false; int dx = 0, dy = 0;
    bool nameLit = false;

    float val (int i) const { return haveHeld ? held[i] : in->v[i].load (std::memory_order_relaxed); }
    void again() const { if (host->request_redraw) host->request_redraw (host->host_ctx); }
    const char* name (int m) const { return m >= 0 && m < id.models ? id.names[m] : ""; }

    uint32_t render (uint32_t* px, int stride, uint32_t now, bool full, e16_rect* dirty, uint32_t maxDirty)
    {
        if (! started) { started = true; lastMs = now; notes = in->notes.load (std::memory_order_relaxed); drawnMs = now - 1000; nameMs = now - NAME_MS; }
        const uint32_t dt = now - lastMs; lastMs = now;
        const int model = mini (id.models - 1, (int) (val (id.model) + 0.5f));
        const uint32_t n = in->notes.load (std::memory_order_relaxed);
        if (n != notes) { notes = n; noteMs = now; noteOn = true; }
        if (turning) { turnMs = now; turned = true; }
        if (model != shownModel && shownModel >= 0) { nameMs = now; }
        const bool user = full || model != shownModel || step != shownStep;   // what a paused screen still shows
        if (level >= 4 && ! user) return 0;
        const Scene& sc = *sceneOf (model);
        if (! user && sc.frameMs && now - drawnMs < sc.frameMs) { again(); return 0; }
        drawnMs = now;

        // ---- the pose
        Pose p {};
        p.h = cl (val (id.harmonics)); p.t = cl (val (id.timbre)); p.m = cl (val (id.morph)); p.d = cl (val (id.decay));
        p.key = notes ? in->key.load (std::memory_order_relaxed) : -1;
        const float lvl = in->level.load (std::memory_order_relaxed);
        const int heldKeys = in->held.load (std::memory_order_relaxed);
        p.age = noteOn ? (float) (now - noteMs) * 0.001f : 60.0f;
        if (noteOn)
        {
            p.e = expf (-p.age / (0.12f + p.d * 1.1f));
            if (heldKeys > 0) p.e = maxf (p.e, minf (0.6f, lvl * 2.2f));  // a note that is held on (GATE, DRONE): it stays awake
        }
        const uint32_t sinceTurn = now - turnMs;
        if (turned && sinceTurn >= TURN_FADE_MS) turned = false;
        if (turned) p.e = maxf (p.e, 0.5f * (1.0f - (float) sinceTurn / (float) TURN_FADE_MS));   // a turn shows what it does
        if (step >= 0) p.e = maxf (p.e, 0.5f);                           // a held step: its sound's picture, awake
        const bool sounding = noteOn && (p.e > QUIET || lvl > SILENT);
        nameLit = now - nameMs < NAME_MS;
        const bool active = (sounding || turned) && level < 4;
        if (! sounding && ! turned && step < 0) { noteOn = false; p.e = 0; p.age = 60.0f; }
        if (active) clock = (clock + (dt < 200 ? dt : 200)) % 600000u;
        p.now = (float) clock * 0.001f;
        const bool still = level >= 1;
        int dim = 256;
        const float e = p.e;
        if (level == 2)
        {
            p.e = e > 0.55f ? sc.poses[2] : e > 0.2f ? sc.poses[1] : sc.poses[0];
            p.now = floorf (p.now * 10.0f) * 0.1f; p.age = floorf (p.age * 10.0f) * 0.1f;
        }
        else if (level >= 3)
        {
            p.e = sc.lightsE; p.now = 1.013f; p.age = 0.1f;
            dim = 72 + 46 * (int) ceilf (e * 4.0f);                      // four steps of light over the resting glow
        }

        // ---- the kept background
        if (model != bgModel || (int) still != bgStill)
        {
            Cv c; c.px = bg; c.clearSpans();
            sc.b (c);
            if (still && sc.w) { Pose q = p; q.e = 0; q.now = 0.4f; q.age = 60.0f; c.at (0, 0); sc.w (c, q); }
            bgModel = model; bgStill = still;
            std::memcpy (work, bg, sizeof work);
            for (int y = 0; y < H; ++y) { p0[y] = 0; p1[y] = W; }
        }
        else for (int y = 0; y < H; ++y) if (p0[y] < p1[y]) std::memcpy (work + y * W + p0[y], bg + y * W + p0[y], (size_t) (p1[y] - p0[y]) * 4);
        // ---- what moves
        Cv c; c.px = work; c.clearSpans();                                  // (each function starts at local = canvas: at (0, 0))
        if (level == 3) { c.lit = sc.lit; c.nLit = sc.nLit; c.dim = dim > 256 ? 256 : dim; }
        if (! still && sc.w) sc.w (c, p);
        c.at (0, 0); sc.f (c, p);
        c.lit = nullptr; c.nLit = 0;
        shownModel = model; shownStep = step;                               // their texts: captions()
        if (active || nameLit) again();

        // ---- what changed
        uint32_t nd = 0;
        if (full)
        {
            for (int y = 0; y < H; ++y) std::memcpy (px + y * stride, work + y * W, W * 4);
            if (maxDirty > 0) { dirty[0] = { 0, 0, W, H }; nd = 1; }
        }
        else nd = diff (c, px, stride, dirty, maxDirty);
        std::memcpy (p0, c.x0, sizeof p0); std::memcpy (p1, c.x1, sizeof p1);
        return nd;
    }

    uint32_t diff (const Cv& c, uint32_t* px, int stride, e16_rect* dirty, uint32_t maxDirty)
    {
        uint32_t map[TR] {};
        for (int y = 0; y < H; ++y)
        {
            const int a = mini (p0[y], c.x0[y]), b = p1[y] > c.x1[y] ? p1[y] : c.x1[y];
            if (a >= b) continue;
            const uint32_t* s = work + y * W; uint32_t* d = px + y * stride;
            for (int t = a / TW; t * TW < b; ++t)
            {
                const int x = t * TW, w = mini (TW, W - x);
                if (std::memcmp (s + x, d + x, (size_t) w * 4) == 0) continue;
                std::memcpy (d + x, s + x, (size_t) w * 4);
                map[y / TH] |= 1u << t;
            }
        }
        // the changed tiles as rectangles: runs along a row, joined with the same run in the row above
        struct R { int x0, y0, x1, y1; } r[TR * (TC / 2 + 1)];
        int n = 0;
        for (int j = 0; j < TR; ++j)
            for (int t = 0; t < TC; ++t)
            {
                if (! (map[j] >> t & 1)) continue;
                int e = t; while (e < TC && (map[j] >> e & 1)) ++e;
                int k = 0;
                for (; k < n; ++k) if (r[k].x0 == t && r[k].x1 == e && r[k].y1 == j) { r[k].y1 = j + 1; break; }
                if (k == n) r[n++] = { t, j, e, j + 1 };
                t = e;
            }
        const auto join = [&r, &n] (int i, int j)
        {
            r[i] = { mini (r[i].x0, r[j].x0), mini (r[i].y0, r[j].y0), r[i].x1 > r[j].x1 ? r[i].x1 : r[j].x1, r[i].y1 > r[j].y1 ? r[i].y1 : r[j].y1 };
            for (--n; j < n; ++j) r[j] = r[j + 1];
        };
        const auto grows = [&r] (int i, int j)
        {
            const int w = (r[i].x1 > r[j].x1 ? r[i].x1 : r[j].x1) - mini (r[i].x0, r[j].x0), h = (r[i].y1 > r[j].y1 ? r[i].y1 : r[j].y1) - mini (r[i].y0, r[j].y0);
            return w * h - (r[i].x1 - r[i].x0) * (r[i].y1 - r[i].y0) - (r[j].x1 - r[j].x0) * (r[j].y1 - r[j].y0);
        };
        while (n > 20)                                                   // very many: first only neighbours in the list
        {
            int bi = 0, best = 1 << 30;
            for (int i = 0; i + 1 < n; ++i) { const int g = grows (i, i + 1); if (g < best) { best = g; bi = i; } }
            join (bi, bi + 1);
        }
        const int most = (int) (maxDirty < MOST ? maxDirty : MOST);            // few rectangles: each is a draw of its own
        while (n > most && n > 1)
        {
            int bi = 0, bj = 1, best = 1 << 30;                          // the two that grow least together
            for (int i = 0; i < n; ++i) for (int j = i + 1; j < n; ++j)
            {
                const int g = grows (i, j);
                if (g < best) { best = g; bi = i; bj = j; }
            }
            join (bi, bj);
        }
        for (int i = 0; i < n; ++i)
        {
            const int x = r[i].x0 * TW, y = r[i].y0 * TH;
            dirty[i] = { (int16_t) x, (int16_t) y, (uint16_t) (mini (W, r[i].x1 * TW) - x), (uint16_t) (mini (H, r[i].y1 * TH) - y) };
        }
        return (uint32_t) n;
    }

    // the model's name (lit for a moment after a change; a tap on it opens the list) and the held step: the host writes them
    // over the picture in the app's own font
    int captions (e16_caption* c, int most) const
    {
        int n = 0;
        if (n < most) { std::snprintf (c[n].text, sizeof c[n].text, "%s", name (shownModel)); c[n].place = 0; c[n].lit = nameLit; c[n].list_param = id.model; ++n; }
        if (shownStep >= 0 && n < most) { std::snprintf (c[n].text, sizeof c[n].text, "STEP %d", shownStep + 1); c[n].place = 1; c[n].lit = 1; c[n].list_param = -1; ++n; }
        return n;
    }

    void turnParam (int i, float d) const { if (host->ui_turn_param) host->ui_turn_param (host->host_ctx, (uint32_t) i, d); }
    void openModels() const { if (host->open_list) host->open_list (host->host_ctx, (uint32_t) id.model); }
    bool touch (int phase, int x, int y)
    {
        if (phase == 0) { down = true; moved = false; dx = x; dy = y; }
        else if (phase == 1 && down)
        {
            if (! moved && abs (x - dx) + abs (y - dy) < 4) return true;
            moved = true;
            // sideways = TIMBRE, up and down = MORPH (the picture's width is 1.6 x TIMBRE, as in the design)
            if (x != dx) turnParam (id.timbre, (float) (x - dx) * (1.6f / W));
            if (y != dy) turnParam (id.morph, (float) (dy - y) * (2.4f / W));
            dx = x; dy = y; turnMs = lastMs; turned = true;
        }
        else if (phase == 2) down = false;
        return true;
    }
};

PScreen* pscreen_create (const Shown* in, const e16_host* host, const PScreenIds& id)
{
    tables();
    void* m = std::calloc (1, sizeof (PScreen));
    if (m == nullptr) return nullptr;
    auto* s = new (m) PScreen;
    s->in = in; s->host = host; s->id = id;
    return s;
}
void pscreen_destroy (PScreen* s) { std::free (s); }
void pscreen_state (PScreen* s, const e16_screen_state* st)
{
    s->level = st->level; s->step = st->step; s->turning = st->turning;
    s->haveHeld = st->values != nullptr && st->step >= 0;
    if (s->haveHeld) for (uint32_t i = 0; i < st->value_count && i < 32; ++i) s->held[i] = st->values[i];
}
uint32_t pscreen_render (PScreen* s, uint32_t* px, int stride, uint32_t now_ms, bool full, e16_rect* d, uint32_t max) { return s->render (px, stride, now_ms, full, d, max); }
bool pscreen_touch (PScreen* s, int phase, int x, int y) { return s->touch (phase, x, y); }
bool pscreen_turn (PScreen* s, int delta) { s->turnParam (s->id.model, (float) (delta > 0 ? 1 : -1)); return true; }
int pscreen_captions (PScreen* s, e16_caption* c, int most) { return s->captions (c, most); }
bool pscreen_push (PScreen* s) { s->openModels(); return true; }
