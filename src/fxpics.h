/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [fxpic] The big page's pictures after REVERB's room (fxpage.c includes this once; docs/FX_PICTURES_PLAN.md, UI_STYLE 0): DELAY's hallway, TAPE
 * ECHO's loop. One mesh each, from pic_a (values 0..1), pic_t (the time in s) and the track's last hits (pic_hit). */
static uint32_t pic_c(uint32_t c) { return skin_code_rgb(c, 0); }
static float pic_hit(const fxpage_model_t *m, int k, float *lv)   /* age of hit k in s, < 0 = none */
{
    *lv = m->anim_play ? m->pic_hit_lv[k] : 0.0f;
    return *lv > 0.02f ? m->pic_hit_t[k] : -1.0f;
}
static void pic_edge(uint32_t fr)
{
    mp_box(FXBIG_X, FXBIG_Y, FXBIG_W, 1, fr, 1.0f); mp_box(FXBIG_X, FXBIG_Y + FXBIG_H - 1, FXBIG_W, 1, fr, 1.0f);
    mp_box(FXBIG_X, FXBIG_Y + 1, 1, FXBIG_H - 2, fr, 1.0f); mp_box(FXBIG_X + FXBIG_W - 1, FXBIG_Y + 1, 1, FXBIG_H - 2, fr, 1.0f);
}
static void pic_seg(float x0, float y0, float x1, float y1, float w, uint32_t c, float a) { const float x[2] = {x0, x1}, y[2] = {y0, y1}; mp_line(x, y, 2, w, c, a); }
static void pic_handles(const fxpage_model_t *m, uint32_t rgb, uint32_t bg, const float *hx, const float *hy)
{
    const int n = m->eq_nbands, hot = m->eq_drag - 1;
    int i;
    for (i = 0; i < n; i++) {
        if (i == hot || n == 1) mp_ring(hx[i], hy[i], 15.5f, 17.0f, rgb, i == hot ? 0.8f : 0.45f);
        mp_ring(hx[i], hy[i], 0.0f, 12.5f, bg, 1.0f); mp_ring(hx[i], hy[i], 0.0f, 11.0f, i == hot ? 0xffffffu : rgb, 1.0f);
    }
}
static void pic_digits(const fxpage_model_t *m, const float *hx, const float *hy, emit_fn emit, void *ectx)   /* after mp_emit; one handle has no number */
{
    static const char *const DIG[4] = {"1", "2", "3", "4"};
    int i;
    if (m->eq_nbands > 1)
        for (i = 0; i < m->eq_nbands && i < 4; i++) text(emit, ectx, DIG[i], (int)(hx[i] + 0.5f) - 12, (int)(hy[i] + 0.5f) + 5, 24, 14, 13, BTN_XS, 1, i == m->eq_drag - 1 ? 0xff000000u : 0xffffffffu);
    if (m->eq_drag > 0 && m->eq_drag <= m->eq_nbands) big_readout(m, hx[m->eq_drag - 1], emit, ectx);
}

/* ---- DELAY: a hallway, one doorway per echo. Depth = time; TIME moves the first doorway (and so all of them), FEEDBACK is their height, HI CUT
 * dulls the later ones; a hit runs down the hall and lights each doorway as its echo sounds */
#define HALL_DOORS 40
static void big_hall(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), corner = pic_c(0x52616du);
    const uint32_t white = skin_day() ? rgb : 0xffffffu, bright = mp_mix(rgb, white, 0.12f), dull = mp_mix(bg, rgb, 0.42f);
    const float tau = m->pic_t, fb = m->pic_a[1], cut = 1.0f - m->pic_a[2], mix = m->pic_a[5], ht = (ROOM_U + ROOM_D) * 0.94f;
    float lit[HALL_DOORS], amp[HALL_DOORS], w[HALL_DOORS], hx[FXEQ_MAX], hy[FXEQ_MAX], a, lv, t;
    int n = 0, i, k, h, o0, o1;
    for (a = fb; n < HALL_DOORS && a >= 0.03f; a *= fb) {
        w[n] = hall_q((float)(n + 1) * tau);
        if (w[n] < HALL_BACK + 0.01f) break;
        amp[n] = a; lit[n++] = 0.0f;
    }
    for (h = 0; h < PIC_HITS; h++)
        if ((t = pic_hit(m, h, &lv)) >= 0.0f)
            for (k = 0; k < n; k++) { const float s = t - (float)(k + 1) * tau; if (s < 0.0f) break; if (s < 1.0f) { const float v = lv * expf(-4.5f * s); if (v > lit[k]) lit[k] = v; } }
    mp_begin();
    pic_edge(fr);
    o0 = room_loop(1.0f, 0.0f, mp_mix(bg, pic_c(0x141a20u), 0.9f), 1.0f); o1 = room_loop(HALL_BACK, 0.0f, bg, 1.0f); room_join(o0, o1);
    o1 = room_loop(HALL_BACK, 0.0f, bg, 1.0f); mp_q(o1, o1 + 1, o1 + 3, o1 + 2);
    mp_opaque();
    for (i = 1; i < 30; i++) {                                  /* the floor: a line each quarter second, a brighter one each second */
        const float q = hall_q(0.25f * i);
        if (q < HALL_BACK) break;
        mp_box(ROOM_CX - ROOM_W * q, (float)(int)(ROOM_CY + ROOM_D * q), 2.0f * ROOM_W * q, 1, pic_c(i & 3 ? 0x1f282fu : 0x3a4752u), 1.0f);
    }
    for (i = 0; i < 4; i++) {
        const float u = i & 1 ? ROOM_W : -ROOM_W, v = i & 2 ? ROOM_D : -ROOM_U;
        pic_seg(ROOM_CX + u, ROOM_CY + v, ROOM_CX + u * HALL_BACK, ROOM_CY + v * HALL_BACK, 1.3f, corner, 1.0f);
    }
    room_frame(HALL_BACK, 1.2f, corner, 1.0f);
    for (k = n - 1; k >= 0; k--) {                              /* the farthest first */
        const float q = w[k], fl = ROOM_CY + ROOM_D * q, dh = ht * q * amp[k], x0 = ROOM_CX - ROOM_W * HALL_DOOR * q, x1 = ROOM_CX + ROOM_W * HALL_DOOR * q;
        const float th = 20.0f * q > 2.0f ? 20.0f * q : 2.0f, hd = th < dh * 0.5f ? th : dh * 0.5f, dk = cut * (0.35f + 0.25f * k);
        const uint32_t c = mp_mix(bright, dull, dk > 1.0f ? 1.0f : dk), face = mp_mix(c, white, lit[k] * 0.45f), rim = mp_mix(c, white, 0.2f + lit[k] * 0.5f);
        float al = (0.22f + 0.5f * amp[k] + 0.7f * lit[k]) * (0.35f + 0.65f * mix), ar;
        al = al > 1.0f ? 1.0f : al; ar = al + 0.25f > 1.0f ? 1.0f : al + 0.25f;
        if (lit[k] > 0.05f && mp_room(4, 6)) {                  /* its light on the floor, toward us */
            const float q1 = q * 1.25f < 1.0f ? q * 1.25f : 1.0f, y1 = ROOM_CY + ROOM_D * q1, xa = ROOM_W * HALL_DOOR * q1, la = lit[k] * (0.3f + 0.7f * amp[k]) * 0.6f * (0.2f + 0.8f * mix);
            const int v = mp_nv;
            mp_p(x0, fl, c, la); mp_p(x1, fl, c, la); mp_p(ROOM_CX - xa, y1, c, 0.1f * la); mp_p(ROOM_CX + xa, y1, c, 0.1f * la); mp_q(v, v + 1, v + 2, v + 3);
        }
        mp_box(x0, fl - dh, th, dh, face, al); mp_box(x1 - th, fl - dh, th, dh, face, al); mp_box(x0 + th, fl - dh, x1 - x0 - 2.0f * th, hd, face, al);
        if (q > 0.12f) { mp_box(x0, fl - dh, 1, dh, rim, ar); mp_box(x1 - 1.0f, fl - dh, 1, dh, rim, ar); mp_box(x0 + 1.0f, fl - dh, x1 - x0 - 2.0f, 1, rim, ar); }
    }
    for (h = PIC_HITS - 1; h >= 0; h--)                          /* the hits on their way */
        if ((t = pic_hit(m, h, &lv)) >= 0.0f) {
            const float q = hall_q(t), av = lv * powf(fb > 0.02f ? fb : 0.02f, t / tau), dk = cut * (0.35f + 0.25f * t / tau);
            if (q > HALL_BACK && av > 0.03f) room_frame(q, 3.5f * (q > 0.4f ? q : 0.4f), mp_mix(mp_mix(bright, dull, dk > 1.0f ? 1.0f : dk), white, 0.35f), (av > 0.12f ? av : 0.12f) * (0.3f + 0.7f * mix));
        }
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    for (k = 0; k < n && k < 8 && w[k] > 0.2f; k++) {
        char s[4];
        snprintf(s, sizeof s, "%d", k + 1);
        if (k && w[k - 1] - w[k] < 0.05f) break;                /* too close together to read */
        text(emit, ectx, s, (int)(ROOM_CX - ROOM_W * HALL_DOOR * w[k]) - 30, (int)(ROOM_CY + ROOM_D * w[k]) - 2, 24, 14, w[k] > 0.6f ? 14 : w[k] > 0.35f ? 12 : 10, BTN_XS, 2, lit[k] > 0.3f ? 0xffffffffu : CAP_RGB);
    }
    pic_digits(m, hx, hy, emit, ectx);
}

