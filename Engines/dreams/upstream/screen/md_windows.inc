/* SPDX-License-Identifier: GPL-3.0-only */
/* mutable-dreams-clap: the six-window screen (direction C with direction A's creatures), included by md_clap.c.
 *
 *   One living scene per Biome, split into six windows by thin panel rails; window n sits over knob n and holds track
 *   n's creature. Top caps: the track's lamp and voice (tap a window = select its track; the selected one again = the
 *   TRACK page). Bottom strip: the knob page's six labels and values, each over its knob (tap = the next page).
 *   Biome choice: six Biomes of a family, one per window, each with its own sky / weather / season / landform; a family
 *   ribbon at the top (arrows step pages, then families; the dots jump), tap a window to load, the loaded one again or
 *   the Biome label to leave. The selector browses, its push loads. The Panel page (or Screen: Classic) shows the
 *   FM-1's own screen.
 *
 *   Layers: `art` 390 x 143 (the scene, 2 screen px each; the background painted once per Biome, the creatures
 *   redrawn alone as they glow), `ovl` 780 x 285 ARGB (rails, caps, strip, type), a per-window dim. A frame composes
 *   only the damaged rectangles. Nothing here takes the audio lock. */

#define SW 780
#define SH 285
#define CAP_H 18                               /* the top caps */
#define STRIP_Y 261                            /* the knob strip */
#define RIB_H 22                               /* the Biome chooser's family ribbon */
#define ART_Y0 9                               /* creatures: art rows ART_Y0 .. ART_Y1 (between the caps and the strip) */
#define ART_Y1 130
#define CR_SIZE 23.0f
#define ANIM_MS 50u                            /* the creatures move at 20 fps at most */
#define CHOOSE_IDLE_MS 12000u

static const int KX[6] = {45, 184, 323, 462, 601, 740};
static const int SEAM[5] = {114, 253, 392, 531, 670};
static const uint32_t TRACKC[6] = {0xf3efe2, 0xf2d479, 0x9edcb6, 0x8cb8ee, 0xf2a7bd, 0xc4a6ee};
/* the frame: a dark plate with light type (F_BG, F_INK, F_DIM), the same layout */
#define PANEL 0x0b0d11u                        /* caps, strip, rails, ribbon (opaque); the tag and plates translucent */
#define PANEL_LINE 0x2a2e36u
#define PANEL_INK 0xe9e4dau                    /* 15.6 : 1 on PANEL */
#define PANEL_DIM 0x8a8f98u                    /* 6.0 : 1 on PANEL */
#define TAG_DIM 0xa9aeb6u                      /* the tag's tempo line, the plate's Tone: 4.5 : 1 or more over any sky */
#define SEL_BG 0x353b47u                       /* the selected track's cap */
#define SEL_INK 0xffffffu
#define SEL_DIM 0xa9aeb6u
#define RAIL_BG 0x2a2e36u                      /* an empty value rail */
#define CREAM 0xfbf8eeu
#define GOLDISH 0xead9b0u
#define VEIL 0x141c20u

static uint32_t art_bg[SC_AW * SC_AH], art[SC_AW * SC_AH];
static uint32_t ovl[SW * SH];
static int8_t win_x[SW];

typedef struct { int x0, y0, x1, y1; } rect_t;

static struct {
    int ready;
    /* the scene */
    int mode;                                  /* 0 the live Biome, 1 the chooser */
    int biome, models_sig;
    sc_scene_t scene;
    int kind[6], cx[6], cy[6];
    rect_t box[6];                             /* each creature's art pixels */
    int q[6], muted[6];                        /* drawn: glow level 0..4, muted */
    uint32_t ev[6], pulse_at[6];
    int qnow[6];
    int dim[6], dim_sig;
    /* the chooser */
    int ch_open, ch_fam, ch_first, ch_hi, ch_loaded_any, ch_prev_page, ch_pend;
    uint32_t ch_at;
    int ch_key;
    /* overlay signatures */
    uint32_t cap_sig[6], strip_sig, label_sig, plate_sig;
    rect_t plate;
    /* the play button over the Biome's tag */
    rect_t btn;                                /* as drawn (no hit before the first drawing) */
    uint32_t hint_until;                       /* "SP-16 PLAY" shows until then (Clock: Host, no transport control) */
    /* damage */
    rect_t dmg[40];
    int nd;
    uint32_t now;
} U;

/* ------------------------------------------------------------ small helpers --- */
static uint32_t now_app(void) { return (uint32_t)(__atomic_load_n(&g_frames, __ATOMIC_RELAXED) / 44u); }
static uint32_t fnv(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }
static uint32_t fnv_s(uint32_t h, const char *s)
{
    while (*s) h = fnv(h, (uint8_t)*s++);
    return fnv(h, 0);
}
static int win_x0(int k) { return k ? SEAM[k - 1] + 2 : 0; }
static int win_x1(int k) { return k < 5 ? SEAM[k] - 2 : SW; }
static void damage(int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > SW) x1 = SW;
    if (y1 > SH) y1 = SH;
    if (x0 >= x1 || y0 >= y1) return;
    if (U.nd < (int)(sizeof U.dmg / sizeof U.dmg[0])) {
        U.dmg[U.nd].x0 = x0; U.dmg[U.nd].y0 = y0; U.dmg[U.nd].x1 = x1; U.dmg[U.nd].y1 = y1;
        U.nd++;
    } else {
        rect_t *r = &U.dmg[U.nd - 1];
        if (x0 < r->x0) r->x0 = x0;
        if (y0 < r->y0) r->y0 = y0;
        if (x1 > r->x1) r->x1 = x1;
        if (y1 > r->y1) r->y1 = y1;
    }
}
static inline uint32_t mix8c(uint32_t a, uint32_t b, uint32_t t)   /* t 0..256 */
{
    uint32_t it = 256u - t;
    return ((((a & 0xff00ffu) * it + (b & 0xff00ffu) * t + 0x800080u) >> 8) & 0xff00ffu) |
           ((((a & 0x00ff00u) * it + (b & 0x00ff00u) * t + 0x008000u) >> 8) & 0x00ff00u);
}
static uint32_t lumc(uint32_t c) { return (((c >> 16) & 255u) * 30u + ((c >> 8) & 255u) * 59u + (c & 255u) * 11u) / 100u; }
static void upcase(char *d, const char *s, size_t n)
{
    size_t i;
    for (i = 0; s[i] && i + 1 < n; i++)
        d[i] = (char)(s[i] >= 'a' && s[i] <= 'z' ? s[i] - 32 : s[i]);
    d[i] = 0;
}

