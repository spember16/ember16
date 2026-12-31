// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mixout] The MIXER's project values (tree) -> the engine's buses (mix/MixBus.h), UI thread.
//
// Stock storage (.prj, read from the demo projects and mastress.prj):
//   ProjectData: masterVolume, headphoneVolume, sendTrackVolume (0..127), monitorVolume, bSoftLimitter,
//                bDaveSmithFilter, daveSmithRouteMode, daveSmithSendMode, daveSmithSendTrack
//   SceneDataN > TrackDataM > SendData {sendChannel 0, sendAmount 0..127}
//   SceneDataN > SendFx / MasterFx {effectType Off / Delay / Reverb / Chorus / Flanger / FxType_2BandEQ /
//                FxType_MultiModeFilter / FxType_LoFi / FxType_Compressor / FxType_Distortion / FxType_Phaser, bSync,
//                bBypass, bType1, bType2, params}
//   SceneDataN > RoutingData {assignMode "Master", headphoneOutCh "CueMaster", effectMode "EffectModeSend" /
//                "EffectModeMaster", (newer saves also) bDaveSmithFilter .. daveSmithSendTrack}
// The routing / FX values are per scene; the analog filter values exist in both places (RoutingData wins when it has
// them, as the MIXER page always did).
#pragma once
#include "../../../src/plat/plat_storage.h"     // [plat] the data / internal / stick paths
#include <JuceHeader.h>
#include <array>
#include <map>
#include "../AppContext.h"
#include "../Log.h"
#include "../fx/FxTreeCore.h"
#include "../pages/TrackShared.h"
#include "BusFx.h"
#include "BusTree.h"                                         // [busfx] stock bank + our insert types on the bus
#include "Dsf.h"
#include "../SystemRules.h"                                  // [usblamp]
#include "../System.h"                                       // [dsfprobe] sys::onUnit (the filter board)

