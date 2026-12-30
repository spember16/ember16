// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midiimport] MIDI FILE IMPORT, lean version (OPTIMIZATION_NOTES "MIDI FILE IMPORT (LEAN version)"): one .mid file ->
// ONE track of the current pattern (+ the following patterns of the scene when it is longer), nothing else touched.
// UI thread. Plain planning (no Sequencer / AppContext): tools/midiimport_test.cpp checks it.
//
//  - Every note-on of every track and channel of the file (format 0 / 1; a note-on with velocity 0 is a note-off) is
//    placed on the 16th grid: step = nearest 16th; the rest goes to the step's OFFSET (id 10, units of
//    seq::kOffsetBeats = 1/192 beat, so -24..+24 = within half a step) - the off-grid feel stays.
//  - PPQ files: beats = ticks / PPQ (tempo changes do not move notes; the project's BPM plays it). SMPTE files: seconds
//    -> beats at the file's first tempo (120 BPM when it has none).
//  - MIDI track: notes exactly as written; the notes of one step = a step chord: NOTE (id 0x80, the lowest kept note)
//    + NOTE2..4 (0x81..0x83, semitones above it), so 4 notes max (stock's slots); more = the 4 loudest stay (ties: the
//    lower note), the rest are counted as dropped. The same note twice on one step (sub-16th repeats) counts once
//    (counted as merged). VELOCITY (0x84) = the loudest note of the step; LENGTH (0x86, quarter steps 1..256 as the
//    NOTE dock) = the longest. OFFSET = the earliest note's.
//  - TORAIZ AS-1 track (mono, no NOTE2..4): one note per step, the loudest (ties: the higher).
//  - SAMPLE track: one pitch per step, the loudest note (ties: the higher); note 48 = the sample's own pitch (stock
//    MIDI IN: notes 24..72 play pitched, 48 = original), the semitone snapped to the nearest note of the track's SET
//    SCALE (scale + KEY SHIFT; ties: the lower), written like a recorded SCALE pad: PITCH lock (id 0) = PITCH +
//    semitones * 100. Out of the track's range (OFF +-24, M.TMP +-12, RESMPL root only: PadCore scaleInRange) =
//    dropped and counted. VELOCITY (id 4) = the note's velocity. Note lengths are not used (a sample plays its own).
//  - Length: the file's last note-on / note end / end-of-track rounded up to whole bars (16 steps). Up to 256 steps
//    (16 bars, [polylong] long patterns) in one pattern; longer = 256-step chunks into the following patterns (64 max
//    per scene; the rest is cut, counted).
//    Pattern Length grows to the file's bars, never shrinks (user decision 2026-11-26: Length is shared by the 16
//    tracks, so a longer import lengthens that pattern for all of them).
//  - Several patterns loop through FOLLOW ACTIONS (FollowCore.h, saved as sp16xFollow, carried by the re-save sidecar;
//    user 2026-11-26, instead of a runtime chain): each imported pattern but the last = NEXT after 1 play (GOTO the
//    next one when it is in another bank or its chunk has no steps: NEXT would skip it), the last = back to the first
//    (FIRST when the first is slot 1 of its bank and has steps, else GOTO it), CHANCE 100. Only the rules of the
//    patterns written change. The rules written are recorded on the SceneData (sp16xImportFollow "k0:pack,pack;...")
//    so a later, shorter import from the same first pattern clears the ones it no longer covers - only while they are
//    still exactly what the import wrote (a rule the user changed since stays); the record is per track, so another
//    track's import never clears them. An import where every note was dropped changes nothing.
#pragma once
#include <JuceHeader.h>
#include <vector>
#include <algorithm>
#include "../SeqCore.h"
#include "../PadCore.h"
#include "../TrackType.h"
#include "../FollowCore.h"