/* ------------------------------------------------------------ type: the app's fonts, cached as alpha masks --- */
typedef struct { int font, w, h; char s[48]; uint8_t *m; } tmask_t;
static tmask_t tcache[160];
static int tcache_next;
static const tmask_t *tmask(int font, const char *str)
{
    static uint32_t tmp[300 * 24];
    tmask_t *t;
    int i, x, y, end, fh = font == 0 ? 13 : font == 1 ? 14 : font == 2 ? 16 : font == 3 ? 17 : 19;
    for (i = 0; i < (int)(sizeof tcache / sizeof tcache[0]); i++)
        if (tcache[i].m && tcache[i].font == font && !strcmp(tcache[i].s, str))
            return &tcache[i];
    t = &tcache[tcache_next];
    tcache_next = (tcache_next + 1) % (int)(sizeof tcache / sizeof tcache[0]);
    free(t->m);
    t->m = NULL;
    memset(tmp, 0, sizeof tmp);
    end = mc_text(tmp, 300, 300, 24, 2, 0, font, str, 0xFFFFFFFFu);
    t->font = font;
    snprintf(t->s, sizeof t->s, "%s", str);
    t->w = end + 2 > 300 ? 300 : end + 2;
    t->h = fh;
    t->m = (uint8_t *)malloc((size_t)(t->w * t->h));
    if (!t->m) { t->w = t->h = 0; return t; }
    for (y = 0; y < t->h; y++)
        for (x = 0; x < t->w; x++)
            t->m[y * t->w + x] = (uint8_t)((tmp[y * 300 + x] >> 16) & 255u);
    return t;
}
static int text_w(int font, const char *s) { const tmask_t *t = tmask(font, s); return t->w > 4 ? t->w - 4 : 0; }

/* ------------------------------------------------------------ the overlay --- */
static inline void ovl_put(int x, int y, uint32_t c, uint32_t a)   /* c over the overlay, a 0..255 */
{
    uint32_t *d, da;
    if ((unsigned)x >= SW || (unsigned)y >= SH || !a) return;
    d = &ovl[y * SW + x];
    da = *d >> 24;
    if (a >= 255 || !da) { *d = a << 24 | (c & 0xffffffu); return; }
    if (da == 255) { *d = 0xff000000u | mix8c(*d, c, a + (a >> 7)); return; }
    {
        uint32_t oa = a + da * (255u - a) / 255u, k = da * (255u - a) / 255u, o = 0;
        int i;
        for (i = 0; i < 24; i += 8)
            o |= (((c >> i & 255u) * a + (*d >> i & 255u) * k) / oa) << i;
        *d = oa << 24 | o;
    }
}
static void ovl_clear(int x0, int y0, int x1, int y1)
{
    int y;
    if (x0 < 0) x0 = 0;
    if (x1 > SW) x1 = SW;
    for (y = y0 < 0 ? 0 : y0; y < y1 && y < SH; y++)
        if (x1 > x0) memset(&ovl[y * SW + x0], 0, (size_t)(x1 - x0) * 4u);
}
static void ovl_fill(int x0, int y0, int x1, int y1, uint32_t c, uint32_t a)
{
    int x, y;
    for (y = y0 < 0 ? 0 : y0; y < y1 && y < SH; y++)
        for (x = x0 < 0 ? 0 : x0; x < x1 && x < SW; x++)
            ovl_put(x, y, c, a);
}
static int ovl_text(int x, int y, int font, const char *s, uint32_t c, uint32_t a, int shadow)
{
    const tmask_t *t = tmask(font, s);
    int i, j;
    if (shadow)
        for (j = 0; j < t->h; j++)
            for (i = 0; i < t->w; i++)
                if (t->m[j * t->w + i]) ovl_put(x - 2 + i + 1, y + j + 1, 0x000000u, t->m[j * t->w + i] * 150u / 255u);
    for (j = 0; j < t->h; j++)
        for (i = 0; i < t->w; i++)
            if (t->m[j * t->w + i]) ovl_put(x - 2 + i, y + j, c, t->m[j * t->w + i] * a / 255u);
    return t->w - 4;
}
static void ovl_disc(int cx, int cy, int r, uint32_t c, uint32_t a, int ring)
{
    int x, y;
    for (y = -r - 1; y <= r + 1; y++)
        for (x = -r - 1; x <= r + 1; x++) {
            float d = sqrtf((float)(x * x + y * y)) - (float)r;
            float cov = d < -0.5f ? 1.0f : d > 0.5f ? 0.0f : 0.5f - d;
            if (ring) {
                float inner = sqrtf((float)(x * x + y * y)) - (float)(r - 1.5f);
                float ci = inner < -0.5f ? 1.0f : inner > 0.5f ? 0.0f : 0.5f - inner;
                cov -= ci;
            }
            if (cov > 0) ovl_put(cx + x, cy + y, c, (uint32_t)(cov * (float)a));
        }
}

/* ------------------------------------------------------------ composing --- */
static void compose(const sixteen_screen_surface_t *s, int x0, int y0, int x1, int y1)
{
    int x, y;
    if (x1 > s->width) x1 = s->width;
    if (y1 > s->height) y1 = s->height;
    for (y = y0; y < y1; y++) {
        const uint32_t *ar = art + (y >> 1) * SC_AW, *ov = ovl + y * SW;
        uint32_t *o = s->pixels + y * s->stride;
        uint32_t c = 0;
        int ax = -1;
        for (x = x0; x < x1; x++) {
            uint32_t v = ov[x], a = v >> 24;
            if (a == 255) { o[x] = v; continue; }
            if ((x >> 1) != ax) {                  /* (one art pixel, two screen pixels: its dim once) */
                int w = win_x[x];
                ax = x >> 1;
                c = ar[ax];
                if (w >= 0 && U.dim[w]) c = mix8c(c, VEIL, (uint32_t)U.dim[w]);
            }
            o[x] = 0xff000000u | (a ? mix8c(c, v, a + (a >> 7)) : c);
        }
    }
}

