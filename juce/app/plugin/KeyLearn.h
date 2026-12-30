// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [keylearn] GLOBAL KEY for ANY plug-in, whoever made it (user 2026-12-24: "agnostic of the plugin developer"): EMBER16 LISTENS to it. In the
// probe's own process, never in the app: fresh instances play short phrases, their pitches are compared, and what really moves them is kept:
//   NOTES  the pitch follows the notes it gets: GLOBAL KEY keys those notes, nothing more to do
//   KNOB   it plays its own notes, or a pad picks a chord: the parameter that moves everything by semitones (a Key, Root, Tune, Transpose ..
//          whatever it is called; one that only claims to is dropped), its value for each root, and a scale parameter with a major and a minor
//   NONE   no pitch (drums, effects, silence) or nothing that moves it
// Names only choose what is tried and in which order; the ear decides. No JUCE.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sched.h>
#include <signal.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#include <sys/resource.h>
#include <unistd.h>
#include "ClapHost.h"

namespace keylearn
{
enum Kind { None = 0, Notes = 1, Knob = 2 };
struct Result { int kind = None; bool own = false; uint32_t id = 0; double val[12] {}; int scaleId = -1, major = -1, minor = -1; std::string why, knob; int renders = 0; };
constexpr int kLo = 24, kBins = 72;                                        // C1 .. B6, one bin a semitone
using Spec = std::array<float, kBins>;
struct Set { clap_id id; double v; };
inline std::string low (std::string s) { for (char& c : s) c = (char) std::tolower ((unsigned char) c); while (! s.empty() && s.back() == ' ') s.pop_back(); return s; }
// the switches that decide who makes the notes (Mode, Play Mode, Run, Bank, Sequencer ..): what was heard is true for these values only
inline std::vector<clap_id> switches (const plug::Instance& in)
{
    std::vector<clap_id> v;
    for (auto& p : in.paramList())
    {
        if (! (p.flags & CLAP_PARAM_IS_STEPPED) || (p.flags & CLAP_PARAM_IS_READONLY) || p.max - p.min > 20.0 || v.size() >= 8) continue; const auto n = low (p.name);
        for (const char* w : { "mode", "run", "bank", "sequencer", "sequence", "notes", "play" }) if (n.find (w) != std::string::npos && n.find ("filter") == std::string::npos && n.find ("lfo") == std::string::npos && n.find ("vcf") == std::string::npos && n.find ("env") == std::string::npos) { v.push_back (p.id); break; }
    }
    return v;
}
inline std::string textOf (const std::vector<Set>& s) { std::string t; char b[48]; for (auto& q : s) { std::snprintf (b, sizeof b, "%s%u=%g", t.empty() ? "" : ",", (unsigned) q.id, q.v); t += b; } return t.empty() ? "-" : t; }
inline std::vector<Set> setsOf (const std::string& t) { std::vector<Set> v; size_t a = 0; while (a < t.size()) { size_t e = t.find (',', a); if (e == std::string::npos) e = t.size(); const auto q = t.find ('=', a); if (q != std::string::npos && q < e) v.push_back ({ (clap_id) std::strtoul (t.c_str() + a, nullptr, 10), std::strtod (t.c_str() + q + 1, nullptr) }); a = e + 1; } return v; }
struct Heard { Spec s {}; float rms = 0.0f; bool tonal = false; };

inline Heard listen (plug::Library& L, const std::string& id, int note, const std::vector<Set>& sets, double secs = 3.0)
{
    Heard h; std::string err; auto in = plug::Instance::create (L, id, 44100.0, err); if (! in) return h;
    for (auto& s : sets) in->setValue (s.id, s.v);
    clap_event_transport_t tr {}; tr.header.size = sizeof tr; tr.header.type = CLAP_EVENT_TRANSPORT;
    tr.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_TIME_SIGNATURE | CLAP_TRANSPORT_IS_PLAYING; tr.tempo = 150.0; tr.tsig_num = tr.tsig_denom = 4;
    const int blocks = (int) (secs * 44100.0 / 64.0); std::vector<float> x; x.reserve ((size_t) blocks * 32); float l[64], r[64], z[64] {};
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < 64; ++i) l[i] = r[i] = 0.0f;
        if (note >= 0 && b == 40) in->noteOn (note, 0.8, blocks * 64);
        tr.song_pos_beats = (clap_beattime) (b * 64 / 44100.0 * 2.5 * CLAP_BEATTIME_FACTOR);
        in->process (l, r, 64, &tr, z, z); in->endBlock(); if (b % 8 == 0) in->idle();
        for (int i = 0; i < 64; i += 2) x.push_back (0.25f * (l[i] + r[i] + l[i + 1] + r[i + 1]));      // 22.05 kHz mono is plenty
    }
    double e = 0.0; for (float v : x) e += (double) v * v; h.rms = (float) std::sqrt (e / (double) std::max<size_t> (1, x.size())); if (! (h.rms > 1.0e-4f)) return h;
    // the strength of every semitone, one window of 8192 at a time (Goertzel); each window counts the same however loud
    constexpr int N = 8192; static float win[N]; if (win[N / 2] == 0.0f) for (int i = 0; i < N; ++i) win[i] = 0.5f - 0.5f * std::cos (6.2831853f * (float) i / N);
    for (size_t at = 2048; at + N <= x.size(); at += N / 2)
    {
        Spec m {}; float top = 0.0f;
        for (int k = 0; k < kBins; ++k)
        {
            const float w = 6.2831853f * 440.0f * std::pow (2.0f, (float) (kLo + k - 69) / 12.0f) / 22050.0f, c = 2.0f * std::cos (w); float a = 0.0f, b = 0.0f;
            for (int i = 0; i < N; ++i) { const float q = x[at + (size_t) i] * win[i] + c * a - b; b = a; a = q; }
            m[(size_t) k] = std::sqrt (std::max (0.0f, a * a + b * b - c * a * b)); top = std::max (top, m[(size_t) k]);
        }
        if (top < 1.0e-2f) continue;
        for (int k = 0; k < kBins; ++k)                                     // only the peaks: a semitone stronger than both neighbours
        { const float v = m[(size_t) k]; if (v > 0.12f * top && (k == 0 || v >= m[(size_t) k - 1]) && (k == kBins - 1 || v >= m[(size_t) k + 1])) h.s[(size_t) k] += v / top; }
    }
    double n = 0.0; for (float v : h.s) n += (double) v * v; n = std::sqrt (n); if (n > 0.0) { for (float& v : h.s) v = (float) (v / n); h.tonal = true; }
    return h;
}
// how alike b is to a moved up by d semitones: 0..1
inline float alike (const Spec& a, const Spec& b, int d)
{
    double s = 0.0, ea = 0.0, eb = 0.0;
    for (int k = 0; k < kBins; ++k) { const int j = k + d; if (j < 0 || j >= kBins) continue; s += (double) a[(size_t) k] * b[(size_t) j]; ea += (double) a[(size_t) k] * a[(size_t) k]; eb += (double) b[(size_t) j] * b[(size_t) j]; }
    return ea > 0.0 && eb > 0.0 ? (float) (s / std::sqrt (ea * eb)) : 0.0f;
}
// b is a moved by exactly d (or the same pitch class an octave away), clearly, and not by anything else
inline bool moved (const Spec& a, const Spec& b, int d, float& got)
{
    float other = 0.0f; got = 0.0f;
    for (int q = -14; q <= 14; ++q) { const float v = alike (a, b, q); if (((q - d) % 12 + 12) % 12 == 0) got = std::max (got, v); else other = std::max (other, v); }
    if (got > 0.80f && got > other + 0.06f) return true;
    // a chord turned over, or a pattern that wraps by an octave: the note names alone (12, no octaves), and stricter
    float ca[12] {}, cb[12] {}; for (int k = 0; k < kBins; ++k) { ca[k % 12] += a[(size_t) k]; cb[k % 12] += b[(size_t) k]; }
    float best = -1.0f, next = -1.0f; int at = 0;
    for (int q = 0; q < 12; ++q) { float x = 0, y = 0, z = 0; for (int k = 0; k < 12; ++k) { x += ca[k] * cb[(k + q) % 12]; y += ca[k] * ca[k]; z += cb[k] * cb[k]; } const float v = y > 0 && z > 0 ? x / std::sqrt (y * z) : 0; if (v > best) { next = best; best = v; at = q; } else next = std::max (next, v); }
    if (at == ((d % 12) + 12) % 12 && best > 0.86f && best > next + 0.08f) { got = best; return true; }
    got = std::max (got, at == ((d % 12) + 12) % 12 ? best : 0.0f); return false;
}
// the major scale (its tonic 0..11) that holds most of what was heard; C when C is as good as the best
inline int majorOf (const Spec& s)
{
    static const int M[7] = { 0, 2, 4, 5, 7, 9, 11 }; float c[12] {}; for (int k = 0; k < kBins; ++k) c[(kLo + k) % 12] += s[(size_t) k];
    float f[12], best = 0.0f; int at = 0; for (int r = 0; r < 12; ++r) { f[r] = 0.0f; for (int m : M) f[r] += c[(r + m) % 12]; if (f[r] > best) { best = f[r]; at = r; } }
    return f[0] >= best * 0.96f ? 0 : at;
}
// a sequence that comes out in another order: is what was heard in the major scale on `root`? 0..1
inline float inMajor (const Spec& s, int root)
{
    static const bool in[12] = { 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1 }; float a = 0.0f, all = 0.0f;
    for (int k = 0; k < kBins; ++k) { all += s[(size_t) k]; if (in[((kLo + k - root) % 12 + 12) % 12]) a += s[(size_t) k]; }
    return all > 0.0f ? a / all : 0.0f;
}
// the scale itself moved by d (at least five notes heard, so that it says something)
inline bool scaleMoved (const Spec& a, const Spec& b, int d, float& got)
{
    float c[12] {}, top = 0.0f; for (int k = 0; k < kBins; ++k) { c[(kLo + k) % 12] += a[(size_t) k]; } for (float v : c) top = std::max (top, v); int n = 0; for (float v : c) n += v > 0.08f * top ? 1 : 0;
    const int h = majorOf (a); const float x = inMajor (a, h), y = inMajor (b, h + d), stay = inMajor (b, h);
    if (n < 5 || x < 0.86f || y < 0.86f || y < stay + 0.10f) return false;
    got = std::max (got, std::min (x, y)); return true;
}
inline Result learn (plug::Library& L, const std::string& id, bool drums, const std::vector<Set>& base = {})
{
    Result R;
    std::string err; auto in = plug::Instance::create (L, id, 44100.0, err); if (! in) { R.why = err; return R; }
    struct P { clap_id id; std::string name; double lo, hi, def; bool step; int rank; }; std::vector<P> tries; std::vector<Set> scale;
    for (auto& p : in->paramList())
    {
        if (p.flags & CLAP_PARAM_IS_READONLY) continue; const auto n = low (p.name); const auto has = [&n] (const char* w) { return n.find (w) != std::string::npos; };
        const bool step = (p.flags & CLAP_PARAM_IS_STEPPED) != 0;
        if (step && R.scaleId < 0 && p.max - p.min < 200 && (has ("scale") || has ("mode") || has ("quanti")))
        {
            int mj = -1, mn = -1; for (int v = (int) p.min; v <= (int) p.max; ++v) { const auto t = low (in->valueText (p.id, v)); if (mj < 0 && (t == "major" || t == "ionian" || t == "maj")) mj = v; if (mn < 0 && (t == "minor" || t == "aeolian" || t == "natural minor" || t == "min")) mn = v; }
            if (mj >= 0 && mn >= 0) { R.scaleId = (int) p.id; R.major = mj; R.minor = mn; scale = { { p.id, (double) mj } }; }
        }
        if (p.max - p.min < 11.0 || p.max - p.min > 130.0 || has ("detune") || has ("fine") || has ("track") || has ("mod") || has ("lfo") || has ("env") || has ("decay")) continue;
        const int rank = n == "key" || has ("root") || has ("tonic") || has (" key") ? 0 : has ("transp") ? 1 : has ("tun") ? 2 : has ("pitch") || n == "note" ? 3 : -1;
        if (rank >= 0) tries.push_back ({ p.id, p.name, p.min, p.max, p.def, step, rank });
    }
    if (drums && R.scaleId < 0) { R.why = "drums"; return R; }                    // (a drum with a scale is tuned: a tabla)
    std::stable_sort (tries.begin(), tries.end(), [] (const P& a, const P& b) { return a.rank < b.rank; });
    const auto hear = [&] (int note, std::vector<Set> s) { ++R.renders; s.insert (s.begin(), base.begin(), base.end()); return listen (L, id, note, s); };
    float g = 0.0f; const auto a = hear (60, {}), own = hear (-1, {});
    R.own = own.tonal; if (! a.tonal && ! own.tonal) { R.why = "no pitch heard"; return R; }
    if (! own.tonal)
    {   // its pitch goes with the notes?
        const auto b = hear (63, {}), c = hear (65, {}); float g2 = 0.0f; const bool m3 = moved (a.s, b.s, 3, g), m5 = moved (a.s, c.s, 5, g2);
        if (m3 && m5) { R.kind = Notes; char t[64]; std::snprintf (t, sizeof t, "follows its notes (%.2f %.2f)", g, g2); R.why = t; return R; }
    }
    const int note = own.tonal ? -1 : 60; const auto base0 = hear (note, scale); if (! base0.tonal) { R.why = "no pitch with its scale"; return R; }
    std::string tried; int k = 0;
    for (auto& p : tries)
    {
        if (++k > 7) break; const double mid = p.step ? std::round (std::min (std::max (p.lo, 0.0), p.hi)) : std::min (std::max (p.lo, 0.0), p.hi), from = mid + 5.0 <= p.hi ? mid : p.lo;
        auto at = [&] (double v) { auto s = scale; s.push_back ({ p.id, v }); return s; };
        const auto h0 = hear (note, at (from)), h3 = hear (note, at (from + 3.0)); float g3 = 0.0f, g5 = 0.0f; const bool ok3 = h0.tonal && h3.tonal && (moved (h0.s, h3.s, 3, g3) || scaleMoved (h0.s, h3.s, 3, g3));
        char t[96]; bool ok = ok3; if (ok3) { const auto h5 = hear (note, at (from + 4.0)); ok = h5.tonal && (moved (h0.s, h5.s, 4, g5) || scaleMoved (h0.s, h5.s, 4, g5)); }   // + 4: C and E major share only three notes
        std::snprintf (t, sizeof t, "%s%s %.2f %.2f", tried.empty() ? "" : ", ", p.name.c_str(), g3, g5); tried += t;
        if (! ok) continue;
        R.kind = Knob; R.id = p.id; R.knob = p.name; const int home = majorOf (h0.s);        // its major scale with the knob at `from`
        for (int r = 0; r < 12; ++r)
        {   // the nearest value that puts it on root r
            int d = ((r - home) % 12 + 12) % 12; if (d > 6) d -= 12; double v = from + d; if (v < p.lo) v += 12.0; if (v > p.hi) v -= 12.0; if (v < p.lo) v = from + ((r - home) % 12 + 12) % 12; R.val[r] = v;
        }
        char w[160]; std::snprintf (w, sizeof w, "%s moves it (%.2f %.2f), at %g it plays in %d%s", p.name.c_str(), g3, g5, from, home, R.scaleId >= 0 ? ", with a scale" : ""); R.why = w; return R;
    }
    R.why = "nothing moves it (" + tried + ")"; return R;
}
// ---- the child process: <exe> --key-learn <file.clap> <id> <switches as textOf, "?" = as the plug-in starts> -> one KEY line ----
inline int learnChild (const char* path, const char* id, const char* sets)
{
    for (int fd = 3; fd < 1024; ++fd) close (fd);                           // the app's panel, audio and sockets are not ours to keep open
    setpriority (PRIO_PROCESS, 0, 19);
#ifdef __linux__
    prctl (PR_SET_PDEATHSIG, SIGKILL); if (getppid() == 1) _exit (4);       // gone with the app, also when it crashes
    { sched_param sp {}; sched_setscheduler (0, SCHED_IDLE, &sp); }
#endif
    std::setvbuf (stdout, nullptr, _IOLBF, 0); plug::mainThread() = pthread_self(); plug::logHook() = [] (const char*) {};
#ifdef __arm__
    { unsigned f; __asm__ volatile ("vmrs %0, fpscr\n orr %0, %0, #(1 << 24)\n vmsr fpscr, %0" : "=r" (f)); }     // flush to zero, as the audio threads
#endif
    auto& L = plug::openLibrary (path); if (! L.ok()) return 2;
    const plug::Desc* D = nullptr; for (auto& d : L.descs) if (d.id == id) D = &d;
    if (D == nullptr) return 3;
    std::vector<Set> base = setsOf (std::strcmp (sets, "?") ? sets : "");
    if (! std::strcmp (sets, "?")) { std::string e; if (auto in = plug::Instance::create (L, id, 44100.0, e)) for (auto i : switches (*in)) base.push_back ({ i, in->value (i) }); }
    const auto r = learn (L, id, D->features.find ("drum") != std::string::npos, base);
    std::printf ("KEY\t%s\t%d\t%d\t%u\t", textOf (base).c_str(), r.kind, r.own ? 1 : 0, (unsigned) r.id); for (int k = 0; k < 12; ++k) std::printf ("%s%g", k ? "," : "", r.val[k]);
    std::printf ("\t%d\t%d\t%d\t%s\n", r.scaleId, r.major, r.minor, r.why.c_str()); std::fflush (stdout);
    _exit (0);                                                              // (its fresh instances are gone; nothing of the library is needed)
}
inline bool parse (const std::vector<std::string>& f, size_t at, Result& r)      // from the fields after the switches
{
    if (f.size() < at + 8) return false;
    r.kind = std::atoi (f[at].c_str()); r.own = f[at + 1] == "1"; r.id = (uint32_t) std::strtoul (f[at + 2].c_str(), nullptr, 10);
    const char* q = f[at + 3].c_str(); for (int k = 0; k < 12; ++k) { char* e = nullptr; r.val[k] = std::strtod (q, &e); q = *e == ',' ? e + 1 : e; }
    r.scaleId = std::atoi (f[at + 4].c_str()); r.major = std::atoi (f[at + 5].c_str()); r.minor = std::atoi (f[at + 6].c_str()); r.why = f[at + 7];
    return true;
}
}
