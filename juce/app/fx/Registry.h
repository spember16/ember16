// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxframe] Every effect type the app knows: the TypeInfo list (fx/FxUnit.h contract) + a side table of what the
// framework needs besides (picker tile, icon, Track Menu index, LFO offset base, value text, step-lock id).
// UI thread for lookups of the side table; the TypeInfo list is immutable after first use.
//
// MERGE (stock FX agent): append the stock insert/send TypeInfos at the marked line in types(). Lookups take the
// slot KIND because "Reverb" is two effects: our insert plate (InsertFxN) and stock's SEND reverb (SendFx node,
// named params ReverbPreDelay..). Insert lookups of "Reverb" return ours; send lookups never return our types.
//
// slot the codes {0, 1, 2, 0xc, 0xd, 0xa, 9, 0xe, 8, 3, 0x10}; picker code = index in src/trackmenu.c's FX table,
// icon = p61(code+1)_fxicon(code+1)_on/off). Our 1.62/1.63 add REVERB (code 0xb, stock's own reverb tile art
// p6112) at grid slot 12 and TAPE ECHO at slot 13 (1.63 used the never-shown RING MOD row's code; its p6105 art is
// RING MOD, so we show our own icon file or no icon).
#pragma once
#include <cstdio>
#include <cstring>
#include <vector>
#include "FxUnit.h"
#include "FxDef.h"           // [fxapps] one-file effects: fx::Def + registry
#include "Mod.h"
#include "Response.h"         // [fxvis] stock EQ / filter pictures
#include "ours/Reverb.h"
#include "ours/TapeEcho.h"
#include "stock/StockFx.h"   // [merge] stock insert FX Units (fxstock)
#include "Loaded.h"          // [airwindows] effects from Engines/<name>/<name>.e16fx
#include "ours/_All.h"       // [fxapps] generated (tools/gen_registry.sh): every fx/ours/*.h, each registers itself