namespace midiimp
{
enum Kind { Midi = 0, As1, Sample, Plug };                  // Plug: PLUGIN / INSTRUMENT, their own note words (SeqCore PlugStep), chords too
struct Target
{
    int kind = Midi;
    int scale = 0, keyShift = 0, stretch = 0, cents = 0;      // SAMPLE: ScaleSetting + PlaybackData (PadModes scaleOf)
};

struct Hit { double pos16; int note, vel; double len16; };    // one note-on (positions in 16ths)

struct Step
{
    bool on = false;
    int n = 0; uint8_t notes[4] {};                            // MIDI: sorted ascending; AS-1 / SAMPLE: n = 1
    int vel = 0, lenQ = 0, offset = 0;
    int32_t pitch = 0;                                         // SAMPLE: PITCH lock (cents)
};

struct Plan
{
    std::vector<std::vector<Step>> pats;                       // chunks of kChunk steps
    std::vector<int> lengths;                                  // steps per chunk (whole bars, 16..256)
    int notes = 0, placed = 0, steps = 0;                      // note-ons read, notes written, steps on
    int droppedChord = 0, droppedRange = 0, merged = 0, droppedCut = 0;
    int totalSteps = 0;                                        // the file's length in 16ths (whole bars)
    juce::String error;
    int dropped() const { return droppedChord + droppedRange + droppedCut; }
};

constexpr int kStepUnits = 48;                                 // OFFSET units per 16th (1/192 beat each, [seqmarks])
constexpr int kChunk = seq::kMaxSteps;                         // [polylong] one pattern = up to 16 bars (was 64 steps)

// the file's notes, positions in 16ths; totalSteps = its length rounded up to bars. false = nothing usable.
inline bool readHits (const juce::MidiFile& mf, std::vector<Hit>& hits, int& totalSteps, juce::String& error)
{
    hits.clear(); totalSteps = 0;
    const short tf = mf.getTimeFormat();
    double tpb = tf > 0 ? (double) tf : 0.0;                   // ticks per beat
    juce::MidiFile f (mf);
    if (tf <= 0)
    {   // SMPTE: seconds, then beats at the first tempo
        f.convertTimestampTicksToSeconds();
        juce::MidiMessageSequence tempos; f.findAllTempoEvents (tempos);
        const double spq = tempos.getNumEvents() > 0 ? tempos.getEventPointer (0)->message.getTempoSecondsPerQuarterNote() : 0.5;
        tpb = spq > 0.0 ? spq : 0.5;                           // timestamps are seconds now: beats = s / (s per beat)
    }
    if (tpb <= 0.0) { error = "NO TIME BASE"; return false; }
    double endBeats = 0.0;
    for (int tr = 0; tr < f.getNumTracks(); ++tr)
    {
        juce::MidiMessageSequence s (*f.getTrack (tr));
        s.updateMatchedPairs();
        for (int i = 0; i < s.getNumEvents(); ++i)
        {
            const auto* e = s.getEventPointer (i);
            const auto& m = e->message;
            const double b = m.getTimeStamp() / tpb;
            if (m.isEndOfTrackMetaEvent()) { endBeats = std::max (endBeats, b); continue; }
            if (! m.isNoteOn()) continue;                      // JUCE: velocity 0 = not a note-on
            double off = e->noteOffObject != nullptr ? e->noteOffObject->message.getTimeStamp() / tpb : b + 0.25;
            if (off < b) off = b;
            hits.push_back ({ b * 4.0, m.getNoteNumber(), juce::jlimit (1, 127, (int) m.getVelocity()), (off - b) * 4.0 });
            endBeats = std::max (endBeats, off);
        }
    }
    if (hits.empty()) { error = "NO NOTES"; return false; }
    double last = 0.0;
    for (auto& h : hits) last = std::max (last, std::floor (h.pos16 + 0.5) + 1.0);
    last = std::max (last, endBeats * 4.0 - 0.5);              // a note end / end-of-track just past a bar line: no new bar
    totalSteps = std::max (16, (int) std::ceil (last / 16.0 - 1e-9) * 16);
    return true;
}

// sample track: semitones from the sample's pitch for a note (snapped to the SET SCALE), false = out of range
inline bool samplePitch (const Target& t, int note, int& semis)
{
    const int rel = note - 48;
    const auto& sd = pads::kScales[t.scale >= 0 && t.scale < 22 ? t.scale : 0];
    int best = 0, bestD = 1 << 30;
    for (int i = -5 * sd.n; i <= 5 * sd.n; ++i)                 // +-5 octaves: past every playable range
    {
        const int s = pads::scaleSemitone (t.scale, i, 0, t.keyShift);
        const int d = std::abs (s - rel);
        if (d < bestD || (d == bestD && s < best)) { bestD = d; best = s; }
    }
    semis = best;
    return pads::scaleInRange (t.stretch, semis, t.cents);
}

inline Plan plan (const juce::MidiFile& mf, const Target& tg, int maxPatterns)
{
    Plan p;
    std::vector<Hit> hits;
    if (! readHits (mf, hits, p.totalSteps, p.error)) return p;
    p.notes = (int) hits.size();
    maxPatterns = juce::jlimit (1, 64, maxPatterns);
    constexpr int C = kChunk;                                  // [polylong] 256 steps (16 bars) per pattern
    const int nPat = std::min (maxPatterns, (p.totalSteps + C - 1) / C);
    p.pats.assign ((size_t) nPat, std::vector<Step> (C));
    for (int k = 0; k < nPat; ++k) p.lengths.push_back (std::min (C, p.totalSteps - C * k));
    // group by step (time order, then loudness)
    struct G { int step; Hit h; };
    std::vector<G> gs;
    for (auto& h : hits)
    {
        const int st = (int) std::floor (h.pos16 + 0.5);
        gs.push_back ({ st, h });
    }
    std::stable_sort (gs.begin(), gs.end(), [] (const G& a, const G& b) { return a.step != b.step ? a.step < b.step : a.h.pos16 < b.h.pos16; });
    for (size_t i = 0; i < gs.size();)
    {
        size_t j = i;
        while (j < gs.size() && gs[j].step == gs[i].step) ++j;
        const int st = gs[i].step;
        const int n = (int) (j - i);
        if (st < 0 || st >= nPat * C) { p.droppedCut += n; i = j; continue; }
        Step& s = p.pats[(size_t) (st / C)][(size_t) (st % C)];
        s.offset = juce::jlimit (-kStepUnits / 2, kStepUnits / 2, (int) std::lround ((gs[i].h.pos16 - st) * kStepUnits));   // the earliest note
        // distinct notes, loudest velocity / longest length per note
        struct N { int note, vel; double len; };
        std::vector<N> ns;
        for (size_t k = i; k < j; ++k)
        {
            auto it = std::find_if (ns.begin(), ns.end(), [&] (const N& x) { return x.note == gs[k].h.note; });
            if (it != ns.end()) { ++p.merged; it->vel = std::max (it->vel, gs[k].h.vel); it->len = std::max (it->len, gs[k].h.len16); continue; }
            ns.push_back ({ gs[k].h.note, gs[k].h.vel, gs[k].h.len16 });
        }
        const bool poly = tg.kind == Midi || tg.kind == Plug;
        // loudest first; ties: MIDI the lower note, AS-1 / SAMPLE the higher
        std::stable_sort (ns.begin(), ns.end(), [poly] (const N& a, const N& b)
                          { return a.vel != b.vel ? a.vel > b.vel : poly ? a.note < b.note : a.note > b.note; });
        if (tg.kind == Sample)
        {   // the loudest note that fits the track's range
            int semis = 0; size_t use = ns.size();
            for (size_t k = 0; k < ns.size(); ++k) if (samplePitch (tg, ns[k].note, semis)) { use = k; break; }
            if (use == ns.size()) { p.droppedRange += (int) ns.size(); i = j; continue; }
            p.droppedRange += (int) use; p.droppedChord += (int) (ns.size() - use - 1);
            s.on = true; s.n = 1; s.notes[0] = (uint8_t) ns[use].note; s.vel = ns[use].vel;
            s.pitch = tg.cents + semis * 100;
        }
        else
        {
            const size_t keep = std::min (ns.size(), (size_t) (poly ? 4 : 1));
            p.droppedChord += (int) (ns.size() - keep);
            ns.resize (keep);
            s.on = true; s.n = (int) keep; s.vel = 0; double len = 0.0;
            std::sort (ns.begin(), ns.end(), [] (const N& a, const N& b) { return a.note < b.note; });
            for (int k = 0; k < (int) keep; ++k) { s.notes[k] = (uint8_t) ns[(size_t) k].note; s.vel = std::max (s.vel, ns[(size_t) k].vel); len = std::max (len, ns[(size_t) k].len); }
            s.lenQ = juce::jlimit (1, 256, (int) std::lround (len * 4.0));
        }
        p.placed += s.n; ++p.steps;
        i = j;
    }
    return p;
}

// one planned step into a StepData (fresh, stock-initialised words; the caller resets the track's steps first)
inline void writeStep (const Step& s, const Target& tg, int track, int pos, int32_t* w)
{
    if (! s.on) return;
    seq::stepSetOn (w, track, pos);
    auto midi = [w] (int id, int32_t v) { w[3 + id] = (int32_t) (((uint32_t) w[3 + id] & 0xc0000000u) | (((uint32_t) v & 0x3fffffu) << 8) | (uint32_t) (0x80 | id)); };
    if (tg.kind == Sample)
    {
        seq::paramSet (w, 0, s.pitch);
        seq::paramSet (w, 4, juce::jlimit (1, 127, s.vel));
    }
    else if (tg.kind == Plug)
    {   // as Sequencer::plugWrite: the lowest note = a PITCH lock over the track's PITCH, the others and LENGTH in our words
        seq::PlugStep ps; ps.note = true; ps.lenQ = juce::jlimit (0, 4095, s.lenQ);
        for (int k = 1; k < s.n; ++k) ps.iv[k - 1] = (int8_t) juce::jlimit (-63, 63, s.notes[k] - s.notes[0]);
        seq::paramSet (w, 0, seq::plugPitchOf (s.notes[0], tg.cents));
        seq::plugWriteWords (w, ps);
        seq::paramSet (w, 4, juce::jlimit (1, 127, s.vel));
    }
    else
    {   // stock MIDI ids (Sequencer::setStepChord / setStepMidiParam): 0x80 NOTE, 0x81..0x83 NOTE2..4, 0x84 VELOCITY,
        // 0x86 LENGTH
        midi (0, s.notes[0]);
        if (tg.kind == Midi) for (int k = 1; k < 4; ++k) midi (k, k < s.n ? s.notes[k] - s.notes[0] : 0);
        midi (4, juce::jlimit (1, 127, s.vel));
        midi (6, s.lenQ);
    }
    if (s.offset != 0) seq::paramSet (w, 10, s.offset);            // as TRACK MENU > SEQUENCE's held-step OFFSET
}

// the import target of a track (TrackData); false = a THRU track (nothing it could play)
inline bool targetOf (const juce::ValueTree& td, Target& t)
{
    const auto ty = ttype::of (td);
    if (ty == ttype::Thru) return false;
    t = {};
    t.kind = ty == ttype::Midi ? Midi : ty == ttype::As1 ? As1 : ty == ttype::Plugin || ty == ttype::Instrument ? Plug : Sample;
    if (t.kind == Midi || t.kind == As1) return true;
    const auto ss = td.getChildWithName ("ScaleSetting"), pb = td.getChildWithName ("PlaybackData");
    t.scale = pads::scaleIndex (ss.getProperty ("scaleType", "Chromatic").toString().toRawUTF8());
    t.keyShift = (int) ss.getProperty ("keyShift", 0);
    const auto m = pb.getProperty ("stretchMode", "Off").toString();
    t.stretch = m == "Resample" ? 1 : m == "MT" ? 2 : 0;
    t.cents = (int) pb.getProperty ("pitchCent", 0);
    return true;
}

// the follow rule of imported chunk i (of n, first pattern k0); none for a one-pattern import
inline follow::Rule importRule (const Plan& p, int k0, int i)
{
    const int n = (int) p.pats.size();
    auto hasSteps = [&] (int c) { for (auto& st : p.pats[(size_t) c]) if (st.on) return true; return false; };
    follow::Rule r; r.count = 1; r.chance = 100;
    if (n < 2) return {};
    if (i + 1 < n)
    {
        const int k = k0 + i;
        if ((k + 1) / follow::kBankSize == k / follow::kBankSize && hasSteps (i + 1)) r.act = follow::Next;
        else { r.act = follow::Goto; r.target = (uint8_t) (k + 1); }
    }
    else if (k0 % follow::kBankSize == 0 && hasSteps (0)) r.act = follow::First;
    else { r.act = follow::Goto; r.target = (uint8_t) k0; }
    return r;
}

// the SceneData record of the rules imports wrote: "k0:pack,pack;k0:..."
// keyed by the first pattern AND the track ("k0/t"): another track's import never touches this one's rules
inline juce::String recordKey (int k0, int t) { return juce::String (k0) + "/" + juce::String (t); }
inline std::vector<int32_t> importRecord (const juce::ValueTree& sd, int k0, int t)
{
    std::vector<int32_t> v;
    for (auto& e : juce::StringArray::fromTokens (sd.getProperty ("sp16xImportFollow").toString(), ";", ""))
        if (e.containsChar (':') && e.upToFirstOccurrenceOf (":", false, false) == recordKey (k0, t))
            for (auto& x : juce::StringArray::fromTokens (e.fromFirstOccurrenceOf (":", false, false), ",", "")) v.push_back (x.getIntValue());
    return v;
}
inline void setImportRecord (juce::ValueTree sd, int k0, int t, const std::vector<int32_t>& v)
{
    juce::StringArray out;
    for (auto& e : juce::StringArray::fromTokens (sd.getProperty ("sp16xImportFollow").toString(), ";", ""))
        if (e.containsChar (':') && e.upToFirstOccurrenceOf (":", false, false) != recordKey (k0, t)) out.add (e);
    if (! v.empty())
    {
        juce::StringArray xs; for (auto x : v) xs.add (juce::String (x));
        out.add (recordKey (k0, t) + ":" + xs.joinIntoString (","));
    }
    if (out.isEmpty()) sd.removeProperty ("sp16xImportFollow", nullptr);
    else sd.setProperty ("sp16xImportFollow", out.joinIntoString (";"), nullptr);
}

// the plan into the sequencer: patterns firstPattern.. of scene s (its SceneData node sd), track t; several patterns
// loop by follow actions (importRule). Nothing placed (every note dropped) = nothing touched, false.
template <typename Seq> bool apply (Seq& sq, const Plan& p, const Target& tg, int s, int firstPattern, int t, juce::ValueTree sd)
{
    const int n = (int) p.pats.size();
    if (p.steps == 0 || n == 0) return false;
    for (int k = 0; k < n; ++k)
        sq.importTrackSteps (s, firstPattern + k, t, p.lengths[(size_t) k],
                             [&] (int j, int32_t* w) { writeStep (p.pats[(size_t) k][(size_t) j], tg, t, j, w); });
    // a previous import of this track from this pattern: its rules this one does not rewrite go, while still unchanged
    const auto old = sd.isValid() ? importRecord (sd, firstPattern, t) : std::vector<int32_t>();
    for (int i = n < 2 ? 0 : n; i < (int) old.size() && firstPattern + i < 64; ++i)
        if (sq.patternRule (s, firstPattern + i).pack() == old[(size_t) i]) sq.setPatternRule (s, firstPattern + i, follow::Rule {});
    std::vector<int32_t> mine;
    for (int i = 0; i < n && n > 1; ++i)
    {
        const auto r = importRule (p, firstPattern, i);
        sq.setPatternRule (s, firstPattern + i, r);
        mine.push_back (r.pack());
    }
    if (sd.isValid()) setImportRecord (sd, firstPattern, t, mine);
    sq.importDone (s);
    return true;
}

// the report (message popup lines; joined for the log)
inline juce::StringArray summary (const Plan& p, int firstPattern)
{
    juce::StringArray l;
    if (p.error.isNotEmpty()) { l.add (p.error); return l; }
    const int n = (int) p.pats.size();
    l.add (juce::String (p.steps) + " STEPS, " + juce::String (p.placed) + " NOTES");
    if (p.steps == 0) l.add ("NOTHING IMPORTED (THE TRACK IS UNCHANGED)");
    else l.add (n > 1 ? "PATTERNS " + juce::String (firstPattern + 1) + "-" + juce::String (firstPattern + n) + " (FOLLOW: LOOP)"
                 : "PATTERN " + juce::String (firstPattern + 1));
    if (p.droppedChord > 0) l.add (juce::String (p.droppedChord) + " DROPPED (TOO MANY PER STEP)");
    if (p.droppedRange > 0) l.add (juce::String (p.droppedRange) + " DROPPED (OUT OF RANGE)");
    if (p.droppedCut > 0) l.add (juce::String (p.droppedCut) + " DROPPED (PAST PATTERN 64)");
    return l;
}

// PIONEER DJ SAMPLER/MIDI on internal storage and the stick (OPTIMIZATION_NOTES FOLDERS), created when first needed
inline juce::File dirOf (const juce::String& root) { return juce::File (root).getChildFile ("MIDI"); }
inline juce::Array<juce::File> listFiles (const juce::String& root)
{
    juce::Array<juce::File> out;
    const auto d = dirOf (root);
    if (juce::File (root).isDirectory() && ! d.isDirectory()) d.createDirectory();
    if (! d.isDirectory()) return out;
    for (const auto& e : juce::RangedDirectoryIterator (d, false, "*.mid;*.midi;*.MID;*.MIDI", juce::File::findFiles))
        if (! e.getFile().getFileName().startsWith ("._")) out.add (e.getFile());
    std::sort (out.begin(), out.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName().compareIgnoreCase (b.getFileName()) < 0; });
    return out;
}
// [tidy3] UTILITY > SYSTEM > APPS > FILES offers IMPORT TO TRACK on a .mid / .midi file inside <root>/MIDI (any depth)
inline bool importable (const juce::File& f, const juce::File& root)
{
    return f.existsAsFile() && f.hasFileExtension ("mid;midi") && f.isAChildOf (root.getChildFile ("MIDI"));
}

inline bool load (const juce::File& f, juce::MidiFile& mf)
{
    if (f.getSize() > 4 * 1024 * 1024) return false;                // a plain sanity cap
    juce::FileInputStream in (f);
    return in.openedOk() && mf.readFrom (in);
}
}
