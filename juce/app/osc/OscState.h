// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [osc] SP16-OSC core profile (core/1): the state the app reports, and the fixed table of every out / both address
// ("slots"). Plain C++.
//   - State: filled by the UI thread (Shell::oscTick, at most 30 times a second and only while a client is known),
//     handed to the osc thread through Snapshot (a lock-free triple buffer: no lock, no allocation, no waiting).
//   - Slots: one per out / both address in ADDRESS_MAP.md core; the server keeps per client a hash of the value it last
//     sent per slot (coalescing: only changed values go out, at the client's tick).
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace osc
{
constexpr int kTracks = 16, kKnobs = 6, kSel = 16;
constexpr int kSlotMax = 320;                                  // room in the slot table (core/1 uses 226)            // kSel: /scene/{n}/select and /pattern/{n}/select 1-16

struct TrackState
{
    char name[64] {};
    int32_t color = 0;                                         // 0xRRGGBB
    char type[12] {};                                          // SAMPLE THRU MIDI AS-1 PLUGIN INSTRUMENT
    int mute = 0, solo = 0;
    float volume = 0.0f, pan = 0.5f, send = 0.0f;              // fader positions 0..1 (pan 0.5 = centre)
};

struct State
{
    int playing = 0, rec = 0;
    float bpm = 120.0f;
    int locked = 0;
    int bar = 1, beat = 1, step = 1;
    char posText[16] { "1.1.1" };
    int selected = 1;                                          // 1-16
    TrackState track[kTracks];
    float master = 100.0f / 127.0f;
    float pad[kTracks] {};                                     // velocity 0..1 while held, 0 up
    char padMode[16] { "PLAY" };
    int scene = 1, sceneCount = 1, sceneQueued = 0;
    int pattern = 1, patternCount = 64, patternQueued = 0;
    char page[64] {};
    char knobLabel[kKnobs][24] {}, knobText[kKnobs][24] {};
    float xyX = 0.5f, xyY = 0.5f;
    int xyTouch = 0;
};

// A value as sent: type 'i', 'f', 's' or 'F' (two floats, /sp16/xy)
struct Value
{
    char type = 'i';
    int32_t i = 0;
    float f = 0.0f, f2 = 0.0f;
    const char* s = "";
    uint64_t hash() const
    {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&h] (const void* p, size_t n) { const auto* b = (const uint8_t*) p; for (size_t k = 0; k < n; ++k) { h ^= b[k]; h *= 1099511628211ull; } };
        mix (&type, 1);
        if (type == 'i') mix (&i, 4);
        else if (type == 'f') mix (&f, 4);
        else if (type == 'F') { mix (&f, 4); mix (&f2, 4); }
        else mix (s, std::strlen (s));
        return h | 1;                                          // 0 = "nothing sent yet"
    }
};

// ---- the slot table ---------------------------------------------------------------------------------------------
enum class F : uint8_t
{
    Play, Rec, Bpm, Locked, Bar, Beat, Step, PosText, Selected, Master, PadMode,
    Scene, SceneCount, SceneQueued, Pattern, PatternCount, PatternQueued, Page, Xy, XyX, XyY, XyTouch,
    TrSelect, TrName, TrColor, TrType, TrMute, TrSolo, TrVolume, TrPan, TrSend,   // per track
    Pad,                                                                           // per pad
    SceneSel, PatternSel,                                                          // per 1-16
    KnobLabel, KnobText,                                                           // per knob
};
struct Slot { char addr[40]; F f; uint8_t idx; bool both; };

