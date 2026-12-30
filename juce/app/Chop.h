// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [chop] UTILITY > SYSTEM > APPS > CHOP core (UI-free; apps/ChopApp.h is the page, src/chop.c draws it, tools/chop_test.cpp
// tests this on the Mac). A tool for LONG recordings (a 3-10 minute track, a jam, a vinyl rip): open, view, slice,
// process, export short samples. Projects keep stock's 32 s per-sample limit; this never loads a long file whole.
//
// Memory (the unit has little RAM and the sample budget must not starve):
//  - the audio stays native PCM. A WAV / AIFF up to ramCap bytes (default min (48 MB, a quarter of free RAM)) is held
//    as its own file bytes (16 / 24-bit stays 16 / 24-bit; a reader over the bytes), a longer one is read from disk
//    region by region (each thread its own reader: analysis, the preview streamer, the view, export);
//  - FLAC / MP3 are decoded ONCE to a scratch WAV (FLAC: its own bit depth, MP3: 24-bit) next to the exports, because
//    their seeking is slow / inexact (MP3 lengths are estimates); the scratch is deleted when CHOP closes;
//  - one pass on a worker builds a compact peak pyramid (int16 min / max + uint16 RMS per block; the base block grows
//    with the file so level 0 stays <= 256 K blocks: <= ~6 MB for any length, ~2.5 MB for 10 min stereo), the onset
//    envelope (hop 128, one float a hop: 0.8 MB per 10 min) and the tempo votes (BpmDetect.h's estimator);
//  - the preview is a lock-free ring (0.74 s) filled by a worker; the audio thread only copies out of it.
// Exports: WAV at the source's bit depth (a slice without processing is copied as integers: bit exact), temp + rename,
// refused when the target would fill (MoveToUsb.h m2u::wouldFill).
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <unistd.h>
#include "FileOps.h"
#include "MoveToUsb.h"
#include "BpmDetect.h"
#include "Stretch.h"
extern "C" {
#include "../../src/wavepyr.h"
}

namespace chop
{
constexpr int kMaxSlices = 999;
constexpr juce::int64 kMinLen = 128;                   // as SET SLICE (slices::kMinLen)
constexpr int kHop = 128;                              // onset envelope hop (frames)
// (a project track's sample limit: prj::overSampleLimit in the page, the single source; nothing here)

inline bool isAudio (const juce::File& f)
{
    return f.hasFileExtension ("wav;aif;aiff;flac;mp3") && ! f.getFileName().startsWithChar ('.');
}

// ---------------------------------------------------------------- the opened source
struct Source
{
    juce::File file;                                   // what was picked
    juce::File pcm;                                    // what is read: file itself or the scratch WAV
    bool scratch = false;
    std::shared_ptr<const juce::MemoryBlock> ram;      // pcm's bytes, when held in RAM
    double rate = 44100.0;
    int ch = 2, bits = 16;
    bool isFloat = false;
    juce::int64 frames = 0;
    juce::String format;                               // WAV / AIFF / FLAC / MP3

    double seconds() const { return rate > 0 ? (double) frames / rate : 0.0; }
    std::unique_ptr<juce::AudioFormatReader> reader (juce::AudioFormatManager& fm) const
    {
        std::unique_ptr<juce::AudioFormatReader> r;
        if (ram != nullptr) r.reset (fm.createReaderFor (std::make_unique<juce::MemoryInputStream> (*ram, false)));
        else r.reset (fm.createReaderFor (pcm));
        if (r != nullptr && r->lengthInSamples > frames) r->lengthInSamples = frames;
        return r;
    }
    int outBits() const { return isFloat ? 32 : juce::jlimit (8, 32, bits); }
};

// read frames [a, a + n) as float, stereo (mono duplicated); out of range = silence
inline void readFloat (juce::AudioFormatReader& r, juce::int64 a, int n, float* l, float* rr)
{
    float* d[2] = { l, rr };
    std::fill (l, l + n, 0.0f); std::fill (rr, rr + n, 0.0f);
    if (n <= 0) return;
    r.read (d, 2, a, n);
    if (r.numChannels == 1) std::copy (l, l + n, rr);
}

// ---------------------------------------------------------------- peak pyramid (compact)
struct Peaks
{
    int B = 256, nch = 1;                              // base block (frames, power of two), channels (1 / 2)
    juce::int64 frames = 0;
    struct Lv { std::vector<int16_t> mn, mx; std::vector<uint16_t> rms; juce::int64 n = 0; };   // [blk * nch + c]
    std::vector<Lv> lv;