/* ------------------------------------------------------------ the scene and its creatures --- */
static int fam_of(int f)
{
    int k = sc_family_by_name(mc_family_name(f));
    return k >= 0 ? k : (f >= 0 && f < SC_FAMILIES ? f : 0);
}
static void canvas_win(sc_canvas_t *c, uint32_t *px, int k)
{
    c->px = px; c->w = SC_AW; c->h = SC_AH;
    c->cx0 = win_x0(k) / 2; c->cx1 = (win_x1(k) + 1) / 2;
    c->cy0 = ART_Y0; c->cy1 = ART_Y1;
}
static void creature_redraw(int k, int q, int muted)   /* track k's creature at glow q 0..2 (main mode) */
{
    sc_canvas_t c;
    rect_t o = U.box[k];
    int y;
    float on = muted ? 0.0f : (float)q / 2.0f;
    uint32_t tc = muted ? sc_mix(TRACKC[k], U.scene.ink, 0.6f) : TRACKC[k];
    for (y = o.y0; y < o.y1; y++)                       /* the old creature away */
        memcpy(&art[y * SC_AW + o.x0], &art_bg[y * SC_AW + o.x0], (size_t)(o.x1 - o.x0) * 4u);
    canvas_win(&c, art, k);
    sc_box_reset(&c);
    sc_creature(&c, &U.scene, U.kind[k], U.cx[k], U.cy[k], tc, on, CR_SIZE, k);
    U.box[k].x0 = c.bx0; U.box[k].y0 = c.by0; U.box[k].x1 = c.bx1; U.box[k].y1 = c.by1;
    if (U.box[k].x0 >= U.box[k].x1) U.box[k].x0 = U.box[k].x1 = U.box[k].y0 = U.box[k].y1 = 0;
    U.q[k] = q;
    U.muted[k] = muted;
    if (o.x0 < o.x1) damage(o.x0 * 2, o.y0 * 2, o.x1 * 2, o.y1 * 2);
    if (U.box[k].x0 < U.box[k].x1) damage(U.box[k].x0 * 2, U.box[k].y0 * 2, U.box[k].x1 * 2, U.box[k].y1 * 2);
}
static int models_sig(const mc_view_t *v)
{
    int i, s = 0;
    for (i = 0; i < 6; i++) s = s * 31 + v->model[i];
    return s;
}
static void place_creatures(const mc_view_t *v)
{
    int k;
    uint32_t used = 0;
    for (k = 0; k < 6; k++) {
        U.kind[k] = sc_creature_kind(&U.scene, k, v->model[k], used);
        used |= 1u << U.kind[k];
        U.cx[k] = KX[k] / 2;
        sc_creature_place(&U.scene, k, U.kind[k], U.cx[k], &U.cy[k]);
    }
    U.models_sig = models_sig(v);
}
static void creatures_new(const mc_view_t *v)    /* a sound model changed: the creatures again, the scene kept */
{
    int k, y;
    for (k = 0; k < 6; k++) {
        rect_t o = U.box[k];
        for (y = o.y0; y < o.y1; y++)
            memcpy(&art[y * SC_AW + o.x0], &art_bg[y * SC_AW + o.x0], (size_t)(o.x1 - o.x0) * 4u);
        if (o.x0 < o.x1) damage(o.x0 * 2, o.y0 * 2, o.x1 * 2, o.y1 * 2);
        U.box[k].x0 = U.box[k].x1 = U.box[k].y0 = U.box[k].y1 = 0;
    }
    place_creatures(v);
    for (k = 0; k < 6; k++) creature_redraw(k, U.qnow[k], v->mute[k]);
}
static void paint_live(const mc_view_t *v)        /* the live Biome's whole scene */
{
    int bpm, models[6], k;
    uint32_t seed = 0;
    sc_canvas_t c = {art_bg, SC_AW, SC_AH, 0, 0, SC_AW, SC_AH, 0, 0, 0, 0};
    if (!mc_biome_info(v->biome, &bpm, &seed, models)) seed = (uint32_t)v->biome;
    sc_scene_make(&U.scene, fam_of(v->family), v->biome, v->pos < 0 ? 0 : v->pos, seed);
    sc_paint(&c, &U.scene, 0, SC_AW);
    memcpy(art, art_bg, sizeof art);
    place_creatures(v);
    for (k = 0; k < 6; k++) {
        U.box[k].x0 = U.box[k].x1 = U.box[k].y0 = U.box[k].y1 = 0;
        creature_redraw(k, U.qnow[k], v->mute[k]);
    }
    U.biome = v->biome;
}
static void paint_chooser_win(int k)              /* one window of the chooser: its own Biome's scene */
{
    int n = mc_family_size(U.ch_fam), sf = fam_of(U.ch_fam), y;
    {
        int pos = U.ch_first + k, id = mc_family_biome(U.ch_fam, pos), bpm, models[6];
        uint32_t seed = 0;
        sc_scene_t sc;
        sc_canvas_t c = {art_bg, SC_AW, SC_AH, 0, 0, SC_AW, SC_AH, 0, 0, 0, 0};
        if (pos >= n || id < 0) {                  /* past the family's end: an empty, dark window */
            int x, y;
            sc_scene_make(&sc, sf, 0, 0, 0);
            for (y = 0; y < SC_AH; y++)
                for (x = win_x0(k) / 2; x < (win_x1(k) + 1) / 2 && x < SC_AW; x++)
                    art_bg[y * SC_AW + x] = sc_tone(&sc, sc_mix(sc.ink, sc.hills[2], 0.25f));
            goto done;
        }
        if (!mc_biome_info(id, &bpm, &seed, models)) { seed = (uint32_t)id; memset(models, 0, sizeof models); }
        sc_scene_make(&sc, sf, id, pos, seed);
        sc_paint(&c, &sc, win_x0(k) / 2, (win_x1(k) + 1) / 2);
        {
            int kind = sc_creature_kind(&sc, k, models[k], 0);
            sc_canvas_t cc;
            sc_creature_place(&sc, k, kind, KX[k] / 2, &y);
            canvas_win(&cc, art_bg, k);
            cc.cy0 = (RIB_H + 34) / 2;                 /* (below the Biome's name) */
            sc_creature(&cc, &sc, kind, KX[k] / 2, y, TRACKC[k], 0.0f, CR_SIZE, k);
        }
    }
done:
    for (y = 0; y < SC_AH; y++) {                  /* (its columns into the picture) */
        int x0 = win_x0(k) / 2, x1 = (win_x1(k) + 1) / 2;
        if (x1 > SC_AW) x1 = SC_AW;
        memcpy(&art[y * SC_AW + x0], &art_bg[y * SC_AW + x0], (size_t)(x1 - x0) * 4u);
    }
}