/* ---- TAPE ECHO: the tape loop. The PLAY head's distance from REC = TIME, the return line's height = FEEDBACK; a hit is written at REC, rides the
 * tape, is heard at PLAY and written again, weaker. FLUTTER shakes the tape, DRIVE thickens the marks, TONE is their brightness */
#define TAPE_YB 352.0f
static float tape_wob(const fxpage_model_t *m, float x)
{
    const float d = (x - 84.0f) / 632.0f;
    return m->anim_play && d > 0.0f && d < 1.0f ? sinf(x * 0.045f + m->anim_t * 9.0f) * m->pic_a[4] * 5.0f * 4.0f * d * (1.0f - d) : 0.0f;
}
static void tape_mark(const fxpage_model_t *m, float x, float y, int top, float a, float al, uint32_t c)
{
    const float gap = 3.4f + m->pic_a[3] * 1.2f, w = 1.5f + m->pic_a[3] * 2.5f, wy = top ? tape_wob(m, x) : 0.0f;
    static const float SH[7] = {0.28f, 0.42f, 0.82f, 1.0f, 0.64f, 0.41f, 0.26f};   /* a hit: sudden, then fading */
    int j;
    for (j = 0; j < 7; j++) {
        const float xx = x - (float)(j - 3) * gap, h = SH[j] * 26.0f * a + 1.5f;
        if ((top && xx < TAPE_REC) || xx < 84.0f || xx > 716.0f) continue;
        mp_box(xx - w * 0.5f, y + wy - h * 0.62f, w, h, c, al);
    }
}
static void big_tape(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    enum { TOP = 41, ARC = 20 };
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu);
    const uint32_t tape = skin_day() ? 0x9c7a62u : 0x8a5a4cu, reel = pic_c(0x22292fu), rim = pic_c(0x46525du), hub = pic_c(0x7e8d9au), white = skin_day() ? rgb : 0xffffffu;
    const float tau = m->pic_t > 0.2f ? m->pic_t : 0.2f, fb = m->pic_a[1] * 1.1f > 0.97f ? 0.97f : m->pic_a[1] * 1.1f, mix = m->pic_a[5];
    const float px = TAPE_REC + 58.0f + 360.0f * (m->eq_nbands ? m->eq_band[0].freq_norm : 0.5f), sp = (px - TAPE_REC) / tau, t = m->anim_play ? m->anim_t : 0.0f;
    float xs[TOP + 2 * ARC + 2], ys[TOP + 2 * ARC + 2], hx[FXEQ_MAX], hy[FXEQ_MAX], flash = 0.0f, rec = 0.0f, lv, age, hyy;
    int i, k, h, n = 0;
    fxpage_eq_handles(m, hx, hy);
    hyy = TAPE_YB - 24.0f - 92.0f * m->pic_a[1];
    mp_begin();
    pic_edge(fr);
    mp_box(FXBIG_X + 1, FXBIG_Y + 1, FXBIG_W - 2, FXBIG_H - 2, bg, 1.0f);
    mp_opaque();
    for (i = 0; i <= ARC; i++) { const float q = 3.14159265f * i / ARC; xs[n] = 84.0f - 62.0f * sinf(q); ys[n++] = 268.0f + 84.0f * cosf(q); }     /* up the left reel */
    for (i = 1; i < TOP; i++) { const float x = 84.0f + 632.0f * i / TOP; xs[n] = x; ys[n++] = TAPE_TOP + tape_wob(m, x); }
    for (i = 0; i <= ARC; i++) { const float q = 3.14159265f * i / ARC; xs[n] = 716.0f + 62.0f * sinf(q); ys[n++] = 268.0f - 84.0f * cosf(q); }
    mp_line(xs, ys, n, 4.0f, tape, 1.0f);
    mp_box(84.0f, TAPE_YB - 2.0f, 632.0f, 4.0f, tape, 1.0f);
    for (i = 0; i < 2; i++) {
        const float cx = i ? 716.0f : 84.0f, cy = 268.0f;
        mp_ring(cx, cy, 0.0f, 54.0f, rim, 1.0f); mp_ring(cx, cy, 0.0f, 52.5f, reel, 1.0f);
        for (k = 0; k < 3; k++) { const float q = t * sp / 80.0f + k * 2.0943951f; mp_ring(cx + 27.0f * cosf(q), cy + 27.0f * sinf(q), 0.0f, 11.0f, bg, 1.0f); }
        mp_ring(cx, cy, 0.0f, 7.0f, hub, 1.0f);
    }
    for (h = PIC_HITS - 1; h >= 0; h--) {
        float a = 1.0f, dull = 1.0f;
        const float td = 0.65f + 0.35f * m->pic_a[2];
        if ((age = pic_hit(m, h, &lv)) < 0.0f) continue;
        for (k = 0; k < 24 && age >= 0.0f && a > 0.05f; k++, age -= tau, a *= fb, dull *= td) {   /* copy k, written k TIMEs after the hit */
            const float d = age * sp, x = TAPE_REC + d, s = a * lv;
            const uint32_t c = mp_mix(mp_mix(bg, rgb, 0.55f), mp_mix(rgb, white, 0.15f), dull);
            if (age < 0.13f && s > rec) rec = s;
            if (age >= tau && age < tau + 0.13f && s > flash) flash = s;
            if (x <= 712.0f) tape_mark(m, x, TAPE_TOP, 1, s, 0.35f + 0.65f * s, c);
            else if (x - 902.0f >= 0.0f && 712.0f - (x - 902.0f) > 96.0f) tape_mark(m, 712.0f - (x - 902.0f), TAPE_YB, 0, s, 0.6f * (616.0f - (x - 902.0f)) / 616.0f * (0.35f + 0.65f * s), c);   /* back along the bottom, fading */
        }
    }
    for (i = 0; i < 2; i++) {                                   /* the heads */
        const float x = i ? px : TAPE_REC, g = i ? flash : rec;
        mp_box(x - 13.0f, TAPE_TOP + 9.0f, 26.0f, 16.0f, pic_c(0x8f9ca8u), 1.0f); mp_box(x - 12.0f, TAPE_TOP + 10.0f, 24.0f, 14.0f, mp_mix(rim, white, g), 1.0f);
    }
    if (flash > 0.0f) mp_ring(px, TAPE_TOP, 15.0f + 18.0f * (1.0f - flash), 17.0f + 18.0f * (1.0f - flash), rgb, flash * (0.3f + 0.7f * mix));
    pic_seg(px, TAPE_TOP + 26.0f, px, hyy, 1.5f, hub, 1.0f);
    {                                                           /* what goes back to REC */
        const float X[6] = {px, TAPE_REC + 12.0f, TAPE_REC + 5.0f, TAPE_REC + 1.5f, TAPE_REC, TAPE_REC}, Y[6] = {hyy, hyy, hyy - 1.5f, hyy - 5.0f, hyy - 12.0f, TAPE_TOP + 48.0f};
        const float al = 0.2f + 0.5f * fb + 0.3f * flash;
        mp_line(X, Y, 6, 1.0f + fb * 4.0f, rgb, al > 1.0f ? 1.0f : al);
        pic_seg(TAPE_REC - 6.0f, TAPE_TOP + 56.0f, TAPE_REC, TAPE_TOP + 46.0f, 2.0f, rgb, 0.3f + 0.7f * fb); pic_seg(TAPE_REC, TAPE_TOP + 46.0f, TAPE_REC + 6.0f, TAPE_TOP + 56.0f, 2.0f, rgb, 0.3f + 0.7f * fb);
    }
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    text(emit, ectx, "REC", (int)TAPE_REC - 60, (int)TAPE_TOP + 23, 42, 14, 12, BTN_XS, 2, BTN_RGB);
    text(emit, ectx, "PLAY", (int)px + 18, (int)TAPE_TOP + 23, 42, 14, 12, BTN_XS, 0, BTN_RGB);
    if (px - TAPE_REC > 150.0f) text(emit, ectx, "FEEDBACK", (int)TAPE_REC, (int)hyy - 9, (int)(px - TAPE_REC), 12, 11, BTN_XS, 1, CAP_RGB);
    if (m->eq_drag == 0) text(emit, ectx, m->knob[0].value, (int)px + 22, (int)hyy + 5, 90, 16, 15, BTN_XS, 0, LIVE_RGB);
    pic_digits(m, hx, hy, emit, ectx);
}