    static int16_t q (float v) { return (int16_t) juce::jlimit (-32767, 32767, (int) std::lrint (v * 32767.0f)); }
    size_t bytes() const { size_t b = 0; for (auto& l : lv) b += l.mn.size() * 4 + l.rms.size() * 2; return b; }
    void begin (juce::int64 n, int channels)
    {
        frames = n; nch = juce::jlimit (1, 2, channels); B = 256;
        while (n / B > (1 << 18)) B *= 2;
        lv.assign (1, {});
        const size_t blocks = (size_t) ((n + B - 1) / B);
        lv[0].mn.reserve (blocks * (size_t) nch); lv[0].mx.reserve (blocks * (size_t) nch); lv[0].rms.reserve (blocks * (size_t) nch);
        for (int c = 0; c < 2; ++c) { lo[c] = 2.0f; hi[c] = -2.0f; ss[c] = 0.0; }
        inBlk = 0;
    }
    // frames in order (stereo floats; mono: r == l)
    void add (const float* l, const float* r, int n)
    {
        const float* ch[2] = { l, r };
        for (int i = 0; i < n; ++i)
        {
            for (int c = 0; c < nch; ++c)
            {
                const float v = ch[c][i];
                lo[c] = std::min (lo[c], v); hi[c] = std::max (hi[c], v); ss[c] += (double) v * v;
            }
            if (++inBlk == B) flush();
        }
    }
    void finish()
    {
        if (inBlk > 0) flush();
        for (size_t k = 1;; ++k)                      // each level from the one below, pairwise
        {
            const auto& d = lv[k - 1];
            if (d.n < 2) break;
            Lv u; u.n = (d.n + 1) / 2;
            u.mn.resize ((size_t) (u.n * nch)); u.mx.resize (u.mn.size()); u.rms.resize (u.mn.size());
            for (juce::int64 j = 0; j < u.n; ++j)
                for (int c = 0; c < nch; ++c)
                {
                    const size_t a = (size_t) (2 * j * nch + c), b = (size_t) ((2 * j + 1 < d.n ? 2 * j + 1 : 2 * j) * nch + c), o = (size_t) (j * nch + c);
                    u.mn[o] = std::min (d.mn[a], d.mn[b]); u.mx[o] = std::max (d.mx[a], d.mx[b]);
                    const double ra = d.rms[a] / 65535.0, rb = d.rms[b] / 65535.0;
                    u.rms[o] = (uint16_t) std::lrint (std::sqrt (0.5 * (ra * ra + rb * rb)) * 65535.0);
                }
            lv.push_back (std::move (u));
        }
    }
    // TWO TONE columns of [f0, f1) over cols (needs (f1 - f0) / cols >= B); mono: both channels in one lane
    void columns (double f0, double f1, int cols, bool mono, float lineh, wl_col_t* o0, wl_col_t* o1) const
    {
        const double spp = (f1 - f0) / juce::jmax (1, cols);
        int k = 0;
        while (k + 1 < (int) lv.size() && (double) ((juce::int64) B << (k + 1)) <= spp) ++k;
        const juce::int64 bs = (juce::int64) B << k;
        const auto& L = lv.empty() ? Lv() : lv[(size_t) k];
        for (int lane = 0; lane < (mono ? 1 : 2); ++lane)
        {
            wl_col_t* out = lane ? o1 : o0;
            if (out == nullptr) continue;
            for (int x = 0; x < cols; ++x)
            {
                const double a = f0 + spp * x, b = a + spp;
                juce::int64 ja = (juce::int64) std::floor (a / bs), jb = (juce::int64) std::ceil (b / bs);
                ja = juce::jmax<juce::int64> (0, ja); jb = juce::jmin (L.n, jb);
                if (jb <= ja || a >= (double) frames) { out[x] = { 1.0f, -1.0f, 0.0f }; continue; }
                int lo = 32767, hi = -32767; double ms = 0.0; int cnt = 0;
                for (juce::int64 j = ja; j < jb; ++j)
                    for (int c = 0; c < nch; ++c)
                    {
                        if (! mono && nch > 1 && c != lane) continue;
                        const size_t o = (size_t) (j * nch + c);
                        lo = std::min<int> (lo, L.mn[o]); hi = std::max<int> (hi, L.mx[o]);
                        const double r = L.rms[o] / 65535.0; ms += r * r; ++cnt;
                    }
                float mn = lo / 32767.0f, mx = hi / 32767.0f;
                if ((mx - mn) * 0.5f < lineh) { const float m = (mx + mn) * 0.5f; mn = m - lineh; mx = m + lineh; }
                out[x] = { juce::jmax (-1.0f, mn), juce::jmin (1.0f, mx), (float) juce::jmin (1.0, std::sqrt (ms / juce::jmax (1, cnt))) };
            }
        }
    }

private:
    float lo[2] {}, hi[2] {};
    double ss[2] {};
    int inBlk = 0;
    void flush()
    {
        auto& l = lv[0];
        for (int c = 0; c < nch; ++c)
        {
            l.mn.push_back (q (lo[c])); l.mx.push_back (q (hi[c]));
            l.rms.push_back ((uint16_t) juce::jlimit (0L, 65535L, std::lrint (std::sqrt (ss[c] / juce::jmax (1, inBlk)) * 65535.0)));
            lo[c] = 2.0f; hi[c] = -2.0f; ss[c] = 0.0;
        }
        ++l.n; inBlk = 0;
    }
};

// ---------------------------------------------------------------- onset envelope (3 bands, positive log-energy flux)
struct Env
{
    std::vector<float> flux, level;                    // per hop of kHop frames: flux, mean square (mono)
    void reserve (juce::int64 frames) { flux.reserve ((size_t) (frames / kHop + 1)); level.reserve (flux.capacity()); }
    size_t bytes() const { return (flux.capacity() + level.capacity()) * sizeof (float); }
    void push (const float* x, int n, double rate)
    {
        if (a1 == 0.0f)                                // ~150 Hz / ~2 kHz one-pole bands (as BpmDetect.h, any rate)
        {
            a1 = (float) (1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * 150.0 / rate));
            a2 = (float) (1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * 2000.0 / rate));
        }
        for (int i = 0; i < n; ++i)
        {
            const float s = x[i];
            lp1 += a1 * (s - lp1); lp2 += a2 * (s - lp2);
            const float lo = lp1, mid = lp2 - lp1, hi = s - lp2;
            acc[0] += lo * lo; acc[1] += mid * mid; acc[2] += hi * hi;
            if (++in == kHop)
            {
                static const float w[3] = { 1.0f, 0.6f, 0.6f };
                float f = 0.0f, lv = 0.0f;
                for (int b = 0; b < 3; ++b)
                {
                    const float e = std::log (1e-9f + acc[b] / kHop), d = e - prev[b];
                    if (d > 0.0f) f += w[b] * d;
                    prev[b] = e; lv += acc[b] / kHop; acc[b] = 0.0f;
                }
                flux.push_back (f); level.push_back (lv); in = 0;
            }
        }
    }
private:
    float a1 = 0.0f, a2 = 0.0f, lp1 = 0.0f, lp2 = 0.0f, acc[3] {}, prev[3] { -20.7f, -20.7f, -20.7f };
    int in = 0;
};

// ---------------------------------------------------------------- open + analyse (worker)
struct Analysis
{
    Source src;
    Peaks peaks;
    Env env;
    double bpm = 0.0;                                  // 0 = no tempo found
    double gridStart = 0.0;                            // frames: the first beat (phase of the whole-file fold)
    double ms = 0.0;
    size_t memBytes() const { return peaks.bytes() + env.bytes() + (src.ram != nullptr ? src.ram->getSize() : 0); }
};

inline juce::int64 freeRam()                           // MemFree + Buffers + Cached - Shmem (/proc/meminfo), -1 = unknown
{
    FILE* f = std::fopen ("/proc/meminfo", "r");
    if (f == nullptr) return -1;
    char line[128]; juce::int64 sum = 0; bool any = false;
    while (std::fgets (line, sizeof line, f))
    {
        long long v = 0; char key[64] {};
        if (std::sscanf (line, "%63[^:]: %lld", key, &v) != 2) continue;
        const juce::String k (key);
        if (k == "MemFree" || k == "Buffers" || k == "Cached") { sum += v; any = true; }
        else if (k == "Shmem") sum -= v;
    }
    std::fclose (f);
    return any ? sum * 1024 : -1;
}
inline juce::int64 defaultRamCap()
{
    const auto fr = freeRam();
    const juce::int64 cap = (juce::int64) 48 << 20;
    return fr > 0 ? juce::jmin (cap, fr / 4) : cap;
}