class Slots
{
public:
    static const Slots& get() { static const Slots s; return s; }
    int count() const { return n; }
    const Slot& operator[] (int k) const { return s[k]; }
    // the slot of a per-index field (n0 = 0-based index), -1 = none
    int of (F f, int n0 = 0) const
    {
        for (int k = 0; k < nb; ++k) if (base[k].f == f) return n0 >= 0 && n0 < base[k].count ? base[k].at + n0 * base[k].stride : -1;
        return -1;
    }
    static Value value (const State& st, const Slot& sl)
    {
        Value v;
        const int x = sl.idx;
        auto I = [&v] (int i) { v.type = 'i'; v.i = i; };
        auto Fl = [&v] (float f) { v.type = 'f'; v.f = f; };
        auto S = [&v] (const char* s) { v.type = 's'; v.s = s; };
        switch (sl.f)
        {
            case F::Play: I (st.playing); break;
            case F::Rec: I (st.rec); break;
            case F::Bpm: Fl (st.bpm); break;
            case F::Locked: I (st.locked); break;
            case F::Bar: I (st.bar); break;
            case F::Beat: I (st.beat); break;
            case F::Step: I (st.step); break;
            case F::PosText: S (st.posText); break;
            case F::Selected: I (st.selected); break;
            case F::Master: Fl (st.master); break;
            case F::PadMode: S (st.padMode); break;
            case F::Scene: I (st.scene); break;
            case F::SceneCount: I (st.sceneCount); break;
            case F::SceneQueued: I (st.sceneQueued); break;
            case F::Pattern: I (st.pattern); break;
            case F::PatternCount: I (st.patternCount); break;
            case F::PatternQueued: I (st.patternQueued); break;
            case F::Page: S (st.page); break;
            case F::Xy: v.type = 'F'; v.f = st.xyX; v.f2 = st.xyY; break;
            case F::XyX: Fl (st.xyX); break;
            case F::XyY: Fl (st.xyY); break;
            case F::XyTouch: I (st.xyTouch); break;
            case F::TrSelect: I (st.selected == x + 1 ? 1 : 0); break;
            case F::TrName: S (st.track[x].name); break;
            case F::TrColor: I (st.track[x].color); break;
            case F::TrType: S (st.track[x].type); break;
            case F::TrMute: I (st.track[x].mute); break;
            case F::TrSolo: I (st.track[x].solo); break;
            case F::TrVolume: Fl (st.track[x].volume); break;
            case F::TrPan: Fl (st.track[x].pan); break;
            case F::TrSend: Fl (st.track[x].send); break;
            case F::Pad: Fl (st.pad[x]); break;
            case F::SceneSel: I (st.scene == x + 1 ? 1 : 0); break;
            case F::PatternSel: I (st.pattern == x + 1 ? 1 : 0); break;
            case F::KnobLabel: S (st.knobLabel[x]); break;
            case F::KnobText: S (st.knobText[x]); break;
        }
        return v;
    }
private:
    Slot s[kSlotMax];
    int n = 0;
    struct Base { F f; int at, stride, count; };
    Base base[48];
    int nb = 0;
    void add (const char* a, F f, bool both, int idx = 0)
    {
        Slot& x = s[n++];
        std::snprintf (x.addr, sizeof x.addr, "%s", a);
        x.f = f; x.both = both; x.idx = (uint8_t) idx;
    }
    void one (const char* a, F f, bool both) { base[nb++] = { f, n, 1, 1 }; add (a, f, both); }
    Slots()
    {
        one ("/sp16/transport/play", F::Play, true);
        one ("/sp16/transport/rec", F::Rec, true);
        one ("/sp16/bpm", F::Bpm, true);
        one ("/sp16/bpm/locked", F::Locked, false);
        one ("/sp16/position/bar", F::Bar, false);
        one ("/sp16/position/beat", F::Beat, false);
        one ("/sp16/position/step", F::Step, false);
        one ("/sp16/position/text", F::PosText, false);
        one ("/sp16/track/select", F::Selected, true);
        one ("/sp16/master/volume", F::Master, true);
        one ("/sp16/pad/mode", F::PadMode, false);
        one ("/sp16/scene", F::Scene, true);
        one ("/sp16/scene/count", F::SceneCount, false);
        one ("/sp16/scene/queued", F::SceneQueued, false);
        one ("/sp16/pattern", F::Pattern, true);
        one ("/sp16/pattern/count", F::PatternCount, false);
        one ("/sp16/pattern/queued", F::PatternQueued, false);
        one ("/sp16/page", F::Page, false);
        one ("/sp16/xy", F::Xy, true);
        one ("/sp16/xy/x", F::XyX, true);
        one ("/sp16/xy/y", F::XyY, true);
        one ("/sp16/xy/touch", F::XyTouch, true);
        // per track: 9 fields, track-major (one track's strip together)
        static const struct { const char* part; F f; bool both; } tr[] = {
            { "select", F::TrSelect, true }, { "name", F::TrName, false }, { "color", F::TrColor, false }, { "type", F::TrType, false },
            { "mute", F::TrMute, true }, { "solo", F::TrSolo, true }, { "volume", F::TrVolume, true }, { "pan", F::TrPan, true }, { "send", F::TrSend, true } };
        const int trAt = n;
        for (int k = 0; k < 9; ++k) base[nb++] = { tr[k].f, trAt + k, 9, kTracks };
        char a[40];
        for (int t = 0; t < kTracks; ++t)
            for (const auto& r : tr) { std::snprintf (a, sizeof a, "/sp16/track/%d/%s", t + 1, r.part); add (a, r.f, r.both, t); }
        base[nb++] = { F::Pad, n, 1, kTracks };
        for (int t = 0; t < kTracks; ++t) { std::snprintf (a, sizeof a, "/sp16/pad/%d", t + 1); add (a, F::Pad, true, t); }
        base[nb++] = { F::SceneSel, n, 1, kSel };
        for (int t = 0; t < kSel; ++t) { std::snprintf (a, sizeof a, "/sp16/scene/%d/select", t + 1); add (a, F::SceneSel, true, t); }
        base[nb++] = { F::PatternSel, n, 1, kSel };
        for (int t = 0; t < kSel; ++t) { std::snprintf (a, sizeof a, "/sp16/pattern/%d/select", t + 1); add (a, F::PatternSel, true, t); }
        base[nb++] = { F::KnobLabel, n, 2, kKnobs };
        base[nb++] = { F::KnobText, n + 1, 2, kKnobs };
        for (int k = 0; k < kKnobs; ++k)
        {
            std::snprintf (a, sizeof a, "/sp16/knob/%d/label", k + 1); add (a, F::KnobLabel, false, k);
            std::snprintf (a, sizeof a, "/sp16/knob/%d/text", k + 1); add (a, F::KnobText, false, k);
        }
    }
};

// UI thread writes State, osc thread reads it: a triple buffer (the writer never waits, the reader always gets the
// newest whole State, no lock).
class Snapshot
{
public:
    State& back() { return buf[w]; }                           // UI: fill, then publish()
    void publish()
    {
        const int old = mid.exchange (w | kFresh, std::memory_order_acq_rel);
        w = old & 3;
    }
    // osc thread: true = a newer State than the last read; `out` points at it until the next read
    bool read (const State*& out)
    {
        bool fresh = false;
        if (mid.load (std::memory_order_acquire) & kFresh)
        {
            const int old = mid.exchange (r, std::memory_order_acq_rel);
            r = old & 3;
            fresh = true;
        }
        out = &buf[r];
        return fresh;
    }
private:
    static constexpr int kFresh = 4;
    State buf[3];
    int w = 0, r = 1;
    std::atomic<int> mid { 2 };
};
} // namespace osc