/* ------------------------------------------------------------ the overlay's parts --- */
static void draw_rails(int chooser)
{
    int k, y0 = chooser ? RIB_H : CAP_H;
    for (k = 0; k < 5; k++) {
        ovl_fill(SEAM[k] - 2, y0, SEAM[k] + 2, STRIP_Y, PANEL, 255);
        ovl_fill(SEAM[k] - 2, y0, SEAM[k] - 1, STRIP_Y, PANEL_LINE, 255);
    }
}
static void draw_cap(int k, const mc_view_t *v)
{
    int x0 = k ? SEAM[k - 1] - 2 : 0, x1 = k < 5 ? SEAM[k] - 2 : SW, sel = v->track == k, cx = win_x0(k) + 12;
    uint32_t bg = sel ? SEL_BG : PANEL, ink = sel ? SEL_INK : PANEL_INK, tc = TRACKC[k];
    char t[40];
    ovl_fill(x0, 0, x1, CAP_H, bg, 255);
    if (k) ovl_fill(x0, 0, x0 + 4, CAP_H, PANEL, 255);
    ovl_fill(x0, CAP_H - 1, x1, CAP_H, PANEL_LINE, 255);
    if (v->mute[k]) {
        ovl_disc(cx, 9, 4, sel ? SEL_DIM : PANEL_DIM, 255, 1);
    } else {
        ovl_disc(cx, 9, 4, U.qnow[k] > 0 ? tc : sc_mix(tc, bg, 0.55f), 255, 0);
        ovl_disc(cx, 9, 4, PANEL_INK, 90, 1);
    }
    snprintf(t, sizeof t, "%d  %s", k + 1, mc_model_short(v->model[k]));
    ovl_text(cx + 10, 2, 0, t, v->mute[k] ? (sel ? SEL_DIM : PANEL_DIM) : ink, 255, 0);
    if (v->mute[k])
        ovl_text(win_x1(k) - 6 - text_w(0, "MUTE"), 2, 0, "MUTE", sel ? SEL_DIM : PANEL_DIM, 255, 0);
}
static uint32_t cap_sig(int k, const mc_view_t *v)
{
    return fnv(fnv(fnv(fnv(fnv(2166136261u, (uint32_t)v->model[k]), (uint32_t)(v->track == k)), (uint32_t)v->mute[k]),
                   (uint32_t)(U.qnow[k] > 0)), (uint32_t)U.mode);
}
static int param_track(int id)
{
    static const int base[7] = {MC_P_LEVEL0, MC_P_MUTE0, MC_P_MODEL0, MC_P_TONE0, MC_P_HARM0, MC_P_SHAPE0, MC_P_SEND0};
    int i;
    for (i = 0; i < 7; i++)
        if (id >= base[i] && id < base[i] + 6) return id - base[i];
    return -1;
}
static void strip_label(int page, int k, int id, char *out, size_t n)
{
    static const char *const tl[6] = {"MODEL", "TONE", "HARMONICS", "SHAPE", "LEVEL", "SEND"};
    int lo, hi, def, list;
    char nm[64];
    if (page == PG_TRACK) { snprintf(out, n, "%s", tl[k]); return; }
    if (id < 0 || !mc_param_range(id, &lo, &hi, &def, nm, sizeof nm, &list)) { out[0] = 0; return; }
    upcase(out, nm, n);
}
static uint32_t strip_sig(md_t *z, const mc_view_t *v)
{
    int ids[8], k;
    uint32_t h = fnv(2166136261u, (uint32_t)z->page);
    page_ids(z->page, ids);
    for (k = 0; k < 6; k++) h = fnv(fnv(h, (uint32_t)ids[k]), ids[k] >= 0 ? (uint32_t)mc_param_get(ids[k]) : 0u);
    return fnv(h, (uint32_t)v->track);
}
static void draw_strip(md_t *z)
{
    int ids[8], k;
    page_ids(z->page, ids);
    ovl_fill(0, STRIP_Y, SW, SH, PANEL, 255);
    ovl_fill(0, STRIP_Y, SW, STRIP_Y + 1, PANEL_LINE, 255);
    for (k = 0; k < 6; k++) {
        char lab[48];
        int lo, hi, def, list, t = ids[k] >= 0 ? param_track(ids[k]) : -1, w;
        char nm[64];
        uint32_t col;
        strip_label(z->page, k, ids[k], lab, sizeof lab);
        if (!lab[0]) continue;
        w = text_w(0, lab);
        ovl_text(KX[k] - w / 2, STRIP_Y + 2, 0, lab, PANEL_INK, 255, 0);
        if (!mc_param_range(ids[k], &lo, &hi, &def, nm, sizeof nm, &list)) continue;
        col = t >= 0 ? sc_mix(TRACKC[t], PANEL_INK, 0.35f) : sc_mix(PANEL_INK, PANEL, 0.35f);
        ovl_fill(KX[k] - 34, STRIP_Y + 18, KX[k] + 34, STRIP_Y + 20, RAIL_BG, 255);
        if (ids[k] >= MC_P_ENC0 && ids[k] < MC_P_ENC0 + NENC) {
            ovl_disc(KX[k], STRIP_Y + 19, 3, col, 255, 1);   /* (a relative encoder: no position) */
        } else {
            int v = mc_param_get(ids[k]), px = KX[k] - 34 + (hi > lo ? 68 * (v - lo) / (hi - lo) : 0);
            ovl_fill(KX[k] - 34, STRIP_Y + 18, px, STRIP_Y + 20, col, 255);
            ovl_disc(px, STRIP_Y + 19, 3, PANEL_INK, 255, 0);
        }
    }
}
/* the Biome's name and tempo, small and dim, at the bottom of window 1 (tap it: the chooser); over it the play button
 * (PLAY / STOP; with Clock: Host the host's transport, or the hint SP-16 PLAY) */
#define HINT_MS 1500u
static int hint_on(void) { return U.hint_until && (int32_t)(U.now - U.hint_until) < 0; }
static uint32_t label_sig(const mc_view_t *v)
{
    return fnv(fnv(fnv(fnv(fnv(fnv(fnv(2166136261u, (uint32_t)v->biome), (uint32_t)v->bpm), (uint32_t)v->freeze), (uint32_t)v->fill),
                       (uint32_t)v->playing), (uint32_t)mc_param_get(MC_P_CLOCK)), (uint32_t)hint_on());
}
#define LABEL_Y 222
#define LABEL_TOP 156                          /* the tag and the button above it: y LABEL_TOP .. STRIP_Y, x 0 .. SEAM[0] */
#define BTN 42
static void wrap2(const char *s, char a[48], char b[48], int font, int maxw)
{
    char up[96];
    int i, cut = -1;
    upcase(up, s, sizeof up);
    snprintf(a, 48, "%s", up);
    b[0] = 0;
    if (text_w(font, a) <= maxw) return;
    for (i = 0; up[i]; i++)
        if (up[i] == ' ') {
            char t[96];
            snprintf(t, sizeof t, "%.*s", i, up);
            if (text_w(font, t) <= maxw) cut = i;
        }
    if (cut < 0) return;
    snprintf(a, 48, "%.*s", cut, up);
    snprintf(b, 48, "%s", up + cut + 1);
}
static void draw_play(const mc_view_t *v, int bottom)   /* the button, its bottom edge at y bottom */
{
    int x0 = 4, x1 = 4 + BTN, y1 = bottom, y0 = bottom - BTN, cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, x, y;
    int host = mc_param_get(MC_P_CLOCK) == 1;
    U.btn.x0 = x0; U.btn.y0 = y0; U.btn.x1 = x1; U.btn.y1 = y1;
    ovl_fill(x0 + 1, y0, x1 - 1, y1, PANEL, 205);          /* (corners cut by a pixel) */
    ovl_fill(x0, y0 + 1, x0 + 1, y1 - 1, PANEL, 205);
    ovl_fill(x1 - 1, y0 + 1, x1, y1 - 1, PANEL, 205);
    ovl_fill(x0 + 1, y0, x1 - 1, y0 + 1, PANEL_LINE, 255);
    ovl_fill(x0 + 1, y1 - 1, x1 - 1, y1, PANEL_LINE, 255);
    ovl_fill(x0, y0 + 1, x0 + 1, y1 - 1, PANEL_LINE, 255);
    ovl_fill(x1 - 1, y0 + 1, x1, y1 - 1, PANEL_LINE, 255);
    if (v->playing) {                                       /* STOP: a square */
        ovl_fill(cx - 7, cy - 7, cx + 7, cy + 7, PANEL_INK, 235);
    } else {                                                /* PLAY: a triangle, its edges smoothed (4 x 4 samples) */
        float tx0 = (float)cx - 6.5f, tx1 = (float)cx + 9.0f, h = 9.0f;
        for (y = cy - 10; y <= cy + 10; y++)
            for (x = cx - 8; x <= cx + 10; x++) {
                int sx, sy, n = 0;
                for (sy = 0; sy < 4; sy++)
                    for (sx = 0; sx < 4; sx++) {
                        float px = (float)x + (sx + 0.5f) / 4.0f, py = (float)y + (sy + 0.5f) / 4.0f - (float)cy;
                        float half = h * (tx1 - px) / (tx1 - tx0);
                        n += px >= tx0 && px <= tx1 && py >= -half && py <= half;
                    }
                if (n) ovl_put(x, y, PANEL_INK, (uint32_t)(235 * n / 16));
            }
    }
    if (host)                                               /* Clock: Host: a small mark, the transport is the SP-16's */
        ovl_disc(x1 - 7, y0 + 7, 2, PANEL_DIM, 220, 0);
    if (hint_on()) {                                        /* SP-16 PLAY: beside the button, two lines */
        int w = text_w(1, "SP-16"), w2 = text_w(1, "PLAY");
        if (w2 > w) w = w2;
        ovl_fill(x1 + 4, cy - 17, x1 + 4 + w + 10 < SEAM[0] - 3 ? x1 + 4 + w + 10 : SEAM[0] - 3, cy + 17, PANEL, 235);
        ovl_text(x1 + 9, cy - 15, 1, "SP-16", PANEL_INK, 255, 0);
        ovl_text(x1 + 9, cy + 1, 1, "PLAY", PANEL_INK, 255, 0);
    }
}
static void draw_label(const mc_view_t *v)
{
    char a[48], b[48], t[64];
    int y = LABEL_Y, w;
    ovl_clear(0, LABEL_TOP, SEAM[0] - 2, STRIP_Y);
    wrap2(mc_biome_name(v->biome), a, b, 1, SEAM[0] - 14);
    if (b[0]) y -= 14;
    snprintf(t, sizeof t, "%d BPM%s%s", v->bpm, v->freeze ? "  FREEZE" : "", v->fill & 1 ? "  FILL" : v->fill & 2 ? "  FILL>" : "");
    w = text_w(1, a);
    if (b[0] && text_w(1, b) > w) w = text_w(1, b);
    if (text_w(0, t) > w) w = text_w(0, t);
    ovl_fill(4, y - 2, 4 + w + 9 < SEAM[0] - 4 ? 4 + w + 9 : SEAM[0] - 4, STRIP_Y - 4, PANEL, 200);   /* (a small tag: legible on any sky) */
    ovl_text(8, y, 1, a, PANEL_INK, 255, 0);
    if (b[0]) ovl_text(8, y + 14, 1, b, PANEL_INK, 255, 0);
    ovl_text(8, LABEL_Y + 16, 0, t, TAG_DIM, 255, 0);    /* (4.5 : 1 on the plate over any sky) */
    draw_play(v, y - 6);                                    /* (4 px over the tag) */
}
/* the TRACK page's readout plate in the selected track's window: model, Tone, its strike as one hairline */
static uint32_t plate_sig(md_t *z, const mc_view_t *v)
{
    int t = v->track;
    if (z->page != PG_TRACK || U.mode) return 0;
    return fnv(fnv(fnv(fnv_s(fnv(2166136261u, (uint32_t)t), mc_tone_name(t)), (uint32_t)v->model[t]),
                   (uint32_t)mc_param_get(MC_P_HARM0 + t)), (uint32_t)mc_param_get(MC_P_SHAPE0 + t)) | 1u;
}
static void draw_plate(md_t *z, const mc_view_t *v)
{
    int t = v->track, x0 = win_x0(t) + 6, x1 = win_x1(t) - 6, y0 = CAP_H + 5, y1 = CAP_H + 51, k, prev = -1;
    float h = (float)mc_param_get(MC_P_HARM0 + t), sh = (float)mc_param_get(MC_P_SHAPE0 + t);
    char nm[64], up[64];
    uint32_t col = sc_mix(TRACKC[t], PANEL_INK, 0.45f);
    (void)z;
    U.plate.x0 = x0; U.plate.y0 = y0; U.plate.x1 = x1; U.plate.y1 = y1;
    ovl_fill(x0, y0, x1, y1, PANEL, 238);
    ovl_fill(x0, y0, x1, y0 + 1, PANEL_LINE, 255);
    ovl_fill(x0, y1 - 1, x1, y1, PANEL_LINE, 255);
    mc_param_text(MC_P_MODEL0 + t, v->model[t], nm, sizeof nm);
    upcase(up, nm, sizeof up);
    ovl_text(x0 + 6, y0 + 2, 0, up, PANEL_INK, 255, 0);
    {
        const char *tn = mc_tone_name(t);
        ovl_text(x0 + 6, y0 + 15, 1, strcmp(tn, "custom") ? tn : "custom tone", TAG_DIM, 255, 0);
    }
    for (k = 0; k < x1 - x0 - 12; k++) {        /* the strike: HARMONICS the ring's speed, SHAPE its length */
        float u = (float)k / (float)(x1 - x0 - 12);
        int y = y1 - 8 - (int)(6.0f * expf(-u * (5.5f - sh / 30.0f)) * sinf(u * (12.0f + h / 3.0f)));
        if (prev >= 0) {
            int a = prev < y ? prev : y, b = prev < y ? y : prev, yy;
            for (yy = a; yy <= b; yy++) ovl_put(x0 + 6 + k, yy, col, 255);
        }
        prev = y;
    }
}

