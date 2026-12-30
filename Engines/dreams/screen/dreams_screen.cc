// SPDX-License-Identifier: GPL-3.0-only
// DREAMS screen: the Mutable Dreams CLAP port's six-window screen (upstream/screen/md_windows.inc, Kid Bunka's scenes in
// md_scene.c), for EMBER16's DREAMS instrument. The drawing is the CLAP's, line for line where it can be; what changed:
//  * one screen per instrument (the CLAP's file statics are this class's members; the pixel layers are allocated when
//    the screen opens and freed when it closes: a closed screen costs nothing);
//  * the firmware's state comes through DScreenHost (a snapshot the audio thread publishes; nothing here locks or waits);
//  * the TRACK page becomes the PART plate: tap a window = select its part, the selected one again = its plate (model,
//    Tone, strike; the other windows dimmed), again = off. The selected part is what the pads play
//    (SCALE, MIDI IN, Push, new steps; user 2026-12-21); until one is picked that is the track's CHANNEL;
//  * the strip shows EMBER16's generated page (the dock's knobs), a tap suggests the next page;
//  * the play button: the SP-16's own PLAY runs DREAMS (the transport), a tap shows the hint, as the CLAP on EMBER16.
#include "dreams_screen.h"
extern "C" {
#include "md_scene.h"
}
#include "dreams_text.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>

namespace {
constexpr int SW = 780, SH = 285, CAP_H = 18, STRIP_Y = 261, RIB_H = 22, ART_Y0 = 9, ART_Y1 = 130;
constexpr float CR_SIZE = 23.0f;
constexpr uint32_t ANIM_MS = 50u, CHOOSE_IDLE_MS = 12000u, HINT_MS = 1500u;
constexpr int KX[6] = { 45, 184, 323, 462, 601, 740 };
constexpr int SEAM[5] = { 114, 253, 392, 531, 670 };
constexpr uint32_t TRACKC[6] = { 0xf3efe2, 0xf2d479, 0x9edcb6, 0x8cb8ee, 0xf2a7bd, 0xc4a6ee };
constexpr uint32_t PANEL = 0x0b0d11u, PANEL_LINE = 0x2a2e36u, PANEL_INK = 0xe9e4dau, PANEL_DIM = 0x8a8f98u, TAG_DIM = 0xa9aeb6u,
                   SEL_BG = 0x353b47u, SEL_INK = 0xffffffu, SEL_DIM = 0xa9aeb6u, RAIL_BG = 0x2a2e36u, CREAM = 0xfbf8eeu,
                   GOLDISH = 0xead9b0u, VEIL = 0x141c20u;
constexpr int LABEL_Y = 222, LABEL_TOP = 156, BTN = 42;
struct rect_t { int x0, y0, x1, y1; };
struct tmask_t { int font, w, h; char s[48]; uint8_t* m; };

uint32_t fnv (uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }
uint32_t fnv_s (uint32_t h, const char* s) { while (*s) h = fnv (h, (uint8_t) *s++); return fnv (h, 0); }
int win_x0 (int k) { return k ? SEAM[k - 1] + 2 : 0; }
int win_x1 (int k) { return k < 5 ? SEAM[k] - 2 : SW; }
inline uint32_t mix8c (uint32_t a, uint32_t b, uint32_t t)
{
    uint32_t it = 256u - t;
    return ((((a & 0xff00ffu) * it + (b & 0xff00ffu) * t + 0x800080u) >> 8) & 0xff00ffu) |
           ((((a & 0x00ff00u) * it + (b & 0x00ff00u) * t + 0x008000u) >> 8) & 0x00ff00u);
}
void upcase (char* d, const char* s, size_t n)
{
    size_t i;
    for (i = 0; s[i] && i + 1 < n; i++) d[i] = (char) (s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]);
    d[i] = 0;
}
int window_at (int x) { for (int k = 0; k < 6; k++) if (x < (k < 5 ? SEAM[k] : SW)) return k; return 5; }
}

struct DScreen
{
    const DScreenHost* H;
    uint32_t art_bg[SC_AW * SC_AH], art[SC_AW * SC_AH];
    uint32_t ovl[SW * SH];
    int8_t win_x[SW];
    tmask_t tcache[160] {};
    int tcache_next = 0;
    int page = 0, part = 0, plate = 0, full = 1;
    struct
    {
        int ready, mode, biome, models_sig;
        sc_scene_t scene;
        int kind[6], cx[6], cy[6];
        rect_t box[6];
        int q[6], muted[6];
        uint32_t ev[6], pulse_at[6];
        int qnow[6];
        int dim[6]; uint32_t dim_sig;
        int ch_open, ch_fam, ch_first, ch_hi, ch_prev_page, ch_pend;
        uint32_t ch_at;
        int ch_key;
        uint32_t cap_sig[6], strip_sig, label_sig, plate_sig;
        rect_t plate;
        rect_t btn;
        uint32_t hint_until;
        rect_t dmg[40];
        int nd;
        uint32_t now, anim_at;
    } U {};

    // ---- the host's catalogue, under the CLAP's names -------------------------------------------------------------
    int mc_family_count() const { return H->family_count (H->ctx); }
    const char* mc_family_name (int f) const { return H->family_name (H->ctx, f); }
    int mc_family_size (int f) const { return H->family_size (H->ctx, f); }
    int mc_family_biome (int f, int pos) const { return H->family_biome (H->ctx, f, pos); }
    const char* mc_biome_name (int id) const { return H->biome_name (H->ctx, id); }
    int mc_biome_info (int id, int* bpm, uint32_t* seed, int models[6]) const { return H->biome_info (H->ctx, id, bpm, seed, models); }
    struct View : DView { int family, pos, track; };
    void mc_view (View* v) const
    {
        DView d {};
        H->view (H->ctx, &d);
        static_cast<DView&> (*v) = d;
        v->family = H->family_of (H->ctx, d.biome);
        v->pos = H->pos_in (H->ctx, d.biome);
        v->track = H->play_part ? H->play_part (H->ctx, -2) : part;           // what the pads play is what is lit
    }
    void redraw() const { if (H->request_redraw) H->request_redraw (H->ctx); }