/* ---- the movement effects. Their time axis is the rate itself: the first crest (trough) stands under the handle, always one whole cycle or more */
#define PIC_X0 (FXBIG_X + 1.0f)
#define PIC_W (FXBIG_W - 2.0f)
#define PIC_CY (FXBIG_Y + FXBIG_H * 0.5f)
#define PIC_BOT (FXBIG_Y + FXBIG_H - 1.0f)
#define PIC_WAVE 191
static const float *pic_xs(void)                                /* the 4 px columns */
{
    static float xs[PIC_WAVE];
    int i;
    if (xs[1] == 0.0f) for (i = 0; i < PIC_WAVE; i++) xs[i] = PIC_X0 + PIC_W * i / (PIC_WAVE - 1);
    return xs;
}
static float pic_sin(float p) { return sinf(p * 6.2831853f); }
static float pic_lfo(float p, float shape) { const float v = pic_sin(p), w = p - floorf(p); return v + ((w < 0.5f ? 1.0f : -1.0f) - v) * shape; }
static float pic_quarter(const fxpage_model_t *m) { return 190.0f - 166.0f * m->eq_band[0].freq_norm; }      /* px of a quarter cycle */
static float pic_now(const fxpage_model_t *m, float *cycles)    /* the moving line's place 0..1: whole cycles only, so it always sits on the real phase */
{
    const float c = PIC_W / (4.0f * pic_quarter(m)), n = floorf(c);
    *cycles = c;
    return fmodf(m->pic_ph, n < 1.0f ? 1.0f : n) / c;
}
static void pic_ground(uint32_t bg, uint32_t fr)
{
    mp_begin(); pic_edge(fr); mp_box(PIC_X0, FXBIG_Y + 1, PIC_W, FXBIG_H - 2, bg, 1.0f);
}
static void pic_times(void)
{
    int i;
    for (i = 1; i < 8; i++) mp_box((float)(int)(PIC_X0 + PIC_W * i / 8.0f), FXBIG_Y + 1, 1, FXBIG_H - 2, pic_c(i & 1 ? 0x15191du : 0x2b343cu), 1.0f);
}
/* TREMOLO: the level from LOUD down; AUTO PAN: the place between L and R */
static void big_lfo(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), white = skin_day() ? 0x202428u : 0xffffffu;
    const int pan = m->pic == PIC_PAN;
    const float dep = m->pic_a[1], sh = m->pic_a[2], off = pan ? 0.0f : m->pic_a[3] * 0.5f, *xs = pic_xs(), top = FXBIG_Y + 24.0f;
    float ya[PIC_WAVE], yb[PIC_WAVE], hx[FXEQ_MAX], hy[FXEQ_MAX], cyc, now = pic_now(m, &cyc);
    int i;
#define LFO_Y(p) (pan ? PIC_CY + 92.0f * dep * pic_lfo(p, sh) : top + 180.0f * dep * 0.5f * (1.0f + pic_lfo(p, sh)))
    for (i = 0; i < PIC_WAVE; i++) { const float p = cyc * i / (PIC_WAVE - 1); ya[i] = LFO_Y(p); yb[i] = off > 0.0f ? LFO_Y(p + off) : 0.0f; }
    pic_ground(bg, fr);
    pic_times();
    mp_box(PIC_X0, pan ? (float)(int)PIC_CY : top, PIC_W, 1, pic_c(0x3a4752u), 1.0f);
    mp_opaque();
    mp_area(xs, ya, PIC_WAVE, pan ? PIC_CY : PIC_BOT, rgb, 0.13f);
    if (off > 0.0f) mp_line(xs, yb, PIC_WAVE, 1.6f, rgb, 0.45f);
    mp_line(xs, ya, PIC_WAVE, 2.4f, rgb, 1.0f);
    if (m->anim_play) {
        const float x = PIC_X0 + PIC_W * now;
        mp_box(x - 0.5f, FXBIG_Y + 1, 1, FXBIG_H - 2, white, 0.25f);
        if (off > 0.0f) mp_ring(x, LFO_Y(cyc * now + off), 0.0f, 4.0f, mp_mix(bg, rgb, 0.6f), 1.0f);
        mp_ring(x, LFO_Y(cyc * now), 0.0f, 6.0f, white, 1.0f);
    }