/* the chooser's ribbon and window labels */
static void draw_chooser_ovl(const mc_view_t *v)
{
    int k, n = mc_family_size(U.ch_fam), nf = mc_family_count(), pages = (n + 5) / 6;
    char t[80];
    ovl_fill(0, 0, SW, RIB_H, PANEL, 255);
    ovl_fill(0, RIB_H - 1, SW, RIB_H, PANEL_LINE, 255);
    /* arrows: the previous / next page of six, then the neighbouring family */
    snprintf(t, sizeof t, "<  %s", U.ch_first > 0 ? "BACK" : mc_family_name((U.ch_fam + nf - 1) % nf));
    ovl_text(10, 4, 0, t, PANEL_INK, 255, 0);
    snprintf(t, sizeof t, "%s  >", U.ch_first + 6 < n ? "MORE" : mc_family_name((U.ch_fam + 1) % nf));
    ovl_text(SW - 10 - text_w(0, t), 4, 0, t, PANEL_INK, 255, 0);
    ovl_fill(SEAM[0] - 2, 0, SEAM[0] - 1, RIB_H, PANEL_LINE, 255);
    ovl_fill(SEAM[4] + 1, 0, SEAM[4] + 2, RIB_H, PANEL_LINE, 255);
    /* the family, its page, and the 25 families as dots */
    if (pages > 1) snprintf(t, sizeof t, "%s  %d/%d", mc_family_name(U.ch_fam), U.ch_first / 6 + 1, pages);
    else snprintf(t, sizeof t, "%s", mc_family_name(U.ch_fam));
    ovl_text(SEAM[0] + 10, 4, 0, t, PANEL_INK, 255, 0);
    for (k = 0; k < nf; k++) {
        int x = SEAM[4] - 10 - (nf - 1 - k) * 12;
        sc_scene_t sc;
        sc_scene_make(&sc, fam_of(k), 0, 0, 0);
        if (k == U.ch_fam) ovl_disc(x, 11, 5, PANEL_INK, 255, 1);
        ovl_disc(x, 11, k == U.ch_fam ? 3 : 2, sc_tone(&sc, sc.sky[2]), 255, 0);
        if (k == v->family && k != U.ch_fam) ovl_disc(x, 11, 4, PANEL_DIM, 255, 1);
    }
    draw_rails(1);
    for (k = 0; k < 6; k++) {
        int pos = U.ch_first + k, id = mc_family_biome(U.ch_fam, pos), x0 = win_x0(k) + 6, bpm, models[6], y = RIB_H + 6;
        uint32_t seed;
        char a[48], b[48];
        if (pos >= n || id < 0) continue;
        {
            int mw = win_x1(k) - win_x0(k) - 14, f = 3;
            wrap2(mc_biome_name(id), a, b, f, mw);
            if (text_w(f, a) > mw || text_w(f, b) > mw) { f = 1; wrap2(mc_biome_name(id), a, b, f, mw); }   /* (a long name: smaller) */
            while (strlen(b) > 1 && text_w(f, b) > mw) { size_t l = strlen(b); b[l - 1] = 0; if (l > 4) memcpy(b + l - 4, "..", 3); }
            ovl_text(x0, y, f, a, id == v->biome ? CREAM : 0xf4ecdfu, 255, 1);
            if (b[0]) ovl_text(x0, y + 16, f, b, id == v->biome ? CREAM : 0xf4ecdfu, 255, 1);
        }
        if (mc_biome_info(id, &bpm, &seed, models)) {
            snprintf(t, sizeof t, "%d / %d   %d BPM", pos + 1, n, bpm);
            ovl_text(x0, y + (b[0] ? 33 : 17), 0, t, GOLDISH, id == v->biome ? 240 : 205, 1);
        }
        if (id == v->biome) {                      /* the one playing: a frame */
            int fx0 = win_x0(k), fx1 = win_x1(k);
            ovl_fill(fx0, RIB_H, fx1, RIB_H + 2, 0xffffffu, 210);
            ovl_fill(fx0, STRIP_Y - 2, fx1, STRIP_Y, 0xffffffu, 210);
            ovl_fill(fx0, RIB_H, fx0 + 2, STRIP_Y, 0xffffffu, 210);
            ovl_fill(fx1 - 2, RIB_H, fx1, STRIP_Y, 0xffffffu, 210);
        } else if (pos == U.ch_hi) {               /* the selector's: a gold underline + PUSH */
            ovl_fill(win_x0(k) + 6, STRIP_Y - 22, win_x1(k) - 6, STRIP_Y - 20, GOLDISH, 230);
            ovl_text(win_x0(k) + 8, STRIP_Y - 18, 0, "PUSH = LOAD", GOLDISH, 230, 1);
        }
    }
}