// coarse tempo (estimator votes) -> fine tempo + first beat by folding the whole envelope at candidate periods
inline void refineTempo (Analysis& a, double coarse)
{
    const auto& e = a.env.flux;
    const int n = (int) e.size();
    if (coarse <= 0.0 || n < 64) return;
    const double hopsPerSec = a.src.rate / kHop;
    auto score = [&] (double bpm, double* phaseHop)
    {
        const double P = 60.0 * hopsPerSec / bpm;
        const int bins = juce::jmax (8, (int) std::lrint (P * 2.0));
        std::vector<double> h ((size_t) bins, 0.0);
        for (int i = 0; i < n; ++i)
        {
            const double ph = std::fmod ((double) i, P) / P;
            h[(size_t) juce::jmin (bins - 1, (int) (ph * bins))] += e[(size_t) i];
        }
        int bi = 0;
        for (int b = 1; b < bins; ++b) if (h[(size_t) b] > h[(size_t) bi]) bi = b;
        if (phaseHop != nullptr) *phaseHop = (bi + 0.5) / bins * P;
        return h[(size_t) bi];
    };
    double best = coarse, bs = -1.0;
    for (double b = coarse - 1.0; b <= coarse + 1.0 + 1e-9; b += 0.02) if (const double s = score (b, nullptr); s > bs) { bs = s; best = b; }
    const double c2 = best;
    for (double b = c2 - 0.03; b <= c2 + 0.03 + 1e-9; b += 0.002) if (const double s = score (b, nullptr); s > bs) { bs = s; best = b; }
    double ph = 0.0;
    score (best, &ph);
    a.bpm = best;
    a.gridStart = ph * kHop;                           // hop resolution; refineGrid puts it on the sample
}
inline juce::int64 refineOnset (juce::AudioFormatReader& r, juce::int64 t, juce::int64 frames);
// the first beat to the sample: the median offset of the attacks found near 9 beats spread over the file
inline void refineGrid (Analysis& a, juce::AudioFormatReader& r)
{
    if (a.bpm <= 0) return;
    const double P = 60.0 * a.src.rate / a.bpm;
    const juce::int64 beats = (juce::int64) ((double) a.src.frames / P);
    std::vector<double> off;
    for (int k = 0; k < 9 && beats > 2; ++k)
    {
        const double t = a.gridStart + (double) (1 + (beats - 2) * k / 8) * P;
        if (t >= (double) a.src.frames - 1024) continue;
        off.push_back ((double) refineOnset (r, (juce::int64) t, a.src.frames) - t);
    }
    if (off.empty()) return;
    std::sort (off.begin(), off.end());
    a.gridStart += off[off.size() / 2];
    a.gridStart = std::fmod (a.gridStart, P);
    if (a.gridStart < 0) a.gridStart += P;
}

struct OpenOptions
{
    juce::File scratchDir;                             // FLAC / MP3 scratch WAVs go here
    juce::int64 ramCap = -1;                           // -1 = defaultRamCap()
};