namespace fx
{
enum class Kind { Insert, Send };

inline const std::vector<const TypeInfo*>& types()
{
    static std::vector<const TypeInfo*> v = []
    {
        std::vector<const TypeInfo*> l; l.reserve (kMaxDefs + kMaxLoaded);          // [airwindows] never moves: loaded ones join
        l.insert (l.end(), { &ours::reverbType(), &ours::tapeEchoType() });
        for (auto* t : fx::stock::types()) l.push_back (t);              // [merge] the ten stock insert effects
        // [merge] user 2026-11-25: also RING MOD, TREMOLO, AUTO PAN, AUTO WAH, LIMITER (stock names them in its picker
        // but never implemented them: these Units are our own designs). Stock 1.60 opening such a slot: its insert
        // the Track Menu shows NONE - the same as our REVERB / TAPE ECHO slots.
        for (auto* t : fx::stock::extraTypes()) l.push_back (t);
        for (const Def* d : defs())                                      // [fxapps] one-file effects, by uid
            if (d->uid > 0) l.push_back (d->type);
        return l;
    }();
    static int have = 0;                                                 // [airwindows] loaded since the last call (UI)
    for (; have < loaded().n; ++have) v.push_back (loaded().order[have]->type);
    return v;
}

// ours = not a stock type: never a SEND effect, value text from the Def (not fx::stock::format)
inline bool isOurs (const TypeInfo* t)
{
    if (t == &ours::reverbType() || t == &ours::tapeEchoType()) return true;
    const Def* d = t != nullptr ? defs().byTree (t->treeName) : nullptr;      // [fxapps]
    return d != nullptr && d->uid > 0 && d->type == t;
}

// nullptr = unknown / "Off" -> the slot passes audio through
inline const TypeInfo* find (const char* treeName, Kind kind = Kind::Insert)
{
    if (treeName == nullptr || ! treeName[0] || ! std::strcmp (treeName, "Off")) return nullptr;
    if (kind == Kind::Insert && ! std::strcmp (treeName, "Reverb")) return &ours::reverbType();
    for (auto* t : types())
    {
        if (std::strcmp (t->treeName, treeName)) continue;
        if (kind == Kind::Send && isOurs (t)) continue;
        return t;
    }
    // NOTE send "Delay" is stock's 11SendFxDelay (TIME 10..4000 ms, 8 sync values, uses LoCut/Spread): NOT the insert
    // delay. Without its own Unit it stays unknown (pass-through, stored values untouched).
    return nullptr;
}

// ---- side table ----------------------------------------------------------------------------------------------
// [fxapps] the side table is fx::Def (fx/FxDef.h): the ten stock types stay table-driven here; REVERB, TAPE ECHO and
// the five extras register their 1.63 numbers in fx/ours/Builtin.h; one-file effects carry their own Def.
using Extra = Def;

inline const Def* stockDef (const char* treeName)
{
    auto mk = [] (const TypeInfo* t, int code, int tm, int lfo, ResponseFn rf = nullptr)
    { Def d; d.type = t; d.pickerCode = code; d.tmIndex = tm; d.lfoOffBase = lfo; d.pickerOrder = 0; d.response = rf; return d; };
    static const Def e[] = {
        mk (&fx::stock::kChorusType, 1, 1, 0), mk (&fx::stock::kFlangerType, 2, 2, 5),
        mk (&fx::stock::kEq2BandType, 0xc, 12, 11, &resp::eq2Band),                                // [fxvis] pictures
        mk (&fx::stock::kMultiModeFilterType, 0xd, 13, 17, &resp::multiModeFilter), mk (&fx::stock::kInsertDelayType, 0xa, 10, 22),
        mk (&fx::stock::kLoFiType, 9, 9, 26, &resp::loFiFilter), mk (&fx::stock::kCompressorType, 0xe, 14, 32),
        mk (&fx::stock::kDistortionType, 8, 8, 38), mk (&fx::stock::kPhaserType, 3, 3, 44), mk (&fx::stock::kDuckerType, 0x10, 16, 50) };
    if (treeName == nullptr) return nullptr;
    for (const auto& x : e) if (! std::strcmp (x.treeName(), treeName)) return &x;
    return nullptr;
}

inline const Extra* extra (const char* treeName)
{
    if (const Def* d = stockDef (treeName)) return d;
    return defs().byTree (treeName);
}

// the name a TRACK MENU FX row writes as text (types without a stock label picture), nullptr = stock picture
inline const char* rowName (const char* treeName)
{
    const Def* d = defs().byTree (treeName);
    return d != nullptr && d->tmIndex < 0 ? d->type->displayName : nullptr;
}

// Node attributes (params with a treeKey) that stock stores as strings (bType1/bType2: EQ band types, MMF type/slope,
// LoFi filter type/position, Comp knee/detect, DUCKER SOURCE "SourceTrack1..16"/"None"): the stock agent's tables
// convert them. nullptr / -1 = not a string attribute of that type (bools and numbers are converted generically).
// [merge] fx::stock's enum<->string tables (fx/stock/StockFx.h).
inline int (*attrToInt) (const TypeInfo* type, int k, const char* str) = &fx::stock::attrToInt;          // -1 = unknown string
inline const char* (*attrFromInt) (const TypeInfo* type, int k, int value) = &fx::stock::attrFromInt;    // nullptr = not a string

// The dock label picture for a parameter name (stock's 75x9 "parametername" pictures, read off the skin: each name has
// a red version = a step-lockable parameter and a grey one = not lockable; stock FX pages use the red ones). nullptr =
// no stock picture: the page draws the name as text in the same colours (red 181,56,57 / grey 90,105,115).
inline const char* labelPicture (const char* name, bool lockable)
{
    static const struct { const char* name; int red, grey; } kPics[] = {
        { "RATE", 689, 690 }, { "DELAY", 691, 692 }, { "WIDTH", 693, 694 }, { "PHASE", 695, 696 }, { "MIX RATIO", 697, 698 },
        { "MIX", 697, 698 }, { "CUT OFF", 699, 700 }, { "CUTOFF", 699, 700 }, { "RESONANCE", 701, 702 }, { "GAIN", 703, 704 },
        { "TIME", 705, 706 }, { "CURVE", 707, 708 }, { "ATTACK", 709, 710 }, { "DEPTH", 711, 712 }, { "THRESHOLD", 713, 714 },
        { "RATIO", 715, 716 }, { "KNEE", 717, 718 }, { "RELEASE", 719, 720 }, { "FEEDBACK", 738, 739 }, { "BEATS", 740, 741 },
        { "HI CUT", 742, 743 }, { "LO CUT", 744, 745 }, { "SPREAD", 746, 747 }, { "PRE DELAY", 748, 749 },
        { "ROOM SIZE", 750, 751 }, { "REV TIME", 752, 753 }, { "DAMPING", 754, 755 }, { "FREQUENCY", 758, 759 },
        { "OSC RATE", 760, 761 }, { "LOW GAIN", 762, 763 }, { "HI GAIN", 764, 765 }, { "TONE", 766, 767 },
        { "BPF FREQ", 768, 769 }, { "BPF Q", 770, 771 }, { "PREAMP", 772, 773 }, { "BITS", 774, 775 },
        { "SMPL RATE", 776, 777 }, { "B1 Q", 778, 779 }, { "B1 FREQUENCY", 780, 781 }, { "B1 GAIN", 782, 783 },
        { "B2 Q", 784, 785 }, { "B2 FREQUENCY", 786, 787 }, { "B2 GAIN", 788, 789 }, { "REDUCTION", 790, 791 },
        { "BIT DEPTH", 792, 793 }, { "OUTPUT GAIN", 794, 795 }, { "DRIVE", 796, 797 }, { "LO FREQ", 798, 799 },
        { "HI FREQ", 800, 801 }, { "DYNAMICS", 802, 803 }, { "GLIDE", 804, 805 }, { "DECAY", 814, -1 } };
    static char buf[4][32];
    static int k;
    if (name == nullptr) return nullptr;
    for (const auto& e : kPics)
        if (! std::strcmp (e.name, name) && (lockable ? e.red : e.grey) > 0)
        {
            char* o = buf[k++ & 3];
            std::snprintf (o, 32, "p%04d_parametername", lockable ? e.red : e.grey);
            return o;
        }
    return nullptr;
}

// The insert picker grid: tree names in slot order (slot 0 = NONE = "Off"). Types not registered yet are still shown
// (stock tiles), picking one stores the type and the slot passes audio through until its Unit exists.
inline const std::vector<const char*>& insertPickerOrder()
{
    static std::vector<const char*> v = []
    {
        std::vector<const char*> l; l.reserve (kMaxDefs + kMaxLoaded);
        l.insert (l.end(), { "Off", "Chorus", "Flanger", "FxType_2BandEQ", "FxType_MultiModeFilter",
            "FxType_InsertDelay", "FxType_LoFi", "FxType_Compressor", "FxType_Distortion", "FxType_Phaser", "FxType_Ducker",
            "Reverb", "TapeEcho", "RingMod", "Tremolo", "AutoPan", "AutoWah", "Sp16Limiter" });
        for (const Def* d : defs()) if (d->uid > 0) l.push_back (d->treeName());   // [fxapps] one-file effects, by uid
        return l;
    }();
    static int have = 0;                                                 // [airwindows] last: the loaded ones, by set
    for (; have < loaded().n; ++have) v.push_back (loaded().order[have]->treeName());
    return v;
}
}
