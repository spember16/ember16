// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mod] Dock (knobs 1-6) parts of our 1.63 modulation features, shared by the Track Menu AMP ENVELOPE / LFO pages
// (pages/VoicePages.h) and TRACK SETTING (pages/TrackSettingPage.h). UI thread only.
//
// 1.63 layout (SP16_1.63_GUIDE.md 13, 15, 16, 19):
//   AMP ENVELOPE   knob 6 = ENV DEST (short name). SHIFT layer: knob 3 DECAY, knob 4 SUSTAIN, knob 5 ENV DECAY,
//                  knob 6 ENV DEPTH. Hold a step + SHIFT + knob 3 / 4 = that step's DECAY / SUSTAIN lock (red label).
//   LFO            knob 4 = DEST 2 (short name), knob 5 = DEPTH 2. Stock picks DEST 1 on its LfoView list page (not
//                  built in our app yet); until then knob 6 = DESTINATION (DEST 1, same list) and SHIFT + knob 6 =
//                  SHAPE (Wave 1 had them on knobs 4 / 5, which 1.63 gives to DEST 2 / DEPTH 2).
//   TRACK SETTING  knob 5 = AT DEST OFF / ON, knob 6 = AT MODE CHANNEL / POLY.
// Our labels are drawn as text in stock's label colours (red c b53839 for amounts, grey 5a6973 for choices, measured
// from the stock label pictures p0727 / p0654) at the label box of LS_L_121 (x+6, 10 px down, 75 x 9), so no edited
// Pioneer picture is shipped. Optional pictures: /root/data/sp16app_skin/<name>.png are not used (text only).
#pragma once
#include <JuceHeader.h>
#include "ModCore.h"
#include "../VoiceTree.h"
#include "../Sequencer.h"
#include "../TrackType.h"                    // [midiguides]
#include "../midi/MidiCore.h"                // [midicc34] ccNodeName
extern "C" {
#include "../../../src/sp16.h"
#include "../../../src/home.h"
}