    // ---- small helpers --------------------------------------------------------------------------------------------
    void damage (int x0, int y0, int x1, int y1)
    {
        if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > SW) x1 = SW; if (y1 > SH) y1 = SH;
        if (x0 >= x1 || y0 >= y1) return;
        if (U.nd < (int) (sizeof U.dmg / sizeof U.dmg[0])) { U.dmg[U.nd] = { x0, y0, x1, y1 }; U.nd++; }
        else
        {
            rect_t* r = &U.dmg[U.nd - 1];
            if (x0 < r->x0) r->x0 = x0; if (y0 < r->y0) r->y0 = y0; if (x1 > r->x1) r->x1 = x1; if (y1 > r->y1) r->y1 = y1;
        }
    }
    const tmask_t* tmask (int font, const char* str)
    {
        for (auto& t : tcache) if (t.m && t.font == font && ! std::strcmp (t.s, str)) return &t;
        tmask_t* t = &tcache[tcache_next];
        tcache_next = (tcache_next + 1) % (int) (sizeof tcache / sizeof tcache[0]);
        std::free (t->m); t->m = nullptr;
        static uint8_t tmp[300 * 24];
        int w = 0, h = 0;
        std::memset (tmp, 0, sizeof tmp);
        dtext_mask (font, str, tmp, 300, &w, &h);
        t->font = font;
        std::snprintf (t->s, sizeof t->s, "%s", str);
        t->w = w; t->h = h;
        t->m = (uint8_t*) std::malloc ((size_t) (t->w * t->h + 1));
        if (! t->m) { t->w = t->h = 0; return t; }
        std::memcpy (t->m, tmp, (size_t) (t->w * t->h));
        return t;
    }
    int text_w (int font, const char* s) { const tmask_t* t = tmask (font, s); return t->w > 4 ? t->w - 4 : 0; }

    // ---- the overlay ----------------------------------------------------------------------------------------------
    inline void ovl_put (int x, int y, uint32_t c, uint32_t a)
    {
        if ((unsigned) x >= SW || (unsigned) y >= SH || ! a) return;
        uint32_t* d = &ovl[y * SW + x];
        uint32_t da = *d >> 24;
        if (a >= 255 || ! da) { *d = a << 24 | (c & 0xffffffu); return; }
        if (da == 255) { *d = 0xff000000u | mix8c (*d, c, a + (a >> 7)); return; }
        uint32_t oa = a + da * (255u - a) / 255u, k = da * (255u - a) / 255u, o = 0;
        for (int i = 0; i < 24; i += 8) o |= (((c >> i & 255u) * a + (*d >> i & 255u) * k) / oa) << i;
        *d = oa << 24 | o;
    }
    void ovl_clear (int x0, int y0, int x1, int y1)
    {
        if (x0 < 0) x0 = 0; if (x1 > SW) x1 = SW;
        for (int y = y0 < 0 ? 0 : y0; y < y1 && y < SH; y++) if (x1 > x0) std::memset (&ovl[y * SW + x0], 0, (size_t) (x1 - x0) * 4u);
    }
    void ovl_fill (int x0, int y0, int x1, int y1, uint32_t c, uint32_t a)
    {
        for (int y = y0 < 0 ? 0 : y0; y < y1 && y < SH; y++)
            for (int x = x0 < 0 ? 0 : x0; x < x1 && x < SW; x++) ovl_put (x, y, c, a);
    }
    int ovl_text (int x, int y, int font, const char* s, uint32_t c, uint32_t a, int shadow)
    {
        const tmask_t* t = tmask (font, s);
        if (shadow)
            for (int j = 0; j < t->h; j++)
                for (int i = 0; i < t->w; i++)
                    if (t->m[j * t->w + i]) ovl_put (x - 2 + i + 1, y + j + 1, 0x000000u, t->m[j * t->w + i] * 150u / 255u);
        for (int j = 0; j < t->h; j++)
            for (int i = 0; i < t->w; i++)
                if (t->m[j * t->w + i]) ovl_put (x - 2 + i, y + j, c, t->m[j * t->w + i] * a / 255u);
        return t->w - 4;
    }
    void ovl_disc (int cx, int cy, int r, uint32_t c, uint32_t a, int ring)
    {
        for (int y = -r - 1; y <= r + 1; y++)
            for (int x = -r - 1; x <= r + 1; x++)
            {
                float d = sqrtf ((float) (x * x + y * y)) - (float) r;
                float cov = d < -0.5f ? 1.0f : d > 0.5f ? 0.0f : 0.5f - d;
                if (ring)
                {
                    float inner = sqrtf ((float) (x * x + y * y)) - (float) (r - 1.5f);
                    float ci = inner < -0.5f ? 1.0f : inner > 0.5f ? 0.0f : 0.5f - inner;
                    cov -= ci;
                }
                if (cov > 0) ovl_put (cx + x, cy + y, c, (uint32_t) (cov * (float) a));
            }
    }
    // ---- composing ------------------------------------------------------------------------------------------------
    void compose (uint32_t* px, int w, int h, int stride, int x0, int y0, int x1, int y1)
    {
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        for (int y = y0; y < y1; y++)
        {
            const uint32_t *ar = art + (y >> 1) * SC_AW, *ov = ovl + y * SW;
            uint32_t* o = px + y * stride;
            uint32_t c = 0;
            int ax = -1;
            for (int x = x0; x < x1; x++)
            {
                uint32_t v = ov[x], a = v >> 24;
                if (a == 255) { o[x] = v; continue; }
                if ((x >> 1) != ax)
                {
                    int wn = win_x[x];
                    ax = x >> 1;
                    c = ar[ax];
                    if (wn >= 0 && U.dim[wn]) c = mix8c (c, VEIL, (uint32_t) U.dim[wn]);
                }
                o[x] = 0xff000000u | (a ? mix8c (c, v, a + (a >> 7)) : c);
            }
        }
    }
    // ---- the scene and its creatures ------------------------------------------------------------------------------
    int fam_of (int f) { int k = sc_family_by_name (mc_family_name (f)); return k >= 0 ? k : (f >= 0 && f < SC_FAMILIES ? f : 0); }
    void canvas_win (sc_canvas_t* c, uint32_t* px, int k)
    {
        c->px = px; c->w = SC_AW; c->h = SC_AH;
        c->cx0 = win_x0 (k) / 2; c->cx1 = (win_x1 (k) + 1) / 2;
        c->cy0 = ART_Y0; c->cy1 = ART_Y1;
    }
    void creature_redraw (int k, int q, int muted)
    {
        sc_canvas_t c;
        rect_t o = U.box[k];
        float on = muted ? 0.0f : (float) q / 2.0f;
        uint32_t tc = muted ? sc_mix (TRACKC[k], U.scene.ink, 0.6f) : TRACKC[k];
        for (int y = o.y0; y < o.y1; y++) std::memcpy (&art[y * SC_AW + o.x0], &art_bg[y * SC_AW + o.x0], (size_t) (o.x1 - o.x0) * 4u);
        canvas_win (&c, art, k);
        sc_box_reset (&c);
        sc_creature (&c, &U.scene, U.kind[k], U.cx[k], U.cy[k], tc, on, CR_SIZE, k);
        U.box[k] = { c.bx0, c.by0, c.bx1, c.by1 };
        if (U.box[k].x0 >= U.box[k].x1) U.box[k] = { 0, 0, 0, 0 };
        U.q[k] = q; U.muted[k] = muted;
        if (o.x0 < o.x1) damage (o.x0 * 2, o.y0 * 2, o.x1 * 2, o.y1 * 2);
        if (U.box[k].x0 < U.box[k].x1) damage (U.box[k].x0 * 2, U.box[k].y0 * 2, U.box[k].x1 * 2, U.box[k].y1 * 2);
    }
    static int models_sig (const View* v) { int s = 0; for (int i = 0; i < 6; i++) s = s * 31 + v->model[i]; return s; }
    void place_creatures (const View* v)
    {
        uint32_t used = 0;
        for (int k = 0; k < 6; k++)
        {
            U.kind[k] = sc_creature_kind (&U.scene, k, v->model[k], used);
            used |= 1u << U.kind[k];
            U.cx[k] = KX[k] / 2;
            sc_creature_place (&U.scene, k, U.kind[k], U.cx[k], &U.cy[k]);
        }
        U.models_sig = models_sig (v);
    }
    void creatures_new (const View* v)
    {
        for (int k = 0; k < 6; k++)
        {
            rect_t o = U.box[k];
            for (int y = o.y0; y < o.y1; y++) std::memcpy (&art[y * SC_AW + o.x0], &art_bg[y * SC_AW + o.x0], (size_t) (o.x1 - o.x0) * 4u);
            if (o.x0 < o.x1) damage (o.x0 * 2, o.y0 * 2, o.x1 * 2, o.y1 * 2);
            U.box[k] = { 0, 0, 0, 0 };
        }
        place_creatures (v);
        for (int k = 0; k < 6; k++) creature_redraw (k, U.qnow[k], v->mute[k]);
    }
    void paint_live (const View* v)
    {
        int bpm, models[6];
        uint32_t seed = 0;
        sc_canvas_t c = { art_bg, SC_AW, SC_AH, 0, 0, SC_AW, SC_AH, 0, 0, 0, 0 };
        if (! mc_biome_info (v->biome, &bpm, &seed, models)) seed = (uint32_t) v->biome;
        sc_scene_make (&U.scene, fam_of (v->family), v->biome, v->pos < 0 ? 0 : v->pos, seed);
        sc_paint (&c, &U.scene, 0, SC_AW);
        std::memcpy (art, art_bg, sizeof art);
        place_creatures (v);
        for (int k = 0; k < 6; k++) { U.box[k] = { 0, 0, 0, 0 }; creature_redraw (k, U.qnow[k], v->mute[k]); }
        U.biome = v->biome;
    }
    void paint_chooser_win (int k)
    {
        int n = mc_family_size (U.ch_fam), sf = fam_of (U.ch_fam), y;
        int pos = U.ch_first + k, id = mc_family_biome (U.ch_fam, pos), bpm, models[6];
        uint32_t seed = 0;
        sc_scene_t sc;
        sc_canvas_t c = { art_bg, SC_AW, SC_AH, 0, 0, SC_AW, SC_AH, 0, 0, 0, 0 };
        if (pos >= n || id < 0)
        {
            sc_scene_make (&sc, sf, 0, 0, 0);
            for (y = 0; y < SC_AH; y++)
                for (int x = win_x0 (k) / 2; x < (win_x1 (k) + 1) / 2 && x < SC_AW; x++)
                    art_bg[y * SC_AW + x] = sc_tone (&sc, sc_mix (sc.ink, sc.hills[2], 0.25f));
        }
        else
        {
            if (! mc_biome_info (id, &bpm, &seed, models)) { seed = (uint32_t) id; std::memset (models, 0, sizeof models); }
            sc_scene_make (&sc, sf, id, pos, seed);
            sc_paint (&c, &sc, win_x0 (k) / 2, (win_x1 (k) + 1) / 2);
            int kind = sc_creature_kind (&sc, k, models[k], 0);
            sc_canvas_t cc;
            sc_creature_place (&sc, k, kind, KX[k] / 2, &y);
            canvas_win (&cc, art_bg, k);
            cc.cy0 = (RIB_H + 34) / 2;
            sc_creature (&cc, &sc, kind, KX[k] / 2, y, TRACKC[k], 0.0f, CR_SIZE, k);
        }
        for (y = 0; y < SC_AH; y++)
        {
            int x0 = win_x0 (k) / 2, x1 = (win_x1 (k) + 1) / 2;
            if (x1 > SC_AW) x1 = SC_AW;
            std::memcpy (&art[y * SC_AW + x0], &art_bg[y * SC_AW + x0], (size_t) (x1 - x0) * 4u);
        }
    }
    // ---- the overlay's parts --------------------------------------------------------------------------------------
    void draw_rails (int chooser)
    {
        int y0 = chooser ? RIB_H : CAP_H;
        for (int k = 0; k < 5; k++) { ovl_fill (SEAM[k] - 2, y0, SEAM[k] + 2, STRIP_Y, PANEL, 255); ovl_fill (SEAM[k] - 2, y0, SEAM[k] - 1, STRIP_Y, PANEL_LINE, 255); }
    }
    void draw_cap (int k, const View* v)
    {
        int x0 = k ? SEAM[k - 1] - 2 : 0, x1 = k < 5 ? SEAM[k] - 2 : SW, sel = v->track == k, cx = win_x0 (k) + 12;
        uint32_t bg = sel ? SEL_BG : PANEL, ink = sel ? SEL_INK : PANEL_INK, tc = TRACKC[k];
        char t[40];
        ovl_fill (x0, 0, x1, CAP_H, bg, 255);
        if (k) ovl_fill (x0, 0, x0 + 4, CAP_H, PANEL, 255);
        ovl_fill (x0, CAP_H - 1, x1, CAP_H, PANEL_LINE, 255);
        if (v->mute[k]) ovl_disc (cx, 9, 4, sel ? SEL_DIM : PANEL_DIM, 255, 1);
        else { ovl_disc (cx, 9, 4, U.qnow[k] > 0 ? tc : sc_mix (tc, bg, 0.55f), 255, 0); ovl_disc (cx, 9, 4, PANEL_INK, 90, 1); }
        std::snprintf (t, sizeof t, "%d  %s", k + 1, H->model_short (H->ctx, v->model[k]));
        ovl_text (cx + 10, 2, 0, t, v->mute[k] ? (sel ? SEL_DIM : PANEL_DIM) : ink, 255, 0);
        if (v->mute[k]) ovl_text (win_x1 (k) - 6 - text_w (0, "MUTE"), 2, 0, "MUTE", sel ? SEL_DIM : PANEL_DIM, 255, 0);
    }
    uint32_t cap_sig (int k, const View* v)
    {
        return fnv (fnv (fnv (fnv (fnv (2166136261u, (uint32_t) v->model[k]), (uint32_t) (v->track == k)), (uint32_t) v->mute[k]),
                         (uint32_t) (U.qnow[k] > 0)), (uint32_t) U.mode);
    }
    uint32_t strip_sig (const View* v)
    {
        uint32_t h = fnv (2166136261u, (uint32_t) page);
        for (int k = 0; k < 6; k++)
        {
            char lab[48]; float norm = 0; int pt = -1;
            const int ok = H->page_knob (H->ctx, page, k, lab, sizeof lab, &norm, &pt);
            h = fnv (fnv (fnv_s (h, ok ? lab : ""), (uint32_t) (norm * 1000.0f)), (uint32_t) pt);
        }
        return fnv (h, (uint32_t) v->track);
    }
    void draw_strip()
    {
        ovl_fill (0, STRIP_Y, SW, SH, PANEL, 255);
        ovl_fill (0, STRIP_Y, SW, STRIP_Y + 1, PANEL_LINE, 255);
        for (int k = 0; k < 6; k++)
        {
            char lab[48]; float norm = 0; int t = -1;
            if (! H->page_knob (H->ctx, page, k, lab, sizeof lab, &norm, &t) || ! lab[0]) continue;
            int w = text_w (0, lab);
            ovl_text (KX[k] - w / 2, STRIP_Y + 2, 0, lab, PANEL_INK, 255, 0);
            uint32_t col = t >= 0 ? sc_mix (TRACKC[t], PANEL_INK, 0.35f) : sc_mix (PANEL_INK, PANEL, 0.35f);
            ovl_fill (KX[k] - 34, STRIP_Y + 18, KX[k] + 34, STRIP_Y + 20, RAIL_BG, 255);
            int px = KX[k] - 34 + (int) (68.0f * (norm < 0 ? 0 : norm > 1 ? 1 : norm));
            ovl_fill (KX[k] - 34, STRIP_Y + 18, px, STRIP_Y + 20, col, 255);
            ovl_disc (px, STRIP_Y + 19, 3, PANEL_INK, 255, 0);
        }
    }
    int hint_on() const { return U.hint_until && (int32_t) (U.now - U.hint_until) < 0; }
    uint32_t label_sig (const View* v)
    {
        return fnv (fnv (fnv (fnv (fnv (fnv (2166136261u, (uint32_t) v->biome), (uint32_t) v->bpm), (uint32_t) v->freeze), (uint32_t) v->fill),
                         (uint32_t) v->playing), (uint32_t) hint_on());
    }
    void wrap2 (const char* s, char a[48], char b[48], int font, int maxw)
    {
        char up[96];
        int cut = -1;
        upcase (up, s, sizeof up);
        std::snprintf (a, 48, "%s", up);
        b[0] = 0;
        if (text_w (font, a) <= maxw) return;
        for (int i = 0; up[i]; i++)
            if (up[i] == ' ') { char t[96]; std::snprintf (t, sizeof t, "%.*s", i, up); if (text_w (font, t) <= maxw) cut = i; }
        if (cut < 0) return;
        std::snprintf (a, 48, "%.*s", cut, up);
        std::snprintf (b, 48, "%s", up + cut + 1);
    }
    void draw_play (const View* v, int bottom)
    {
        int x0 = 4, x1 = 4 + BTN, y1 = bottom, y0 = bottom - BTN, cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
        U.btn = { x0, y0, x1, y1 };
        ovl_fill (x0 + 1, y0, x1 - 1, y1, PANEL, 205);
        ovl_fill (x0, y0 + 1, x0 + 1, y1 - 1, PANEL, 205);
        ovl_fill (x1 - 1, y0 + 1, x1, y1 - 1, PANEL, 205);
        ovl_fill (x0 + 1, y0, x1 - 1, y0 + 1, PANEL_LINE, 255);
        ovl_fill (x0 + 1, y1 - 1, x1 - 1, y1, PANEL_LINE, 255);
        ovl_fill (x0, y0 + 1, x0 + 1, y1 - 1, PANEL_LINE, 255);
        ovl_fill (x1 - 1, y0 + 1, x1, y1 - 1, PANEL_LINE, 255);
        if (v->playing) ovl_fill (cx - 7, cy - 7, cx + 7, cy + 7, PANEL_INK, 235);
        else
        {
            float tx0 = (float) cx - 6.5f, tx1 = (float) cx + 9.0f, h = 9.0f;
            for (int y = cy - 10; y <= cy + 10; y++)
                for (int x = cx - 8; x <= cx + 10; x++)
                {
                    int n = 0;
                    for (int sy = 0; sy < 4; sy++)
                        for (int sx = 0; sx < 4; sx++)
                        {
                            float px = (float) x + (sx + 0.5f) / 4.0f, py = (float) y + (sy + 0.5f) / 4.0f - (float) cy;
                            float half = h * (tx1 - px) / (tx1 - tx0);
                            n += px >= tx0 && px <= tx1 && py >= -half && py <= half;
                        }
                    if (n) ovl_put (x, y, PANEL_INK, (uint32_t) (235 * n / 16));
                }
        }
        ovl_disc (x1 - 7, y0 + 7, 2, PANEL_DIM, 220, 0);          // (the transport is the SP-16's)
        if (hint_on())
        {
            int w = text_w (1, "SP-16"), w2 = text_w (1, "PLAY");
            if (w2 > w) w = w2;
            ovl_fill (x1 + 4, cy - 17, x1 + 4 + w + 10 < SEAM[0] - 3 ? x1 + 4 + w + 10 : SEAM[0] - 3, cy + 17, PANEL, 235);
            ovl_text (x1 + 9, cy - 15, 1, "SP-16", PANEL_INK, 255, 0);
            ovl_text (x1 + 9, cy + 1, 1, "PLAY", PANEL_INK, 255, 0);
        }
    }
    void draw_label (const View* v)
    {
        char a[48], b[48], t[64];
        int y = LABEL_Y, w;
        ovl_clear (0, LABEL_TOP, SEAM[0] - 2, STRIP_Y);
        wrap2 (mc_biome_name (v->biome), a, b, 1, SEAM[0] - 14);
        if (b[0]) y -= 14;
        // (the tempo DREAMS plays at: EMBER16's; none before the first piece tells it)
        std::snprintf (t, sizeof t, "%s%s%s", v->bpm > 0 ? (std::to_string (v->bpm) + " BPM").c_str() : "", v->freeze ? "  FREEZE" : "", v->fill & 1 ? "  FILL" : v->fill & 2 ? "  FILL>" : "");
        w = text_w (1, a);
        if (b[0] && text_w (1, b) > w) w = text_w (1, b);
        if (text_w (0, t) > w) w = text_w (0, t);
        ovl_fill (4, y - 2, 4 + w + 9 < SEAM[0] - 4 ? 4 + w + 9 : SEAM[0] - 4, STRIP_Y - 4, PANEL, 200);
        ovl_text (8, y, 1, a, PANEL_INK, 255, 0);
        if (b[0]) ovl_text (8, y + 14, 1, b, PANEL_INK, 255, 0);
        ovl_text (8, LABEL_Y + 16, 0, t, TAG_DIM, 255, 0);
        draw_play (v, y - 6);
    }
    uint32_t plate_sig (const View* v)
    {
        int t = v->track;
        if (! plate || U.mode) return 0;
        return fnv (fnv (fnv_s (fnv (2166136261u, (uint32_t) t), v->tone[t] >= 0 ? H->tone_name (H->ctx, v->tone[t]) : "biome"), (uint32_t) v->model[t]), (uint32_t) v->biome) | 1u;
    }
    void draw_plate (const View* v)
    {
        int t = v->track, x0 = win_x0 (t) + 6, x1 = win_x1 (t) - 6, y0 = CAP_H + 5, y1 = CAP_H + 51, prev = -1;
        char up[64];
        uint32_t col = sc_mix (TRACKC[t], PANEL_INK, 0.45f);
        U.plate = { x0, y0, x1, y1 };
        ovl_fill (x0, y0, x1, y1, PANEL, 238);
        ovl_fill (x0, y0, x1, y0 + 1, PANEL_LINE, 255);
        ovl_fill (x0, y1 - 1, x1, y1, PANEL_LINE, 255);
        upcase (up, H->model_name (H->ctx, v->model[t]), sizeof up);
        ovl_text (x0 + 6, y0 + 2, 0, up, PANEL_INK, 255, 0);
        ovl_text (x0 + 6, y0 + 15, 1, v->tone[t] >= 0 ? H->tone_name (H->ctx, v->tone[t]) : "the Biome's voice", TAG_DIM, 255, 0);
        const float hh = (float) v->harm[t], sh = (float) v->shape[t];   // the strike: HARMONICS its ring, SHAPE its length
        for (int k = 0; k < x1 - x0 - 12; k++)
        {
            float u = (float) k / (float) (x1 - x0 - 12);
            int y = y1 - 8 - (int) (6.0f * expf (-u * (5.5f - sh / 30.0f)) * sinf (u * (12.0f + hh / 3.0f)));
            if (prev >= 0) { int a = prev < y ? prev : y, b = prev < y ? y : prev; for (int yy = a; yy <= b; yy++) ovl_put (x0 + 6 + k, yy, col, 255); }
            prev = y;
        }
    }
    void draw_chooser_ovl (const View* v)
    {
        int n = mc_family_size (U.ch_fam), nf = mc_family_count(), pages = (n + 5) / 6;
        char t[80];
        ovl_fill (0, 0, SW, RIB_H, PANEL, 255);
        ovl_fill (0, RIB_H - 1, SW, RIB_H, PANEL_LINE, 255);
        std::snprintf (t, sizeof t, "<  %s", U.ch_first > 0 ? "BACK" : mc_family_name ((U.ch_fam + nf - 1) % nf));
        ovl_text (10, 4, 0, t, PANEL_INK, 255, 0);
        std::snprintf (t, sizeof t, "%s  >", U.ch_first + 6 < n ? "MORE" : mc_family_name ((U.ch_fam + 1) % nf));
        ovl_text (SW - 10 - text_w (0, t), 4, 0, t, PANEL_INK, 255, 0);
        ovl_fill (SEAM[0] - 2, 0, SEAM[0] - 1, RIB_H, PANEL_LINE, 255);
        ovl_fill (SEAM[4] + 1, 0, SEAM[4] + 2, RIB_H, PANEL_LINE, 255);
        if (pages > 1) std::snprintf (t, sizeof t, "%s  %d/%d", mc_family_name (U.ch_fam), U.ch_first / 6 + 1, pages);
        else std::snprintf (t, sizeof t, "%s", mc_family_name (U.ch_fam));
        ovl_text (SEAM[0] + 10, 4, 0, t, PANEL_INK, 255, 0);
        for (int k = 0; k < nf; k++)
        {
            int x = SEAM[4] - 10 - (nf - 1 - k) * 12;
            sc_scene_t sc;
            sc_scene_make (&sc, fam_of (k), 0, 0, 0);
            if (k == U.ch_fam) ovl_disc (x, 11, 5, PANEL_INK, 255, 1);
            ovl_disc (x, 11, k == U.ch_fam ? 3 : 2, sc_tone (&sc, sc.sky[2]), 255, 0);
            if (k == v->family && k != U.ch_fam) ovl_disc (x, 11, 4, PANEL_DIM, 255, 1);
        }
        draw_rails (1);
        for (int k = 0; k < 6; k++)
        {
            int pos = U.ch_first + k, id = mc_family_biome (U.ch_fam, pos), x0 = win_x0 (k) + 6, bpm, models[6], y = RIB_H + 6;
            uint32_t seed;
            char a[48], b[48];
            if (pos >= n || id < 0) continue;
            int mw = win_x1 (k) - win_x0 (k) - 14, f = 3;
            wrap2 (mc_biome_name (id), a, b, f, mw);
            if (text_w (f, a) > mw || text_w (f, b) > mw) { f = 1; wrap2 (mc_biome_name (id), a, b, f, mw); }
            while (std::strlen (b) > 1 && text_w (f, b) > mw) { size_t l = std::strlen (b); b[l - 1] = 0; if (l > 4) std::memcpy (b + l - 4, "..", 3); }
            ovl_text (x0, y, f, a, id == v->biome ? CREAM : 0xf4ecdfu, 255, 1);
            if (b[0]) ovl_text (x0, y + 16, f, b, id == v->biome ? CREAM : 0xf4ecdfu, 255, 1);
            if (mc_biome_info (id, &bpm, &seed, models))
            {
                std::snprintf (t, sizeof t, "%d / %d", pos + 1, n); (void) bpm;   // (no Biome tempo: DREAMS plays at EMBER16's)
                ovl_text (x0, y + (b[0] ? 33 : 17), 0, t, GOLDISH, id == v->biome ? 240 : 205, 1);
            }
            if (id == v->biome)
            {
                int fx0 = win_x0 (k), fx1 = win_x1 (k);
                ovl_fill (fx0, RIB_H, fx1, RIB_H + 2, 0xffffffu, 210);
                ovl_fill (fx0, STRIP_Y - 2, fx1, STRIP_Y, 0xffffffu, 210);
                ovl_fill (fx0, RIB_H, fx0 + 2, STRIP_Y, 0xffffffu, 210);
                ovl_fill (fx1 - 2, RIB_H, fx1, STRIP_Y, 0xffffffu, 210);
            }
            else if (pos == U.ch_hi)
            {
                ovl_fill (win_x0 (k) + 6, STRIP_Y - 22, win_x1 (k) - 6, STRIP_Y - 20, GOLDISH, 230);
                ovl_text (win_x0 (k) + 8, STRIP_Y - 18, 0, "PUSH = LOAD", GOLDISH, 230, 1);
            }
        }
    }
    // ---- the whole screen -----------------------------------------------------------------------------------------
    void ui_levels (const View* v, uint32_t now)
    {
        for (int k = 0; k < 6; k++)
        {
            if (v->events[k] != U.ev[k]) { U.ev[k] = v->events[k]; U.pulse_at[k] = now; }
            float env = 1.0f - (float) (now - U.pulse_at[k]) / 480.0f;
            if (now - U.pulse_at[k] > 480u) env = 0;
            U.qnow[k] = v->mute[k] ? 0 : env > 0.6f ? 2 : (env > 0 || v->peak[k] > 0.02f) ? 1 : 0;
        }
    }
    void dims (const View* v)
    {
        for (int k = 0; k < 6; k++)
            U.dim[k] = U.mode ? (U.ch_first + k == U.ch_hi || mc_family_biome (U.ch_fam, U.ch_first + k) == v->biome ? 0 : 60)
                              : (plate && k != v->track ? 120 : 0);
    }
    void build_all (const View* v)
    {
        std::memset (ovl, 0, sizeof ovl);
        if (U.mode)
        {
            if (U.ch_key != U.ch_fam * 1000 + U.ch_first) { U.ch_key = U.ch_fam * 1000 + U.ch_first; U.ch_pend = 0x3f; }
            draw_chooser_ovl (v);
        }
        else
        {
            if (U.biome != v->biome || U.ch_key >= 0) { U.ch_key = -1; paint_live (v); }
            else if (U.models_sig != models_sig (v)) creatures_new (v);
            draw_rails (0);
            for (int k = 0; k < 6; k++) { draw_cap (k, v); U.cap_sig[k] = cap_sig (k, v); }
            draw_label (v);
            U.label_sig = label_sig (v);
            U.plate_sig = plate_sig (v);
            if (U.plate_sig) draw_plate (v);
        }
        draw_strip();
        U.strip_sig = strip_sig (v);
        dims (v);
        U.dim_sig = 0;
        for (int k = 0; k < 6; k++) U.dim_sig = U.dim_sig * 131 + (uint32_t) U.dim[k];
    }
    void chooser_open (int open)
    {
        if (open == U.ch_open) { U.ch_at = U.now; return; }
        U.ch_open = open;
        U.ch_at = U.now;
        if (open)
        {
            View v; mc_view (&v);
            U.ch_fam = v.family;
            U.ch_hi = v.pos >= 0 ? v.pos : 0;
            U.ch_first = U.ch_hi / 6 * 6;
            U.ch_key = -2;
        }
    }
    void chooser_family (int f)
    {
        int nf = mc_family_count();
        f = (f % nf + nf) % nf;
        U.ch_fam = f; U.ch_first = U.ch_hi = 0; U.ch_at = U.now;
    }
    uint32_t chooser_key (const View* v)
    {
        uint32_t h = fnv (fnv (fnv (fnv (2166136261u, (uint32_t) U.ch_fam), (uint32_t) U.ch_first), (uint32_t) U.ch_hi), (uint32_t) v->biome);
        return fnv (fnv (h, (uint32_t) page), strip_sig (v));
    }
    void load (int id) { H->set_param (H->ctx, H->biome_param, (float) id); }

    uint32_t render (uint32_t* px, int w, int h, int stride, uint32_t now, bool force, DRect* d, uint32_t maxd)
    {
        View v;
        uint32_t sig;
        mc_view (&v);
        if (! v.valid) return 0;                                       // (no snapshot yet: nothing to draw)
        U.now = now;
        ui_levels (&v, U.now);
        if (U.ch_open && now - U.ch_at > CHOOSE_IDLE_MS) chooser_open (0);
        if (! U.ready)
        {
            for (int x = 0; x < SW; x++) { win_x[x] = -1; for (int k = 0; k < 6; k++) if (x >= win_x0 (k) && x < win_x1 (k)) win_x[x] = (int8_t) k; }
            U.biome = -1; U.ch_key = -2; U.ready = 1; force = true;
        }
        U.nd = 0;
        // (a glow fades over the half second after a note: while one does, the next frame is asked for, 20 a second at
        // most; a steady picture asks for nothing: the audio side asks when the parts' notes change)
        bool animating = false;
        for (int k = 0; k < 6; k++) animating |= U.pulse_at[k] && now - U.pulse_at[k] <= 520u;
        if (U.ch_open != U.mode) { U.mode = U.ch_open; force = true; }
        if (! U.mode && U.biome != v.biome) force = true;
        if (U.mode)
        {
            dims (&v);
            sig = chooser_key (&v);
            if (sig != U.label_sig || U.ch_key != U.ch_fam * 1000 + U.ch_first) force = true;
            U.label_sig = sig;
        }
        if (w < SW || h < SH) return 0;
        if (force || full)
        {
            build_all (&v);
            if (U.mode) U.label_sig = chooser_key (&v);
            compose (px, w, h, stride, 0, 0, w, h);
            full = 0;
            if (U.mode && U.ch_pend) redraw();
            if (animating) redraw();
            if (! maxd) return 0;
            d[0] = { 0, 0, (uint16_t) w, (uint16_t) h };
            return 1;
        }
        if (U.mode)
        {
            int k;
            for (k = 0; k < 6 && ! (U.ch_pend >> k & 1); k++) {}
            if (k >= 6 || ! maxd) return 0;
            U.ch_pend &= ~(1 << k);
            paint_chooser_win (k);
            compose (px, w, h, stride, win_x0 (k), RIB_H, win_x1 (k), STRIP_Y);
            if (U.ch_pend) redraw();
            d[0] = { (int16_t) win_x0 (k), (int16_t) RIB_H, (uint16_t) (win_x1 (k) - win_x0 (k)), (uint16_t) (STRIP_Y - RIB_H) };
            return 1;
        }
        // (the creatures' glows: 20 frames a second at most; everything else as soon as it changes)
        const bool glowNow = now - U.anim_at >= ANIM_MS || U.anim_at == 0;
        if (glowNow) U.anim_at = now ? now : 1;
        else if (animating) redraw();
        if (U.models_sig != models_sig (&v)) creatures_new (&v);
        dims (&v);
        sig = 0;
        for (int k = 0; k < 6; k++) sig = sig * 131 + (uint32_t) U.dim[k];
        if (sig != U.dim_sig) { U.dim_sig = sig; damage (0, CAP_H, SW, STRIP_Y); }
        for (int k = 0; k < 6; k++) if ((glowNow && U.qnow[k] != U.q[k]) || v.mute[k] != U.muted[k]) creature_redraw (k, U.qnow[k], v.mute[k]);
        for (int k = 0; k < 6; k++)
            if ((sig = cap_sig (k, &v)) != U.cap_sig[k])
            {
                int x0 = k ? SEAM[k - 1] - 2 : 0, x1 = k < 5 ? SEAM[k] - 2 : SW;
                U.cap_sig[k] = sig; draw_cap (k, &v); damage (x0, 0, x1, CAP_H);
            }
        if ((sig = strip_sig (&v)) != U.strip_sig) { U.strip_sig = sig; draw_strip(); damage (0, STRIP_Y, SW, SH); }
        if ((sig = label_sig (&v)) != U.label_sig) { U.label_sig = sig; draw_label (&v); damage (0, LABEL_TOP, SEAM[0], STRIP_Y); }
        if ((sig = plate_sig (&v)) != U.plate_sig)
        {
            if (U.plate_sig) { ovl_clear (U.plate.x0, U.plate.y0, U.plate.x1, U.plate.y1); damage (U.plate.x0, U.plate.y0, U.plate.x1, U.plate.y1); }
            U.plate_sig = sig;
            if (sig) { draw_plate (&v); damage (U.plate.x0, U.plate.y0, U.plate.x1, U.plate.y1); }
        }
        if (animating || hint_on()) redraw();
        if (! U.nd) return 0;
        if ((uint32_t) U.nd > maxd)
        {
            rect_t a = U.dmg[0];
            for (int k = 1; k < U.nd; k++)
            {
                if (U.dmg[k].x0 < a.x0) a.x0 = U.dmg[k].x0; if (U.dmg[k].y0 < a.y0) a.y0 = U.dmg[k].y0;
                if (U.dmg[k].x1 > a.x1) a.x1 = U.dmg[k].x1; if (U.dmg[k].y1 > a.y1) a.y1 = U.dmg[k].y1;
            }
            U.dmg[0] = a; U.nd = maxd ? 1 : 0;
        }
        for (int k = 0; k < U.nd; k++)
        {
            compose (px, w, h, stride, U.dmg[k].x0, U.dmg[k].y0, U.dmg[k].x1, U.dmg[k].y1);
            d[k] = { (int16_t) U.dmg[k].x0, (int16_t) U.dmg[k].y0, (uint16_t) (U.dmg[k].x1 - U.dmg[k].x0), (uint16_t) (U.dmg[k].y1 - U.dmg[k].y0) };
        }
        return (uint32_t) U.nd;
    }
    // ---- input ----------------------------------------------------------------------------------------------------
    bool touch (int phase, int x, int y, uint32_t now)
    {
        if (phase != 0) return phase == 2;
        View v; mc_view (&v);
        U.now = now;
        if (y >= STRIP_Y - 8)                                       // the strip: the next generated page
        {
            if (U.ch_open) chooser_open (0);
            const int n = H->page_count (H->ctx);
            if (n > 0 && H->suggest_page) H->suggest_page (H->ctx, (uint32_t) ((page + 1) % n));
            redraw();
            return true;
        }
        if (U.ch_open)
        {
            int n = mc_family_size (U.ch_fam);
            U.ch_at = U.now;
            if (y < RIB_H + 22)
            {
                if (x < SEAM[0])
                {
                    if (U.ch_first > 0) { U.ch_first -= 6; U.ch_hi = U.ch_first; }
                    else { chooser_family (U.ch_fam - 1); U.ch_first = U.ch_hi = (mc_family_size (U.ch_fam) - 1) / 6 * 6; }
                }
                else if (x >= SEAM[4])
                {
                    if (U.ch_first + 6 < n) { U.ch_first += 6; U.ch_hi = U.ch_first; }
                    else chooser_family (U.ch_fam + 1);
                }
                else
                {
                    int nf = mc_family_count(), f = nf - 1 - (SEAM[4] - 10 - x + 6) / 12;
                    if (f >= 0 && f < nf && x >= SEAM[4] - 10 - (nf - 1) * 12 - 6) chooser_family (f);
                }
                redraw();
                return true;
            }
            int k = window_at (x);
            if (U.ch_first + k < n)
            {
                int id = mc_family_biome (U.ch_fam, U.ch_first + k);
                if (id == v.biome) chooser_open (0);
                else { load (id); U.ch_hi = U.ch_first + k; }
            }
            redraw();
            return true;
        }
        if (U.btn.x1 > U.btn.x0 && x < U.btn.x1 + 6 && y >= U.btn.y0 - 4 && y < U.btn.y1 + 2)
        {
            U.hint_until = (U.now + HINT_MS) | 1u;                   // (the SP-16's PLAY runs the generator)
            redraw();
            return true;
        }
        if (x < SEAM[0] && y >= LABEL_Y - 20) { chooser_open (1); redraw(); return true; }
        int k = window_at (x);
        if (k == v.track) plate = ! plate;
        else { part = k; if (H->play_part) H->play_part (H->ctx, k); }
        redraw();
        return true;
    }
    bool turn (int delta, uint32_t now)
    {
        U.now = now;
        if (! U.ch_open) chooser_open (1);
        else
        {
            int n = mc_family_size (U.ch_fam);
            U.ch_hi += delta;
            if (U.ch_hi < 0) U.ch_hi = 0;
            if (U.ch_hi >= n) U.ch_hi = n - 1;
            U.ch_first = U.ch_hi / 6 * 6;
            U.ch_at = U.now;
        }
        redraw();
        return true;
    }
    bool push (uint32_t now)
    {
        U.now = now;
        if (! U.ch_open) { chooser_open (1); redraw(); return true; }
        View v; mc_view (&v);
        int id = mc_family_biome (U.ch_fam, U.ch_hi);
        if (id < 0 || id == v.biome) chooser_open (0);
        else { load (id); U.ch_at = U.now; }
        redraw();
        return true;
    }
};

DScreen* dscreen_create (const DScreenHost* host)
{
    void* m = std::calloc (1, sizeof (DScreen));
    if (m == nullptr) return nullptr;
    auto* s = new (m) DScreen();
    s->H = host;
    return s;
}
void dscreen_destroy (DScreen* s)
{
    if (s == nullptr) return;
    for (auto& t : s->tcache) std::free (t.m);
    s->~DScreen();
    std::free (s);
}
void dscreen_page (DScreen* s, int page) { if (s && page != s->page) { s->page = page; } }
uint32_t dscreen_render (DScreen* s, uint32_t* px, int w, int h, int stride, uint32_t now_ms, bool force, DRect* d, uint32_t maxd)
{
    return s ? s->render (px, w, h, stride, now_ms, force, d, maxd) : 0;
}
bool dscreen_touch (DScreen* s, int phase, int x, int y, uint32_t now_ms) { return s && s->touch (phase, x, y, now_ms); }
bool dscreen_turn (DScreen* s, int delta, uint32_t now_ms) { return s && s->turn (delta, now_ms); }
bool dscreen_push (DScreen* s, uint32_t now_ms) { return s && s->push (now_ms); }
