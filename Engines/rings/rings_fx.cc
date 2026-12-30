// SPDX-License-Identifier: MIT
// Copyright (C) 2026 the EMBER16 authors
// RINGS for EMBER16 (juce/app/engines/e16_effect.h): the track's sound strikes a chord of resonators. The resonators are
// Mutable Instruments' (Emilie Gillet, MIT; rings_dsp.h). Here: the notes (chords, GLOBAL KEY), what happens when
// something changes, the dry / wet mix, when it may sleep, what the picture sees, names and icon. docs/RINGS.md
#include <cstdio>
#include <new>
#include "../../juce/app/engines/e16_effect.h"
#include "rings_dsp.h"
#include "rings_cost.inc"
#include "screen/pond.h"

extern const e16_effect kCloudsFx __attribute__ ((visibility ("hidden")));      // clouds_fx.cc

namespace
{
using namespace rg;
enum { P_STRUCTURE, P_BRIGHTNESS, P_DAMPING, P_POSITION, P_CHORD, P_MIX, P_ROOT, P_NOTES, P_MODEL, P_COUNT };

// ---- chords: the notes in the order NOTES adds them (root, the note that says which chord it is, fifth, colour), open --------
const char* const kChordNames[] = { "OCTAVES", "FIFTHS", "SUS4", "MINOR", "MIN 7", "MIN 9", "MIN 11", "MAJOR", "MAJ 7", "MAJ 9", "DOM 7", "6 / 9", "DIM 7" };
constexpr int kChords = (int) (sizeof kChordNames / sizeof kChordNames[0]);
const int8_t kChord[kChords][4] = {
    { 0, 12, 24, 19 }, { 0, 7, 12, 19 }, { 0, 17, 7, 12 },
    { 0, 15, 7, 12 }, { 0, 15, 7, 22 }, { 0, 15, 10, 26 }, { 0, 15, 10, 17 },
    { 0, 16, 7, 12 }, { 0, 16, 7, 23 }, { 0, 16, 11, 26 }, { 0, 16, 10, 19 }, { 0, 16, 9, 14 }, { 0, 15, 6, 21 } };
const char* const kModelNames[] = { "MODAL", "SYMPATH", "STRING" };

inline bool inScale (int n, int root, bool minor)
{
    static const uint16_t maj = 0xab5, mnr = 0x5ad;                       // bits 0 2 4 5 7 9 11 / 0 2 3 5 7 8 10
    return ((minor ? mnr : maj) >> ((((n - root) % 12) + 12) % 12) & 1) != 0;
}
// the notes that sound: 0 on `follow` = as set. FIT: the root moves with the key and every note goes to the nearest one of
// the scale, a third staying a third and a seventh a seventh; TRANSPOSE: all move by the key's shift
void chordNotes (int root, int chord, int n, const e16_fx_key& k, float* out)
{
    if (k.follow) root += k.shift;
    if (k.follow && k.mode == 0 && ! inScale (root, k.root, k.minor != 0)) --root;      // (every note outside has one just below)
    for (int i = 0; i < n; ++i)
    {
        int iv = kChord[chord][i], note = root + iv;
        if (k.follow && k.mode == 0 && ! inScale (note, k.root, k.minor != 0))
        {   // both neighbours are in the scale; the one that keeps the interval's kind (2nd, 3rd, 6th, 7th) wins; a
            // tritone goes up to the fifth
            static const int8_t to[12] = { -1, 1, -1, 1, -1, 1, 1, -1, 1, -1, 1, -1 };
            note += to[iv % 12];
        }
        out[i] = (float) note;
    }
}

struct Inst
{
    enum State { CLEAN, LIVE, RELEASE, DIRTY };                          // DIRTY: its strings are being emptied, a step at a time
    Bank bank[2];
    int state[2], step[2]; float out[2], fall[2];                       // RELEASE: the level and how fast it falls
    int cur, v[P_COUNT];
    bool started, moving;
    Knobs k; float pitch[kNotes], tonic;                                 // as they are now (gliding)
    float dry, wet;
    int seenChord, seenRoot, chord, root, steady;                        // a new chord counts once it stood still for a moment
    e16_fx_key key;
    float rate, hpX, hpY; Limiter lim;
    int quiet;
    // for the picture
    uint32_t hits; float hitLevel, slow, level; int since;