/* ------------------------------------------------------------ the whole screen --- */
static void ui_levels(const mc_view_t *v, uint32_t now)   /* each track's glow 0..4: its last note and its level */
{
    int k;
    for (k = 0; k < 6; k++) {
        float lv, env;
        if (v->events[k] != U.ev[k]) { U.ev[k] = v->events[k]; U.pulse_at[k] = now; }
        env = 1.0f - (float)(now - U.pulse_at[k]) / 480.0f;
        if (now - U.pulse_at[k] > 480u) env = 0;
        lv = env;                                           /* a note: full, half, then held soft while it sounds */
        U.qnow[k] = v->mute[k] ? 0 : lv > 0.6f ? 2 : (lv > 0 || v->peak[k] > 0.02f) ? 1 : 0;
    }
}
static void dims(md_t *z, const mc_view_t *v)
{
    int k;
    for (k = 0; k < 6; k++)
        U.dim[k] = U.mode ? (U.ch_first + k == U.ch_hi || mc_family_biome(U.ch_fam, U.ch_first + k) == v->biome ? 0 : 60)
                          : (z->page == PG_TRACK && k != v->track ? 120 : 0);
}
static void build_all(md_t *z, const mc_view_t *v)
{
    int k;
    memset(ovl, 0, sizeof ovl);
    if (U.mode) {                                  /* (the windows' scenes come one a frame: the old picture till then) */
        if (U.ch_key != U.ch_fam * 1000 + U.ch_first) { U.ch_key = U.ch_fam * 1000 + U.ch_first; U.ch_pend = 0x3f; }
        draw_chooser_ovl(v);
    } else {
        if (U.biome != v->biome || U.ch_key >= 0) { U.ch_key = -1; paint_live(v); }
        else if (U.models_sig != models_sig(v)) creatures_new(v);
        draw_rails(0);
        for (k = 0; k < 6; k++) { draw_cap(k, v); U.cap_sig[k] = cap_sig(k, v); }
        draw_label(v);
        U.label_sig = label_sig(v);
        U.plate_sig = plate_sig(z, v);
        if (U.plate_sig) draw_plate(z, v);
    }
    draw_strip(z);
    U.strip_sig = strip_sig(z, v);
    dims(z, v);
    U.dim_sig = 0;
    for (k = 0; k < 6; k++) U.dim_sig = U.dim_sig * 131 + (uint32_t)U.dim[k];
}
static void chooser_open_(md_t *z, int open, int restore);
static void chooser_open(md_t *z, int open) { chooser_open_(z, open, 1); }
static void chooser_open_(md_t *z, int open, int restore)
{
    if (open == U.ch_open) { U.ch_at = U.now; return; }
    U.ch_open = open;
    U.ch_at = U.now;
    if (open) {
        mc_view_t v;
        mc_view(&v);
        U.ch_fam = mc_family_shown();
        U.ch_hi = U.ch_fam == v.family && v.pos >= 0 ? v.pos : 0;
        U.ch_first = U.ch_hi / 6 * 6;
        U.ch_prev_page = z->page;
        U.ch_key = -2;
        if (z->page != PG_LIVE) {
            z->page = PG_LIVE;
            if (z->hrc) z->hrc->suggest_page(z->host, PG_LIVE);
        }
    } else {
        mc_family_follow();                       /* (the Family knob back to what plays) */
        if (restore && U.ch_prev_page != PG_LIVE && U.ch_prev_page != PG_PANEL && z->page == PG_LIVE) {
            z->page = U.ch_prev_page;
            if (z->hrc) z->hrc->suggest_page(z->host, (clap_id)z->page);
        }
    }
}
static void chooser_family(int f)
{
    int nf = mc_family_count();
    f = (f % nf + nf) % nf;
    mc_param_set(MC_P_FAMILY, f);
    U.ch_fam = f;
    U.ch_first = U.ch_hi = 0;
    U.ch_at = U.now;
}
static uint32_t frame_key(md_t *z, const mc_view_t *v)
{
    uint32_t h = fnv(fnv(fnv(2166136261u, (uint32_t)v->biome), (uint32_t)v->track), (uint32_t)z->page);
    int k;
    for (k = 0; k < 6; k++) h = fnv(fnv(fnv(h, (uint32_t)U.qnow[k]), (uint32_t)v->mute[k]), (uint32_t)v->model[k]);
    h = fnv(fnv(fnv(fnv(h, (uint32_t)v->freeze), (uint32_t)v->fill), (uint32_t)v->bpm), (uint32_t)v->playing);
    h = fnv(fnv(h, (uint32_t)mc_param_get(MC_P_CLOCK)), (uint32_t)hint_on());
    h = fnv(fnv(fnv(fnv(h, (uint32_t)U.ch_open), (uint32_t)U.ch_fam), (uint32_t)U.ch_first), (uint32_t)U.ch_hi);
    return fnv(fnv(h, z->value_sig), (uint32_t)z->classic);
}
static uint32_t chooser_key(md_t *z, const mc_view_t *v)
{
    uint32_t h = fnv(fnv(fnv(fnv(2166136261u, (uint32_t)U.ch_fam), (uint32_t)U.ch_first), (uint32_t)U.ch_hi), (uint32_t)v->biome);
    return fnv(fnv(h, (uint32_t)z->page), strip_sig(z, v));
}
static void set_classic(md_t *z)
{
    int c = mc_param_get(MC_P_SCREEN) == 1 || z->page == PG_PANEL;
    if (c == z->classic) return;
    z->classic = c;
    z->full = 1;
    if (z->open) {
        mc_screen_open(c);                        /* (the firmware draws its own frames only while they show) */
        if (c) pic_layout(z->cw ? z->cw : SW, z->ch ? z->ch : SH);
    }
    if (!c) U.ready = 0;
    if (z->hscreen && z->hscreen->request_redraw) z->hscreen->request_redraw(z->host);
}
static void ui_tick(md_t *z, uint32_t now)       /* main thread, every 5 ms */
{
    uint32_t seq = __atomic_load_n(&g_last_seq, __ATOMIC_ACQUIRE);
    int t = mc_track();
    U.now = now;
    if (t != z->last_track) {                     /* the TRACK page follows the selected track */
        z->last_track = t;
        if (z->hrc) z->hrc->changed(z->host);
    }
    if (g_rc_seq != z->seen_rc) {                 /* the host read a page: the one it shows (EMBER16) */
        z->seen_rc = g_rc_seq;
        if (g_rc_page >= 0 && g_rc_page < NPAGES) z->page = g_rc_page;
    }
    if (seq != z->seen_seq) {                     /* a knob turned on a page we did not know: its page (other hosts) */
        int id = (int)__atomic_load_n(&g_last_id, __ATOMIC_RELAXED), i;
        z->seen_seq = seq;
        if (!page_has(z->page, id))
            for (i = 0; i < NPAGES; i++)
                if (page_has(i, id) && (i != PG_TRACK || (id >= MC_P_HARM0 && id < MC_P_SEND0 + 6))) { z->page = i; break; }
        if (!z->classic || z->page != PG_PANEL) {
            if (id == MC_P_FAMILY || id == MC_P_BIOME) {
                chooser_open(z, 1);
                U.ch_fam = mc_family_shown();
                if (id == MC_P_FAMILY) { U.ch_first = U.ch_hi = 0; }
                else { int p = mc_param_get(MC_P_BIOME); U.ch_hi = p; U.ch_first = p / 6 * 6; }
            } else if (U.ch_open && id != MC_P_VOLUME && id != MC_P_PLAY) {
                chooser_open_(z, 0, 0);                   /* (a knob closed it: its page stays under the hand) */
            }
        }
    }
    set_classic(z);
    if (!z->open || z->classic) return;
    if (U.ch_open && now - U.ch_at > CHOOSE_IDLE_MS) chooser_open(z, 0);
    if (now - z->anim_at >= ANIM_MS) {
        mc_view_t v;
        uint32_t key;
        z->anim_at = now;
        mc_view(&v);
        ui_levels(&v, now);
        key = frame_key(z, &v);
        if (key != z->frame_key && z->hscreen && z->hscreen->request_redraw) {
            z->frame_key = key;
            z->hscreen->request_redraw(z->host);
        }
    }
}
static uint32_t ui_render(md_t *z, const sixteen_screen_surface_t *s, bool force, sixteen_screen_rect_t *d, uint32_t maxd)
{
    mc_view_t v;
    int k, x;
    uint32_t sig;
    mc_view(&v);
    U.now = now_app();
    ui_levels(&v, U.now);
    if (!U.ready) {
        for (x = 0; x < SW; x++) {
            win_x[x] = -1;
            for (k = 0; k < 6; k++)
                if (x >= win_x0(k) && x < win_x1(k)) win_x[x] = (int8_t)k;
        }
        U.biome = -1;
        U.ch_key = -2;
        U.ready = 1;
        force = true;
    }
    U.nd = 0;
    if (U.ch_open != U.mode) { U.mode = U.ch_open; force = true; }
    if (!U.mode && U.biome != v.biome) force = true;
    if (U.mode) {                                  /* the chooser: anything new, all of it again (rare, cheap) */
        dims(z, &v);
        sig = chooser_key(z, &v);
        if (sig != U.label_sig || U.ch_key != U.ch_fam * 1000 + U.ch_first) force = true;
        U.label_sig = sig;
    }
    if (force || z->full) {
        build_all(z, &v);
        if (U.mode) U.label_sig = chooser_key(z, &v);
        compose(s, 0, 0, s->width, s->height);
        z->full = 0;
        if (U.mode && U.ch_pend && z->hscreen && z->hscreen->request_redraw) z->hscreen->request_redraw(z->host);
        if (!maxd) return 0;
        d[0].x = 0; d[0].y = 0; d[0].width = s->width; d[0].height = s->height;
        return 1;
    }
    if (U.mode) {                                  /* the chooser's next window */
        for (k = 0; k < 6 && !(U.ch_pend >> k & 1); k++) {}
        if (k >= 6 || !maxd) return 0;
        U.ch_pend &= ~(1 << k);
        paint_chooser_win(k);
        compose(s, win_x0(k), RIB_H, win_x1(k), STRIP_Y);
        if (U.ch_pend && z->hscreen && z->hscreen->request_redraw) z->hscreen->request_redraw(z->host);
        d[0].x = (int16_t)win_x0(k); d[0].y = RIB_H; d[0].width = (uint16_t)(win_x1(k) - win_x0(k)); d[0].height = STRIP_Y - RIB_H;
        return 1;
    }
    /* the live scene: only what changed */
    if (U.models_sig != models_sig(&v)) creatures_new(&v);
    dims(z, &v);
    sig = 0;
    for (k = 0; k < 6; k++) sig = sig * 131 + (uint32_t)U.dim[k];
    if (sig != U.dim_sig) {                        /* the TRACK page dims the other windows */
        U.dim_sig = sig;
        damage(0, CAP_H, SW, STRIP_Y);
    }
    for (k = 0; k < 6; k++)
        if (U.qnow[k] != U.q[k] || v.mute[k] != U.muted[k])
            creature_redraw(k, U.qnow[k], v.mute[k]);
    for (k = 0; k < 6; k++)
        if ((sig = cap_sig(k, &v)) != U.cap_sig[k]) {
            int x0 = k ? SEAM[k - 1] - 2 : 0, x1 = k < 5 ? SEAM[k] - 2 : SW;
            U.cap_sig[k] = sig;
            draw_cap(k, &v);
            damage(x0, 0, x1, CAP_H);
        }
    if ((sig = strip_sig(z, &v)) != U.strip_sig) {
        U.strip_sig = sig;
        draw_strip(z);
        damage(0, STRIP_Y, SW, SH);
    }
    if ((sig = label_sig(&v)) != U.label_sig) {
        U.label_sig = sig;
        draw_label(&v);
        damage(0, LABEL_TOP, SEAM[0], STRIP_Y);
    }
    if ((sig = plate_sig(z, &v)) != U.plate_sig) {
        if (U.plate_sig) {
            ovl_clear(U.plate.x0, U.plate.y0, U.plate.x1, U.plate.y1);
            damage(U.plate.x0, U.plate.y0, U.plate.x1, U.plate.y1);
        }
        U.plate_sig = sig;
        if (sig) {
            draw_plate(z, &v);
            damage(U.plate.x0, U.plate.y0, U.plate.x1, U.plate.y1);
        }
    }
    if (!U.nd) return 0;
    if ((uint32_t)U.nd > maxd) {                   /* more than the host takes: one rectangle round them all */
        rect_t a = U.dmg[0];
        for (k = 1; k < U.nd; k++) {
            if (U.dmg[k].x0 < a.x0) a.x0 = U.dmg[k].x0;
            if (U.dmg[k].y0 < a.y0) a.y0 = U.dmg[k].y0;
            if (U.dmg[k].x1 > a.x1) a.x1 = U.dmg[k].x1;
            if (U.dmg[k].y1 > a.y1) a.y1 = U.dmg[k].y1;
        }
        U.dmg[0] = a;
        U.nd = maxd ? 1 : 0;
    }
    for (k = 0; k < U.nd; k++) {
        compose(s, U.dmg[k].x0, U.dmg[k].y0, U.dmg[k].x1, U.dmg[k].y1);
        d[k].x = (int16_t)U.dmg[k].x0; d[k].y = (int16_t)U.dmg[k].y0;
        d[k].width = (uint16_t)(U.dmg[k].x1 - U.dmg[k].x0); d[k].height = (uint16_t)(U.dmg[k].y1 - U.dmg[k].y0);
    }
    return (uint32_t)U.nd;
}