#undef LFO_Y
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    text(emit, ectx, pan ? "L" : "LOUD", FXBIG_X + 8, FXBIG_Y + 17, 60, 12, 11, BTN_XS, 0, CAP_RGB);
    text(emit, ectx, pan ? "R" : "QUIET", FXBIG_X + 8, FXBIG_Y + FXBIG_H - 8, 60, 12, 11, BTN_XS, 0, CAP_RGB);
    pic_digits(m, hx, hy, emit, ectx);
}
/* CHORUS: two voices drifting over your sound; DELAY = how far away they are */
static float chorus_mid(const fxpage_model_t *m) { return PIC_CY + 26.0f - 40.0f * m->pic_a[3]; }
static void big_chorus(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), white = skin_day() ? 0x202428u : 0xffffffu;
    const uint32_t second = mp_mix(rgb, skin_day() ? 0x000000u : 0xffffffu, 0.4f), grey = pic_c(0x8f9ca8u);
    const float amp = 62.0f * m->pic_a[1], cy = chorus_mid(m), off = m->pic_a[2] * 0.5f, mix = m->pic_a[5], *xs = pic_xs(), dry = PIC_BOT - 24.0f;
    float ya[PIC_WAVE], yb[PIC_WAVE], hx[FXEQ_MAX], hy[FXEQ_MAX], cyc, now = pic_now(m, &cyc);
    int i;
    for (i = 0; i < PIC_WAVE; i++) { const float p = cyc * i / (PIC_WAVE - 1); ya[i] = cy - amp * pic_sin(p); yb[i] = cy - amp * pic_sin(p + off); }
    pic_ground(bg, fr);
    pic_times();
    mp_box(PIC_X0, dry - 1.0f, PIC_W, 2, grey, 1.0f);
    mp_opaque();
    if (off > 0.0f) mp_line(xs, yb, PIC_WAVE, 2.0f, second, 0.25f + 0.5f * mix);
    mp_line(xs, ya, PIC_WAVE, 2.4f, rgb, 0.35f + 0.65f * mix);
    if (m->anim_play) {
        const float x = PIC_X0 + PIC_W * now, y0 = cy - amp * pic_sin(cyc * now), y1 = cy - amp * pic_sin(cyc * now + off);
        mp_box(x - 0.5f, y0 < y1 ? y0 : y1, 1, dry - (y0 < y1 ? y0 : y1), rgb, 0.4f);
        mp_ring(x, y1, 0.0f, 6.0f, second, 1.0f); mp_ring(x, y0, 0.0f, 6.0f, rgb, 1.0f); mp_ring(x, dry, 0.0f, 4.0f, white, 1.0f);
    }
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    text(emit, ectx, "YOUR SOUND", FXBIG_X + 8, FXBIG_Y + FXBIG_H - 9, 120, 12, 11, BTN_XS, 0, CAP_RGB);
    pic_digits(m, hx, hy, emit, ectx);
}
/* FLANGER: the comb's teeth (0 .. 5 kHz), PHASER: its three dips (20 Hz .. 20 kHz); the second line = the right side (PHASE) */
#define COMB_N 381
static float comb_y(float db) { const float y = FXBIG_Y + 16.0f + (18.0f - db) / 48.0f * (FXBIG_H - 26.0f); return y < FXBIG_Y + 3.0f ? FXBIG_Y + 3.0f : y > PIC_BOT - 2.0f ? PIC_BOT - 2.0f : y; }
static float comb_at(float c, float s, float fb, float w)       /* dry (1 - w) + w * z / (1 - fb z), z = c + i s, as a height */
{
    const float dr = 1.0f - fb * c, di = -fb * s, d = 1.0f / (dr * dr + di * di), re = 1.0f - w + w * (c * dr + s * di) * d, im = w * (s * dr - c * di) * d;
    return comb_y(10.0f * log10f(re * re + im * im + 1.5e-4f));
}
static void big_comb(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    static float xs[COMB_N], fq[COMB_N], ya[COMB_N], yb[COMB_N];
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), second = mp_mix(rgb, skin_day() ? 0x000000u : 0xffffffu, 0.4f);
    const int ph = m->pic == PIC_PHASER;
    const float w = m->pic_a[5] * 0.5f, fb = (ph ? 0.85f : 0.92f) * m->pic_a[4], width = m->pic_a[1], off = m->pic_a[2] * 0.5f;
    const float top = 300.0f * powf(60.0f, m->pic_a[3]), low = top * powf(0.01f, width) > 20.0f ? top * powf(0.01f, width) : 20.0f, d0 = (0.1f + 6.9f * m->pic_a[3]) * 0.001f;
    float hx[FXEQ_MAX], hy[FXEQ_MAX];
    int i, side;
    if (xs[1] == 0.0f) for (i = 0; i < COMB_N; i++) { xs[i] = PIC_X0 + PIC_W * i / (COMB_N - 1); fq[i] = 20.0f * powf(1000.0f, (float)i / (COMB_N - 1)); }
    for (side = 0; side < 2; side++) {
        const float u = 0.5f + 0.5f * pic_sin((m->anim_play ? m->pic_ph : 0.0f) + side * off), f = low + (top - low) * u * u * u, d = d0 * (1.0f - 0.9f * width * (1.0f - u));
        float *y = side ? yb : ya;
        const int st = side ? 2 : 1;                            /* the fainter line: every other point */
        if (side && off <= 0.0f) break;
        for (i = 0; i < COMB_N; i += st) {
            const float a = ph ? -12.0f * atanf(fq[i] / f) : -6.2831853f * 5000.0f * i / (COMB_N - 1) * d;
            y[i / st] = comb_at(cosf(a), sinf(a), fb, w);
        }
    }
    pic_ground(bg, fr);
    if (ph) {
        static const float LINES[8] = {50, 100, 200, 500, 1000, 2000, 5000, 10000};
        const float xa = big_x(log10f(low / 20.0f) / 3.0f), xb = big_x(log10f((top < 20000.0f ? top : 20000.0f) / 20.0f) / 3.0f);
        mp_box(xa, FXBIG_Y + 1, xb - xa, FXBIG_H - 2, mp_mix(bg, rgb, 0.09f), 1.0f);        /* how far it sweeps */
        for (i = 0; i < 8; i++) mp_box((float)(int)big_x(log10f(LINES[i] / 20.0f) / 3.0f), FXBIG_Y + 1, 1, FXBIG_H - 2, pic_c(i == 1 || i == 4 || i == 7 ? 0x2b343cu : 0x15191du), 1.0f);
    } else for (i = 1; i < 5; i++) mp_box((float)(int)(PIC_X0 + PIC_W * i / 5.0f), FXBIG_Y + 1, 1, FXBIG_H - 2, pic_c(0x2b343cu), 1.0f);
    mp_box(PIC_X0, (float)(int)comb_y(0.0f), PIC_W, 1, pic_c(0x3a4752u), 1.0f);
    mp_opaque();
    if (off > 0.0f) {
        static float x2[COMB_N / 2 + 1];
        if (x2[0] == 0.0f) for (i = 0; i <= COMB_N / 2; i++) x2[i] = xs[2 * i];
        mp_line(x2, yb, COMB_N / 2 + 1, 1.4f, second, 0.4f);
    }
    mp_area(xs, ya, COMB_N, PIC_BOT, rgb, 0.15f);
    mp_line(xs, ya, COMB_N, 2.2f, rgb, 1.0f);
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    for (i = 1; i < (ph ? 4 : 5); i++) {
        static const char *const K[4] = {"1K", "2K", "3K", "4K"}, *const F[3] = {"100", "1K", "10K"};
        const float x = ph ? big_x((i - 1.0f + 0.69897f) / 3.0f) : PIC_X0 + PIC_W * i / 5.0f;
        text(emit, ectx, ph ? F[i - 1] : K[i - 1], (int)x + 5, FXBIG_Y + FXBIG_H - 6, 30, 12, 11, BTN_XS, 0, CAP_RGB);
    }
    pic_digits(m, hx, hy, emit, ectx);
}
/* RING MOD: your sound (grey) and what the tone makes of it; FREQUENCY sideways, DEPTH = how much RATE wobbles the tone */
static void big_ring(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    static float xs[COMB_N], ya[COMB_N], up[PIC_WAVE], dn[PIC_WAVE];
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), grey = pic_c(0x5a6772u);
    const float t = m->anim_play ? m->anim_t : 0.0f, mix = m->pic_a[5], lev = m->anim_play ? 0.35f + 0.65f * m->anim_a[5] : 0.8f;
    const float cyc = (2.0f + 38.0f * m->pic_a[0]) * (1.0f + 0.35f * m->pic_a[1] * pic_sin(m->anim_play ? m->pic_ph : 0.0f));
    float hx[FXEQ_MAX], hy[FXEQ_MAX];
    int i;
    if (xs[1] == 0.0f) for (i = 0; i < COMB_N; i++) xs[i] = PIC_X0 + PIC_W * i / (COMB_N - 1);
    for (i = 0; i < COMB_N; i++) {
        const float k = (float)i / (COMB_N - 1), e = 90.0f * lev * sinf(k * 9.0f + t) * (0.75f + 0.25f * sinf(k * 17.0f - t * 2.0f));
        ya[i] = PIC_CY - e * (1.0f - mix + mix * pic_sin(cyc * k + 0.48f * t));
        if (!(i & 1)) { up[i / 2] = PIC_CY - fabsf(e); dn[i / 2] = PIC_CY + fabsf(e); }
    }
    pic_ground(bg, fr);
    mp_between(pic_xs(), up, dn, PIC_WAVE, pic_c(0x1b2228u), 1.0f);
    mp_box(PIC_X0, (float)(int)PIC_CY, PIC_W, 1, pic_c(0x3a4752u), 1.0f);
    mp_opaque();
    mp_line(pic_xs(), up, PIC_WAVE, 1.3f, grey, 1.0f); mp_line(pic_xs(), dn, PIC_WAVE, 1.3f, grey, 1.0f);
    mp_line(xs, ya, COMB_N, 2.0f, rgb, 1.0f);
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    pic_digits(m, hx, hy, emit, ectx);
}