    static Inst& of (void* p) { return *static_cast<Inst*> (p); }
    static int init (void* p, float sr, uint32_t)
    {   // the memory is zeroed: default-initialise, so the strings are not cleared twice
        auto* s = new (p) Inst;
        s->rate = sr; s->cur = 0; s->started = false; std::memset (&s->key, 0, sizeof s->key); std::memset (s->v, 0, sizeof s->v);
        for (int i = 0; i < 2; ++i) { s->bank[i].rate = sr; s->bank[i].conv = 48000.0f / sr; s->bank[i].model = -1; s->state[i] = CLEAN; s->step[i] = 0; s->out[i] = 0; s->fall[i] = 0; }
        s->hits = 0; s->clearSmall();
        return 0;
    }
    void clearSmall() { hpX = hpY = 0; lim.peak = 0.5f; quiet = 0; hitLevel = slow = level = 0; since = 1 << 20; }
    void drop (int i) { if (state[i] == LIVE || state[i] == RELEASE) { state[i] = bank[i].model == MODAL ? CLEAN : DIRTY; step[i] = 0; } }
    static void reset (void* p) { auto& s = of (p); s.drop (0); s.drop (1); s.started = false; s.clearSmall(); }
    static void setParam (void* p, uint32_t i, int32_t x) { if (i < P_COUNT) of (p).v[i] = x; }
    static void setKey (void* p, const e16_fx_key* k) { of (p).key = *k; }

    Knobs target() const { const float d = (float) v[P_DAMPING] * 0.01f; return { mn (0.9995f, (float) v[P_STRUCTURE] * 0.01f), (float) v[P_BRIGHTNESS] * 0.01f, d * (v[P_MODEL] == MODAL ? 0.75f : 0.95f), (float) v[P_POSITION] * 0.01f }; }
    float dryTo() const { return v[P_MIX] <= 50 ? 1.0f : (float) (100 - v[P_MIX]) * 0.02f; }      // the dry sound stays whole up to the middle
    float wetTo() const { return v[P_MIX] >= 50 ? 1.0f : (float) v[P_MIX] * 0.02f; }
    static bool near (float& x, float to, float a, float eps) { if (x == to) return false; x += (to - x) * a; if (std::fabs (to - x) < eps) x = to; return true; }