/* ------------------------------------------------------------ input --- */
static void suggest(md_t *z, int page)
{
    z->page = page;
    if (z->hrc) z->hrc->suggest_page(z->host, (clap_id)page);
}
static int window_at(int x)
{
    int k;
    for (k = 0; k < 6; k++)
        if (x < (k < 5 ? SEAM[k] : SW)) return k;
    return 5;
}
static void play_tap(md_t *z, const mc_view_t *v)  /* the play button: PLAY / STOP, or the host's transport */
{
    if (mc_param_get(MC_P_CLOCK) != 1) {
        mc_param_set(MC_P_PLAY, v->playing ? 0 : 1);
    } else if (z->htc) {                           /* Clock: Host: ask the host to start / stop its transport */
        int hp = mc_transport_playing();
        if (hp > 0 || (hp < 0 && v->playing)) z->htc->request_stop(z->host);
        else z->htc->request_start(z->host);
    } else {                                       /* the host cannot be asked (EMBER16): its own PLAY does it */
        U.hint_until = (U.now + HINT_MS) | 1u;
    }
}
static bool ui_touch(md_t *z, int32_t phase, int32_t x, int32_t y)
{
    mc_view_t v;
    int k;
    if (phase != SIXTEEN_TOUCH_DOWN) return phase == SIXTEEN_TOUCH_UP;
    mc_view(&v);
    U.now = now_app();
    if (y >= STRIP_Y - 8) {                        /* the strip: the next knob page */
        if (U.ch_open) chooser_open(z, 0);
        k = (z->page + 1) % NPAGES;
        if (k == PG_PANEL) k++;                    /* (Panel shows the FM-1's screen: by the host's own paging only) */
        suggest(z, k);
        return true;
    }
    if (U.ch_open) {
        int n = mc_family_size(U.ch_fam);
        U.ch_at = U.now;
        if (y < RIB_H + 22) {                      /* the ribbon (40 px deep to the touch) */
            if (x < SEAM[0]) {
                if (U.ch_first > 0) { U.ch_first -= 6; U.ch_hi = U.ch_first; }
                else { chooser_family(U.ch_fam - 1); U.ch_first = U.ch_hi = (mc_family_size(U.ch_fam) - 1) / 6 * 6; }
            } else if (x >= SEAM[4]) {
                if (U.ch_first + 6 < n) { U.ch_first += 6; U.ch_hi = U.ch_first; }
                else chooser_family(U.ch_fam + 1);
            } else {
                int nf = mc_family_count(), f = nf - 1 - (SEAM[4] - 10 - x + 6) / 12;
                if (f >= 0 && f < nf && x >= SEAM[4] - 10 - (nf - 1) * 12 - 6) chooser_family(f);
            }
            return true;
        }
        k = window_at(x);
        if (U.ch_first + k < n) {
            int id = mc_family_biome(U.ch_fam, U.ch_first + k);
            if (id == v.biome) chooser_open(z, 0);     /* the one playing again: back to the scene */
            else { mc_biome_load(id); U.ch_hi = U.ch_first + k; }
        }
        return true;
    }
    if (U.btn.x1 > U.btn.x0 && x < U.btn.x1 + 6 && y >= U.btn.y0 - 4 && y < U.btn.y1 + 2) {   /* the play button */
        play_tap(z, &v);
        return true;
    }
    if (x < SEAM[0] && y >= LABEL_Y - 20) {        /* the Biome's name: the chooser */
        chooser_open(z, 1);
        return true;
    }
    k = window_at(x);
    if (k == v.track && z->page != PG_TRACK) suggest(z, PG_TRACK);
    else mc_param_set(MC_P_TRACK, k);
    return true;
}
static bool ui_turn(md_t *z, int32_t delta)
{
    int n;
    U.now = now_app();
    if (!U.ch_open) chooser_open(z, 1);
    else {
        n = mc_family_size(U.ch_fam);
        U.ch_hi += delta;
        if (U.ch_hi < 0) U.ch_hi = 0;
        if (U.ch_hi >= n) U.ch_hi = n - 1;
        U.ch_first = U.ch_hi / 6 * 6;
        U.ch_at = U.now;
    }
    return true;
}
static bool ui_push(md_t *z)
{
    mc_view_t v;
    int id;
    U.now = now_app();
    if (!U.ch_open) { chooser_open(z, 1); return true; }
    mc_view(&v);
    id = mc_family_biome(U.ch_fam, U.ch_hi);
    if (id < 0 || id == v.biome) chooser_open(z, 0);
    else { mc_biome_load(id); U.ch_at = U.now; }
    return true;
}