/* ---- dynamics: the last three seconds as they were (fx/DynTap.h): grey = in, the track's colour = out, amber from the top = what is held back */
#define AMBER 0xe8a230u
static void pic_box(float x, float y, float w, float h, uint32_t bg, uint32_t fr) { mp_box(x, y, w, h, fr, 1.0f); mp_box(x + 1, y + 1, w - 2, h - 2, bg, 1.0f); }
static void dyn_time(const fxpage_model_t *m, float x0, float w, float top, float bot, float gain, float per_db, uint32_t rgb)
{
    static float xs[FXDYN_N], yi[FXDYN_N], yo[FXDYN_N], yg[FXDYN_N];
    const float y0 = FXBIG_Y + 6.0f, h = FXBIG_H - 12.0f, base = PIC_BOT;
    int i;
    for (i = 0; i < FXDYN_N; i++) {
        float a = (top - m->dyn_in[i] - gain) / (top - bot), b = (top - m->dyn_out[i]) / (top - bot), g = -m->dyn_gr[i] * per_db;
        xs[i] = x0 + w * i / (FXDYN_N - 1);
        yi[i] = a > 1.0f ? base - 0.5f : y0 + (a < 0.0f ? 0.0f : a) * h; yo[i] = b > 1.0f ? base - 1.5f : y0 + (b < 0.0f ? 0.0f : b) * h;
        yg[i] = FXBIG_Y + 1.0f + (g > FXBIG_H - 4.0f ? FXBIG_H - 4.0f : g);
    }
    mp_area(xs, yi, FXDYN_N, base, pic_c(0x222b33u), 1.0f);
    mp_opaque();
    mp_line(xs, yi, FXDYN_N, 1.2f, pic_c(0x3f4c57u), 1.0f);
    mp_line(xs, yo, FXDYN_N, 2.0f, rgb, 1.0f);
    if (m->dyn_live) { mp_area(xs, yg, FXDYN_N, FXBIG_Y + 1.0f, AMBER, 0.35f); mp_line(xs, yg, FXDYN_N, 1.0f, AMBER, 1.0f); }
}
static void dyn_meters(const fxpage_model_t *m, uint32_t rgb)     /* IN, GR, OUT at x 704, 732, 760: 60 dB (GR 20) */
{
    const float top = 166.0f, h = PIC_BOT - 166.0f, v[3] = {(m->dyn_now[0] + 60.0f) / 60.0f, -m->dyn_now[1] / 20.0f, (m->dyn_now[2] + 60.0f) / 60.0f};
    int i;
    for (i = 0; i < 3; i++) {
        const float k = v[i] < 0.0f ? 0.0f : v[i] > 1.0f ? 1.0f : v[i];
        mp_box(704.0f + 28.0f * i, top, 16.0f, h, pic_c(0x2d3339u), 1.0f);
        mp_box(704.0f + 28.0f * i, i == 1 ? top : top + h * (1.0f - k), 16.0f, h * k, i == 0 ? pic_c(0x8f9ca8u) : i == 1 ? AMBER : rgb, 1.0f);
    }
}
static void dyn_names(emit_fn emit, void *ectx)
{
    static const char *const N[3] = {"IN", "GR", "OUT"};
    int i;
    for (i = 0; i < 3; i++) text(emit, ectx, N[i], 698 + 28 * i, 160, 28, 12, 10, BTN_XS, 1, CAP_RGB);
}
static void dyn_scale(const char *const *t, const float *y, int n, int x, emit_fn emit, void *ectx) { int i; for (i = 0; i < n; i++) text(emit, ectx, t[i], x, (int)y[i] - 3, 30, 12, 10, BTN_XS, 0, CAP_RGB); }
/* COMPRESSOR, GLUE: what goes in against what comes out (1 THRESHOLD, 2 RATIO) + the time view */
static void big_comp(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), grid = pic_c(0x1b2126u), white = skin_day() ? 0x202428u : 0xffffffu;
    const float th = comp_thr(m, m->eq_band[0].freq_norm), k1 = 1.0f - 1.0f / comp_ratio(m, m->eq_band[1].freq_norm), kn = m->pic == PIC_GLUE ? 6.0f : m->sel_c ? 9.0f : 0.0f;
    static const char *const T[4] = {"-12", "-24", "-36", "-48"};
    float xs[61], ys[61], hx[FXEQ_MAX], hy[FXEQ_MAX], ty[4];
    int i;
    mp_begin();
    pic_box(FXBIG_X, FXBIG_Y, COMP_W, FXBIG_H, bg, fr); pic_box(FXBIG_X + COMP_W + 8, FXBIG_Y, 440, FXBIG_H, bg, fr);
    for (i = 0; i < 4; i++) {
        ty[i] = comp_y(-12.0f * (i + 1));
        mp_box(FXBIG_X + 1, (float)(int)ty[i], COMP_W - 2, 1, grid, 1.0f); mp_box((float)(int)comp_x(-12.0f * (i + 1)), FXBIG_Y + 1, 1, FXBIG_H - 2, grid, 1.0f);
        mp_box(FXBIG_X + COMP_W + 9, (float)(int)ty[i], 438, 1, grid, 1.0f);
    }
    dyn_meters(m, rgb);
    dyn_time(m, FXBIG_X + COMP_W + 9.0f, 438.0f, 0.0f, -60.0f, 0.0f, 3.5f, rgb);
    pic_seg(comp_x(-60.0f), comp_y(-60.0f), comp_x(0.0f), comp_y(0.0f), 1.0f, pic_c(0x3a4752u), 1.0f);
    for (i = 0; i <= 60; i++) {
        const float l = -60.0f + i, e = l - th, o = kn > 0.0f && fabsf(e) < kn ? (e + kn) * (e + kn) / (4.0f * kn) : e > 0.0f ? e : 0.0f;
        xs[i] = comp_x(l); ys[i] = comp_y(l - o * k1);
    }
    mp_line(xs, ys, 61, 2.4f, rgb, 1.0f);
    mp_box(comp_x(th), (float)(int)comp_y(th), FXBIG_X + COMP_W + 447.0f - comp_x(th), 1, white, 0.5f);
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    dyn_scale(T, ty, 4, FXBIG_X + COMP_W + 14, emit, ectx);
    dyn_names(emit, ectx);
    pic_digits(m, hx, hy, emit, ectx);
}
/* LIMITER, MAXIMIZER: the sound after GAIN (1) against the CEILING (2) */
static void big_limit(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), white = skin_day() ? 0x202428u : 0xffffffu;
    const float gain = 24.0f * m->eq_band[0].freq_norm, yc = lim_y(lim_ceil(m, m->eq_band[1].freq_norm));
    static const char *const T[4] = {"+12", "0", "-12", "-24"};
    float hx[FXEQ_MAX], hy[FXEQ_MAX], ty[4];
    int i;
    mp_begin();
    pic_box(FXBIG_X, FXBIG_Y, LIM_W, FXBIG_H, bg, fr);
    for (i = 0; i < 4; i++) { ty[i] = lim_y(12.0f - 12.0f * i); mp_box(FXBIG_X + 1, (float)(int)ty[i], LIM_W - 2, 1, pic_c(i == 1 ? 0x3a4752u : 0x1b2126u), 1.0f); }
    dyn_meters(m, rgb);
    dyn_time(m, FXBIG_X + 1.0f, LIM_W - 2.0f, 26.0f, -34.0f, gain, 3.6f, rgb);
    mp_box(FXBIG_X + 1, FXBIG_Y + 1, LIM_W - 2, yc - FXBIG_Y - 1.0f, skin_day() ? 0xffffffu : 0x000000u, 0.25f);
    mp_box(FXBIG_X + 1, (float)(int)yc, LIM_W - 2, 1.5f, white, 1.0f);
    fxpage_eq_handles(m, hx, hy);
    mp_box(hx[0] + 12.0f, (float)(int)hy[0], 54.0f, 1, rgb, 0.7f);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    dyn_scale(T, ty, 4, FXBIG_X + 6, emit, ectx);
    text(emit, ectx, "CEILING", FXBIG_X + LIM_W - 120, (int)yc - 6, 80, 12, 11, BTN_XS, 2, BTN_RGB);
    dyn_names(emit, ectx);
    pic_digits(m, hx, hy, emit, ectx);
}
/* TRANSIENT: one hit, close up (one second): grey = your sound, the track's colour = after; the dot runs with each hit of the track */
static float tr_y(float v) { return PIC_BOT - 11.0f - (v < 0.0f ? 0.0f : v > 1.9f ? 1.9f : v) * 108.0f; }
static void big_transient(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    enum { N = 171 };
    static float xs[N], ya[N], yb[N];
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), white = skin_day() ? 0x202428u : 0xffffffu;
    float hx[FXEQ_MAX], hy[FXEQ_MAX], lv, t = pic_hit(m, 0, &lv);
    int i;
    for (i = 0; i < N; i++) { const float u = 1.08f * i / (N - 1); xs[i] = TR_X0 + 660.0f * u; ya[i] = tr_y(tr_env(u)); yb[i] = tr_y(tr_after(m, u)); }
    pic_ground(bg, fr);
    for (i = 0; i <= 6; i++) mp_box(TR_X0 + 110.0f * i, FXBIG_Y + 1, 1, FXBIG_H - 13, pic_c(0x1b2126u), 1.0f);
    mp_area(xs, ya, N, PIC_BOT - 11.0f, pic_c(0x222b33u), 1.0f);
    mp_box(PIC_X0, PIC_BOT - 11.0f, PIC_W, 1, pic_c(0x3a4752u), 1.0f);
    mp_opaque();
    if (m->pic_a[5] > 0.5f) mp_box(PIC_X0, tr_y(0.95f), PIC_W, 1, white, 0.5f);        /* CLIP */
    mp_line(xs, ya, N, 1.4f, pic_c(0x6a7884u), 1.0f);
    mp_area(xs, yb, N, PIC_BOT - 11.0f, rgb, 0.16f);
    mp_line(xs, yb, N, 2.4f, rgb, 1.0f);
    if (t >= 0.0f && t < 1.02f) { const float x = TR_X0 + 660.0f * t; mp_box(x - 0.5f, FXBIG_Y + 1, 1, FXBIG_H - 13, white, 0.25f); mp_ring(x, tr_y(tr_after(m, t)), 0.0f, 5.0f, white, 1.0f); }
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    pic_digits(m, hx, hy, emit, ectx);
}
/* DUCKER: how far and how long the source pushes this track down; the dot runs with each trigger */
static float duck_bend(float u, float n) { const float c = powf(100.0f, 2.0f * n - 1.0f); return fabsf(c - 1.0f) < 0.02f ? u : (powf(c, u) - 1.0f) / (c - 1.0f); }
static float duck_at(const fxpage_model_t *m, float x, float xa, float xr)       /* what is left of the track */
{
    const float dp = m->pic_a[5];
    if (x < DUCK_X0 || x >= xr) return 1.0f;
    return x < xa ? 1.0f - dp * duck_bend((x - DUCK_X0) / (xa - DUCK_X0), m->pic_a[1]) : 1.0f - dp * (1.0f - duck_bend((x - xa) / (xr - xa), m->pic_a[3]));
}
static void big_duck(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), src = m->src_track > 0 ? m->src_color & 0xffffffu : pic_c(0x5a6772u), white = skin_day() ? 0x202428u : 0xffffffu;
    const float xa = duck_xa(m->eq_band[0].freq_norm), xr = duck_xr(xa, m->eq_band[1].freq_norm);
    float xs[PIC_WAVE + 3], yw[PIC_WAVE + 3], yd[PIC_WAVE + 3], yg[PIC_WAVE + 3], hx[FXEQ_MAX], hy[FXEQ_MAX], ex[3];
    int i, n = 0, e = 0;
    ex[0] = DUCK_X0; ex[1] = xa; ex[2] = xr;
    for (i = 0; i < PIC_WAVE; i++) {                            /* the columns + the exact corners */
        const float x = PIC_X0 + PIC_W * i / (PIC_WAVE - 1);
        while (e < 3 && ex[e] <= x) { if (ex[e] < x - 0.01f) xs[n++] = ex[e]; e++; }
        xs[n++] = x;
    }
    for (i = 0; i < n; i++) { const float g = duck_at(m, xs[i], xa, xr), v = 0.62f + 0.2f * sinf(xs[i] * 0.045f) + 0.14f * sinf(xs[i] * 0.11f); yw[i] = DUCK_Y(v); yd[i] = DUCK_Y(v * g); yg[i] = DUCK_Y(g); }
    pic_ground(bg, fr);
    mp_area(xs, yw, n, DUCK_Y(0.0f), pic_c(0x1b2228u), 1.0f);
    for (i = 0; i < 3; i++) mp_box(PIC_X0, (float)(int)DUCK_Y(0.5f * i), PIC_W, 1, pic_c(i == 1 ? 0x1b2126u : 0x3a4752u), 1.0f);
    mp_opaque();
    mp_line(xs, yw, n, 1.2f, pic_c(0x3f4c57u), 1.0f);
    mp_area(xs, yd, n, DUCK_Y(0.0f), rgb, 0.3f);
    mp_box(DUCK_X0 - 0.75f, FXBIG_Y + 1, 1.5f, DUCK_Y(0.0f) - FXBIG_Y - 1.0f, src, 1.0f);
    mp_line(xs, yg, n, 2.4f, rgb, 1.0f);
    if (m->anim_play && m->pic_trig >= 0.0f && m->pic_trig < m->pic_t + m->pic_t2) {
        const float x = m->pic_trig < m->pic_t ? DUCK_X0 + (xa - DUCK_X0) * m->pic_trig / m->pic_t : xa + (xr - xa) * (m->pic_trig - m->pic_t) / m->pic_t2;
        mp_ring(x, DUCK_Y(duck_at(m, x, xa, xr)), 0.0f, 6.0f, white, 1.0f);
    }
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    text(emit, ectx, m->src_track > 0 ? m->box1_text : "NO SOURCE", (int)DUCK_X0 + 6, FXBIG_Y + FXBIG_H - 20, 90, 12, 11, BTN_XS, 0, m->src_track > 0 ? 0xff000000u | src : CAP_RGB);
    pic_digits(m, hx, hy, emit, ectx);
}