// Open `f` and analyse it. Returns nullptr on cancel; error text in j.error.
inline std::shared_ptr<Analysis> open (const juce::File& f, const OpenOptions& opt, fops::Job& j)
{
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    auto A = std::make_shared<Analysis>();
    auto& S = A->src;
    S.file = f; S.pcm = f;
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr || r->lengthInSamples <= 0 || r->sampleRate <= 0) { j.error = "Cannot read this file."; return nullptr; }
    S.rate = r->sampleRate; S.ch = juce::jlimit (1, 2, (int) r->numChannels); S.bits = (int) r->bitsPerSample;
    S.isFloat = r->usesFloatingPointData; S.frames = r->lengthInSamples;
    S.format = f.hasFileExtension ("flac") ? "FLAC" : f.hasFileExtension ("mp3") ? "MP3" : f.hasFileExtension ("aif;aiff") ? "AIFF" : "WAV";
    const bool compressed = S.format == "FLAC" || S.format == "MP3";
    if (S.format == "MP3") { S.bits = 24; S.isFloat = false; r->lengthInSamples = (juce::int64) 1 << 40; S.frames = 0; }   // decoded to the end
    if (S.format == "FLAC") S.bits = juce::jlimit (16, 24, S.bits);

    std::unique_ptr<juce::AudioFormatWriter> scratchW;
    if (compressed)
    {
        const auto est = S.format == "MP3" ? (juce::int64) (f.getSize() * 12) : f.getSize() * 3;   // generous PCM estimate
        if (! opt.scratchDir.createDirectory()) { j.error = "Cannot create the scratch folder."; return nullptr; }
        if (m2u::wouldFill (opt.scratchDir, est)) { j.error = "Not enough free space to decode this file."; return nullptr; }
        S.pcm = opt.scratchDir.getChildFile (".chop_" + juce::String::toHexString (f.getFullPathName().hashCode64()) + "_" + juce::String ((juce::int64) juce::Time::currentTimeMillis()) + ".wav");
        S.pcm.deleteFile(); S.scratch = true;
        std::unique_ptr<juce::OutputStream> os (S.pcm.createOutputStream().release());
        juce::WavAudioFormat wav;
        if (os != nullptr)
            scratchW = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (S.rate).withNumChannels (S.ch).withBitsPerSample (S.bits));
        if (scratchW == nullptr) { S.pcm.deleteFile(); j.error = "Cannot write the scratch file."; return nullptr; }
    }
    else
    {
        const juce::int64 cap = opt.ramCap >= 0 ? opt.ramCap : defaultRamCap();
        if (f.getSize() <= cap)                        // small enough: the file's own bytes in RAM
        {
            auto mb = std::make_shared<juce::MemoryBlock>();
            if (f.loadFileAsData (*mb)) { S.ram = mb; r.reset (fm.createReaderFor (std::make_unique<juce::MemoryInputStream> (*S.ram, false))); }
            if (r == nullptr) { j.error = "Cannot read this file."; return nullptr; }
        }
    }

    A->peaks.begin (S.frames > 0 ? S.frames : (juce::int64) (f.getSize() * 12 / 4), S.ch);
    A->env.reserve (S.frames > 0 ? S.frames : f.getSize() * 3);
    auto est = std::make_unique<abpm::Estimator>();
    std::vector<int> votes;                            // 0.1 BPM bins
    const int chunk = 32768;
    juce::AudioBuffer<float> buf (2, chunk);
    std::vector<float> mono ((size_t) chunk);
    const double estScale = S.rate / abpm::kRate;      // the estimator assumes 44.1 kHz
    juce::int64 pos = 0, nextVote = (juce::int64) (8.0 * S.rate);
    j.total = juce::jmax<juce::int64> (1, S.frames > 0 ? S.frames : f.getSize());
    for (;;)
    {
        if (j.cancel.load()) { scratchW.reset(); if (S.scratch) S.pcm.deleteFile(); return nullptr; }
        int n = S.format == "MP3" ? 1152 * 28 : chunk;
        if (S.frames > 0) n = (int) juce::jmin<juce::int64> (chunk, S.frames - pos);
        if (n <= 0) break;
        buf.clear();
        bool ended = false;
        if (S.format == "MP3")                         // MP3: in decoder frames (1152), as prj::realLength counts them,
        {                                              // so the frames before the decoder's end are kept
            int got = 0;
            while (got + 1152 <= n && r->read (&buf, got, 1152, pos + got, true, true)) got += 1152;
            if (got < n) ended = true;
            n = got;
            if (n <= 0) break;
        }
        else
        {
            const bool ok = r->read (&buf, 0, n, pos, true, true);
            if (! ok && compressed) break;            // the decoder ran out
        }
        if (S.ch == 1) buf.copyFrom (1, 0, buf, 0, 0, n);
        A->peaks.add (buf.getReadPointer (0), buf.getReadPointer (1), n);
        for (int i = 0; i < n; ++i) mono[(size_t) i] = 0.5f * (buf.getSample (0, i) + buf.getSample (1, i));
        A->env.push (mono.data(), n, S.rate);
        est->push (mono.data(), n);
        if (scratchW != nullptr && ! scratchW->writeFromAudioSampleBuffer (buf, 0, n)) { scratchW.reset(); S.pcm.deleteFile(); j.error = "Scratch write failed (disk full?)."; return nullptr; }
        pos += n;
        if (S.frames > 0) j.done = pos; else j.done = juce::jmin<juce::int64> (j.total.load(), pos * 2);
        while (pos >= nextVote)
        {
            const double b = est->estimate();
            if (b > 0) votes.push_back ((int) std::lrint (b * estScale * 10.0));
            nextVote += (juce::int64) (4.0 * S.rate);
        }
        if (S.format == "MP3" && (ended || pos >= ((juce::int64) 1 << 31))) break;
    }
    if (S.frames <= 0)                                 // MP3: the real decoded length
    {
        S.frames = pos;
        if (pos <= 0) { scratchW.reset(); S.pcm.deleteFile(); j.error = "Cannot decode this file."; return nullptr; }
        A->peaks.frames = pos;
    }
    A->peaks.finish();
    scratchW.reset();                                  // scratch header written
    if (! votes.empty())                               // the most frequent 0.1 BPM bin (neighbours count half)
    {
        std::sort (votes.begin(), votes.end());
        int best = votes[0]; double bc = -1;
        for (int v : votes)
        {
            double c = 0;
            for (int w : votes) c += w == v ? 1.0 : std::abs (w - v) == 1 ? 0.5 : 0.0;
            if (c > bc) { bc = c; best = v; }
        }
        refineTempo (*A, best / 10.0);
        if (auto rr = A->src.reader (fm)) refineGrid (*A, *rr);
    }
    A->ms = juce::Time::getMillisecondCounterHiRes() - t0;
    j.done = j.total.load();
    return A;
}