    // values that glide, once per chunk; true = the resonators need new settings
    bool glide (int n)
    {
        if (v[P_CHORD] != seenChord || v[P_ROOT] != seenRoot) { seenChord = v[P_CHORD]; seenRoot = v[P_ROOT]; steady = 0; }
        else if (steady < 64) steady += n;
        if (steady >= 32) { chord = seenChord; root = seenRoot; }
        const float a = (float) n / ((float) n + 200.0f), b = (float) n / ((float) n + 150.0f);
        const Knobs t = target(); bool m = false;
        m |= near (k.structure, t.structure, a, 1e-4f); m |= near (k.brightness, t.brightness, a, 1e-4f);
        m |= near (k.damping, t.damping, a, 1e-4f); m |= near (k.position, t.position, a, 1e-4f);
        float to[kNotes]; chordNotes (root, chord, kNotes, key, to);
        for (int i = 0; i < kNotes; ++i) m |= near (pitch[i], to[i], b, 1e-3f);
        tonic = pitch[0];
        return m;
    }
    void snap()
    {
        k = target(); chord = seenChord = v[P_CHORD]; root = seenRoot = v[P_ROOT]; steady = 64;
        chordNotes (root, chord, kNotes, key, pitch); tonic = pitch[0]; dry = dryTo(); wet = wetTo();
    }
    // a new MODEL or number of notes: the other bank takes over from silence, this one rings out (0.2 s) without input
    void change()
    {
        const int o = cur ^ 1, m = v[P_MODEL], n = v[P_NOTES];
        for (int i = 0; i < 2; ++i) if (state[i] == DIRTY) { if (bank[i].clearStep (step[i]++)) state[i] = CLEAN; break; }
        if (state[cur] == LIVE)
        {
            if (bank[cur].model == m && bank[cur].notes == n) return;
            if (state[o] == RELEASE) { fall[o] = 1.0f / (0.01f * rate); return; }       // still busy with the change before: hurry
            if (state[o] != CLEAN) return;
            state[cur] = RELEASE; out[cur] = 1.0f; fall[cur] = 1.0f / (0.2f * rate); cur = o;
        }
        else if (state[cur] != CLEAN) { if (state[o] != CLEAN) return; cur = o; }
        bank[cur].start (m, n); bank[cur].set (pitch, tonic, k); state[cur] = LIVE; out[cur] = 0.0f;      // out: its input comes in over a chunk
    }
    static int process (void* p, float* L, float* R, uint32_t frames)
    {
        auto& s = of (p); int n = (int) frames; int alive = 0;
        for (int at = 0; at < n; at += kChunk) alive = s.chunk (L + at, R + at, n - at < kChunk ? n - at : kChunk);
        return alive;
    }
    int chunk (float* L, float* R, int n)
    {
        if (! started) { snap(); started = true; }
        float pk = 0.0f; for (int i = 0; i < n; ++i) pk = mx (pk, mx (std::fabs (L[i]), std::fabs (R[i])));
        const float dt = dryTo(), wt = wetTo();
        if (wt == 0.0f && wet == 0.0f && dry == 1.0f)                    // MIX 0: the sound as it is, nothing else runs
        {
            drop (0); drop (1); level = 0; hpX = hpY = 0;
            for (int i = 0; i < 2; ++i) if (state[i] == DIRTY && bank[i].clearStep (step[i]++)) state[i] = CLEAN;
            started = false; since = 1 << 20;
            return pk > 0.0f;
        }
        const bool moved = glide (n);
        change();
        if (moved) for (int i = 0; i < 2; ++i) if (state[i] == LIVE || state[i] == RELEASE) bank[i].set (pitch, tonic, k);

        // ---- the exciter: the middle of the stereo sound without what lies far under the lowest note
        float x[kChunk], hot = 0.0f;
        const float f = mn (120.0f, mx (20.0f, 220.0f * ratio (pitch[0] - 69.0f))), pole = 1.0f - 2.0f * PI * f / rate;
        for (int i = 0; i < n; ++i) { const float m = 0.5f * (L[i] + R[i]); hpY = pole * (hpY + m - hpX); hpX = m; x[i] = hpY; hot = mx (hot, std::fabs (hpY)); }
        listen (hot, n);

        float a[kChunk] {}, b[kChunk] {};
        Sum q;
        for (int i = 0; i < 2; ++i)
        {
            if (state[i] != LIVE && state[i] != RELEASE) continue;
            Bank& B = bank[i]; const bool live = state[i] == LIVE;
            const float scale = 1.0f / std::sqrt ((float) B.notes), hi = B.notes == 1 && B.model != SYMPATHETIC ? 1.2f : 1.5f, lo = 2.0f - hi;
            float in[kChunk], g = out[i], g1 = 1.0f;
            if (! live) { std::memset (in, 0, sizeof in); g1 = mx (0.0f, g - fall[i] * (float) n); }
            else if (g < 1.0f) for (int j = 0; j < n; ++j) in[j] = x[j] * (float) (j + 1) / (float) n;
            else std::memcpy (in, x, sizeof in);
            B.process (in, q, n);
            const float pre = kModelGain[B.model] * kLevel[B.model] * scale, dg = live ? 0.0f : (g1 - g) / (float) n; float h = live ? 1.0f : g;
            for (int j = 0; j < n; ++j)
            {   // the module's sum (first pick-up minus second), the second one leaning to one side, note by note
                h += dg; const float c = pre * h;
                a[j] += c * (q.a[j] - hi * q.p[j] - lo * q.m[j]); b[j] += c * (q.a[j] - lo * q.p[j] - hi * q.m[j]);
            }
            out[i] = g1;
            if (! live && g1 <= 0.0f) drop (i);
        }
        lim.process (a, b, n, 1.0f);
        const float dd = (glideTo (dry, dt, n) - dry) / (float) n, dw = (glideTo (wet, wt, n) - wet) / (float) n;
        float loud = 0.0f;
        for (int j = 0; j < n; ++j)
        {
            dry += dd; wet += dw; const float l = a[j] * wet * kOut, r = b[j] * wet * kOut;
            loud = mx (loud, mx (std::fabs (l), std::fabs (r)));
            L[j] = L[j] * dry + l; R[j] = R[j] * dry + r;
        }
        if (std::fabs (dry - dt) < 1e-4f) dry = dt;
        if (std::fabs (wet - wt) < 1e-4f) wet = wt;
        level = mx (loud, level * (1.0f - (float) n / (0.08f * rate)));
        if (pk > 0.0f || loud >= 1.0e-5f) { quiet = 0; return 1; }       // -100 dBFS, for longer than the lowest string's period
        if (quiet < 4096) quiet += n;
        if (quiet < 4096) return 1;
        level = 0; return 0;
    }
    static float glideTo (float x, float to, int n) { const float a = (float) n / ((float) n + 150.0f); return x + (to - x) * a; }
    void listen (float hot, int n)
    {
        since = since > 1 << 20 ? since : since + n;
        if (hot > 0.015f && hot > 1.8f * slow && since > (int) (0.05f * rate)) { ++hits; hitLevel = mn (1.0f, 0.15f + hot * 1.6f); since = 0; }
        slow = mx (hot, slow * (1.0f - (float) n / (0.12f * rate)));
    }
    static void monitor (const void* p, e16_fx_monitor* m)
    {
        const auto& s = *static_cast<const Inst*> (p);
        m->hits = s.hits; m->hit_level = s.hitLevel; m->level = s.wet > 0.0f ? mn (1.0f, s.level) : 0.0f;
        m->note_count = (uint32_t) s.v[P_NOTES]; for (int i = 0; i < 4; ++i) m->note[i] = s.pitch[i];
    }
    static constexpr float kLevel[3] = { 1.7f, 0.6f, 0.55f };            // into the limiter: the models about equally loud, loud playing still louder
    static constexpr float kOut = 0.75f;                                 // after it: at MIX 50 the ring is a few dB over a busy break (rings_render)
};
constexpr float Inst::kLevel[3];
constexpr float Inst::kOut;

// ---- parameters -------------------------------------------------------------------------------------------------------
constexpr uint32_t NM = E16_FX_PARAM_NO_MOD;
const e16_fx_param kP[P_COUNT] = {
    { "structure", "STRUCTURE", "STRC", 0, 100, 28, 0, nullptr }, { "brightness", "BRIGHTNESS", "BRT", 0, 100, 42, 0, nullptr },
    { "damping", "DAMPING", "DAMP", 0, 100, 70, 0, nullptr }, { "position", "POSITION", "POS", 0, 100, 30, 0, nullptr },
    { "chord", "CHORD", "CHRD", 0, kChords - 1, 4, E16_FX_PARAM_KNOB, kChordNames }, { "mix", "MIX RATIO", "MIX", 0, 100, 35, 0, nullptr },
    { "root", "ROOT", "ROOT", 24, 84, 45, E16_FX_PARAM_KNOB, nullptr }, { "notes", "NOTES", "NOTE", 1, 4, 4, NM, nullptr },
    { "model", "MODEL", "MODL", 0, 2, 0, NM, kModelNames } };                 // a box with a list on the page
int fmt (uint32_t i, int32_t x, char* o)
{
    static const char* const n[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (i == P_ROOT) { std::snprintf (o, 16, "%s%d", n[x % 12], (int) x / 12 - 2); return 1; }           // 60 = C3, as the rest of EMBER16
    return 0;
}
// the icon: a drop over three rings on the water
int icon (float x, float y)
{
    const float dx = x - 28.5f, dy = y - 35.0f, d = std::sqrt (dx * dx + dy * dy * 7.0f);
    if (d >= 17.5f && d <= 21.0f) return 2;
    if (d >= 9.0f && d <= 12.5f) return 1;
    const float u = (y - 12.0f) / 13.0f;                                 // the drop, 12 .. 25
    if (u >= 0.0f && u <= 1.0f && std::fabs (dx) <= 4.6f * std::sqrt (mx (0.0f, u < 0.6f ? u / 0.6f * u / 0.6f : 1.0f - (u - 0.6f) * (u - 0.6f) / 0.16f))) return 1;
    return 0;
}
const e16_effect kRings = { sizeof (e16_effect), 8, "org.ember16.rings", "RINGS", "RNG", "YOUR SOUND RINGS A CHORD", "Mutable Instruments Rings",
    kP, P_COUNT, E16_EFFECT_TAIL | E16_EFFECT_COST_ESTIMATE, sizeof (Inst), 16, RINGS_COST, Inst::init, Inst::reset, Inst::setParam, Inst::process,
    nullptr, fmt, icon, Inst::setKey, Inst::monitor, &pond::kScreen };
const e16_effect* const kAll[] = { &kRings, &kCloudsFx };
const e16_effect_set kSet = { E16_EFFECT_API, sizeof (e16_effect_set), "org.ember16.mutable", "MUTABLE", "1.0.0", "EMBER16", "MIT",
    "Emilie Gillet (Mutable Instruments)", "https://pichenettes.github.io/mutable-instruments-documentation/", kAll, 2 };
}

extern "C" __attribute__ ((visibility ("default"))) const e16_effect_set* e16_get_effect_set (uint32_t api)
{
    return api == E16_EFFECT_API ? &kSet : nullptr;
}