/* ---- AUTO WAH: the peak jumps up with the sound and slides back: 1 where it rests (FREQUENCY, RESONANCE), 2 how far it can go (RANGE) */
static void big_wah(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    static float fq[PIC_WAVE];
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu);
    const float f0 = wah_hz(m->pic_a[1]), q = wah_q(m->pic_a[3]), mix = m->pic_a[5], e = m->anim_play ? m->pic_env : 0.0f, *xs = pic_xs();
    float ya[PIC_WAVE], yb[PIC_WAVE], hx[FXEQ_MAX], hy[FXEQ_MAX];
    int i, s;
    if (fq[0] == 0.0f) for (i = 0; i < PIC_WAVE; i++) fq[i] = 20.0f * powf(1000.0f, (float)i / (PIC_WAVE - 1));
    for (s = 0; s < 2; s++) {
        const float f = s ? f0 * powf(2.0f, WAH_OCT * m->pic_a[2] * e) : f0;
        for (i = 0; i < PIC_WAVE; i++) {
            const float r = fq[i] / f, a = 1.0f - r * r, b = r / q, d = 1.0f / (a * a + b * b), re = r * b * d * mix + 1.0f - mix, im = r * a * d * mix;   /* a band: its peak = Q */
            (s ? yb : ya)[i] = wah_y(10.0f * log10f(re * re + im * im + 1e-6f));
        }
    }
    pic_ground(bg, fr);
    { const float x1 = big_x(log10f(f0 / 20.0f) / 3.0f), x2 = big_x(log10f(wah_top(m) / 20.0f) / 3.0f); mp_box(x1, FXBIG_Y + 1, x2 - x1, FXBIG_H - 2, mp_mix(bg, rgb, 0.09f), 1.0f); mp_box(x2, FXBIG_Y + 1, 1, FXBIG_H - 2, mp_mix(bg, rgb, 0.6f), 1.0f); }
    for (i = 0; i < 3; i++) mp_box((float)(int)big_x((0.69897f + i) / 3.0f), FXBIG_Y + 1, 1, FXBIG_H - 2, pic_c(0x2b343cu), 1.0f);
    mp_box(PIC_X0, (float)(int)wah_y(0.0f), PIC_W, 1, pic_c(0x3a4752u), 1.0f);
    mp_opaque();
    mp_line(xs, ya, PIC_WAVE, 1.4f, pic_c(0x6a7884u), 1.0f);
    mp_area(xs, yb, PIC_WAVE, PIC_BOT, rgb, 0.13f);
    mp_line(xs, yb, PIC_WAVE, 2.4f, rgb, 1.0f);
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    text(emit, ectx, "100", (int)big_x(0.69897f / 3.0f) + 5, FXBIG_Y + FXBIG_H - 6, 30, 12, 11, BTN_XS, 0, CAP_RGB);
    text(emit, ectx, "1K", (int)big_x(1.69897f / 3.0f) + 5, FXBIG_Y + FXBIG_H - 6, 30, 12, 11, BTN_XS, 0, CAP_RGB);
    text(emit, ectx, "10K", (int)big_x(2.69897f / 3.0f) + 5, FXBIG_Y + FXBIG_H - 6, 30, 12, 11, BTN_XS, 0, CAP_RGB);
    pic_digits(m, hx, hy, emit, ectx);
}
/* ---- DISTORTION: the bend (1 DRIVE), what it does to a wave, and the part of the sound it takes (2 LO, 3 HI, 4 TONE) */
static void big_dist(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    enum { N = 265 };
    static float xs[N], ya[N], yb[N];
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), grid = pic_c(0x24292eu), white = skin_day() ? 0x202428u : 0xffffffu;
    const float dr = m->pic_a[0], k = 1.0f + 24.0f * dr * dr, nk = 1.0f / tanhf(k * 0.6f > 1.0f ? k * 0.6f : 1.0f), mix = m->pic_a[5], t = m->anim_play ? m->anim_t : 0.0f, lev = m->anim_play ? 0.3f + 0.7f * m->anim_a[5] : 0.8f;
    const float lo = m->pic_a[2] < m->pic_a[3] ? m->pic_a[2] : m->pic_a[3], hi = m->pic_a[2] < m->pic_a[3] ? m->pic_a[3] : m->pic_a[2];
    float cx[81], cy[81], hx[FXEQ_MAX], hy[FXEQ_MAX];
    int i;
    for (i = 0; i <= 80; i++) { const float u = -1.0f + i / 40.0f; float v = tanhf(u * k) * nk; v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v; cx[i] = 131.0f + 104.0f * u; cy[i] = PIC_CY - 98.0f * v; }
    for (i = 0; i < N; i++) {
        const float u = (float)i / (N - 1), v = lev * (0.7f * sinf(u * 31.0f + t * 2.0f) + 0.25f * sinf(u * 93.0f + t * 5.0f)) * (0.6f + 0.4f * sinf(u * 6.3f + t));
        float o = tanhf(v * k) * nk;
        o = o > 1.05f ? 1.05f : o < -1.05f ? -1.05f : o;
        xs[i] = 253.0f + 528.0f * u; ya[i] = DIST_WY - v * 52.0f; yb[i] = DIST_WY - 52.0f * (v * (1.0f - mix) + o * mix);
    }
    mp_begin();
    pic_box(FXBIG_X, FXBIG_Y, 226, FXBIG_H, bg, fr); pic_box(252, FXBIG_Y, 530, 126, bg, fr); pic_box(252, DIST_BY, 530, DIST_BH, bg, fr);
    mp_box(FXBIG_X + 1, PIC_CY, 224, 1, grid, 1.0f); mp_box(131, FXBIG_Y + 1, 1, FXBIG_H - 2, grid, 1.0f); mp_box(253, DIST_WY, 528, 1, grid, 1.0f);
    mp_box(dist_x(lo), DIST_BY + 1, dist_x(hi) - dist_x(lo), DIST_BH - 2, mp_mix(bg, rgb, 0.22f), 1.0f);
    for (i = 0; i < 3; i++) mp_box((float)(int)dist_x((0.69897f + i) / 3.0f), DIST_BY + 1, 1, DIST_BH - 2, pic_c(0x2b343cu), 1.0f);
    mp_box(dist_x(lo) - 1.0f, DIST_BY + 1, 2, DIST_BH - 2, rgb, 1.0f); mp_box(dist_x(hi) - 1.0f, DIST_BY + 1, 2, DIST_BH - 2, rgb, 1.0f);
    mp_opaque();
    pic_seg(131.0f - 98.0f, PIC_CY + 98.0f, 131.0f + 98.0f, PIC_CY - 98.0f, 1.0f, pic_c(0x3a4752u), 1.0f);
    mp_line(cx, cy, 81, 2.4f, rgb, 1.0f);
    mp_line(xs, ya, N, 1.4f, pic_c(0x5a6772u), 1.0f); mp_line(xs, yb, N, 2.2f, rgb, 1.0f);
    for (i = 0; i <= 80; i++) { const float n = i / 80.0f, r = powf(1000.0f, n - m->pic_a[1]), d = 10.0f * log10f(1.0f + r * r * r * r); cx[i] = dist_x(n); cy[i] = DIST_BY + 20.0f + 1.6f * (d > 42.0f ? 42.0f : d); }
    mp_line(cx, cy, 81, 1.5f, white, 0.8f);
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    text(emit, ectx, "100", (int)dist_x(0.69897f / 3.0f) + 5, FXBIG_Y + FXBIG_H - 6, 30, 12, 10, BTN_XS, 0, CAP_RGB);
    text(emit, ectx, "1K", (int)dist_x(1.69897f / 3.0f) + 5, FXBIG_Y + FXBIG_H - 6, 30, 12, 10, BTN_XS, 0, CAP_RGB);
    text(emit, ectx, "10K", (int)dist_x(2.69897f / 3.0f) + 5, FXBIG_Y + FXBIG_H - 6, 30, 12, 10, BTN_XS, 0, CAP_RGB);
    pic_digits(m, hx, hy, emit, ectx);
}
/* ---- TAPE (saturation): grey = your sound, the track's colour = what the tape does to it; up = DRIVE, sideways = TONE */
static float sat_bend(int c, float x)
{
    if (c == 0) return x > 3.0f ? 1.0f : x < -3.0f ? -1.0f : x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
    if (c == 1) { const float o = 0.29126f, y = x + 0.3f; return ((y > 3.0f ? 1.0f : y < -3.0f ? -1.0f : y * (27.0f + y * y) / (27.0f + 9.0f * y * y)) - o) / 0.9151f; }
    { const float u = 2.0f * x / 3.0f, v = u > 1.0f ? 1.0f : u < -1.0f ? -1.0f : u; return 1.5f * (v - v * v * v / 3.0f); }
}
static void big_sat(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    static float xs[COMB_N], ya[COMB_N], yb[COMB_N], in[COMB_N], out[COMB_N];
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), tape = skin_day() ? 0x9c7a62u : 0x8a5a4cu;
    const float t = m->anim_play ? m->anim_t : 0.0f, dr = m->pic_a[1], pre = powf(10.0f, dr * 24.0f / 20.0f), mix = m->pic_a[4], tone = m->pic_a[3] * 2.0f - 1.0f, lev = m->anim_play ? 0.3f + 0.7f * m->anim_a[5] : 0.85f, mid = FXBIG_Y + 92.0f;
    const int ch = (int)(m->pic_a[0] * 2.0f + 0.5f);
    float a = 1e-6f, b = 1e-6f, g, l, hx[FXEQ_MAX], hy[FXEQ_MAX];
    int i, k;
    if (xs[1] == 0.0f) for (i = 0; i < COMB_N; i++) xs[i] = PIC_X0 + PIC_W * i / (COMB_N - 1);
    for (i = 0; i < COMB_N; i++) {
        const float u = (float)i / (COMB_N - 1), x = lev * (0.72f * sinf(u * 25.1f + t * 2.0f) + 0.22f * sinf(u * 75.4f + t * 6.0f)) * (0.62f + 0.38f * sinf(u * 6.3f + t));
        in[i] = x; out[i] = dr < 0.005f ? x : sat_bend(ch, x * pre); a += x * x; b += out[i] * out[i];
    }
    g = m->pic_a[2] > 0.5f ? sqrtf(a / b) : 1.0f;                 /* AUTO LEVEL */
    for (i = 0, l = out[0]; i < COMB_N; i++) {
        float y;
        l += (out[i] - l) * 0.35f; y = (l + (out[i] - l) * (1.0f + tone * 0.9f)) * g; y = y > 1.15f ? 1.15f : y < -1.15f ? -1.15f : y;
        ya[i] = mid - 72.0f * in[i]; yb[i] = mid - 72.0f * (in[i] + (y - in[i]) * mix);
    }
    pic_ground(bg, fr);
    mp_box(PIC_X0, mid, PIC_W, 1, pic_c(0x24292eu), 1.0f);
    mp_opaque();
    pic_seg(90.0f, FXBIG_Y + 220.0f, 710.0f, FXBIG_Y + 214.0f, 2.5f, tape, 1.0f);
    for (k = 0; k < 2; k++) {
        const float cx = k ? 710.0f : 90.0f, cy = FXBIG_Y + 194.0f, r = k ? 20.0f : 26.0f;
        mp_ring(cx, cy, 0.0f, r, mp_mix(bg, tape, 0.7f), 1.0f); mp_ring(cx, cy, 0.0f, r - 1.5f, mp_mix(bg, tape, 0.28f), 1.0f); mp_ring(cx, cy, 0.0f, 10.0f, pic_c(0x7e8d9au), 1.0f); mp_ring(cx, cy, 0.0f, 9.0f, pic_c(0x2d3339u), 1.0f);
        for (i = 0; i < 3; i++) { const float q = t * (k ? 2.6f : 2.0f) + i * 2.0943951f; pic_seg(cx, cy, cx + 9.0f * cosf(q), cy + 9.0f * sinf(q), 2.0f, pic_c(0xbec5cau), 1.0f); }
    }
    mp_box(376, FXBIG_Y + 208.0f, 48, 13, pic_c(0x465059u), 1.0f); mp_box(377, FXBIG_Y + 209.0f, 46, 11, pic_c(0x2d3339u), 1.0f);
    mp_line(xs, ya, COMB_N, 1.4f, pic_c(0x5a6772u), 1.0f);
    mp_line(xs, yb, COMB_N, 2.4f, rgb, 1.0f);
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    pic_digits(m, hx, hy, emit, ectx);
}
/* ---- LO-FI: the steps: 1 sideways = REDUCTION (wide), down = BIT DEPTH (tall); with a filter on its curve beside them (2 CUT OFF, RESONANCE) */
static uint32_t lofi_rnd(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return *s >> 16; }
static void big_lofi(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    static const int BITS[17] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 24};
    static float xs[2 * COMB_N], ys[2 * COMB_N], gx[PIC_WAVE], gy[PIC_WAVE];
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu);
    const int filt = m->pic_curve, bi = (int)(m->pic_a[2] * 17.0f + 0.5f);
    const float w = lofi_w(m), t = m->anim_play ? m->anim_t : 0.0f, dur = 0.024f * w / FXBIG_W, rate = 44.1f * powf(1000.0f, m->pic_a[1]), pre = powf(10.0f, m->pic_a[0] * 42.0f / 20.0f), mix = m->pic_a[5];
    const float lv = bi >= 17 ? 0.0f : bi >= 12 ? 4096.0f : (float)(1 << BITS[bi]) * 0.5f;
    float hx[FXEQ_MAX], hy[FXEQ_MAX], step = rate * dur;            /* samples in the window */
    uint32_t seed = 7u + (uint32_t)(t * 20.0f) * 7919u;
    int i, n = 0, cols = (int)(w / 4.0f);