// ---------------------------------------------------------------- slicing
// The boundaries from = b[0] < b[1] < ... < b[n] = frames; slice k = [b[k], b[k + 1]). [slice1] from = slice 1's start
// (0 unless moved): cuts closer than 128 frames after it are dropped.
inline std::vector<juce::int64> clean (std::vector<juce::int64> cuts, juce::int64 frames, juce::int64 from = 0)
{
    std::vector<juce::int64> b { from };
    std::sort (cuts.begin(), cuts.end());
    for (auto c : cuts)
        if (c >= b.back() + kMinLen && c <= frames - kMinLen && (int) b.size() < kMaxSlices) b.push_back (c);
    b.push_back (frames);
    return b;
}
// [slice1] n equal parts of [from, frames)
inline std::vector<juce::int64> equalParts (juce::int64 frames, int n, juce::int64 from = 0)
{
    n = juce::jlimit (1, kMaxSlices, n);
    std::vector<juce::int64> c;
    for (int k = 1; k < n; ++k) c.push_back (from + (juce::int64) std::nearbyint ((double) (frames - from) * k / n));   // [chopslicer] half to even, as SET SLICE (slices::equal)
    return clean (c, frames, from);
}
// every `beats` beats from start (frames), at bpm; the part before the first beat is its own slice. [slice1] from = slice
// 1's start: nothing before it is sliced (ChopApp passes start = from + NUDGE when slice 1 was moved).
inline std::vector<juce::int64> grid (juce::int64 frames, double rate, double bpm, double beats, double start, juce::int64 from = 0)
{
    std::vector<juce::int64> c;
    if (bpm <= 0 || beats <= 0) return clean (c, frames, from);
    const double step = 60.0 * rate / bpm * beats;
    while (start - step >= 0) start -= step;
    for (double t = start; t < (double) frames && (int) c.size() < kMaxSlices; t += step) c.push_back ((juce::int64) std::lrint (t));
    return clean (c, frames, from);
}
// onsets from the envelope: sensitivity 0..100, minimum gap (frames) -> hop-resolution frame positions
inline std::vector<juce::int64> pickOnsets (const Env& e, double rate, int sens, juce::int64 minGap)
{
    const auto& f = e.flux;
    const int n = (int) f.size();
    std::vector<juce::int64> out;
    if (n < 4) return out;
    double mean = 0, var = 0, lmax = 0;
    for (int i = 0; i < n; ++i) { mean += f[(size_t) i]; lmax = std::max (lmax, (double) e.level[(size_t) i]); }
    mean /= n;
    for (int i = 0; i < n; ++i) var += (f[(size_t) i] - mean) * (f[(size_t) i] - mean);
    const double sd = std::sqrt (var / n);
    std::vector<double> pre ((size_t) n + 1, 0.0);
    for (int i = 0; i < n; ++i) pre[(size_t) i + 1] = pre[(size_t) i] + f[(size_t) i];
    const int w = juce::jmax (2, (int) (0.25 * rate / kHop));                 // +-0.25 s local mean
    const double k = 3.0 - 2.8 * juce::jlimit (0, 100, sens) / 100.0;       // sens 0: strict .. 100: loose
    const int gap = juce::jmax (1, (int) (minGap / kHop));
    const double floorLvl = lmax * 1e-5;                                     // -50 dB under the loudest hop
    int last = -1000000;
    for (int i = 1; i < n; ++i)
    {
        const int a = juce::jmax (0, i - w), b = juce::jmin (n, i + w + 1);
        const double local = (pre[(size_t) b] - pre[(size_t) a]) / (b - a);
        const double v = f[(size_t) i];
        if (v < local + k * sd || v <= 0.0) continue;
        if (e.level[(size_t) i] < floorLvl) continue;
        bool peak = true;
        const int pw = juce::jmin (gap, juce::jmax (1, (int) (0.03 * rate / kHop)));   // a local peak (+-30 ms) ...
        for (int d = juce::jmax (0, i - pw); d <= juce::jmin (n - 1, i + pw) && peak; ++d) if (f[(size_t) d] > v) peak = false;
        if (! peak || i - last < gap) continue;                                  // ... at least the minimum length on
        out.push_back ((juce::int64) (i - 1) * kHop);                        // the hop where the energy rose
        last = i;
        if ((int) out.size() >= kMaxSlices) break;
    }
    return out;
}
// an onset found at hop resolution -> the attack's first sample: the first frame above 10 % of the peak that follows
inline juce::int64 refineOnset (juce::AudioFormatReader& r, juce::int64 t, juce::int64 frames)
{
    const juce::int64 a = juce::jmax<juce::int64> (0, t - 2 * kHop);
    const int n = (int) juce::jmin<juce::int64> (4 * kHop + 512, frames - a);
    if (n <= 8) return t;
    std::vector<float> l ((size_t) n), rr ((size_t) n);
    readFloat (r, a, n, l.data(), rr.data());
    float pk = 0.0f; int pi = 0;
    for (int i = 0; i < n; ++i) { const float v = std::max (std::abs (l[(size_t) i]), std::abs (rr[(size_t) i])); if (v > pk) { pk = v; pi = i; } }
    if (pk <= 0.0f) return t;
    // the quiet level before: the median-ish floor of the first hop
    float fl = 0.0f;
    for (int i = 0; i < juce::jmin (kHop, pi); ++i) fl = std::max (fl, std::max (std::abs (l[(size_t) i]), std::abs (rr[(size_t) i])));
    const float thr = std::max (0.1f * pk, fl * 2.0f);
    for (int i = 0; i <= pi; ++i)
        if (std::max (std::abs (l[(size_t) i]), std::abs (rr[(size_t) i])) >= thr) return a + i;
    return t;
}
// [sampleedit] the scan of zeroCross over any source: read (a, n, l, r) fills n frames from a as float stereo (mono:
// r = l). A crossing at a + i = the mono sum changes sign between frames a + i - 1 and a + i, or is exactly 0 there.
// dir 0: the nearest within +-radius of t (t itself when none; the earlier one on a tie); dir +1 / -1: the first one
// strictly after / before t within radius (-1 when none: the caller keeps its own value)
template <class Read>
inline juce::int64 zeroCrossScan (Read&& read, juce::int64 t, juce::int64 frames, int radius, int dir = 0)
{
    const juce::int64 a = juce::jmax<juce::int64> (0, dir > 0 ? t : t - radius);
    const juce::int64 z = juce::jmin<juce::int64> (frames, dir < 0 ? t + 1 : t + radius + 1);
    const int n = (int) juce::jmax<juce::int64> (0, z - a);
    if (n < 2) return dir != 0 ? -1 : t;
    std::vector<float> l ((size_t) n), rr ((size_t) n);
    read (a, n, l.data(), rr.data());
    juce::int64 best = dir != 0 ? -1 : t, bd = radius + 1;
    for (int i = 1; i < n; ++i)
    {
        const float p = l[(size_t) i - 1] + rr[(size_t) i - 1], q = l[(size_t) i] + rr[(size_t) i];
        if ((p <= 0.0f && q > 0.0f) || (p >= 0.0f && q < 0.0f) || q == 0.0f)
        {
            const juce::int64 at = a + i;
            if ((dir > 0 && at <= t) || (dir < 0 && at >= t)) continue;
            if (std::abs (at - t) < bd) { bd = std::abs (at - t); best = at; }
        }
    }
    return best;
}
// nearest zero crossing (mono sum) within +-radius frames; t itself when none
inline juce::int64 zeroCross (juce::AudioFormatReader& r, juce::int64 t, juce::int64 frames, int radius = 441)
{
    return zeroCrossScan ([&r] (juce::int64 a, int n, float* l, float* rr) { readFloat (r, a, n, l, rr); }, t, frames, radius);   // [sampleedit] shared scan
}
// [sampleedit] CHOP's NORMALIZE rule (one place; SampleEdit.h uses it too): peak -> -0.1 dBFS, then the extra gain
constexpr float kNormalizeDb = -0.1f;
inline float normalizeGain (float peak, float gainDb = 0.0f)
{
    return peak > 0.0f ? juce::Decibels::decibelsToGain (kNormalizeDb) / peak * juce::Decibels::decibelsToGain (gainDb) : 1.0f;
}

// ---------------------------------------------------------------- processing (non-destructive until export)
struct Proc
{
    float gainDb = 0.0f;
    bool normalize = false;
    int fadeInMs = 0, fadeOutMs = 0;
    bool reverse = false, trim = false;
    int chans = 0;                                     // 0 keep, 1 mono, 2 stereo
    bool stretch = false;                              // time stretch to the project BPM (WSOLA, Stretch.h)
    int pitch = 0;                                     // semitones (WSOLA, length kept)
    bool identity() const { return gainDb == 0.0f && ! normalize && fadeInMs == 0 && fadeOutMs == 0 && ! reverse && ! trim && chans == 0 && ! stretch && pitch == 0; }
    bool operator== (const Proc& o) const
    {
        return gainDb == o.gainDb && normalize == o.normalize && fadeInMs == o.fadeInMs && fadeOutMs == o.fadeOutMs && reverse == o.reverse
            && trim == o.trim && chans == o.chans && stretch == o.stretch && pitch == o.pitch;
    }
};

