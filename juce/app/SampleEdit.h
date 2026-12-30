// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [sampleedit] SAMPLING/EDIT + PLAYBACK + FILES sample tools (ours; stock 1.60 has none of them). UI-free core, tested
// on the Mac by tools/sampleedit_test.cpp (chained from tools/files_test.sh).
//  - ZERO SNAP: START / END / LOOP START (PLAYBACK) and SELECTION START / END (SAMPLING/EDIT) land on the nearest zero
//    crossing of the mono sum within +-10 ms (CHOP's chop::zeroCrossScan), read from the sample in RAM (no file).
//    A touch drag takes the nearest crossing; a knob turn takes the nearest crossing of where it would land, or the
//    next one past the old value in the turn's direction (so a small step / SHIFT never sticks on one crossing).
//  - TRIM: a new WAV with only frames [a, b) of the file, same rate / bit depth / channels (integers copied: bit
//    exact, chop::writeSlice); the track is pointed at it with START 0, END = its length, LOOP START shifted, the
//    SET SLICE grid shifted (points outside dropped; an equal grid becomes a hand grid at the same places).
//  - NORMALIZE: CHOP's rule (chop::normalizeGain: peak -> -0.1 dBFS; [normalize] SAMPLING/EDIT's SAMPLE TOOLS pass the
//    NORMALIZE button's target instead, default -1 dBFS), two passes over the file in chunks (any length:
//    FILES may hand a 10-minute file), into a new file of the same length / format. A part [a, b) only: the gain
//    applies inside it, ramped over 5 ms at an inner edge (no step at the edges, nothing outside changes or clips).
//  Files: <name>_trim.wav / <name>_norm.wav (then _trim_2 ...) next to the original when that is inside a Samples
//  folder (stock's path form needs it), else the caller's folder. The original is never touched. Tempo: the new
//  file gets the sidecar <file>.dat { bar 0, bpm, sampleNum } (as LIVE SAMPLING SAVE) with the original's tempo, so
//  TIME STRETCH plays it at the same speed (without one the loader would guess from the new, shorter length).
//  sidecarBpm: > 0 that tempo, < 0 a sidecar saying "no tempo" (bar 0, bpm 0: stock forces TIME STRETCH Off), 0 none.
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <vector>
#include "Chop.h"
#include "FileOps.h"
#include "Pcm.h"
#include "SliceGrid.h"
#include "NetTime.h"     // [clock] NORMALIZE keeps the recording stamp

