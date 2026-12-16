// [fxframe] The insert FX slots in the project tree (UI thread) and their hand-over to the engine (fx::Host).
//
// Stock storage (read from the .prj copies; stock 1.60 + our 1.62/1.63):
//   SceneDataN > TrackDataM > InsertFx0 / InsertFx1 (stock) / InsertFx2 (FX3, ours: mastress.prj saved by 1.62 has
//   them and stock 1.60 opens that file). Attributes: effectType ("Off", "Chorus", "FxType_InsertDelay", our
//   "Reverb" / "TapeEcho", ...), bSync, bBypass, bType1, bType2, params = six [name, double] pairs (inserts: name
//   "None"), the double = (value - min) / (max - min) in float precision.
//   A stock-saved project has no InsertFx2: missing = Off; the node is created on the first FX3 edit only, so an
//   untouched project still saves byte-identical.
//   SHIFT-layer params (index 6..11 without a treeKey) have no stock storage: kept in our own property "sp16Params"
//   (array of doubles) on the node. UNVERIFIED that stock 1.60 ignores the extra property (it reads named properties).
// Stock behaviour kept: switching a slot to another type and back keeps each type's settings for the session (1.63
// guide: "Switching a slot between REVERB and LO-FI keeps each effect's own settings"), and clears that slot's step
// locks (stock, our 1.63 notes).
#pragma once
#include <JuceHeader.h>
#include <array>
#include <map>
#include "../AppContext.h"
#include "../Sequencer.h"
#include "../Log.h"
#include "Registry.h"
#include "FxTreeCore.h"
#include "FxPageModel.h"     // [fxvis] valueText
#include "../motion/MotionRec.h"   // [motionrec]

namespace fxtree
{
inline juce::ValueTree trackNode (AppContext& app, int t)
{
    if (app.project == nullptr) return {};
    return app.project->tree.getChildWithName ("SceneData" + juce::String (app.project->scene)).getChildWithName ("TrackData" + juce::String (t));
}

// the slot's node; create = make InsertFx2 (FX3) when missing, shaped like stock's InsertFx1
inline juce::ValueTree node (AppContext& app, int t, int s, bool create = false)
{
    auto td = trackNode (app, t);
    if (! td.isValid()) return {};
    auto n = td.getChildWithName ("InsertFx" + juce::String (s));
    if (n.isValid() || ! create || s != 2) return n;
    n = makeInsertFxNode ("InsertFx2");
    const int at = td.indexOf (td.getChildWithName ("InsertFx1"));
    td.addChild (n, at >= 0 ? at + 1 : -1, nullptr);
    logLine ("FX: track " + juce::String (t + 1) + " InsertFx2 (FX3) created");
    return n;
}

// session memory of each type's values per track/slot (type switch and back keeps them)
inline std::map<juce::String, std::array<int32_t, fx::kMaxParams>>& remembered()
{
    static std::map<juce::String, std::array<int32_t, fx::kMaxParams>> m;
    return m;
}
inline juce::String memKey (int t, int s, const char* type) { return juce::String (t) + "/" + juce::String (s) + "/" + type; }

// the slot as it is in the tree -> the engine
// keep ([scenecut]): a slot whose type stays keeps its running effect and takes the values only (Host::update)
inline void push (AppContext& app, int t, int s, bool keep = false)
{
    auto n = node (app, t, s);
    const auto* ty = type (n);
    int32_t v[fx::kMaxParams] {};
    if (ty != nullptr) readValues (n, *ty, v);
    if (keep) app.engine.fxHost().update (t, s, ty, ty != nullptr ? v : nullptr, bypassed (n));
    else app.engine.fxHost().load (t, s, ty, ty != nullptr ? v : nullptr, bypassed (n));
}

// every slot of every track of the current scene (project load, scene change, BROWSE assign). keep = false (a new
// project): every effect starts fresh; true (scene change, BROWSE assign): same-type effects keep running.
inline void pushAll (AppContext& app, bool keep = false)
{
    int loaded = 0, kept = 0;
    for (int t = 0; t < fx::kTracks; ++t)
        for (int s = 0; s < fx::kSlots; ++s)
        {
            const auto* was = app.engine.fxHost().typeUi (t, s);
            push (app, t, s, keep);
            const auto* now = app.engine.fxHost().typeUi (t, s);
            if (now != nullptr) { ++loaded; if (keep && now == was) ++kept; }
        }
    logLine ("FX: " + juce::String (loaded) + " insert effect(s) loaded" + (keep ? ", " + juce::String (kept) + " kept running" : juce::String()));
    if (const char* bad = fx::defs().problem) logLine (juce::String ("FX registry: ") + bad);    // [fxapps]
}

inline void setBypass (AppContext& app, int t, int s) { app.engine.fxHost().setBypass (t, s, bypassed (node (app, t, s))); }

// knob edit of the committed type: tree + engine
inline void setValue (AppContext& app, int t, int s, int k, int32_t v)
{
    auto n = node (app, t, s, true);
    const auto* ty = type (n);
    if (ty == nullptr || k < 0 || k >= ty->numParams) return;
    v = juce::jlimit (ty->params[k].minValue, ty->params[k].maxValue, v);
    writeValue (n, *ty, k, v);
    app.engine.fxHost().setBase (t, s, k, v);
    motionrec::touchFx (app, t, s, ty->treeName, k, v);                // [motionrec] REC + PLAY: into the motion lane
}

// SELECT FX: commit another type to the slot (treeName "Off" = NONE)
inline void setType (AppContext& app, int t, int s, const char* treeName)
{
    if (typeName (node (app, t, s)) == treeName) return;               // (FX3: no node yet = "Off")
    auto n = node (app, t, s, true);
    if (! n.isValid()) return;
    if (const auto* oty = type (n))                                    // remember the old type's values
    {
        std::array<int32_t, fx::kMaxParams> a {};
        readValues (n, *oty, a.data());
        remembered()[memKey (t, s, oty->treeName)] = a;
    }
    n.setProperty ("effectType", juce::String (treeName), nullptr);
    if (const auto* ty = type (n))
    {
        auto it = remembered().find (memKey (t, s, ty->treeName));
        for (int k = 0; k < ty->numParams; ++k)
            writeValue (n, *ty, k, it != remembered().end() ? it->second[(size_t) k] : ty->params[k].defaultValue);
        // [fxstock2] stock: a freshly picked DUCKER listens to its own track (saved .prj: track 2 -> SourceTrack2)
        if (it == remembered().end() && ty == &fx::stock::kDuckerType) writeValue (n, *ty, 7, t + 1);
    }
    if (app.seq != nullptr && s < 2) app.seq->clearLanes (t, s);       // stock: a type change clears the slot's locks
    push (app, t, s);
    logLine ("FX: track " + juce::String (t + 1) + " FX" + juce::String (s + 1) + " = " + juce::String (treeName));
}

// the value as shown (TypeInfo integer, or the effect's own text): [fxvis] one implementation, fx/FxPageModel.h
inline juce::String valueText (const fx::TypeInfo& ty, int k, int32_t v, const int32_t* all, double bpm)
{
    char b[24] {};
    fxvis::valueText (b, (int) sizeof b, ty, k, v, all, bpm);
    return b;
}
}