// the processed slice [a, b) as float (2 channels; outCh = channels to write). stretchRatio = project BPM / source BPM.
inline void render (juce::AudioFormatReader& r, const Source& s, juce::int64 a, juce::int64 b, const Proc& p, double stretchRatio,
                    juce::AudioBuffer<float>& out, int& outCh)
{
    const int n = (int) juce::jmax<juce::int64> (0, b - a);
    out.setSize (2, n + 1, false, false, false);
    readFloat (r, a, n, out.getWritePointer (0), out.getWritePointer (1));
    out.setSample (0, n, 0.0f); out.setSample (1, n, 0.0f);
    int len = n;
    outCh = p.chans == 1 ? 1 : p.chans == 2 ? 2 : s.ch;
    if (p.chans == 1 || (p.chans == 0 && s.ch == 1))
        for (int i = 0; i < len; ++i) { const float m = 0.5f * (out.getSample (0, i) + out.getSample (1, i)); out.setSample (0, i, m); out.setSample (1, i, m); }
    if (p.trim)                                        // silence below -60 dBFS at both ends
    {
        auto loud = [&] (int i) { return std::max (std::abs (out.getSample (0, i)), std::abs (out.getSample (1, i))) > 0.001f; };
        int x = 0, z = len;
        while (x < len && ! loud (x)) ++x;
        while (z > x && ! loud (z - 1)) --z;
        if (x > 0) for (int c = 0; c < 2; ++c) std::memmove (out.getWritePointer (c), out.getReadPointer (c) + x, sizeof (float) * (size_t) (z - x));
        len = juce::jmax (1, z - x);
    }
    if (p.reverse) for (int c = 0; c < 2; ++c) std::reverse (out.getWritePointer (c), out.getWritePointer (c) + len);
    const double tr = p.stretch && stretchRatio > 0 ? stretchRatio : 1.0, pf = std::pow (2.0, p.pitch / 12.0);
    if (tr != 1.0 || p.pitch != 0)                     // WSOLA: timeRate = source per output, pitch inside the grain
    {
        juce::AudioBuffer<float> src (2, len + 2);
        src.clear();
        for (int c = 0; c < 2; ++c) src.copyFrom (c, 0, out, c, 0, len);
        const int outLen = juce::jmax (1, (int) std::lrint (len / tr));
        out.setSize (2, outLen + 1, false, true, false);
        out.clear();
        auto v = std::make_unique<WsolaVoice>();
        v->start (src.getReadPointer (0), src.getReadPointer (1), 0.0, (double) len, tr, pf, 1024, 384);
        for (int at = 0; at < outLen && ! v->isFinished(); at += 512)
            v->render (out.getWritePointer (0) + at, out.getWritePointer (1) + at, juce::jmin (512, outLen - at), 1.0f, 1.0f);
        len = outLen;
    }
    float g = juce::Decibels::decibelsToGain (p.gainDb);
    if (p.normalize)
    {
        float pk = 0.0f;
        for (int c = 0; c < 2; ++c) pk = std::max (pk, out.getMagnitude (c, 0, len));
        g = normalizeGain (pk, p.gainDb);                                     // [sampleedit] the shared rule
    }
    if (g != 1.0f) out.applyGain (0, len, g);
    const int fi = juce::jmin (len, (int) (p.fadeInMs * s.rate / 1000.0)), fo = juce::jmin (len, (int) (p.fadeOutMs * s.rate / 1000.0));
    for (int c = 0; c < 2; ++c)
    {
        float* d = out.getWritePointer (c);
        for (int i = 0; i < fi; ++i) d[i] *= (float) i / fi;
        for (int i = 0; i < fo; ++i) d[len - 1 - i] *= (float) i / fo;
    }
    out.setSize (2, len, true, false, true);
}