namespace mixtree
{
inline juce::ValueTree root (AppContext& app) { return app.project != nullptr ? app.project->tree : juce::ValueTree(); }
inline bool masterMode (AppContext& app) { return tracks::routing (app).getProperty ("effectMode").toString() == "EffectModeMaster"; }
inline juce::ValueTree fxNode (AppContext& app, bool master) { return tracks::scene (app).getChildWithName (master ? "MasterFx" : "SendFx"); }
inline juce::ValueTree fxNode (AppContext& app) { return fxNode (app, masterMode (app)); }
// [busfx] the node holding the running effect (stock's node, or our Sp16BusFx child while stock's type is "Off") + its type
inline juce::ValueTree effNode (AppContext& app) { return bustree::eff (fxNode (app)); }
inline const fx::TypeInfo* fxType (const juce::ValueTree& n) { return bustree::type (n); }
inline bool sendPost (AppContext& app, int t);   // [mixout] below
inline int fxIndex (AppContext& app) { return bustree::choice (fxNode (app)); }   // [busfx] picker choice, 0 = NONE

// a value of the analog filter settings (RoutingData first, then ProjectData)
inline juce::var dsfProp (AppContext& app, const char* k, const juce::var& d)
{
    auto rd = tracks::routing (app);
    return rd.hasProperty (k) ? rd.getProperty (k) : root (app).getProperty (k, d);
}
inline void setDsfProp (AppContext& app, const char* k, const juce::var& v)
{
    auto rd = tracks::routing (app);
    if (rd.hasProperty (k)) rd.setProperty (k, v, nullptr);
    root (app).setProperty (k, v, nullptr);
}

// [busboth] BUS FX = STOCK (ONE AT A TIME) / BOTH (ours, per project; user 2026-11-30): ProjectData property
// "sp16BusFx" = "BOTH", absent = STOCK (stock projects sound as on stock; setting STOCK removes the property, so a project
// never switched has no extra). Stock 1.60 ignores the property (its SAVE drops it; the re-save sidecar brings it back,
// a project-level extra) and plays only the effect MODE (RoutingData effectMode) points at. BOTH: send sum -> SEND
// effect -> SEND return -> master sum -> MASTER effect; MODE only picks which effect the pages edit.
inline bool both (AppContext& app) { return app.project != nullptr && root (app).getProperty ("sp16BusFx").toString() == "BOTH"; }
// [busboth] the engine slot (mix::MixBus kMain / kSecond) the MASTER/SEND FX page edits: STOCK = kMain (the mode's
// effect); BOTH = kMain for SEND, kSecond for MASTER
inline int editSlot (AppContext& app) { return both (app) && masterMode (app) ? mix::MixBus::kSecond : mix::MixBus::kMain; }

// the bus effect of the current scene + mode -> engine ([busboth] BOTH: SEND -> slot kMain, MASTER -> slot kSecond)
// keep ([scenecut]): the same type in the same routing keeps its running effect (MixBus::updateSlot)
inline void loadNode (AppContext& app, int slot, const juce::ValueTree& stock, bool master, bool keep = false)
{
    auto n = bustree::eff (stock);                                               // [busfx]
    const auto* ty = fxType (n);
    int32_t v[fx::kMaxParams] {};
    if (ty != nullptr) fxtree::readValues (n, *ty, v);
    if (keep) app.engine.bus().updateSlot (slot, ty, ty != nullptr ? v : nullptr, fxtree::bypassed (n), master);
    else app.engine.bus().loadSlot (slot, ty, ty != nullptr ? v : nullptr, fxtree::bypassed (n), master);
}
inline void pushFx (AppContext& app, bool keep = false)
{
    auto& bus = app.engine.bus();
    if (both (app))                                                              // [busboth]
    {
        bus.setMasterMode (false);
        loadNode (app, mix::MixBus::kMain, fxNode (app, false), false, keep);
        loadNode (app, mix::MixBus::kSecond, fxNode (app, true), true, keep);
        return;
    }
    bus.setMasterMode (masterMode (app));
    loadNode (app, mix::MixBus::kMain, fxNode (app), masterMode (app), keep);
    if (bus.slotUsed (mix::MixBus::kSecond)) bus.loadSlot (mix::MixBus::kSecond, nullptr, nullptr, false, true);   // [busboth] off
}
// [airwindows] look for effect folders added since the start (a picker opens): slots that were MISSING one play again
inline void lookForEffects (AppContext& app)
{
    if (fx::load::rescan() == 0 || app.project == nullptr) return;
    fxtree::pushAll (app, true);
    pushFx (app, true);
}
// [busboth] the edited effect only (BOTH: the other slot keeps running untouched, its tail too)
inline void pushEdited (AppContext& app)
{
    if (! both (app)) { pushFx (app); return; }
    const bool m = masterMode (app);
    loadNode (app, m ? mix::MixBus::kSecond : mix::MixBus::kMain, fxNode (app, m), m);
}

// ---- analog filter (hardware: the loop + DAC + select line; mix/Dsf.h) --------------------------------------------
struct DsfState { dsf::Writer writer; int drivePot = 0, hpPot = 0, mode = -1; bool havePots = false; };
inline DsfState& dsfState() { static DsfState s; return s; }
// [dsfprobe] the analog filter hardware is ours to drive: the unit, audio up, setting analogFilter not OFF
inline bool dsfHw (AppContext& app) { return app.settings.analogLoop && app.haveAudio && sys::onUnit(); }
// [dsfprobe] MASTER variant (mix/Dsf.h): LOOP (default: board line 133 always 0 = MAIN direct, the filter inserted by
// send / return; proven on the unit 2026-11-29; hdslave's notes say the same) or MAIN PATH (stock 1.60: line 133 = 1 in
// MASTER + ACTIVE, the filter in series with MAIN, PHONES = the loop capture; UNVERIFIED on our unit). An empty file
// sp16_dsf_mainpath (or .txt) on the stick picks MAIN PATH for that session.
inline bool dsfMainPathVariant()
{
    static const bool v = [] {
        const char* stick = std::getenv ("BOOTMENU_STICK");
        const juce::File root (stick != nullptr && *stick ? stick : PLAT_STICK_DIR);
        return root.getChildFile ("sp16_dsf_mainpath").existsAsFile() || root.getChildFile ("sp16_dsf_mainpath.txt").existsAsFile();
    }();
    return v;
}
// [dsffix] the route the project asks for (plain tree reads, Mac-tested on the real projects): 0 = ACTIVE off
// (bDaveSmithFilter false), 1 MASTER, 2 TRACK (daveSmithRouteMode; RoutingData of the scene first, then ProjectData;
inline int dsfRoute (AppContext& app)
{
    if (app.project == nullptr || ! (bool) dsfProp (app, "bDaveSmithFilter", true)) return 0;
    return dsfProp (app, "daveSmithRouteMode", "DaveSmithRouteMode_Master").toString() == "DaveSmithRouteMode_Track" ? 2 : 1;
}
// route engaged: the project's route on the hardware (dsfHw), else 0. [dsffix] no longer gated on audio_loop_ok(): it was
// taken once per push (project open / ACTIVE / pot / MIXER edit) and never again, so a loop stream that was down at that
// instant left the route off for the session (unit 2026-11-30: "route off/bypass" with ACTIVE on, every line). The
// engine already plays the dry path while the return is not live (Engine::aux, audio_loop_live, ~6 ms crossfade).
inline int dsfMode (AppContext& app) { return dsfHw (app) ? dsfRoute (app) : 0; }
inline void pushDsf (AppContext& app)
{
    if (app.project == nullptr) return;
    auto& st = dsfState();
    const int mode = dsfMode (app);
    const int t = juce::jlimit (0, 15, (int) dsfProp (app, "daveSmithSendTrack", 0));
    const bool post = dsfProp (app, "daveSmithSendMode", "DaveSmithSendMode_PreFx").toString() == "DaveSmithSendMode_PostFx";
    app.engine.setDsfMainPath (dsfMainPathVariant());                            // [dsfprobe]
    app.engine.setDsf (mode, t, post, dsf::driveGain (st.drivePot));
    st.writer.enabled = dsfHw (app);                                             // [dsfprobe] was: + audio_loop_ok()
    st.writer.setMainPath (mode == 1 && dsfMainPathVariant());                   // [dsfprobe] LOOP: always 0; stock: MAIN PATH in MASTER + ACTIVE
    if (mode != st.mode)
    {
        st.mode = mode;
        logLine (juce::String ("ANALOG FILTER: ") + (mode == 0 ? "off (bypass)" : mode == 1 ? "MASTER" : "TRACK " + juce::String (t + 1) + (post ? " POST FX" : " PRE FX"))
                 + ", board line 133 = " + juce::String (st.writer.relayLevel()) + (st.writer.enabled ? "" : " (not written: not the unit / analogFilter OFF)"));
    }
}
inline void lamps (AppContext& app, bool treeMoved);                                             // [unitfix3] below
// every UI tick (5 ms): the panel's DRIVE (pot 0) and HP CUTOFF (pot 2) pots; both read inverted (freesp16 notes:
// clockwise = smaller raw value on those two) UNVERIFIED on our side
// [optui] gen = PadModes::treeChanges: the tree's switches are read again only when it moved
inline void tick (AppContext& app, uint32_t gen)
{
    if (! app.havePanel) return;
    static uint32_t seen = 0xffffffffu; static bool limiterOn = false;
    const bool moved = gen != seen;
    seen = gen;
    if (moved) limiterOn = app.project != nullptr && (bool) root (app).getProperty ("bSoftLimitter", false);
    auto& st = dsfState();
    const int drive = 1023 - juce::jlimit (0, 1023, app.panel.pots[0]);
    const int hp = 1023 - juce::jlimit (0, 1023, app.panel.pots[2]);
    if (! st.havePots || std::abs (drive - st.drivePot) >= 4) { st.drivePot = drive; if (st.havePots) pushDsf (app); }
    st.hpPot = hp;
    st.havePots = true;
    {   // [dsfprobe] board line 133 = 0 (filter off MAIN) once at start on the unit, whatever the setting / project: a board
        // that powers up at 1 would keep the filter in the MAIN path until a project with the filter on loads
        static bool once = false;
        if (! once && app.haveAudio)
        {
            once = true;
            if (sys::onUnit() && st.writer.relayLevel() < 0)
            {
                st.writer.enabled = true;
                st.writer.setMainPath (false);
                st.writer.enabled = dsfHw (app);
                logLine (juce::String ("ANALOG FILTER: board line 133 = ") + juce::String (st.writer.relayLevel()) + " at start (filter off the MAIN path; POLARITY "
                         + juce::String (dsf::kLine133MainPath) + " = filter in MAIN path, mix/Dsf.h kLine133MainPath); MASTER variant "
                         + (dsfMainPathVariant() ? "MAIN PATH (stock, flag sp16_dsf_mainpath)" : "LOOP (default)"));
            }
        }
    }
    // [potfeel] HP CUTOFF: no longer here - the panel RX thread steps the glide + writes the DAC every 3 ms frame as stock
    // (src/panel.c panel_set_hp_cb -> dsf::Writer::hpTick, installed in Main.cpp); the UI tick was 5 ms and stalls with the UI
    {   // [phonesknob] unit diagnostics: the output-volume pot's level (mix/OutVol.h) - the first one, every entry / exit of
        // 0 (MAIN + PHONES muted), else at most every 2 s when it moved 32+; only a level seen on two ticks in a row (not the
        // filter's mid-turn values)
        static int lastLv = -2, prevTick = -3;
        static double at = 0.0;
        const int lv = app.engine.potLevel();
        const double now = app.nowSec();
        const bool steady = lv == prevTick;
        prevTick = lv;
        if (steady && lv >= 0 && lv != lastLv && (lastLv < 0 || (lv == 0) != (lastLv == 0) || (now - at >= 2.0 && std::abs (lv - lastLv) >= 32)))
        {
            at = now; lastLv = lv;
            logLine ("OUTPUT VOLUME pot (byte 40): raw " + juce::String (app.panel.pots[1]) + " level " + juce::String (lv)
                     + (lv == 0 ? " -> MAIN + PHONES muted" : " -> PHONES / OUT 3-8 " + juce::String (20.0 * std::log10 (mix::outVolGain (lv)), 1) + " dB"));
        }
    }
    {   // [unitfix3] unit diagnostics: the pots (raw / used) and the HP DAC word, every 10 s when something moved
        static double at = 0.0;
        static int lastD = -100, lastH = -100;
        const double now = app.nowSec();
        if (now - at >= 10.0 && (std::abs (drive - lastD) >= 8 || std::abs (hp - lastH) >= 8))
        {
            at = now; lastD = drive; lastH = hp;
            logLine ("ANALOG FILTER pots: DRIVE raw " + juce::String (app.panel.pots[0]) + " -> " + juce::String (drive) + " (gain "
                     + juce::String (dsf::driveGain (drive), 2) + "), HP CUTOFF raw " + juce::String (app.panel.pots[2]) + " -> "
                     + juce::String (hp) + " (filtered " + juce::String (app.panel.hp_level) + ", DAC word " + juce::String ((int) st.writer.lastWord()) + ", writes " + (st.writer.enabled ? "on" : "off") + ")");
        }
    }
    {   // [dsfprobe] one line every 10 s on the unit: which of the Q2 hypotheses holds (mix/Dsf.h). Route + ACTIVE, board line
        // 133 as written, loop streams / return live, HP CUE source, peaks since the last line (MAIN after DRIVE, PHONES,
        // loop send, loop return), DRIVE gain, the PHONES/VOLUME pot (byte 40: raw + the level used, [phonesknob] mix/OutVol.h)
        static double at = 0.0;
        const double now = app.nowSec();
        if (app.haveAudio && now - at >= 10.0 && sys::onUnit())
        {
            at = now;
            float pk[4];
            audio_dsf_peaks (pk);
            const int cue = app.engine.cueSource();
            const bool active = app.project != nullptr && (bool) dsfProp (app, "bDaveSmithFilter", true);
            const int rl = st.writer.relayLevel();
            const int want = dsfRoute (app);                                     // [dsffix] asked vs engaged + why
            logLine (juce::String ("ANALOG FILTER state: variant ") + (dsfMainPathVariant() ? "MAIN PATH (stock)" : "LOOP") + ", ACTIVE " + juce::String (active ? "on" : "off")
                     + ", project route " + (want == 1 ? juce::String ("MASTER") : want == 2 ? "TRACK " + juce::String ((int) dsfProp (app, "daveSmithSendTrack", 0) + 1) : "off")
                     + ", route " + (st.mode == 1 ? juce::String ("MASTER") : st.mode == 2 ? "TRACK" : "off/bypass")
                     + (st.mode != 0 && ! audio_loop_live() && ! (st.mode == 1 && dsfMainPathVariant()) ? " (dry: return not live)" : "")
                     + (st.mode == 0 && want != 0 ? (dsfHw (app) ? juce::String (" (NOT ENGAGED)") : " (no hardware / analogFilter OFF)") : juce::String())
                     + ", line 133 " + (rl < 0 ? juce::String ("never written") : rl == dsf::kLine133MainPath ? juce::String (rl) + " (filter in MAIN path)" : juce::String (rl) + " (filter on loop, MAIN direct)")
                     + (st.writer.enabled ? "" : " [writes off]")
                     + ", loop " + (audio_loop_ok() ? "ok" : "not open") + " return " + (audio_loop_live() ? "LIVE" : "not live")
                     + ", HP CUE " + (cue < 0 ? juce::String ("MASTER") : "OUT " + juce::String (cue & 0xf))
                     + " | peaks MAIN " + juce::String (pk[0], 4) + " PHONES " + juce::String (pk[1], 4) + " SEND " + juce::String (pk[2], 4)
                     + " RETURN " + juce::String (pk[3], 5) + " | DRIVE x" + juce::String (dsf::driveGain (st.drivePot), 2)
                     + " pot40 raw " + juce::String (app.panel.pots[1]) + " level " + juce::String (app.engine.potLevel())
                     + " | MIXER HEADPHONES " + root (app).getProperty ("headphoneVolume", 127).toString()   // [dsffix]
                     + (app.engine.potLevel() == 0 ? " (MAIN + PHONES muted)" : ""));
        }
    }
    lamps (app, moved);                                                          // [unitfix3]
    st.writer.limitTick (juce::Time::getMillisecondCounterHiRes(),
                         limiterOn,
                         app.haveAudio, [&] (bool m) { app.engine.setInputMuted (m); });
}

// ---- [unitfix3] panel lamps + the ACTIVE button (stock lamp ids = the TX mono channels, emulator panel_map / profile
//    decoded); emulator E14 (hwsuite HW-35): lit when the master output peaks at / above about -0.9 dBFS, off ~0.5 s
//    after. Ours: main out or filter send (after DRIVE) peak >= 0.89, held 0.5 s.
//    blinking 15 calls on / 15 off while busy (states 1 / 3) or 7 / 7 (state 4), 30 / 30 after an error. Ours: sys::UsbLamp
//    ([usblamp]; how long a call is there is UNVERIFIED: a quarter second each way, USB STOP held twice as fast).
//  - USB STOP / WAKE UP (lamp 0x18 = mono 24): registered by the same controller, whose LED function answers ONLY 0x19
struct LampState { int active = -1, over = -1, usb = -1; double overUntil = 0.0, usbCheck = 0.0; bool mounted = false, usbStopped = false; bool stopHeld = false; sys::UsbLamp blink; double ioCheck = 0.0; long long io = -1; juce::String stat; };   // [powerdown] usbStopped; [usblamp] USB STOP is down; the drive's traffic
inline LampState& lampState() { static LampState s; return s; }
inline bool usbMounted (juce::String* stat = nullptr)                 // stat ([usblamp]) = the drive's traffic counter
{
    juce::StringArray l; l.addLines (juce::File ("/proc/mounts").loadFileAsString());
    for (auto& m : l) if (m.contains (" " PLAT_MEDIA_DIR "usb") && ! m.startsWith ("stick-out "))   // [stickback]
        { if (stat != nullptr) *stat = m.startsWith ("/dev/") ? "/sys/class/block/" + m.fromFirstOccurrenceOf ("/dev/", false, false).upToFirstOccurrenceOf (" ", false, false) + "/stat" : juce::String(); return true; }
    return false;
}
inline void lamps (AppContext& app, bool treeMoved)
{
    if (! app.havePanel) return;
    auto& ls = lampState();
    const double now = app.nowSec();
    const int act = ! treeMoved && ls.active >= 0 ? ls.active : app.project != nullptr && (bool) dsfProp (app, "bDaveSmithFilter", true) ? 1 : 0;
    if (act != ls.active) { ls.active = act; panel_set_mono (23, act); }
    if (audio_over_peak() >= 0.89f) ls.overUntil = now + 0.5;
    const int ov = now < ls.overUntil ? 1 : 0;
    if (ov != ls.over) { ls.over = ov; panel_set_mono (34, ov); }
    if (now >= ls.usbCheck) { ls.usbCheck = now + 1.0; ls.mounted = usbMounted (&ls.stat); }
    if (! ls.mounted) ls.usbStopped = false;                            // [stick612] pulled: the next one lights it again
    if (ls.mounted && ! ls.usbStopped && now >= ls.ioCheck)             // [usblamp] ten times a second, one short line
    { ls.ioCheck = now + 0.1; char b[160] {}; ls.io = -1; if (FILE* f = ls.stat.isNotEmpty() ? std::fopen (ls.stat.toRawUTF8(), "r") : nullptr) { if (std::fgets (b, sizeof b, f) != nullptr) ls.io = sys::UsbLamp::count (b); std::fclose (f); } }
    const int usb = ls.blink.feed (now, ls.mounted, ls.usbStopped, ls.stopHeld, ls.io);     // [powerdown] after USB STOP: off (stock, emulator)
    if (usb != ls.usb) { ls.usb = usb; panel_set_mono (25, usb); panel_set_mono (24, 0); }
}
inline void toggleActive (AppContext& app)
{
    if (app.project == nullptr) return;
    const bool on = ! (bool) dsfProp (app, "bDaveSmithFilter", true);
    setDsfProp (app, "bDaveSmithFilter", on);
    pushDsf (app);
    logLine (juce::String ("ANALOG FILTER: ACTIVE ") + (on ? "on" : "off"));
}

// everything (project open, scene change, start). keep ([scenecut], scene change): the bus effect keeps running when
// its type and routing stay
inline void pushAll (AppContext& app, bool keep = false)
{
    if (app.project == nullptr) return;
    auto r = root (app);
    auto& bus = app.engine.bus();
    for (int t = 0; t < 16; ++t)
    {
        bus.setTrackSend (t, (int) tracks::track (app, t).getChildWithName ("SendData").getProperty ("sendAmount", 0));
        bus.setTrackPost (t, sendPost (app, t));
    }
    bus.setSendReturn ((int) r.getProperty ("sendTrackVolume", 100));
    bus.setHeadphones ((int) r.getProperty ("headphoneVolume", 127));
    bus.setSoftLimiter ((bool) r.getProperty ("bSoftLimitter", false));
    pushFx (app, keep);
    pushDsf (app);
    const auto* ty = fxType (effNode (app));                                     // [busfx]
    logLine (juce::String ("MIXER: bus FX ") + (both (app) ? "BOTH, edit " : "") + (masterMode (app) ? "MASTER " : "SEND ") + (ty != nullptr ? ty->displayName : "NONE")
             + ", SEND " + r.getProperty ("sendTrackVolume", 100).toString() + ", limiter " + (r.getProperty ("bSoftLimitter", false) ? "on" : "off"));
}

// ---- edits (MIXER page) -----------------------------------------------------------------------------------------------
inline void setSendAmount (AppContext& app, int t, int v)
{
    tracks::track (app, t).getChildWithName ("SendData").setProperty ("sendAmount", v, nullptr);
    app.engine.bus().setTrackSend (t, v);
}
inline void setSendVolume (AppContext& app, int v) { root (app).setProperty ("sendTrackVolume", v, nullptr); app.engine.bus().setSendReturn (v); }
inline void setHeadphones (AppContext& app, int v) { root (app).setProperty ("headphoneVolume", v, nullptr); app.engine.bus().setHeadphones (v); }
inline void setLimiter (AppContext& app, bool on) { root (app).setProperty ("bSoftLimitter", on, nullptr); app.engine.bus().setSoftLimiter (on); }

// session memory of each type's values per scene + mode (stock: a type switch and back keeps the values UNVERIFIED)
inline bustree::Memory& remembered() { static bustree::Memory m; return m; }   // [busfx] keyed by type name + kind

// [mixout] FX SEND PRE / POST per track (ours): SendData property "sp16SendMode" = "PRE" / "POST", absent = PRE
// (user 2026-11-26: stock's behaviour by default, stock projects sound as on stock; stock ignores the property)
inline bool sendPost (AppContext& app, int t)
{
    return tracks::track (app, t).getChildWithName ("SendData").getProperty ("sp16SendMode", "PRE").toString() == "POST";
}
// [lfosend] why a SEND AMOUNT modulation (LFO / ENV / AT / strip / motion) of track t cannot be heard, or "" when the
// send bus plays it: STOCK + MODE MASTER (stock turns the send unit off and greys the send controls), SEND return 0,
// POST with the track VOLUME 0. The text is the on-screen hint (mix/SendHint.h). UI thread.
inline juce::String sendSilentReason (AppContext& app, int t)
{
    if (app.project == nullptr) return {};
    if (masterMode (app) && ! both (app)) return "SEND IS OFF: MIXER MODE = MASTER";
    if ((int) root (app).getProperty ("sendTrackVolume", 100) <= 0) return "SEND RETURN IS 0";
    if (sendPost (app, t) && app.project->tracks[t & 15].volume <= 0) return "TRACK VOLUME 0 (POST SEND)";
    return {};
}
inline void setSendPost (AppContext& app, int t, bool post)
{
    auto sd = tracks::track (app, t).getChildWithName ("SendData");
    if (! sd.isValid()) return;
    sd.setProperty ("sp16SendMode", post ? "POST" : "PRE", nullptr);
    app.engine.bus().setTrackPost (t, post);
    logLine ("track " + juce::String (t + 1) + " FX SEND " + (post ? "POST" : "PRE"));
}

// FX SETTING TYPE: commit picker choice ci (mix::busChoices: 0 NONE, 1..10 stock's bank, then our insert types) to the
// current mode's node [busfx]
inline void setType (AppContext& app, int ci)
{
    auto n = fxNode (app);
    if (! n.isValid() || ci < 0 || ci >= (int) mix::busChoices().size()) return;
    const bool master = masterMode (app);
    bustree::setChoice (n, ci, &remembered(), juce::String (app.project->scene) + (master ? "/M" : "/S"));
    pushEdited (app);                                                            // [busboth]
    logLine (juce::String ("MIXER: FX SETTING TYPE ") + mix::busChoices()[(size_t) ci].caption);
}
inline void setMode (AppContext& app, bool master)
{
    auto rd = tracks::routing (app);
    if (! rd.isValid()) return;
    rd.setProperty ("effectMode", master ? "EffectModeMaster" : "EffectModeSend", nullptr);
    if (! both (app)) pushFx (app);                                              // [busboth] BOTH: MODE = which one is edited
    logLine (juce::String ("MIXER: FX SETTING MODE ") + (master ? "MASTER" : "SEND") + (both (app) ? " (BOTH: edit)" : ""));
}
// [busboth] BUS FX STOCK / BOTH (UTILITY row, MIXER SHIFT + FX SETTING, MASTER/SEND FX SHIFT + MASTER|SEND)
inline void setBoth (AppContext& app, bool on)
{
    if (app.project == nullptr || on == both (app)) return;
    if (on) root (app).setProperty ("sp16BusFx", "BOTH", nullptr);
    else root (app).removeProperty ("sp16BusFx", nullptr);
    pushFx (app);
    logLine (juce::String ("MIXER: BUS FX ") + (on ? "BOTH (MASTER + SEND play together; not on stock 1.60)" : "STOCK (one at a time)"));
}
inline void setValue (AppContext& app, int k, int32_t v)
{
    auto n = effNode (app);                                                      // [busfx]
    const auto* ty = fxType (n);
    if (ty == nullptr || k < 0 || k >= ty->numParams) return;
    const auto& p = ty->params[k];
    v = fx::clampValue (p, v);                                                   // [echotimes]
    bustree::writeValue (n, *ty, k, v);
    app.engine.bus().setValue (editSlot (app), k, v);                            // [busboth]
}
inline void setTexture (AppContext& app, int choice)                             // [lofidust] as fxtree::setTexture
{
    auto n = effNode (app);
    if (const auto* ty = fxType (n)) fxtree::pickTexture (n, *ty, choice, [&] (int k, int32_t v) { setValue (app, k, v); });
}
inline void setBypass (AppContext& app, bool on)
{
    effNode (app).setProperty ("bBypass", on, nullptr);                          // [busfx]
    app.engine.bus().setBypass (editSlot (app), on);                             // [busboth]
}
}
