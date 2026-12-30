// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [globalkey] GENERATORS (docs/GLOBAL_KEY.md "Generators"), the UI side: does a track's plug-in / instrument make notes
// in a key GLOBAL KEY can set, and how. Main thread (reads parameter texts: clap.params value_to_text is main-thread).
//  * INSTRUMENT engines: e16_engine set_key (DREAMS has it): FOLLOWS. An engine without it: OWN KEY.
//  * CLAP plug-ins: a KEY parameter (named Key / Root / Root Note / Tonic / Key Root / Scale Root) whose value texts name
//    all 12 pitch classes, and a SCALE parameter (Scale / Mode / Scale Type) with values named Major / Minor (Ionian /
//    Aeolian), or a KEYMAP FILE next to the plug-in ("<plug-in file>.keymap", lines key= scale= major= minor= naming
//    its own parameter and value names; optional id= limits it to one plug-in id): a plug-in whose scales have other
//    names ships its own map, the app names no plug-in. Both mapped (or a KEY and no SCALE at all): FOLLOWS, the engine
//    drives them as an overlay (Engine::gkPlugApply). A KEY / SCALE that does not map: OWN KEY (left alone; the KEY
//    button and the page say so). No such parameters: an ordinary sound source (its input notes are keyed): NONE.
//  * While it follows, the driven parameters are DRIVEN on the instance (Instance::setDriven): an edit from any host
//    route becomes the user's value (restored when the overlay ends, saved), and an edit on the plug-in's own screen is
//    taken the same way (polled: a value that is neither what we sent nor what we sent before, twice in a row); the
//    dock / Push show "K:" + the user's value. An INSTRUMENT engine's ROOT / SCALE / TRANSPOSE get the mark only (the
//    engine keeps its knobs; its overlay is inside).
#pragma once
#include <JuceHeader.h>
#include <cstring>
#include "AppContext.h"
#include "Engine.h"
#include "GlobalKeyTree.h"
#include "plugin/PluginRack.h"
#include "engines/E16Clap.h"
#include "plugin/PluginNotes.h"
#include "plugin/KeyEar.h"