// ---------------------------------------------------------------- export
inline juce::String sliceName (const juce::String& base, int k, int count)
{
    const int w = juce::jmax (2, (int) juce::String (count).length());
    return base + "_" + juce::String (k + 1).paddedLeft ('0', w) + ".wav";
}
inline juce::File defaultFolder (const juce::File& samplesRoot, const Source& s)
{
    return samplesRoot.getChildFile (fops::fatName (s.file.getFileNameWithoutExtension()) + "_chops");
}
inline void fsyncDir (const juce::File& d)
{
#if JUCE_LINUX || JUCE_MAC
    const int fd = ::open (d.getFullPathName().toRawUTF8(), O_RDONLY);
    if (fd >= 0) { ::fsync (fd); ::close (fd); }
#else
    (void) d;
#endif
}
// stock's sidecar "<file>.dat" { bar 0, bpm, sampleNum } (as LIVE SAMPLING SAVE: SamplingService.h); temp + rename
inline bool writeSidecar (const juce::File& f, double bpm, juce::int64 frames)
{
    juce::ValueTree adj ("SampleAdjunctData");
    adj.setProperty ("bar", 0.0, nullptr); adj.setProperty ("bpm", bpm, nullptr); adj.setProperty ("sampleNum", (int) frames, nullptr);
    juce::MemoryOutputStream mo; adj.writeToStream (mo);
    const auto dat = f.getSiblingFile (f.getFileName() + ".dat"), tmp = f.getSiblingFile ("." + f.getFileName() + ".dat.part");
    if (! tmp.replaceWithData (mo.getData(), mo.getDataSize())) { tmp.deleteFile(); return false; }
    return tmp.moveFileTo (dat);
}
// one slice -> WAV at the source's bit depth. Unprocessed: integers straight through (bit exact). frames written in
// *written. sidecarBpm > 0: also the .dat sidecar. Returns "" or the error.
inline juce::String writeSlice (juce::AudioFormatReader& r, const Source& s, juce::int64 a, juce::int64 b, const Proc& p, double stretchRatio,
                                const juce::File& out, double sidecarBpm, const std::atomic<bool>* cancel, juce::int64* written = nullptr,
                                std::atomic<juce::int64>* progress = nullptr)   // [sampleedit] frames copied so far
{
    const auto tmp = out.getSiblingFile ("." + out.getFileName() + ".part");
    tmp.deleteFile();
    juce::AudioBuffer<float> fb; int outCh = s.ch;
    const bool raw = p.identity();
    if (! raw) render (r, s, a, b, p, stretchRatio, fb, outCh);
    const int bits = s.outBits();
    auto opts = juce::AudioFormatWriterOptions().withSampleRate (s.rate).withNumChannels (outCh).withBitsPerSample (bits);
    if (bits == 32) opts = opts.withSampleFormat (s.isFloat ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                            : juce::AudioFormatWriterOptions::SampleFormat::integral);
    std::unique_ptr<juce::OutputStream> os (tmp.createOutputStream().release());
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w;
    if (os != nullptr) w = wav.createWriterFor (os, opts);
    if (w == nullptr) { tmp.deleteFile(); return "cannot write " + out.getFileName(); }
    bool ok = true;
    juce::int64 n = 0;
    if (raw)
    {
        const int chunk = 16384;
        std::vector<int> c0 ((size_t) chunk), c1 ((size_t) chunk);
        for (juce::int64 at = a; at < b && ok; at += chunk)
        {
            if (cancel != nullptr && cancel->load()) { ok = false; break; }
            const int k = (int) juce::jmin<juce::int64> (chunk, b - at);
            int* d[2] = { c0.data(), c1.data() };
            ok = r.read (d, juce::jmin (2, outCh), at, k, false);
            const int* cs[3] = { c0.data(), c1.data(), nullptr };
            if (outCh == 1) cs[1] = nullptr;
            ok = ok && w->write (cs, k);
            n += k;
            if (progress != nullptr) progress->fetch_add (k);                // [sampleedit]
        }
    }
    else
    {
        n = fb.getNumSamples();
        const float* ch[2] = { fb.getReadPointer (0), fb.getReadPointer (1) };
        ok = w->writeFromFloatArrays (ch, outCh, (int) n);
    }
    w.reset();
    if (! ok) { tmp.deleteFile(); return cancel != nullptr && cancel->load() ? "cancelled" : "write failed (disk full?)"; }
    out.deleteFile();
    if (! tmp.moveFileTo (out)) { tmp.deleteFile(); return "cannot rename " + out.getFileName(); }
    if (sidecarBpm > 0.0) writeSidecar (out, sidecarBpm, n);
    else out.getSiblingFile (out.getFileName() + ".dat").deleteFile();          // a stale one would lie about the tempo
    fsyncDir (out.getParentDirectory());
    if (written != nullptr) *written = n;
    return {};
}
// bytes a slice takes as a WAV (+ header slack)
inline juce::int64 sliceBytes (const Source& s, juce::int64 frames, const Proc& p, double stretchRatio)
{
    const int ch = p.chans == 1 ? 1 : p.chans == 2 ? 2 : s.ch;
    const double len = p.stretch && stretchRatio > 0 ? frames / stretchRatio : (double) frames;
    return (juce::int64) (len * ch * s.outBits() / 8) + 4096;
}

// ---------------------------------------------------------------- the streamed preview
// A worker reads the source (its own reader) into a lock-free ring; render() (the audio thread) copies out of it at
// 44.1 kHz (the worker resamples other rates). No allocation, lock or file access on the audio thread; an empty ring
// = silence. A play request: a path [a, b) once, or [a, b) then [la, lb) looping; or a prepared buffer (a processed
// slice), once or looping.
class Player
{
public:
    static constexpr int kRing = 1 << 15;              // frames (0.74 s at 44.1 kHz)
    static constexpr double kOutRate = 44100.0;

    Player() : ring ((size_t) kRing * 2, 0.0f) {}
    ~Player() { stopThread(); }
    float* ringData() { return ring.data(); }          // the app locks these pages (threads_mlock_range)
    size_t ringBytes() const { return ring.size() * sizeof (float); }

    void setSource (std::shared_ptr<const Analysis> a) { std::lock_guard<std::mutex> l (mu); src = std::move (a); req.kind = Req::Stop; ++reqGen; cv.notify_all(); }
    void startThread (std::function<void()> onStart = nullptr)
    {
        if (th.joinable()) return;
        quit = false;
        th = std::thread ([this, onStart] { if (onStart) onStart(); loop(); });
    }
    void stopThread()
    {
        { std::lock_guard<std::mutex> l (mu); quit = true; }
        cv.notify_all();
        if (th.joinable()) th.join();
    }
    // UI thread
    void play (juce::int64 a, juce::int64 b, bool loop) { request ({ Req::Path, a, b, loop, nullptr }); }
    void playBuffer (std::shared_ptr<const juce::AudioBuffer<float>> buf, juce::int64 at, bool loop) { request ({ Req::Buffer, at, 0, loop, std::move (buf) }); }
    void stop() { request ({ Req::Stop, 0, 0, false, nullptr }); }
    void setGain (float g) { gain.store (g); }
    // the source frame now playing (Path) or the buffer frame (Buffer); -1 when silent
    double position() const
    {
        const int g = shownGen.load (std::memory_order_acquire);
        if (g != reqGen.load() || done.load()) return -1.0;
        std::lock_guard<std::mutex> l (mu);
        const double c = (double) consumed.load() * stepNow;
        if (cur.kind == Req::Stop) return -1.0;
        const double len = (double) (cur.b - cur.a);
        if (cur.kind == Req::Buffer)
        {
            const double bl = cur.buf != nullptr ? cur.buf->getNumSamples() : 0.0;
            if (bl <= 0) return -1.0;
            return cur.loop ? std::fmod ((double) cur.a + c, bl) : std::min (bl, (double) cur.a + c);
        }
        if (! cur.loop || len <= 0) return std::min ((double) cur.b, (double) cur.a + c);
        return (double) cur.a + std::fmod (c, len);
    }
    bool playing() const { return position() >= 0.0; }
    int underruns() const { return under.load(); }