#define LOFI_SIG(q) (0.8f * sinf((q) * 785.4f + 0.4f) + 0.18f * sinf((q) * 2356.2f + t * 1.5f))
    mp_begin();
    pic_box(FXBIG_X, FXBIG_Y, w, FXBIG_H, bg, fr);
    if (lv > 0.0f && lv < 33.0f) for (i = -(int)lv; i <= (int)lv; i++) mp_box(FXBIG_X + 1, PIC_CY - 88.0f * i / lv, w - 2, 1, pic_c(0x171c20u), 1.0f);
    mp_box(FXBIG_X + 1, PIC_CY, w - 2, 1, pic_c(0x2b343cu), 1.0f);
    if (filt) {
        pic_box(FXBIG_X + w + 8, FXBIG_Y, FXBIG_W - w - 8, FXBIG_H, bg, fr);
        for (i = 0; i < PIC_WAVE; i++) { gx[i] = lofi_fx(m, (float)i / (PIC_WAVE - 1)); gy[i] = lofi_fy(m->curve_db[i]); }
        for (i = 0; i < 3; i++) mp_box((float)(int)lofi_fx(m, (0.69897f + i) / 3.0f), FXBIG_Y + 1, 1, FXBIG_H - 2, pic_c(0x2b343cu), 1.0f);
        mp_box(FXBIG_X + w + 9, (float)(int)lofi_fy(0.0f), FXBIG_W - w - 10, 1, pic_c(0x3a4752u), 1.0f);
    }
    mp_opaque();
    for (i = 0; i <= cols; i++) { xs[i] = FXBIG_X + 1.0f + (w - 2.0f) * i / cols; ys[i] = PIC_CY - 88.0f * LOFI_SIG(dur * i / cols); }
    mp_line(xs, ys, cols + 1, 1.4f, pic_c(0x5a6772u), 1.0f);
    cols = step < 360.0f ? (int)step + 1 : (int)(w * 0.5f);        /* a step each; finer than 2 px: a plain line */
    for (i = 0; i <= cols && n < 2 * COMB_N - 2; i++) {
        const float q = step < 360.0f ? (float)i / rate : dur * i / cols;
        float s = LOFI_SIG(q), v = s * pre, x = FXBIG_X + 1.0f + (w - 2.0f) * q / dur;
        v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;
        if (lv > 0.0f && lv < 4000.0f) v = lv <= 1.0f ? (v >= 0.0f ? 0.6f : -0.6f) : floorf(v * lv + 0.5f) / lv;
        v = s * (1.0f - mix) + v * mix;
        if (m->pic_a[9] > 0.0f) v += ((float)(lofi_rnd(&seed) & 255) / 255.0f - 0.5f) * 0.12f * m->pic_a[9] + 0.0f;
        if (x > FXBIG_X + w - 1.0f) x = FXBIG_X + w - 1.0f;
        v = PIC_CY - 88.0f * v;
        if (step < 360.0f && n) { xs[n] = x; ys[n] = ys[n - 1]; n++; }
        xs[n] = x; ys[n++] = v;
    }
    mp_line(xs, ys, n, 2.2f, rgb, 1.0f);
    if (m->pic_a[8] > 0.0f) for (i = 0; i < 6 + (int)(24.0f * m->pic_a[8]); i++) { const float x = FXBIG_X + 6.0f + (w - 14.0f) * (float)(lofi_rnd(&seed) & 1023) / 1023.0f, y = FXBIG_Y + 6.0f + (FXBIG_H - 14.0f) * (float)(lofi_rnd(&seed) & 1023) / 1023.0f; mp_box(x, y, 2, 2, pic_c(0xbec5cau), 0.2f + 0.6f * (float)(lofi_rnd(&seed) & 255) / 255.0f); }
    if (filt) { mp_area(gx, gy, PIC_WAVE, PIC_BOT, rgb, 0.13f); mp_line(gx, gy, PIC_WAVE, 2.2f, rgb, 1.0f); }