namespace gkplug
{
enum Status { None = 0, Follows = 1, Own = 2, Listening = 3 };
// "<plug-in file>.keymap" (main thread, read once per instance): key / scale = parameter names, major / minor = the
// scale parameter's value texts for a major / minor key; id = the plug-in id it is for (absent: every plug-in in the file)
struct KeyMap { bool ok = false; std::string key, scale, major, minor; };
inline KeyMap keymapFor (const plug::Instance& in)
{
    KeyMap m;
    const auto& path = in.libraryPath();
    if (path.empty()) return m;
    const juce::File f (juce::String (path) + ".keymap");
    if (! f.existsAsFile()) return m;
    juce::StringArray lines; f.readLines (lines);
    std::string id;
    for (auto& l : lines)
    {
        const auto k = l.upToFirstOccurrenceOf ("=", false, false).trim().toLowerCase(), v = l.fromFirstOccurrenceOf ("=", false, false).trim();
        if (k == "id") id = v.toStdString(); else if (k == "key") m.key = v.toStdString(); else if (k == "scale") m.scale = v.toStdString();
        else if (k == "major") m.major = v.toStdString(); else if (k == "minor") m.minor = v.toStdString();
    }
    m.ok = ! m.key.empty() && (id.empty() || id == in.info().id);
    return m;
}
inline int pitchClassOf (juce::String t)                              // "C", "C#", "Db", "F# 3", "Bb-1" -> 0..11, else -1
{
    t = t.trim();
    if (t.isEmpty()) return -1;
    static const int base[7] = { 9, 11, 0, 2, 4, 5, 7 };             // A..G
    const juce::juce_wchar c = juce::CharacterFunctions::toUpperCase (t[0]);
    if (c < 'A' || c > 'G') return -1;
    int pc = base[c - 'A'], i = 1;
    if (i < t.length() && (t[i] == '#' || t[i] == 0x266f)) { ++pc; ++i; }
    else if (i < t.length() && (t[i] == 'b' || t[i] == 0x266d)) { --pc; ++i; }
    const auto rest = t.substring (i).trim();
    if (rest.isNotEmpty() && ! rest.containsOnly ("-0123456789")) return -1;   // "Dorian", "Default": not a note
    return ((pc % 12) + 12) % 12;
}
inline bool nameIs (const std::string& n, std::initializer_list<const char*> list)
{
    const auto s = juce::String (n).trim();
    for (auto* x : list) if (s.equalsIgnoreCase (x)) return true;
    return false;
}
struct Map { bool heard = false; int status = None; int keyId = -1, scaleId = -1, keyVal[12]; int majVal = -1, minVal = -1; };
// main thread: what this plug-in offers (reads its parameter texts: call when it is not driven)
inline Map detect (plug::Instance& in)
{
    Map m; for (auto& v : m.keyVal) v = Engine::kNoKeyVal;
    if (auto* I = e16clap::instrumentOf (in.clapPlugin())) { m.status = I->followsKey() ? Follows : None; return m; }   // an engine: its notes come keyed; None = no generator of its own to key
    const KeyMap km = keymapFor (in);
    const KeyMap* kn = km.ok ? &km : nullptr;
    const plug::Instance::Param* kp = nullptr; const plug::Instance::Param* sp = nullptr;
    for (auto& p : in.paramList())
    {
        if (p.flags & CLAP_PARAM_IS_READONLY) continue;
        if (kn != nullptr ? p.name == kn->key : nameIs (p.name, { "Key", "Root", "Root Note", "Tonic", "Key Root", "Scale Root" })) { if (kp == nullptr) kp = &p; }
        else if (kn != nullptr && ! kn->scale.empty() ? p.name == kn->scale : nameIs (p.name, { "Scale", "Mode", "Scale Type" })) { if (sp == nullptr) sp = &p; }
    }
    if (kp == nullptr) return m;                                     // no key of its own: NONE
    m.status = Own;
    if (! (kp->flags & CLAP_PARAM_IS_STEPPED) || kp->max - kp->min > 127) return m;
    for (int v = (int) kp->min; v <= (int) kp->max; ++v)
        if (const int pc = pitchClassOf (juce::String (in.valueText (kp->id, v))); pc >= 0 && m.keyVal[pc] == Engine::kNoKeyVal) m.keyVal[pc] = v;
    for (int v : m.keyVal) if (v == Engine::kNoKeyVal) return m;                      // not all 12 roots: OWN
    m.keyId = (int) kp->id;
    if (sp != nullptr)
    {
        if (! (sp->flags & CLAP_PARAM_IS_STEPPED) || sp->max - sp->min > 127) return m;
        for (int v = (int) sp->min; v <= (int) sp->max; ++v)
        {
            const auto t = juce::String (in.valueText (sp->id, v)).trim();
            const bool maj = kn != nullptr && ! kn->major.empty() ? t == juce::String (kn->major) : (t.equalsIgnoreCase ("Major") || t.equalsIgnoreCase ("Ionian"));
            const bool mnr = kn != nullptr && ! kn->minor.empty() ? t == juce::String (kn->minor) : (t.equalsIgnoreCase ("Minor") || t.equalsIgnoreCase ("Aeolian") || t.equalsIgnoreCase ("Natural Minor"));
            if (maj && m.majVal < 0) m.majVal = v;
            if (mnr && m.minVal < 0) m.minVal = v;
        }
        if (m.majVal < 0 || m.minVal < 0) return m;                  // its scales do not map: OWN
        m.scaleId = (int) sp->id;
    }
    m.status = Follows;
    return m;
}

// [keylearn] what this plug-in is, for the key: an engine and a keymap file say it themselves; every other one is LISTENED to (KeyEar.h),
// again when its switches change. Listening = not known yet (its notes are keyed meanwhile, as an ordinary sound's)
inline std::string switchText (const plug::Instance& in, const std::vector<clap_id>& ids)
{
    std::vector<keylearn::Set> v; for (auto id : ids) { const auto* d = in.drivenOf (id); v.push_back ({ id, d != nullptr ? d->user : in.value (id) }); }
    return keylearn::textOf (v);
}
inline Map mapOf (plug::Instance& in, const std::string& sw, bool ask)
{
    if (e16clap::instrumentOf (in.clapPlugin()) != nullptr || ! KeyEar::get().on() || in.libraryPath().empty() || keymapFor (in).ok) return detect (in);
    Map m; for (auto& v : m.keyVal) v = Engine::kNoKeyVal; keylearn::Result r;
    if (! ask) { m.status = Listening; return m; }                    // [keyfix] GLOBAL KEY off, or the track does not follow: nobody needs to know yet
    const auto a = KeyEar::get().ask (in.libraryPath(), in.info().id, sw, r);
    if (a == KeyEar::Listening) { m.status = Listening; return m; }
    if (a == KeyEar::Failed) return detect (in);
    if (r.kind == keylearn::Knob) { m.status = Follows; m.heard = true; m.keyId = (int) r.id; for (int k = 0; k < 12; ++k) m.keyVal[k] = (int) std::lround (r.val[k]); if (r.scaleId >= 0) { m.scaleId = r.scaleId; m.majVal = r.major; m.minVal = r.minor; } }
    else if (r.kind == keylearn::None && r.own) m.status = Own;
    return m;
}

// [keyfix] the value for each root. A heard knob (Tune, Transpose): the one nearest to where the player has it, so an octave down stays an
// octave down; and which root the player's own value is (TRANSPOSE moves from there)
inline void aim (Engine::GkPlug& P, const Map& m, const plug::Instance& in, double base)
{
    const auto* p = in.param ((clap_id) m.keyId);
    if (! m.heard || p == nullptr) { for (int k = 0; k < 12; ++k) P.keyVal[k].store (m.keyVal[k]); P.baseRoot.store (pitchClassOf (juce::String (in.valueText ((clap_id) m.keyId, base)))); return; }
    int own = -1;
    for (int k = 0; k < 12; ++k)
    {
        int best = m.keyVal[k]; for (int v = m.keyVal[k] - 60; v <= m.keyVal[k] + 60; v += 12) if (v >= p->min && v <= p->max && std::fabs (v - base) < std::fabs (best - base) - 1e-9) best = v;
        P.keyVal[k].store (best); if (std::fabs (best - base) < 0.5) own = k;
    }
    P.baseRoot.store (own);
}
struct Track
{
    std::vector<clap_id> sw; std::string swSeen; uint32_t swAt = 0;   // [keyfix] a switch being turned: asked when it rests
    std::string swNow;                       // [keylearn] the switches and their values the map is for
    const plug::Instance* inst = nullptr; uint32_t serial = 0; Map map; bool armed = false; int live = None;
    double pendKey = -1e9, pendScale = -1e9;                          // a plug-in-side value seen once (confirmed the next tick)
    std::vector<clap_id> marks;                                       // an engine's ROOT / SCALE / TRANSPOSE (mark only)
};
inline Track (&tracks())[16] { static Track t[16]; return t; }
inline uint32_t& gen() { static uint32_t g = 0; return g; }
inline int status (int t) { return t >= 0 && t < 16 ? tracks()[t].live : None; }

// main thread (Shell's GLOBAL KEY tick): arm / disarm every track's overlay, publish the OWN mask
inline void tickWith (AppContext& app, plug::Instance* const* inst);
inline void tick (AppContext& app)
{
    plug::Instance* in[16] {};
    for (int t = 0; t < 16; ++t) in[t] = app.plugins != nullptr ? app.plugins->instrument (t) : nullptr;
    tickWith (app, in);
}
// (tests hand their own instances)
inline void tickWith (AppContext& app, plug::Instance* const* inst)
{
    if (app.project == nullptr) return;
    const bool on = gkey::isOn (app.project->tree) && gkey::project (app.project->tree).on();
    uint32_t own = 0, raw = 0;
    for (int t = 0; t < 16; ++t)
    {
        auto& T = tracks()[t];
        auto& P = app.engine.gkPlug[t];
        plug::Instance* in = inst[t];
        const bool ask = on && in != nullptr && gkey::follows (tracks::track (app, t));
        if (in != T.inst || (in != nullptr && in->paramsSerial() != T.serial))
        {
            if (T.armed) { P.armed.store (0, std::memory_order_release); T.armed = false; }
            if (in == T.inst && in != nullptr) { for (int id : { T.map.keyId, T.map.scaleId }) if (id >= 0) in->setDriven ((clap_id) id, false); for (auto id : T.marks) in->setDriven (id, false); }
            T.marks.clear();
            T.inst = in; T.serial = in != nullptr ? in->paramsSerial() : 0; T.sw = in != nullptr ? keylearn::switches (*in) : std::vector<clap_id>(); T.swNow = in != nullptr ? switchText (*in, T.sw) : std::string();
            T.map = in != nullptr ? mapOf (*in, T.swNow, ask) : Map(); T.swSeen = T.swNow; T.live = T.map.status;
        }
        else if (in != nullptr && ! P.hold.load())                    // [keylearn] heard meanwhile, or another switch: the new map (the overlay goes off first)
        {
            const auto now = switchText (*in, T.sw); const uint32_t ms = juce::Time::getMillisecondCounter();
            if (now != T.swSeen) { T.swSeen = now; T.swAt = ms; }
            if ((now != T.swNow && ms - T.swAt >= 1000u) || (now == T.swNow && T.map.status == Listening))
            {
                const Map nm = mapOf (*in, now, ask);
                if (nm.status != Listening || T.map.status == Listening)
                {
                    if (T.armed) { P.armed.store (0, std::memory_order_release); T.armed = false; for (int id : { T.map.keyId, T.map.scaleId }) if (id >= 0) in->setDriven ((clap_id) id, false); }
                    if (! P.applied.load()) { T.map = nm; T.swNow = now; T.live = nm.status; }
                }
            }
        }
        // a plug-in with no key of its own but its Internal Sequencer on (the PLUGIN SEQ OFF parameter: Mutable Dreams,
        // our test sequencer): a generator in its own key -> OWN; with it off its output is its (keyed) input -> NONE
        int st = T.map.status;
        if (st == None && in != nullptr && e16clap::instrumentOf (in->clapPlugin()) == nullptr)
            if (plugnotes::seqParam (in) >= 0 && plugnotes::seqRunning (in)) st = Own;
        T.live = st;
        if (st == Own) own |= 1u << t;
        const bool follows = on && in != nullptr && gkey::follows (tracks::track (app, t));
        // an INSTRUMENT engine that follows: its ROOT / SCALE / TRANSPOSE knobs marked as driven (their values stay the user's)
        if (in != nullptr && e16clap::instrumentOf (in->clapPlugin()) != nullptr)
        {
            const bool mark = follows && T.map.status == Follows;
            if (mark && T.marks.empty())
                for (auto& p : in->paramList()) if (nameIs (p.name, { "ROOT", "SCALE", "TRANSPOSE" })) { in->setDriven (p.id, true, 0.0, false); T.marks.push_back (p.id); }
            if (! mark && ! T.marks.empty()) { for (auto id : T.marks) in->setDriven (id, false); T.marks.clear(); }
        }
        const bool want = follows && T.map.status == Follows && T.map.keyId >= 0;
        if (T.armed && want)
        {   // the user's own values while it follows: a host edit (Instance took it as the user's value), or an edit on the
            // plug-in's own screen (its value is neither what we sent nor what we sent before, seen twice in a row)
            auto user = [&] (int id, std::atomic<double>& base, std::atomic<double>& sent, std::atomic<double>& prev, double& pend, bool isKey)
            {
                if (id < 0) return;
                const auto* d = in->drivenOf ((clap_id) id);
                if (d != nullptr && d->user != base.load())
                {
                    base.store (d->user);
                    if (isKey) { aim (P, T.map, *in, d->user); P.resend.store (true); }
                }
                if (! P.applied.load() || P.hold.load()) { pend = -1e9; return; }
                const double pv = in->pluginValue ((clap_id) id);
                if (in->sameValue ((clap_id) id, pv, sent.load()) || in->sameValue ((clap_id) id, pv, prev.load())) { pend = -1e9; return; }
                if (pv != pend) { pend = pv; return; }
                pend = -1e9;                                          // the plug-in's own edit: the user's value now
                base.store (pv); in->setDrivenUser ((clap_id) id, pv);
                if (isKey) aim (P, T.map, *in, pv);
                P.resend.store (true);                                // and the key plays again
            };
            user (T.map.keyId, P.baseKey, P.sentKey, P.prevKey, T.pendKey, true);
            user (T.map.scaleId, P.baseScale, P.sentScale, P.prevScale, T.pendScale, false);
        }
        if (want && ! T.armed && ! P.applied.load())                  // the user's values now (the overlay is not on)
        {
            P.keyId.store (T.map.keyId); P.scaleId.store (T.map.scaleId);
            P.relative.store (T.map.heard && T.map.scaleId < 0); P.majVal.store (T.map.majVal); P.minVal.store (T.map.minVal);
            const double bk = in->value ((clap_id) T.map.keyId);
            P.baseKey.store (bk);
            P.baseScale.store (T.map.scaleId >= 0 ? in->value ((clap_id) T.map.scaleId) : 0.0);
            aim (P, T.map, *in, bk);
            P.sentKey.store (-1e9); P.prevKey.store (-1e9); P.sentScale.store (-1e9); P.prevScale.store (-1e9);
            in->setDriven ((clap_id) T.map.keyId, true, bk);
            if (T.map.scaleId >= 0) in->setDriven ((clap_id) T.map.scaleId, true, P.baseScale.load());
            P.armed.store (++gen() == 0 ? ++gen() : gen(), std::memory_order_release);
            T.armed = true;
        }
        else if (! want && T.armed)
        {   // the engine restores the user's values (P.base*, the latest); the knobs read the plug-in again
            P.armed.store (0, std::memory_order_release); T.armed = false;
            for (int id : { T.map.keyId, T.map.scaleId }) if (id >= 0) in->setDriven ((clap_id) id, false);
        }
        if (T.map.heard && T.armed) raw |= 1u << t;                  // [keylearn] its notes stay as they are: the knob moves it
    }
    app.engine.gkOwnMask.store (own, std::memory_order_relaxed);
    app.engine.globalKey().raw.store (raw, std::memory_order_relaxed);
}
// main thread, while a save holds the overlay: the plug-in has the user's values again (a plug-in may apply parameter
// events later, e.g. on a main-thread timer: the caller keeps idling it until this is true)
inline bool holdDone (plug::Instance& in, const Engine::GkPlug& P)
{
    if (P.applied.load()) return false;
    const int k = P.keyId.load(), s = P.scaleId.load();
    return (k < 0 || in.sameValue ((clap_id) k, in.pluginValue ((clap_id) k), P.baseKey.load())) && (s < 0 || in.sameValue ((clap_id) s, in.pluginValue ((clap_id) s), P.baseScale.load()));
}
// does track t's own generator follow? (for the KEY button / page): 1 follows, 0 plays its own key, -1 nothing to say
inline bool listening (int t) { return status (t) == Listening; }
inline int ownFollows (int t) { const int s = status (t); return s == Follows ? 1 : s == Own ? 0 : -1; }
}