namespace modui
{
constexpr uint32_t kRed = 0xffb53839, kGrey = 0xff5a6973;

// text labels drawn over the dock: label[i] nullptr = keep the knob's own picture
struct Labels
{
    const char* text[6] {};
    uint32_t colour[6] { kGrey, kGrey, kGrey, kGrey, kGrey, kGrey };
    void set (int i, const char* t, uint32_t c) { text[i] = t; colour[i] = c; }
};
inline void walkLabels (const Labels& l, emit_fn emit, void* ectx)
{
    static const int CX[6] = { 11, 150, 288, 426, 564, 702 };
    for (int i = 0; i < 6; ++i)
    {
        if (l.text[i] == nullptr) continue;
        draw_op_t o;
        std::memset (&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = l.text[i]; o.x = CX[i] + 6; o.y = 405 + 10 + 9; o.w = 75; o.h = 11;
        o.align = 1; o.size = 12; o.xscale = 92; o.argb = l.colour[i]; o.ellipsis = 1;   // UNVERIFIED vs the pictures
        emit (ectx, &o);
    }
}

inline juce::String shortName (int id) { char l[64], s[16]; mod::destNames (id, l, 64, s, 16); return s; }
inline juce::String longName (int id) { char l[64], s[16]; mod::destNames (id, l, 64, s, 16); return l; }

// [midiguides] a MIDI / AS-1 track's LFO / ENV list = its CC page slots (destList 3); names = the guide parameter
// bound to the slot ("MIDI CC1 > Filter cutoff"), else stock's "MIDI CC1 > PARAMETER3"
inline int listFor (const ProjectInfo& p, int t, int which)
{
    return ttype::isMidiFamily (ttype::of (vtree::track (p, t))) ? 3 : which;
}
inline juce::String midiName (const ProjectInfo* p, int t, int id, bool longForm)
{
    const int j = mod::midiSlotOf (id);
    if (j >= 2 && p != nullptr)
    {
        const int pg = mod::midiSlotPage (j), k = mod::midiSlotParam (j);                     // [midicc34] 4 pages
        const auto c = vtree::track (*p, t).getChildWithName ("MidiTrackData").getChildWithName (midi::ccNodeName (pg));
        const auto key = c.getProperty ("sp16Param" + juce::String (k + 1) + "Guide").toString();
        if (key.isNotEmpty())
        {
            const auto nm = key.fromFirstOccurrenceOf ("\t", false, false).toUpperCase();   // [uxleft] CAPS, as the dock label
            if (longForm) return juce::String ("MIDI CC") + juce::String (pg) + " > " + nm;
            // [uxleft] the short form is a dock value (87 px at 21 px / xscale 80, at most 15 bytes): a guide name that
            // does not fit ends in "..." (UI_STYLE 1) instead of running past the box ("FILTER CUTOFF F" off the screen)
            text_set_xscale (80);
            auto fits = [] (const juce::String& s) { return s.getNumBytesAsUTF8() <= 15 && text_width (s.toRawUTF8(), 21) <= 87; };
            if (fits (nm)) return nm;
            auto cut = nm;
            while (cut.isNotEmpty() && ! fits (cut.trimEnd() + "...")) cut = cut.dropLastCharacters (1);
            return cut.trimEnd() + "...";
        }
    }
    char l[64], s[16];
    if (mod::midiSlotNames (id, l, 64, s, 16)) return longForm ? juce::String (l) : juce::String (s);
    return longForm ? longName (id) : shortName (id);
}

// step through destination list `which` (ModDest.h destList) by d from id
inline int stepDest (int which, int id, int d)
{
    int ids[mod::kMaxDests];
    const int n = mod::destList (which, ids, mod::kMaxDests);
    int i = 0; while (i < n && ids[i] != id) ++i;
    if (i >= n) i = 0;
    return ids[juce::jlimit (0, n - 1, i + (d > 0 ? 1 : -1) * juce::jmax (1, std::abs (d) >= 3 ? 4 : 1))];
}

inline void setLfo (ProjectInfo& p, int t, const char* prop, int v) { vtree::set (p, t, "LfoData", prop, v); }
inline void text (knob_view_t& k, const char* label, const juce::String& v, int gauge = 0, float pos = 0)
{
    k.label = label;
    std::snprintf (k.value, sizeof k.value, "%s", v.toRawUTF8());
    {                                                                    // [midiguides] never end inside a UTF-8 character
        const int n = (int) std::strlen (k.value);
        int i = n - 1;
        while (i > 0 && ((unsigned char) k.value[i] & 0xC0) == 0x80) --i;
        const unsigned c = (unsigned char) k.value[i > 0 ? i : 0];
        const int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
        if (n > 0 && i + len > n) k.value[i] = 0;
    }
    k.gauge = gauge; k.pos = pos; k.dim = 0;
}

// the step held on the step keys (DECAY / SUSTAIN locks), -1 none
inline int heldStep (Sequencer* s) { return s != nullptr ? s->heldStep() : -1; }

// ---- AMP ENVELOPE ----
// fills knobs 3-6 (shift layer) or knob 6 (plain) and their labels
inline void ampDock (const vc::VoiceParams& v, bool shift, Sequencer* seq, int track, knob_view_t* knob, Labels& lab)
{
    char buf[16];
    if (! shift)
    {
        text (knob[5], nullptr, shortName (v.mod.envDest));
        lab.set (5, "ENV DEST", kGrey);
        return;
    }
    const int st = heldStep (seq);
    int d = v.mod.decay, s = v.mod.sustain;
    bool ld = false, ls = false;
    if (st >= 0 && seq != nullptr)
    {
        const int32_t a = seq->stepParam (track, st, 0x11), b = seq->stepParam (track, st, 0x12);
        if (a != seq::kNoLock) { d = mod::clamp127 ((int) a); ld = true; }
        if (b != seq::kNoLock) { s = mod::clamp127 ((int) b); ls = true; }
    }
    mod::decayText (buf, sizeof buf, d, false);
    text (knob[2], nullptr, buf, 1, d / 127.0f);
    lab.set (2, "DECAY", ld ? kRed : kGrey);
    text (knob[3], nullptr, juce::String (s), 1, s / 127.0f);
    lab.set (3, "SUSTAIN", ls ? kRed : kGrey);
    mod::decayText (buf, sizeof buf, v.mod.envDecay, true);
    text (knob[4], nullptr, buf, 1, v.mod.envDecay / 127.0f);
    lab.set (4, "ENV DECAY", kGrey);
    text (knob[5], nullptr, juce::String (v.mod.envDepth), 2, (v.mod.envDepth + 64) / 127.0f);
    lab.set (5, "ENV DEPTH", kRed);
}
// knob k turned by d on the AMP page; returns true if it was ours. Logs like the page does.
inline bool ampTurn (ProjectInfo& p, int t, const vc::VoiceParams& v, bool shift, Sequencer* seq, int k, int d,
                     const std::function<void (const char*, const juce::String&)>& log)
{
    const int acc = std::abs (d) >= 3 ? d * 4 : d;
    if (! shift)
    {
        if (k != 5) return false;
        const int x = stepDest (1, v.mod.envDest, d);
        setLfo (p, t, "envDestination", x); log ("ENV DEST", longName (x)); return true;
    }
    if (k == 2 || k == 3)
    {
        const int st = heldStep (seq);
        const int id = k == 2 ? 0x11 : 0x12;
        if (st >= 0 && seq != nullptr)                              // step lock (1.63: stored in the step itself)
        {
            const int32_t l = seq->stepParam (t, st, id);
            const int x = mod::clamp127 ((l == seq::kNoLock ? (k == 2 ? v.mod.decay : v.mod.sustain) : (int) l) + acc);
            seq->setStepParam (t, st, id, x);
            seq->stepKnobTurned();
            log (k == 2 ? "DECAY lock step" : "SUSTAIN lock step", juce::String (st + 1) + " = " + juce::String (x));
            return true;
        }
        const int x = mod::clamp127 ((k == 2 ? v.mod.decay : v.mod.sustain) + acc);
        setLfo (p, t, k == 2 ? "ampDecay" : "ampSustain", x);
        char b[16]; mod::decayText (b, 16, x, false);
        log (k == 2 ? "DECAY" : "SUSTAIN", k == 2 ? juce::String (b) : juce::String (x));
        return true;
    }
    if (k == 4)
    {
        const int x = mod::clamp127 (v.mod.envDecay + acc);
        setLfo (p, t, "envDecay", x);
        char b[16]; mod::decayText (b, 16, x, true); log ("ENV DECAY", b); return true;
    }
    if (k == 5)
    {
        const int x = juce::jlimit (-64, 63, v.mod.envDepth + acc);
        setLfo (p, t, "envDepth", x); log ("ENV DEPTH", juce::String (x)); return true;
    }
    return false;                                                   // knobs 1, 2 keep VELOCITY / ATTACK under SHIFT
}

// ---- LFO ----
inline void lfoDock (const vc::VoiceParams& v, bool shift, knob_view_t* knob, Labels& lab, const ProjectInfo* p = nullptr, int t = -1)
{
    auto shortName = [p, t] (int id) { return midiName (p, t, id, false); };   // [midiguides]
    static const char* shapeNames[7] = { "SINE", "TRIANGLE", "SAW", "SQUARE", "PULSE25", "PULSE12", "RANDOM" };
    text (knob[3], nullptr, shortName (v.mod.dest2));
    lab.set (3, "DEST 2", kGrey);
    text (knob[4], nullptr, juce::String (v.mod.depth2), 2, (v.mod.depth2 + 64) / 127.0f);
    lab.set (4, "DEPTH 2", kRed);
    if (shift) text (knob[5], "p5092_shape", shapeNames[juce::jlimit (0, 6, v.lfoShape)]);
    else text (knob[5], "p5091_destination", shortName (v.lfoDest));
}
inline bool lfoTurn (ProjectInfo& p, int t, const vc::VoiceParams& v, bool shift, int k, int d,
                     const std::function<void (const char*, const juce::String&)>& log)
{
    const int acc = std::abs (d) >= 3 ? d * 4 : d;
    const int which = listFor (p, t, 0);                                       // [midiguides]
    auto longName = [&p, t] (int id) { return midiName (&p, t, id, true); };
    if (k == 3) { const int x = stepDest (which, v.mod.dest2, d); setLfo (p, t, "destination2", x); log ("DEST 2", longName (x)); return true; }
    if (k == 4) { const int x = juce::jlimit (-64, 63, v.mod.depth2 + acc); setLfo (p, t, "depth2", x); log ("DEPTH 2", juce::String (x)); return true; }
    if (k == 5 && ! shift) { const int x = stepDest (which, v.lfoDest, d); setLfo (p, t, "destination", x); log ("DESTINATION", longName (x)); return true; }
    if (k == 5)
    {
        const int x = juce::jlimit (0, 6, v.lfoShape + (d > 0 ? 1 : -1));
        vtree::set (p, t, "LfoData", "type", juce::String (vtree::lfoShapeName (x))); log ("SHAPE", vtree::lfoShapeName (x)); return true;
    }
    return false;
}
}

#include "EnvGraph.h"                       // the big A-H-D-S-R graph