    // audio thread: adds n frames into L / R
    void render (float* L, float* R, int n) noexcept
    {
        const int fg = flushGen.load (std::memory_order_acquire);
        if (fg != seenGen) { seenGen = fg; rd.store (flushAt.load (std::memory_order_relaxed), std::memory_order_release); consumed.store (0); done.store (false); shownGen.store (fg, std::memory_order_release); }
        if (done.load (std::memory_order_relaxed)) return;
        const uint32_t w = wr.load (std::memory_order_acquire);
        uint32_t r = rd.load (std::memory_order_relaxed);
        const int avail = (int) juce::jmin<uint32_t> ((uint32_t) n, w - r);
        const float g = gain.load (std::memory_order_relaxed);
        for (int i = 0; i < avail; ++i, ++r)
        {
            const size_t k = (size_t) (r & (kRing - 1)) * 2;
            L[i] += ring[k] * g; R[i] += ring[k + 1] * g;
        }
        rd.store (r, std::memory_order_release);
        consumed.fetch_add ((uint32_t) avail, std::memory_order_relaxed);
        if (endGen.load (std::memory_order_acquire) == fg && (int32_t) (r - endAt.load (std::memory_order_relaxed)) >= 0) done.store (true);
        else if (avail < n && active.load (std::memory_order_relaxed)) under.fetch_add (1, std::memory_order_relaxed);
    }

private:
    struct Req { enum Kind { Stop, Path, Buffer } kind = Stop; juce::int64 a = 0, b = 0; bool loop = false; std::shared_ptr<const juce::AudioBuffer<float>> buf; };
    std::vector<float> ring;
    // 32-bit ring counters (they wrap; differences stay right with a power-of-two ring): lock-free on the unit's ARMv7
    std::atomic<uint32_t> wr { 0 }, rd { 0 }, flushAt { 0 }, endAt { 0 };
    std::atomic<int> flushGen { 0 }, endGen { -1 }, shownGen { -1 }, under { 0 };
    std::atomic<int> reqGen { 0 };
    std::atomic<uint32_t> consumed { 0 };                 // output frames since the flush (wraps after 27 h)
    static_assert (std::atomic<uint32_t>::is_always_lock_free && std::atomic<int>::is_always_lock_free
                   && std::atomic<float>::is_always_lock_free && std::atomic<bool>::is_always_lock_free, "the audio side must be lock-free");
    std::atomic<bool> done { true }, active { false };
    std::atomic<float> gain { 1.0f };
    int seenGen = 0;
    mutable std::mutex mu;
    std::condition_variable cv;
    std::thread th;
    bool quit = false;
    Req req, cur;
    double stepNow = 1.0;
    std::shared_ptr<const Analysis> src;

    void request (Req r) { std::lock_guard<std::mutex> l (mu); req = std::move (r); ++reqGen; cv.notify_all(); }

    void loop()
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader;
        std::shared_ptr<const Analysis> readerOf;          // [filesroot] held (a raw pointer could be a reused address)
        int handled = -1;
        double pos = 0.0, step = 1.0;
        Req q;
        bool feeding = false;
        std::vector<float> l (4096 + 4), r (4096 + 4);
        for (;;)
        {
            std::shared_ptr<const Analysis> a;
            {
                std::unique_lock<std::mutex> lk (mu);
                cv.wait_for (lk, std::chrono::milliseconds (feeding ? 3 : 50), [&] { return quit || reqGen.load() != handled; });
                if (quit) return;
                a = src;
                if (reqGen.load() != handled)
                {
                    handled = reqGen.load(); q = req;
                    step = a != nullptr && q.kind == Req::Path ? a->src.rate / kOutRate : 1.0;
                    cur = q; stepNow = step;
                    pos = (double) q.a;
                    flushAt.store (wr.load()); flushGen.store (handled, std::memory_order_release);
                    feeding = q.kind != Req::Stop && (q.kind == Req::Buffer ? q.buf != nullptr : a != nullptr && q.b > q.a);
                    if (q.kind == Req::Stop) { reader.reset(); readerOf.reset(); }   // [filesroot] a stop closes the file (USB MASS STORAGE unmounts)
                    active.store (feeding);
                }
            }
            if (! feeding) continue;
            if (q.kind == Req::Path && (reader == nullptr || readerOf != a)) { reader = a->src.reader (fm); readerOf = a; if (reader == nullptr) { feeding = false; continue; } }
            // fill what the ring has room for (the audio side's rd may lag behind a flush: wait for it)
            for (;;)
            {
                if (reqGen.load() != handled) break;
                const uint32_t w = wr.load(), rr = rd.load (std::memory_order_acquire);
                if (flushGen.load() != shownGen.load()) break;                          // audio not past the flush yet
                const int room = (int) juce::jmin<uint32_t> (4096, (uint32_t) kRing - (w - rr));
                if (room < 256) break;
                int made = 0;
                if (q.kind == Req::Buffer)
                {
                    const auto& b = *q.buf;
                    const int bl = b.getNumSamples();
                    for (; made < room; ++made)
                    {
                        if ((juce::int64) pos >= bl) { if (q.loop && bl > 0) pos = 0; else break; }
                        const size_t k = (size_t) ((w + (uint32_t) made) & (kRing - 1)) * 2;
                        ring[k] = b.getSample (0, (int) pos); ring[k + 1] = b.getSample (juce::jmin (1, b.getNumChannels() - 1), (int) pos);
                        pos += 1.0;
                    }
                }
                else
                {
                    const juce::int64 ia = (juce::int64) pos;
                    const int need = (int) std::ceil (room * step) + 2;
                    if ((int) l.size() < need) { l.resize ((size_t) need); r.resize ((size_t) need); }
                    readFloat (*reader, ia, need, l.data(), r.data());
                    for (; made < room; ++made)
                    {
                        if (pos >= (double) q.b)
                        {
                            if (! q.loop) break;
                            pos = (double) q.a + std::fmod (pos - (double) q.b, (double) juce::jmax<juce::int64> (1, q.b - q.a));
                            break;                                      // re-read from the loop start next round
                        }
                        const double f = pos - (double) ia;
                        const int k0 = (int) f; const float fr = (float) (f - k0);
                        if (k0 + 1 >= need) break;
                        const size_t k = (size_t) ((w + (uint32_t) made) & (kRing - 1)) * 2;
                        ring[k] = l[(size_t) k0] + (l[(size_t) k0 + 1] - l[(size_t) k0]) * fr;
                        ring[k + 1] = r[(size_t) k0] + (r[(size_t) k0 + 1] - r[(size_t) k0]) * fr;
                        pos += step;
                    }
                }
                wr.store (w + (uint32_t) made, std::memory_order_release);
                const bool ended = q.kind == Req::Buffer ? (! q.loop && pos >= q.buf->getNumSamples()) : (! q.loop && pos >= (double) q.b);
                if (ended) { endAt.store (w + (uint32_t) made, std::memory_order_relaxed); endGen.store (handled, std::memory_order_release); feeding = false; break; }
                if (made == 0) break;
            }
        }
    }
};
} // namespace chop