namespace sedit
{
constexpr juce::int64 kMinLen = 128;                   // as pbd::kMinLength / slices::kMinLen

// ---------------------------------------------------------------- ZERO SNAP
inline int radiusFor (double rate) { return juce::jmax (1, (int) std::lround ((rate > 0 ? rate : 44100.0) * 0.010)); }   // +-10 ms
inline auto viewReader (const pcm::View& v)
{
    return [&v] (juce::int64 a, int n, float* l, float* r)
    {
        std::fill (l, l + n, 0.0f); std::fill (r, r + n, 0.0f);
        const juce::int64 f = v.getNumSamples();
        const juce::int64 a0 = juce::jlimit<juce::int64> (0, f, a), a1 = juce::jlimit<juce::int64> (0, f, a + n);
        if (a1 <= a0) return;
        v.read (0, a0, (int) (a1 - a0), l + (a0 - a));
        v.read (1, a0, (int) (a1 - a0), r + (a0 - a));
    };
}
// nearest crossing (touch drags): t itself when none within reach
__attribute__ ((noinline)) inline juce::int64 snapNearest (const pcm::View& v, double rate, juce::int64 t)
{
    if (v.empty()) return t;
    return chop::zeroCrossScan (viewReader (v), t, (juce::int64) v.getNumSamples(), radiusFor (rate));
}
// a knob moved the value from cur to target: the nearest crossing of target if it lies past cur that way, else the
// first crossing past cur that way (within reach of cur), else target unchanged
template <class Read>
inline juce::int64 snapMoveIn (Read&& rd, juce::int64 n, double rate, juce::int64 cur, juce::int64 target)   // [zeroall] over any source (CHOP: the file)
{
    if (n <= 0 || target == cur) return target;
    const int dir = target > cur ? 1 : -1, rad = radiusFor (rate);
    const juce::int64 z = chop::zeroCrossScan (rd, target, n, rad);
    if ((dir > 0 && z > cur) || (dir < 0 && z < cur)) return z;
    const juce::int64 nx = chop::zeroCrossScan (rd, cur, n, rad, dir);
    return nx >= 0 ? nx : target;
}
__attribute__ ((noinline)) inline juce::int64 snapMove (const pcm::View& v, double rate, juce::int64 cur, juce::int64 target)
{
    return v.empty() ? target : snapMoveIn (viewReader (v), (juce::int64) v.getNumSamples(), rate, cur, target);
}
// [zeroall] a new cut at t inside [lo, hi] (SET SLICE and CHOP, ADD SLICE): the nearest crossing in there, else the first
// one after lo (t = lo right behind a slice's start: the nearest is often that start itself), else t
template <class Read>
inline juce::int64 snapCutIn (Read&& rd, juce::int64 n, double rate, juce::int64 t, juce::int64 lo, juce::int64 hi)
{
    if (n <= 0 || hi < lo) return t;
    const int rad = radiusFor (rate);
    juce::int64 z = chop::zeroCrossScan (rd, t, n, rad);
    if (z >= lo && z <= hi) return z;
    z = chop::zeroCrossScan (rd, t, n, rad, z < lo ? 1 : -1);
    return z >= lo && z <= hi ? z : t;
}

// a knob's new value with ZERO SNAP: snapMove, except SHIFT (fine) = exactly the knob's own step (one sample), no snap
inline juce::int64 knobTarget (const pcm::View& v, double rate, juce::int64 cur, juce::int64 target, bool snapOn, bool shift)
{
    return snapOn && ! shift ? snapMove (v, rate, cur, target) : target;
}

// ---------------------------------------------------------------- file names
inline bool nameTaken (const juce::File& dir, const juce::String& base)   // as SamplingService::nameTaken
{
    for (auto ext : { ".wav", ".aiff", ".aif" }) if (dir.getChildFile (base + ext).exists()) return true;
    return false;
}
// <base><suffix>.wav, else <base><suffix>_2.wav, _3 ... (FAT-safe name)
inline juce::File uniqueFile (const juce::File& dir, const juce::String& base, const juce::String& suffix)
{
    const auto b = fops::fatName (base + suffix);
    if (! nameTaken (dir, b)) return dir.getChildFile (b + ".wav");
    for (int i = 2; i < 10000; ++i)
        if (const auto n = b + "_" + juce::String (i); ! nameTaken (dir, n)) return dir.getChildFile (n + ".wav");
    return dir.getChildFile (b + "_x.wav");
}
// next to the original when `inSamples` (its path has stock's path form), else `fallback`
inline juce::File outFolder (const juce::File& original, bool inSamples, const juce::File& fallback)
{
    return inSamples ? original.getParentDirectory() : fallback;
}

// ---------------------------------------------------------------- the source file
inline bool openSource (juce::AudioFormatManager& fm, const juce::File& f, chop::Source& s, std::unique_ptr<juce::AudioFormatReader>& r)
{
    r.reset (fm.createReaderFor (f));
    if (r == nullptr || r->lengthInSamples <= 0) return false;
    s.file = s.pcm = f;
    s.rate = r->sampleRate;
    s.ch = juce::jlimit (1, 2, (int) r->numChannels);
    s.bits = (int) r->bitsPerSample;
    s.isFloat = r->usesFloatingPointData;
    if (! s.isFloat && s.bits != 8 && s.bits != 16 && s.bits != 24 && s.bits != 32) s.bits = 24;   // an odd source: 24-bit out
    s.frames = r->lengthInSamples;
    s.format = f.getFileExtension().substring (1).toUpperCase();
    return true;
}
inline juce::String freeSpaceError (const juce::File& dir, juce::int64 bytes)
{
    if (! dir.isDirectory() && ! dir.createDirectory()) return "Cannot create the folder.";
    if (dir.getBytesFreeOnVolume() < bytes + (1 << 20)) return "Not enough free space.";
    return {};
}

// ---------------------------------------------------------------- TRIM
// frames [a, b) of src -> dst (bit exact). job: progress (total = b - a) + cancel. "" or the error.
__attribute__ ((noinline)) inline juce::String trimFile (juce::AudioFormatManager& fm, const juce::File& src, juce::int64 a, juce::int64 b,
                              const juce::File& dst, double sidecarBpm, fops::Job* job = nullptr)
{
    chop::Source s; std::unique_ptr<juce::AudioFormatReader> r;
    if (! openSource (fm, src, s, r)) return "Cannot read " + src.getFileName() + ".";
    a = juce::jlimit<juce::int64> (0, s.frames, a); b = juce::jlimit<juce::int64> (a, s.frames, b);
    if (b - a < kMinLen) return "The part is too short.";
    if (dst.exists()) return dst.getFileName() + " exists.";
    if (auto e = freeSpaceError (dst.getParentDirectory(), chop::sliceBytes (s, b - a, {}, 1.0)); e.isNotEmpty()) return e;
    if (job != nullptr) { job->total = b - a; job->done = 0; }
    auto e = chop::writeSlice (*r, s, a, b, {}, 1.0, dst, sidecarBpm, job != nullptr ? &job->cancel : nullptr, nullptr,
                               job != nullptr ? &job->done : nullptr);
    if (e.isEmpty() && sidecarBpm < 0.0) chop::writeSidecar (dst, 0.0, b - a);   // "no tempo" kept (stock: TIME STRETCH Off)
    return e;
}

// ---------------------------------------------------------------- NORMALIZE
struct NormResult { float peakDb = -100.0f, gainDb = 0.0f; };
// the gain of frame i for a part [a, b) of an n-frame file: g inside, ramped from 1 over `ramp` frames at an edge that
// is not the file's own end, 1 outside
inline double partGain (juce::int64 i, juce::int64 a, juce::int64 b, juce::int64 n, juce::int64 ramp, double g)
{
    if (i < a || i >= b) return 1.0;
    double k = 1.0;
    if (ramp > 0 && a > 0 && i - a < ramp) k = std::min (k, (double) (i - a) / (double) ramp);
    if (ramp > 0 && b < n && b - 1 - i < ramp) k = std::min (k, (double) (b - 1 - i) / (double) ramp);
    return 1.0 + (g - 1.0) * k;
}
// the whole of src -> dst at the same format, the part [a, b) normalized (a = 0, b = length: the whole file).
// job: progress (total = 2 passes) + cancel. "" or the error; res: the peak found and the gain applied.
__attribute__ ((noinline)) inline juce::String normalizeFile (juce::AudioFormatManager& fm, const juce::File& src, juce::int64 a, juce::int64 b,
                                   const juce::File& dst, double sidecarBpm, fops::Job* job = nullptr, NormResult* res = nullptr,
                                   double targetDb = 1.0)   // [normalize] <= 0: peak -> that dBFS (SAMPLING/EDIT's target); else CHOP's rule
{
    chop::Source s; std::unique_ptr<juce::AudioFormatReader> r;
    if (! openSource (fm, src, s, r)) return "Cannot read " + src.getFileName() + ".";
    const juce::int64 n = s.frames;
    a = juce::jlimit<juce::int64> (0, n, a); b = juce::jlimit<juce::int64> (a, n, b);
    if (b - a < 1) return "Nothing to normalize.";
    if (dst.exists()) return dst.getFileName() + " exists.";
    if (auto e = freeSpaceError (dst.getParentDirectory(), chop::sliceBytes (s, n, {}, 1.0)); e.isNotEmpty()) return e;
    const auto* cancel = job != nullptr ? &job->cancel : nullptr;
    if (job != nullptr) { job->total = (b - a) + n; job->done = 0; }
    const int chunk = 16384, nch = s.ch;
    std::vector<int> i0 ((size_t) chunk), i1 ((size_t) chunk);
    int* d[2] = { i0.data(), i1.data() };
    // pass 1: the peak of the part (integers: left-justified 32-bit; float files: the float bits)
    double pk = 0.0;
    for (juce::int64 at = a; at < b; at += chunk)
    {
        if (cancel != nullptr && cancel->load()) return "cancelled";
        const int k = (int) juce::jmin<juce::int64> (chunk, b - at);
        if (! r->read (d, nch, at, k, false)) return "Cannot read " + src.getFileName() + ".";
        for (int c = 0; c < nch; ++c)
            for (int i = 0; i < k; ++i)
            {
                const double v = s.isFloat ? (double) std::abs (reinterpret_cast<const float*> (d[c])[i]) : std::abs ((double) d[c][i]) / 2147483648.0;
                if (v > pk) pk = v;
            }
        if (job != nullptr) job->done.fetch_add (k);
    }
    if (pk <= 0.0) return "The sample is silent.";
    const double g = targetDb <= 0.0 ? std::pow (10.0, targetDb / 20.0) / pk : (double) chop::normalizeGain ((float) pk);   // [normalize]
    if (res != nullptr) { res->peakDb = (float) juce::Decibels::gainToDecibels (pk); res->gainDb = (float) juce::Decibels::gainToDecibels (g); }
    // pass 2: everything, the part with the gain; integers quantised to the file's own step (exact peak, no clip)
    const auto tmp = dst.getSiblingFile ("." + dst.getFileName() + ".part");
    tmp.deleteFile();
    const int bits = s.outBits();
    auto opts = juce::AudioFormatWriterOptions().withSampleRate (s.rate).withNumChannels (nch).withBitsPerSample (bits)
                    .withMetadataValues (nettime::Clock::carry (r->metadataValues));   // [clock] the recording stamp stays
    if (bits == 32) opts = opts.withSampleFormat (s.isFloat ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                            : juce::AudioFormatWriterOptions::SampleFormat::integral);
    std::unique_ptr<juce::OutputStream> os (tmp.createOutputStream().release());
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w;
    if (os != nullptr) w = wav.createWriterFor (os, opts);
    if (w == nullptr) { tmp.deleteFile(); return "Cannot write " + dst.getFileName() + "."; }
    const juce::int64 ramp = (a > 0 || b < n) ? juce::jmin<juce::int64> ((juce::int64) (s.rate * 0.005), (b - a) / 4) : 0;
    const double step = s.isFloat ? 0.0 : std::ldexp (1.0, 32 - juce::jlimit (8, 32, bits));
    bool ok = true;
    for (juce::int64 at = 0; at < n && ok; at += chunk)
    {
        if (cancel != nullptr && cancel->load()) { ok = false; break; }
        const int k = (int) juce::jmin<juce::int64> (chunk, n - at);
        ok = r->read (d, nch, at, k, false);
        if (ok && at + k > a && at < b)
            for (int i = 0; i < k; ++i)
            {
                const double gi = partGain (at + i, a, b, n, ramp, g);
                if (gi == 1.0) continue;
                for (int c = 0; c < nch; ++c)
                {
                    if (s.isFloat) { float& f = reinterpret_cast<float*> (d[c])[i]; f = (float) (f * gi); continue; }
                    const double v = std::round ((double) d[c][i] * gi / step) * step;
                    d[c][i] = (int) juce::jlimit (-2147483648.0, 2147483647.0, v);
                }
            }
        const int* cs[3] = { d[0], nch > 1 ? d[1] : nullptr, nullptr };
        ok = ok && w->write (cs, k);
        if (job != nullptr) job->done.fetch_add (k);
    }
    w.reset();
    if (! ok) { tmp.deleteFile(); return cancel != nullptr && cancel->load() ? juce::String ("cancelled") : juce::String ("Write failed (disk full?)."); }
    if (! tmp.moveFileTo (dst)) { tmp.deleteFile(); return "Cannot rename " + dst.getFileName() + "."; }
    if (sidecarBpm != 0.0) chop::writeSidecar (dst, juce::jmax (0.0, sidecarBpm), n);   // < 0: "no tempo" kept
    chop::fsyncDir (dst.getParentDirectory());
    return {};
}

// ---------------------------------------------------------------- the track after TRIM
struct Region { juce::int64 start = 0, loopStart = 0, length = 0; };
// a step's START / LOOP START / LENGTH locks (-1 = none) after TRIM [a, a + n) (oldStart: the track's START before,
// used when the step has no START lock of its own). The locked region keeps the part of the audio still there:
//  START: shifted by -a, clamped up to 0 (it began in the cut-off head); past the new end - 128: the step's region is
//         gone: all three locks removed;
//  LOOP START: shifted by -a, clamped up to 0; past the new end - 128: removed;
//  LENGTH: less the cut-off head before its start (max (0, a - start)), at most to the new end; under 128: removed.
inline void trimStepLocks (juce::int64& s, juce::int64& l, juce::int64& len, juce::int64 oldStart, juce::int64 a, juce::int64 n)
{
    const juce::int64 maxS = juce::jmax<juce::int64> (0, n - kMinLen);
    const juce::int64 oldS = s >= 0 ? s : oldStart;
    if (s >= 0)
    {
        s -= a;
        if (s > maxS) { s = l = len = -1; return; }
        s = juce::jmax<juce::int64> (0, s);
    }
    if (l >= 0) { l -= a; l = l > maxS ? -1 : juce::jmax<juce::int64> (0, l); }
    if (len >= 0)
    {
        len -= juce::jmax<juce::int64> (0, a - oldS);
        len = juce::jmin (len, n - (s >= 0 ? s : 0));
        if (len < kMinLen) len = -1;
    }
}
// TRIM [a, a + len): START 0, END = len, LOOP START where it was in the audio (inside START .. END - 128)
inline Region trimmedRegion (juce::int64 oldLoopStart, juce::int64 a, juce::int64 len)
{
    Region r;
    r.length = len;
    r.loopStart = juce::jlimit<juce::int64> (0, juce::jmax<juce::int64> (0, len - kMinLen), oldLoopStart - a);
    return r;
}
// the SET SLICE grid after TRIM [a, a + len) of an oldFrames file: the boundaries shifted by -a, those outside (or
// closer than 128 frames to a kept one / the ends) dropped. An equal grid of one slice (none) stays as it is; any
// other grid is written as a hand grid at the same places (an equal grid would re-span the shorter file).
// Returns the slice count now.
__attribute__ ((noinline)) inline int trimSlices (juce::ValueTree sd, juce::int64 oldFrames, juce::int64 a, juce::int64 len)
{
    if (! sd.isValid()) return 0;
    if (! slices::isManual (sd) && (int) sd.getProperty ("nGrids", 1) <= 1) return 1;
    const auto old = slices::read (sd, oldFrames);
    // [slice1] a moved slice 1 start keeps its place in the audio (0 when TRIM cut it off or left < 128 frames after it)
    const juce::int64 s0 = old.front() - a;
    std::vector<juce::int64> b { s0 > 0 && s0 <= len - slices::kMinLen ? s0 : 0 };
    for (size_t k = 1; k + 1 < old.size(); ++k)
    {
        const juce::int64 y = old[k] - a;
        if (y - b.back() >= slices::kMinLen && len - y >= slices::kMinLen) b.push_back (y);
    }
    b.push_back (len);
    const int n = (int) b.size() - 1;
    const int wo = (int) sd.getProperty ("windowOffset", 0);
    if (n <= 1 && b.front() == 0) slices::writeEqual (sd, 1);
    else { slices::writeManual (sd, b); sd.setProperty ("windowOffset", juce::jlimit (0, n - 1, wo), nullptr); }
    return n;
}
}