/* ------------------------------------------------------------ the screen extension --- */
static void sc_open(const void *p, uint16_t w, uint16_t h)
{
    md_t *z = (md_t *)((const clap_plugin_t *)p)->plugin_data;
    z->open = 1;
    z->full = 1;
    z->cw = w;
    z->ch = h;
    z->classic = mc_param_get(MC_P_SCREEN) == 1 || z->page == PG_PANEL;
    U.ready = 0;
    z->frame_key = 0;
    if (z->classic) {
        pic_layout(w, h);
        mc_screen_open(1);
    }
}
static void sc_close(const void *p)
{
    md_t *z = (md_t *)((const clap_plugin_t *)p)->plugin_data;
    z->open = 0;
    if (U.ch_open) chooser_open(z, 0);
    mc_screen_open(0);
}
static uint32_t sc_render(const void *p, const sixteen_screen_surface_t *s, bool force_full, sixteen_screen_rect_t *d, uint32_t maxd)
{
    md_t *z = (md_t *)((const clap_plugin_t *)p)->plugin_data;
    set_classic(z);
    if (z->classic) return classic_render(p, s, force_full, d, maxd);
    if (s->width != SW || s->height < SH) {       /* (another canvas: the FM-1's screen, which scales) */
        z->classic = 1;
        z->full = 1;
        pic_layout(s->width, s->height);
        mc_screen_open(1);
        return classic_render(p, s, true, d, maxd);
    }
    return ui_render(z, s, force_full, d, maxd);
}
static bool sc_touch(const void *p, int32_t phase, int32_t x, int32_t y)
{
    md_t *z = (md_t *)((const clap_plugin_t *)p)->plugin_data;
    bool r;
    if (z->classic) return classic_touch(p, phase, x, y);
    r = ui_touch(z, phase, x, y);
    ui_tick(z, now_app());
    return r;
}
static bool sc_turn(const void *p, int32_t delta)
{
    md_t *z = (md_t *)((const clap_plugin_t *)p)->plugin_data;
    if (z->classic) return classic_turn(p, delta);
    return ui_turn(z, delta);
}
static bool sc_push(const void *p)
{
    md_t *z = (md_t *)((const clap_plugin_t *)p)->plugin_data;
    if (z->classic) return classic_push(p);
    return ui_push(z);
}