#undef LOFI_SIG
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    pic_digits(m, hx, hy, emit, ectx);
}
/* ---- IMAGER: how wide the sound is, low notes at the bottom, high at the top: 1 WIDTH, 2 the FREQUENCY it starts at */
static void big_imager(fxpage_model_t *m, emit_fn emit, void *ectx)
{
    enum { N = 41, DOTS = 130 };
    static float dx[DOTS], dy[DOTS], dp[DOTS];
    const uint32_t rgb = track_color(m) & 0xffffffu, bg = pic_c(GRAPH_BG & 0xffffffu), fr = pic_c(GRAPH_FRAME & 0xffffffu), soft = mp_mix(rgb, skin_day() ? 0x000000u : 0xffffffu, 0.4f), white = skin_day() ? 0x202428u : 0xffffffu;
    const float y1 = FXBIG_Y + 12.0f, y2 = FXBIG_Y + FXBIG_H - 12.0f, yf = imager_yf(m->pic_a[1]), t = m->anim_play ? m->anim_t : 0.0f, lev = m->anim_play ? m->anim_a[5] : 0.35f;
    float xl[N], xr[N], ys[N], hx[FXEQ_MAX], hy[FXEQ_MAX];
    int i, k;
    if (dy[0] == 0.0f) { uint32_t s = 3; for (i = 0; i < DOTS; i++) { dy[i] = y1 + 4.0f + (y2 - y1 - 8.0f) * (float)(lofi_rnd(&s) & 1023) / 1023.0f; dx[i] = (float)(lofi_rnd(&s) & 1023) / 511.5f - 1.0f; dp[i] = (float)(lofi_rnd(&s) & 1023) / 170.0f; } }
    for (i = 0; i < N; i++) { ys[i] = y1 + (y2 - y1) * i / (N - 1); xl[i] = imager_x(m, ys[i], -1.0f); xr[i] = imager_x(m, ys[i], 1.0f); }
    pic_ground(bg, fr);
    if (mp_room(2 * N, 6 * N)) for (i = 0; i < N; i++) {          /* the shape */
        mp_p(xl[i], ys[i], mp_mix(bg, rgb, 0.14f), 1.0f); mp_p(xr[i], ys[i], mp_mix(bg, rgb, 0.14f), 1.0f);
        if (i) { k = mp_nv - 4; mp_q(k, k + 1, k + 2, k + 3); }
    }
    for (i = -2; i <= 2; i++) mp_box((float)(int)(ROOM_CX + IMG_HW * 0.5f * i), FXBIG_Y + 1, 1, FXBIG_H - 2, pic_c(i == 0 || i == -1 || i == 1 ? 0x3a4752u : 0x1b2126u), 1.0f);
    mp_opaque();
    mp_line(xl, ys, N, 2.4f, rgb, 1.0f); mp_line(xr, ys, N, 2.4f, rgb, 1.0f);
    for (i = 0; i < DOTS; i++) {
        const float e = imager_x(m, dy[i], dx[i] < 0.0f ? -1.0f : 1.0f) - ROOM_CX, x = ROOM_CX + e * fabsf(dx[i]) * (0.85f + 0.15f * sinf(t * 3.0f + dp[i])), a = (0.2f + 0.8f * lev) * (0.6f + 0.4f * sinf(t * 5.0f + dp[i] * 2.0f));
        mp_box(x - 1.5f, dy[i] - 1.5f, 3, 3, soft, a);
    }
    if (m->pic_a[1] > 0.0f) mp_box(PIC_X0, (float)(int)yf, PIC_W, 1, white, 0.5f);
    fxpage_eq_handles(m, hx, hy);
    pic_handles(m, rgb, bg, hx, hy);
    mp_emit(FXBIG_X, FXBIG_Y, FXBIG_W, FXBIG_H, emit, ectx);
    text(emit, ectx, "L", FXBIG_X + 8, FXBIG_Y + 17, 20, 12, 12, BTN_XS, 0, CAP_RGB); text(emit, ectx, "R", FXBIG_X + FXBIG_W - 28, FXBIG_Y + 17, 20, 12, 12, BTN_XS, 2, CAP_RGB);
    text(emit, ectx, "HIGH", FXBIG_X + 8, FXBIG_Y + 34, 40, 12, 10, BTN_XS, 0, CAP_RGB); text(emit, ectx, "LOW", FXBIG_X + 8, FXBIG_Y + FXBIG_H - 8, 40, 12, 10, BTN_XS, 0, CAP_RGB);
    pic_digits(m, hx, hy, emit, ectx);
}
