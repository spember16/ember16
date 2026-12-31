// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [tracktypes] TRACK TYPE and MIDI / TORAIZ AS-1 track pages, and UTILITY > PROJECT > TOUCH STRIP SETTING (USER1 / USER2).
//
//   * TRACK TYPE box (hub header) -> list popup "TRACK TYPE": SAMPLE / THRU / MIDI / TORAIZ AS-1, cursor on the current
//     will be lost.) when a MIDI / AS-1 track with step locks becomes SAMPLE / THRU (TrackPopPage::needsConfirm).
//   * MIDI / AS-1 hub (LS_L_302): SELECT CH -> list "SELECT CH" CH.1..CH.16 (the track's MIDI OUT channel, ProjectData >
//     MidiSettingData > Output channelNo); BANK SELECT -> number popup MSB / LSB (selector edits the framed box, touch
//     picks a box, CANCEL / OK); PROG CHANGE -> number popup; AS-1 shows banks U1..U5 / F1..F5 and programs P01..P99
//     popups (BANK SELECT U1..F5 -> banksellsb; PROGRAM CHANGE "F2 P01 LD JustifiedAncient" -> programchange; stock
//     [pcscroll] ours (a tester's request): PROGRAM CHANGE (number box and AS-1 list, Push list moves too) stores and
//     sends the program on every selector step, rate-limited (midi/PcScroll.h); OK / a row tap sends only what has not
//     gone out yet; BACK / a tap outside keep the program scrolled to (it is already playing on the synth), so the
//     popup reopens on it. CANCEL (user 2026-12-21: the number popup's CANCEL button; Push's list Cancel on both)
//     restores the program stored when the popup opened, dropping a waiting send, and sends it again if scrolling
//     sent another one; with no program stored at the open (no programchange property) it removes the property again
//     and sends nothing (there is no known program to go back to). The AS-1 list has no CANCEL button on the SP-16.
//   * NOTE / CC1 / CC2 tiles: first tap = the dock (NOTE: NOTE VELOCITY LENGTH NOTE2 NOTE3 NOTE4; CC1: PITCH BEND AFTER
//     TOUCH CC #a..; CC2: CC #a..), second tap on CC1 / CC2 = the full page "HOME > TRACK MENU > MIDI CC1" (LS_L_650):
//     PARAMETER boxes (tap = CC list popup "MIDI CC"), ACTIVE buttons. AS-1 tracks name their default CCs (SHAPE, PULSE
//     WIDTH, LP AMOUNT, ...).
//     [ccrows] ours: the CC1 / CC2 tiles are four rows CC1..CC4 (src/trackmenu.c walk_cc_rows, midi/CcRows.h summaries);
//     a row tap = that page's dock, a tap on the framed row = its full page.
//   * UTILITY > PROJECT > TOUCH STRIP SETTING (USER1) / (USER2): "PARAMETER" list of 8 rows ("-" =
//     empty), DELETE button, selector press = SELECT PARAMETER popup (stock picker groups, strip/StripTargets.h), knob 2
//     BOTTOM VALUE, knob 4 TOP VALUE (a fresh pick = the range ends: PITCH -24.0 / +24.0).
#pragma once
#include "PushListKit.h"           // [push2flow] the Push list browser
#include "../Page.h"
#include "../Log.h"
#include "TrackShared.h"
#include "../midi/MidiTrack.h"
#include "../midi/CcNames.h"
#include "../midi/CcLines.h"                 // [tidy3] stock full-page CC name lines
#include "../midi/GuideLib.h"                // [midiguides]
#include "../midi/SynthPick.h"               // [synthpick]
#include "../midi/DeviceDetect.h"            // [mididetect]
#include "../midi/PcScroll.h"                 // [pcscroll] PROGRAM CHANGE sent while scrolling
#include <algorithm>
#include "../strip/TouchStrip.h"
#include "../motion/MotionRec.h"             // [motionrec]
#include "../motion/MotionUi.h"              // [motionrec]
extern "C" {
#include "../../../src/fxpage.h"
#include "../../../src/miditrack.h"
#include "../../../src/utility.h"
#include "../../../src/project.h"                    // [miditracks] popup_t (the TRACK TYPE confirm)
}

namespace tt
{
// a list popup in stock's look (fxpage's LIST popup drawing: title bar, 28 px rows, current value blue)
struct ListPop
{
    fxpage_model_t m {};
    juce::StringArray items;
    void open (const char* title, int value)
    {
        m = {};
        m.pop_open = 1; m.pop_title = title; m.pop_n = juce::jmin (items.size(), FXPOP_MAX);
        for (int i = 0; i < m.pop_n; ++i) m.pop_items[i] = items[i].toRawUTF8();
        m.pop_value = value; m.pop_cursor = juce::jlimit (0, juce::jmax (0, m.pop_n - 1), value);
        // [tidy4] stock (crawl, SELECT CH on CH.15 / CH.16): opens with one row below the cursor when there is one
        const int vis = juce::jmin (14, m.pop_n);
        m.pop_top = juce::jlimit (0, juce::jmax (0, m.pop_n - vis), m.pop_cursor - vis + 2);
        scroll();
    }
    void scroll()
    {
        const int vis = juce::jmin (14, m.pop_n);
        if (m.pop_cursor < m.pop_top) m.pop_top = m.pop_cursor;
        if (m.pop_cursor >= m.pop_top + vis) m.pop_top = m.pop_cursor - vis + 1;
    }
    void turn (int d) { m.pop_cursor = juce::jlimit (0, m.pop_n - 1, m.pop_cursor + d); scroll(); }
    void walk (emit_fn e, void* c) { fxpage_pop_walk (&m, e, c); }
    int rowAt (int x, int y) const { return fxpage_pop_row_at (&m, x, y); }
};

// [midiguides] a list popup in the same look with any number of rows (MIDI guide lists: hundreds of parameters, 140+
// manufacturers) and header rows (tag -1) the cursor skips, as stock's grouped pickers
struct BigList
{
    static constexpr int kDisabled = -1000;           // [plugintype] a disabled row: normal look, the cursor skips it
    static bool skips (int t) { return t == -1 || t == kDisabled; }   // (-2 / -3 are the CC list's pickable rows)
    fxpage_model_t m {};
    std::string title;
    std::vector<std::string> rows;
    std::vector<int> tag;
    std::vector<const char*> ptr;
    std::vector<unsigned char> hdr;                   // [tidy2] header rows drawn lighter (stock tt_user1_pick.png)
    void clear() { rows.clear(); tag.clear(); }
    void add (const std::string& r, int t) { rows.push_back (r); tag.push_back (t); }
    int count() const { return (int) rows.size(); }
    void open (const std::string& ttl, int value)
    {
        m = {}; title = ttl;
        ptr.clear(); for (auto& r : rows) ptr.push_back (r.c_str());
        hdr.clear(); for (int t : tag) hdr.push_back (t == -1 ? 1 : 0);
        m.pop_open = 1; m.pop_hdr = hdr.data(); m.pop_title = title.c_str(); m.pop_items_ext = ptr.data(); m.pop_n = (int) rows.size();
        m.pop_value = value; m.pop_cursor = juce::jlimit (0, juce::jmax (0, m.pop_n - 1), value);
        skip (1); scroll();
    }
    void scroll()
    {
        const int vis = juce::jmin (14, m.pop_n);
        if (m.pop_cursor < m.pop_top) m.pop_top = m.pop_cursor;
        if (m.pop_cursor >= m.pop_top + vis) m.pop_top = m.pop_cursor - vis + 1;
        if (m.pop_cursor > 0 && tag[(size_t) m.pop_cursor - 1] == -1 && m.pop_top == m.pop_cursor) --m.pop_top;   // show its header
    }
    void skip (int d)
    {
        int c = m.pop_cursor;
        while (c >= 0 && c < m.pop_n && skips (tag[(size_t) c])) c += d > 0 ? 1 : -1;
        if (c < 0 || c >= m.pop_n) { c = m.pop_cursor; while (c >= 0 && c < m.pop_n && skips (tag[(size_t) c])) c += d > 0 ? -1 : 1; }
        m.pop_cursor = juce::jlimit (0, juce::jmax (0, m.pop_n - 1), c);
    }
    void turn (int d) { if (m.pop_n <= 0) return; m.pop_cursor = juce::jlimit (0, m.pop_n - 1, m.pop_cursor + d); skip (d); scroll(); }
    void walk (emit_fn e, void* c) { fxpage_pop_walk (&m, e, c); }
    int rowAt (int x, int y) const { return fxpage_pop_row_at (&m, x, y); }
};

// [plugintype] SELECT PLUGIN / SELECT PLUGIN FX: the stock list popup over the hub (TrackPopPage) or the PLUGIN page.
// Rows: NONE first, then every plug-in on the stick with its kind right-aligned (INSTRUMENT / EFFECT; an effect offered
// for a PLUGIN track = "EFFECT · LINE IN"), the track's current one marked (stock's set-value blue); a plug-in the crash
// guard blocked: dimmed, "BLOCKED · TAP TO RETRY" (a pick = the "picked by hand" unblock); one the probe could not use:
// disabled, "NOT USABLE"; no plug-ins: one disabled row "NO PLUG-INS ON THE STICK" + where they go.
struct PluginPicker
{
    BigList list;
    std::vector<PluginRack::Entry> rows;
    std::vector<std::string> right;
    std::vector<const char*> rightPtr;
    std::vector<unsigned char> flag;
    int track = 0;
    bool fx = false, scanWait = false;
    bool open() const { return list.m.pop_open != 0; }
    void close() { list.m.pop_open = 0; }
    void show (AppContext& app, int t, bool isFx)
    {
        track = t; fx = isFx;
        const bool instTrack = ! fx && ttype::of (tracks::track (app, t)) == ttype::Instrument;   // [instruments]
        list.clear(); rows.clear(); right.clear(); flag.clear();
        const auto dot = juce::String::fromUTF8 (" \xc2\xb7 ");
        const auto curTd = tracks::track (app, t);
        const auto curId = curTd.getProperty (fx ? "sp16xPluginFx" : ttype::of (curTd) == ttype::Instrument ? ttype::kEngineProp : "sp16xPlugin").toString();   // [instruments]
        auto add = [&] (const juce::String& name, const juce::String& r, int tg, unsigned char fl)
        {
            list.add (name.toStdString(), tg); right.push_back (r.toStdString()); flag.push_back (fl);
        };
        rows.push_back ({});                                                // NONE
        add ("NONE", {}, 0, 0);
        int cur = 0, usable = 0;
        scanWait = false;
        if (app.plugins != nullptr)
        {
            scanWait = app.plugins->rescan() || app.plugins->scanning();
            for (auto& e : app.plugins->catalog())
            {
                if (fx && (! e.effect || e.engine)) continue;                // [instruments] engines are instruments
                if (! fx && e.engine != instTrack) continue;                  // [plugsplit] SELECT INSTRUMENT = our instruments, SELECT PLUGIN = the stick's plug-ins
                rows.push_back (e);
                if (e.id == curId && curId.isNotEmpty()) cur = (int) list.rows.size();
                const juce::String kind = e.engine ? juce::String ("INSTRUMENT") : e.instrument ? juce::String ("PLUGIN") : fx ? juce::String ("EFFECT") : "EFFECT" + dot + "LINE IN";   // [instruments]
                if (! e.ok) add (e.name, "NOT USABLE", BigList::kDisabled, 1);
                else if (app.plugins->isBlocked (e)) add (e.name, "BLOCKED" + dot + "TAP TO RETRY", (int) rows.size() - 1, 2);
                else add (e.name, app.plugins->heavy (e) ? "HEAVY" + dot + kind : kind, (int) rows.size() - 1, 0);
                ++usable;
            }
        }
        if (scanWait) add ("SCANNING THE STICK", {}, BigList::kDisabled, 1);
        else if (usable == 0) add (instTrack ? "NO INSTRUMENTS INSTALLED" : "NO PLUG-INS ON THE STICK", instTrack ? "" : "PUT THEM IN PLUGINS", BigList::kDisabled, 1);
        list.open (fx ? "SELECT PLUGIN FX" : instTrack ? "SELECT INSTRUMENT" : "SELECT PLUGIN", cur);
        rightPtr.clear(); for (auto& r : right) rightPtr.push_back (r.c_str());
        list.m.pop_right = rightPtr.data(); list.m.pop_flag = flag.data();
    }
    // a scan finished meanwhile: the list again (same cursor row when it still exists)
    bool rescanned (AppContext& app)
    {
        if (! open() || ! scanWait || app.plugins == nullptr || app.plugins->scanning()) return false;
        const int c = list.m.pop_cursor;
        show (app, track, fx);
        if (c < list.m.pop_n && list.tag[(size_t) c] >= 0) { list.m.pop_cursor = c; list.scroll(); }
        return true;
    }
    // row -> the pick, carried out one painted frame later (plugui::choose); false = not a pickable row
    bool pick (AppContext& app, int row)
    {
        if (row < 0 || row >= list.m.pop_n || list.tag[(size_t) row] < 0) return false;
        const auto& e = rows[(size_t) list.tag[(size_t) row]];
        close();
        plugui::choose (app, track, fx, e.id.isEmpty() ? nullptr : &e);
        logLine (juce::String ("SELECT PLUGIN") + (fx ? " FX" : "") + " track " + juce::String (track + 1) + ": " + (e.id.isEmpty() ? juce::String ("NONE") : e.name));
        return true;
    }
    void walk (emit_fn e, void* c) { list.walk (e, c); }
};

// [multitrack] NOTES TO on a MIDI track's hub (docs/PLUGIN_MULTITRACK_DESIGN.md 1): the list popup (UI_STYLE: a button
// + a drop-down). Rows: MIDI OUT (stock), then every PLUGIN track of this scene as "T<n> PLUGIN" with its plug-in's
// name right-aligned. Disabled (UI_STYLE 4: dim, the cursor skips them): a PLUGIN track without a plug-in (NO PLUG-IN)
// and a choice that would close a loop with NOTE THRU ((LOOP)). "(ALSO T3)": another track plays that part already. The
// part's channel: the route's channel, else the track's MIDI OUT channel (SELECT CH then changes it).
struct NotesToPicker
{
    BigList list;
    std::vector<std::string> right;
    std::vector<const char*> rightPtr;
    std::vector<unsigned char> flag;
    int track = 0, ch = 0;
    void show (AppContext& app, int t)
    {
        track = t;
        list.clear(); right.clear(); flag.clear();
        const auto g = plugnotes::graph (app);
        const auto cur = plugnotes::routeOf (app, t);
        ch = cur.valid() ? cur.ch : juce::jlimit (0, 15, app.midi != nullptr ? app.midi->outChannel (t) : t);
        auto add = [&] (const std::string& name, const std::string& r, int tg, unsigned char fl) { list.add (name, tg); right.push_back (r); flag.push_back (fl); };
        add ("MIDI OUT", "DIN / USB", 100, 0);
        int at = 0;
        for (int a = 0; a < 16; ++a)
        {
            if (a == t || ! g.plugin[a]) continue;
            const auto td = tracks::track (app, a);
            const bool eng = ttype::of (td) == ttype::Instrument;          // [instruments]
            const auto id = td.getProperty (eng ? ttype::kEngineProp : "sp16xPlugin").toString();
            auto name = td.getProperty (eng ? "sp16xEngineName" : "sp16xPluginName").toString();
            if (name.isEmpty()) name = id.fromLastOccurrenceOf (".", false, false);
            const std::string row = "T" + std::to_string (a + 1) + (eng ? " INSTRUMENT" : " PLUGIN");
            if (cur.valid() && cur.track == a) at = (int) list.rows.size();
            if (id.isEmpty()) { add (row, "NO PLUG-IN", BigList::kDisabled, 1); continue; }
            bool effect = false;                                            // an effect plug-in (LINE IN): no parts to play
            if (app.plugins != nullptr) for (const auto& e : app.plugins->catalog()) if (e.id == id) effect = ! e.instrument;
            if (effect) { add (row, (name.toUpperCase() + " (EFFECT)").toStdString(), BigList::kDisabled, 1); continue; }
            if (g.routeLoops (t, a)) { add (row, (name.toUpperCase() + " (LOOP)").toStdString(), BigList::kDisabled, 1); continue; }
            juce::String also;
            for (int o = 0; o < 16; ++o) if (o != t && g.live (o) && g.route[o].track == a && g.route[o].ch == ch) { also = " (ALSO T" + juce::String (o + 1) + ")"; break; }
            add (row, (name.toUpperCase() + also).toStdString(), a, 0);
        }
        if (list.rows.size() == 1) add ("NO PLUGIN TRACK IN THIS SCENE", "", BigList::kDisabled, 1);
        list.open ("NOTES TO", at);
        rightPtr.clear(); for (auto& r : right) rightPtr.push_back (r.c_str());
        list.m.pop_right = rightPtr.data(); list.m.pop_flag = flag.data();
    }
    // row -> the route; false = not a pickable row
    bool pick (AppContext& app, int row)
    {
        if (row < 0 || row >= list.m.pop_n || BigList::skips (list.tag[(size_t) row])) return false;
        const int tg = list.tag[(size_t) row];
        list.m.pop_open = 0;
        plugnotes::setRoute (app, track, tg == 100 ? noteroute::Route {} : noteroute::Route { tg, ch });
        tracks::refreshTile (app, track);
        return true;
    }
    void walk (emit_fn e, void* c) { list.walk (e, c); }
};

// [tidy2] the shown MIDI dock (NOTE / CC1 / CC2 page), drawn behind the TRACK TYPE popups as stock (mt_tt_confirm.png)
inline std::function<void (emit_fn, void*)> midiDock;
inline bool midiDockArmed = false;                    // set by a MidiPage tap that opens a popup
inline juce::ValueTree selTrack (AppContext& app) { return tracks::track (app, app.model.selected); }

// the track's MIDI OUT channel (0..15, -1 off) in ProjectData > MidiSettingData > Output channelNo[16]
inline void setOutChannel (AppContext& app, int t, int ch)
{
    if (app.project == nullptr) return;
    auto out = app.project->tree.getOrCreateChildWithName ("MidiSettingData", nullptr).getOrCreateChildWithName ("Output", nullptr);
    juce::Array<juce::var> a;
    if (auto* arr = out.getProperty ("channelNo").getArray()) a = *arr;
    while (a.size() < 16) a.add (a.size());
    a.set (t, ch);
    out.setProperty ("channelNo", juce::var (a), nullptr);
    if (app.midi != nullptr) app.midi->loadProject (app.project);
}
}

// ---- TRACK TYPE / SELECT CH lists, BANK SELECT / PROGRAM CHANGE popups, over the hub ----------------------------------

// [synthpick] SYNTH on a MIDI track's hub: the list popup (SEARCH, NONE, makers -> synths; SEARCH = the naming
// keyboard, then the matches as "Maker Device"). A pick sets the track's synth and fills its empty CC slots with the
// synth's main parameters (midi/SynthPick.h); SHIFT + pick replaces all 22 slots. NONE removes the synth (slots stay).
struct SynthPicker
{
    tt::BigList list;
    popup_t kb {};                                    // SEARCH: the name popup with the keyboard
    std::string kbTitle = "SEARCH SYNTH", kbLine = "Part of the maker or synth name";
    int level = 0, track = 0;                         // 0 makers, 1 one maker's synths, 2 search results
    juce::String maker, query;
    enum { kSearch = -10, kNone = -3, kDetect = -11, kCtrl = -12 };
    // [mididetect] DETECT: ask every device on DIN to identify itself (Identity Request), list who answered; a device
    // picked before goes straight to its remembered guide, a new one to its maker's synths (or all makers) and the
    // guide picked next is remembered for it. NOT A SYNTH marks a controller (profiles: backlog 41).
    bool detecting = false; double detectUntil = 0.0;
    std::vector<devdet::Identity> found;
    std::vector<std::string> usbNames;                // [mididetect] USB MIDI devices on the host port (by name)
    std::string pendingKey;                           // a detected device waiting for its guide
    devdet::Memory memory (AppContext& app) const { return devdet::Memory::parse (app.settings.knownDevices.toStdString()); }
    void remember (AppContext& app, const std::string& k, const std::string& v)
    {
        auto m = memory (app); m.set (k, v);
        app.settings.knownDevices = juce::String (m.text());
        if (! app.settings.saveOurs()) logLine ("settings not saved");
        logLine ("mididetect: remembered " + juce::String (k) + " = " + juce::String (v));
    }
    void startDetect (AppContext& app, double now)
    {
        devdet::inbox().start();
        found.clear();
        const bool sent = app.midi != nullptr && app.midi->link.out.uiSysex (0, devdet::kIdentityRequest, 6);
        detecting = true; detectUntil = now + 1.5;
        level = 3;
        list.clear();
        list.add (sent ? "ASKING THE DEVICES ON MIDI OUT..." : "MIDI OUT NOT READY", tt::BigList::kDisabled);
        list.add ("(their MIDI OUT must come back into the SP-16's MIDI IN)", tt::BigList::kDisabled);
        list.open ("DETECT", 0);
        logLine (juce::String ("mididetect: identity request ") + (sent ? "sent on DIN" : "NOT sent"));
    }
    // every UI tick while detecting: collect replies; true = the list changed
    bool tickDetect (AppContext& app, double now)
    {
        if (! detecting) return false;
        bool changed = false;
        for (auto& b : devdet::inbox().take (now >= detectUntil))
        {
            juce::String hex; for (auto x : b) hex << juce::String::toHexString ((int) x).paddedLeft ('0', 2) << " ";
            logLine ("mididetect: reply " + hex.trim());
            const auto d = devdet::parse (b.data(), (int) b.size());
            if (! d.ok) continue;
            bool dup = false; for (auto& f : found) dup = dup || f.key() == d.key();
            if (! dup) { found.push_back (d); changed = true; }
        }
        if (now >= detectUntil)
        {   // [mididetect] USB MIDI devices on the host port: recognised by their own name (no reply needed)
            char nm[8][48];
            const int k = midi_in_device_names (nm, 8);
            usbNames.clear();
            for (int i = 0; i < k; ++i) { usbNames.push_back (nm[i]); logLine ("mididetect: USB device \"" + juce::String (nm[i]) + "\""); }
            detecting = false; changed = true;
        }
        if (changed) showFound (app);
        return changed;
    }
    void showFound (AppContext& app)
    {
        level = 3;
        list.clear();
        const auto mem = memory (app);
        for (size_t i = 0; i < found.size(); ++i)
        {
            const auto v = mem.get (found[i].key());
            std::string row = devdet::label (found[i]);
            if (v.rfind ("SYNTH:", 0) == 0) row += "  -> " + v.substr (6);
            else if (v.rfind ("CTRL", 0) == 0) row += "  (CONTROLLER)";
            else row += "  (NEW)";
            list.add (row, (int) i);
        }
        for (size_t i = 0; i < usbNames.size(); ++i)
        {
            const auto v = mem.get ("PORT:" + usbNames[i]);
            std::string row = "USB: " + usbNames[i];
            if (v.rfind ("SYNTH:", 0) == 0) row += "  -> " + v.substr (6);
            else if (v.rfind ("CTRL", 0) == 0) row += "  (CONTROLLER)";
            else row += "  (NEW)";
            list.add (row, 100 + (int) i);
        }
        if (found.empty() && usbNames.empty()) list.add (detecting ? "LISTENING..." : "NO DEVICE ANSWERED", tt::BigList::kDisabled);
        if (! detecting && found.empty()) list.add ("(not every synth answers: pick it below by hand)", tt::BigList::kDisabled);
        list.open (detecting ? "DETECT: LISTENING" : "DETECT: " + std::to_string (found.size()) + " FOUND", 0);
    }
    // a detected device picked: its remembered guide, or on to choosing one (remembered when picked)
    bool pickFound (AppContext& app, int i, bool shift)
    {
        if (i >= 100 && i - 100 < (int) usbNames.size())
        {   // a USB device: remembered by its name
            const std::string key = "PORT:" + usbNames[(size_t) (i - 100)];
            const auto v = memory (app).get (key);
            if (v.rfind ("SYNTH:", 0) == 0)
            {
                const juce::String rel (v.substr (6));
                const auto& es = guide::Library::instance().list();
                for (size_t k = 0; k < es.size(); ++k) if (es[k].rel == rel) { pendingKey.clear(); return applyGuide (app, (int) k, shift); }
            }
            pendingKey = key;
            showMakers (app, track);
            list.rows.insert (list.rows.begin() + 2, "NOT A SYNTH (CONTROLLER)"); list.tag.insert (list.tag.begin() + 2, kCtrl);
            list.open ("PICK: " + usbNames[(size_t) (i - 100)], 0);
            return false;
        }
        if (i < 0 || i >= (int) found.size()) return false;
        const auto& d = found[(size_t) i];
        const auto v = memory (app).get (d.key());
        if (v.rfind ("SYNTH:", 0) == 0)
        {
            const juce::String rel (v.substr (6));
            const auto& es = guide::Library::instance().list();
            for (size_t k = 0; k < es.size(); ++k)
                if (es[k].rel == rel) { pendingKey.clear(); return applyGuide (app, (int) k, shift); }
        }
        pendingKey = d.key();
        const juce::String mk (devdet::maker (d));
        if (mk.isNotEmpty() && guide::Library::instance().manufacturers().contains (mk)) showMaker (app, mk);
        else showMakers (app, track);
        if (level == 0) { list.rows.insert (list.rows.begin() + 2, "NOT A SYNTH (CONTROLLER)"); list.tag.insert (list.tag.begin() + 2, kCtrl); list.open ("PICK ITS SYNTH", 0); }
        return false;
    }
    bool open() const { return list.m.pop_open != 0 || kb.kind != POP_NONE; }
    bool typing() const { return kb.kind != POP_NONE; }
    void close() { list.m.pop_open = 0; kb.kind = POP_NONE; }
    static int measure (const char* s, int size, int xscale)
    {
        static juce::Typeface::Ptr tf = [] {
            juce::MemoryBlock mb;
            return juce::File (skin_font_path()).loadFileAsData (mb)
                       ? juce::Typeface::createSystemTypefaceFor (mb.getData(), mb.getSize()) : juce::Typeface::Ptr();
        }();
        if (tf == nullptr) return (int) std::strlen (s) * size / 2;
        juce::Font f (juce::FontOptions (tf).withPointHeight ((float) size).withHorizontalScale ((float) xscale / 100.0f).withFeatureDisabled ("kern"));
        return juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, juce::String::fromUTF8 (s)));
    }
    juce::String currentRel (AppContext& app) const { return guide::trackGuide (tracks::track (app, track)); }
    void showMakers (AppContext& app, int t)
    {
        track = t; level = 0;
        auto& lib = guide::Library::instance();
        lib.forget(); lib.scan();
        list.clear();
        list.add ("SEARCH...", kSearch);
        list.add ("NONE", kNone);
        if (pendingKey.empty()) list.add ("DETECT (ASK THE SYNTH)", kDetect);   // [mididetect]
        const auto mans = lib.manufacturers();
        const auto rel = currentRel (app);
        int cur = rel.isEmpty() ? 1 : 0;
        if (mans.isEmpty()) list.add ("NO SYNTH GUIDES (MIDI/GUIDES)", tt::BigList::kDisabled);
        for (int i = 0; i < mans.size(); ++i)
        {
            if (rel.startsWith (mans[i] + "/")) cur = (int) list.rows.size();
            list.add (mans[i].toStdString(), i);
        }
        list.open ("SYNTH", cur);
    }
    void showMaker (AppContext& app, const juce::String& man)
    {
        level = 1; maker = man;
        list.clear();
        const auto rel = currentRel (app);
        int cur = 0;
        const auto& es = guide::Library::instance().list();
        for (size_t i = 0; i < es.size(); ++i)
            if (es[i].manufacturer == man)
            {
                if (es[i].rel == rel) cur = (int) list.rows.size();
                list.add (es[i].device.toStdString(), (int) i);
            }
        list.open (man.toUpperCase().toStdString(), cur);
    }
    void showResults (AppContext& app, const juce::String& q)
    {
        level = 2; query = q;
        list.clear();
        const auto rel = currentRel (app);
        int cur = 0;
        const auto& es = guide::Library::instance().list();
        for (size_t i = 0; i < es.size(); ++i)
            if ((es[i].manufacturer + " " + es[i].device).containsIgnoreCase (q))
            {
                if (es[i].rel == rel) cur = (int) list.rows.size();
                list.add ((es[i].manufacturer + " " + es[i].device).toStdString(), (int) i);
            }
        if (list.rows.empty()) list.add (("NO MATCH FOR \"" + q + "\"").toStdString(), tt::BigList::kDisabled);
        list.open (("SEARCH: " + q).toUpperCase().toStdString(), cur);
    }
    void startSearch (bool caps)
    {
        kb = {}; kb.measure = &SynthPicker::measure;
        kb.kind = POP_NAME; kb.title = kbTitle.c_str(); kb.lines[0] = kbLine.c_str();
        kb.buttons[0] = "CANCEL"; kb.buttons[1] = "OK"; kb.layer = 0; kb.caps = caps ? 1 : 0;
        std::snprintf (kb.text, sizeof kb.text, "%s", query.toRawUTF8()); kb.caret = (int) std::strlen (kb.text);
    }
    // a keyboard touch: true when handled (key, CANCEL, OK)
    bool kbTouch (AppContext& app, int x, int y)
    {
        char key[96];
        if (! popup_hit (&kb, x, y, key, sizeof key)) return true;
        const juce::String k (key);
        if (k == "bt_1_p0001_genbtn") { kb.kind = POP_NONE; return true; }                     // CANCEL
        if (k == "bt_2_p0001_genbtn") { kbOk (app); return true; }                              // OK
        if (k.startsWith ("130/")) { const int c = kbd_key_code (key); if (c != KBD_NONE) kbd_apply (&kb, c, 40); }
        return true;
    }
    void kbOk (AppContext& app)
    {
        const auto q = juce::String::fromUTF8 (kb.text).trim();
        if (q.isEmpty()) return;
        kb.kind = POP_NONE;
        showResults (app, q);
    }
    // row -> action; true = done (a synth or NONE was picked: the popup closes)
    bool pick (AppContext& app, int row, bool shift)
    {
        if (row < 0 || row >= list.m.pop_n) return false;
        const int tg = list.tag[(size_t) row];
        if (tg == kSearch) { startSearch (shift); return false; }
        if (tg == kDetect) { startDetect (app, juce::Time::getMillisecondCounterHiRes() * 0.001); return false; }   // [mididetect]
        if (tg == kCtrl) { if (! pendingKey.empty()) remember (app, pendingKey, "CTRL"); pendingKey.clear(); showFound (app); return false; }
        if (level == 3) return pickFound (app, tg, shift);
        if (tg < 0 && tg != kNone) return false;
        if (level == 0 && tg != kNone) { showMaker (app, guide::Library::instance().manufacturers()[tg]); return false; }
        return applyGuide (app, tg, shift);
    }
    bool applyGuide (AppContext& app, int tg, bool shift)
    {
        auto td = tracks::track (app, track);
        juce::String rel;
        const guide::Guide* g = nullptr;
        if (tg != kNone)
        {
            rel = guide::Library::instance().list()[(size_t) tg].rel;
            g = guide::Library::instance().get (rel);
        }
        const int n = synthpick::apply (td, rel, g, shift);
        miditrack::pushSlots (app.midi, track, td);
        if (! pendingKey.empty() && rel.isNotEmpty()) remember (app, pendingKey, "SYNTH:" + rel.toStdString());   // [mididetect]
        pendingKey.clear();
        logLine ("track " + juce::String (track + 1) + " SYNTH " + (rel.isEmpty() ? juce::String ("NONE") : rel)
                 + (g != nullptr ? ": " + juce::String (n) + " CC slot(s) filled" + (shift ? " (all replaced)" : " (empty ones)") : juce::String()));
        close();
        return true;
    }
    // BACK: one level up; true = the popup closed
    bool back (AppContext& app)
    {
        if (typing()) { kb.kind = POP_NONE; return false; }
        if (level == 1 && ! pendingKey.empty()) { showFound (app); return false; }      // [mididetect] back to the found list
        if (level == 3) { detecting = false; pendingKey.clear(); devdet::inbox().take (true); showMakers (app, track); return false; }
        if (level != 0) { showMakers (app, track); return false; }
        close(); return true;
    }
    void walk (emit_fn e, void* c) { list.walk (e, c); if (kb.kind != POP_NONE) popup_walk (&kb, e, c); }
};

class TrackPopPage final : public Page
{
public:
    using Page::Page;
    const char* title() const override { return "TRACK MENU > popup"; }
    // [push2flow] the Push list browser: TRACK TYPE, SELECT CH, AS-1 BANK / PROGRAM, SELECT PLUGIN, SYNTH, NOTES TO
    // (choose / cancel = this page's own selector push / BACK; the number boxes and the TRACK TYPE confirm are not lists)
    tt::BigList* bigList()
    {
        if (req.mode == tracks::PopRequest::PluginSelect) return plug.open() ? &plug.list : nullptr;
        if (req.mode == tracks::PopRequest::SynthSelect) return synth.typing() || ! synth.list.m.pop_open ? nullptr : &synth.list;
        if (req.mode == tracks::PopRequest::NotesTo) return notesTo.list.m.pop_open ? &notesTo.list : nullptr;
        return nullptr;
    }
    bool popList() const { return pop.kind == POP_NONE && isList() && list.m.pop_open; }
    // the TRACK TYPE confirm (CANCEL / OK, touch only on the SP-16) as a two-row Push list: Push can answer it
    bool confirmShown() const { return pop.kind == POP_CONFIRM; }
    int confirmRow = 0;
    bool pushList (PushList& l) override
    {
        if (confirmShown()) { l.title = "PARAMETERS WILL BE LOST"; l.n = 2; l.cursor = confirmRow; return true; }
        if (auto* b = bigList()) return pushlist::fromPop (b->m, l);
        return popList() && pushlist::fromPop (list.m, l);
    }
    void pushListRow (int i, char* out, int n, bool& ok) override
    {
        if (confirmShown()) { ok = i == 0 || i == 1; std::snprintf (out, (size_t) n, "%s", i == 0 ? "CANCEL" : i == 1 ? "OK" : ""); return; }
        if (auto* b = bigList()) pushlist::popRow (b->m, i, out, n, ok); else pushlist::popRow (list.m, i, out, n, ok);
    }
    void pushListChoose() override
    {
        if (confirmShown()) { const int r = confirmRow; confirmRow = 0; if (r == 1) confirmOk(); else confirmCancel(); return; }
        Page::pushListChoose();
    }
    void pushListCancel() override { if (confirmShown()) { confirmRow = 0; confirmCancel(); return; } if (programPop()) { pcCancel(); return; } Page::pushListCancel(); }   // [pcscroll] Cancel = back to the old program
    void pushListMove (int i) override
    {
        if (confirmShown()) { confirmRow = juce::jlimit (0, 1, i); return; }
        if (auto* b = bigList()) { b->m.pop_cursor = juce::jlimit (0, juce::jmax (0, b->m.pop_n - 1), i); b->scroll(); }
        else if (popList()) { list.m.pop_cursor = juce::jlimit (0, juce::jmax (0, list.m.pop_n - 1), i); list.scroll(); if (programPop()) pcMove (list.m.pop_cursor); }   // [pcscroll]
        repaintAll();
    }

    void leave() override { pcFlush(); }                                  // [pcscroll] a waiting program goes out
    void enter() override
    {
        pc.reset(); pcTrack = app.model.selected;                          // [pcscroll]
        req = tracks::popRequest();
        {   // [pcscroll] the program stored now (CANCEL goes back to it); -1 = none stored
            const auto o0 = tracks::track (app, pcTrack).getChildWithName ("MidiTrackData").getChildWithName ("MidiOtherData");
            pcOrig = o0.hasProperty ("programchange") ? (int) o0.getProperty ("programchange") : -1;
            pcHadNode = o0.isValid();
        }
        withDock = tt::midiDockArmed && req.mode == tracks::PopRequest::TrackType;   // [tidy2]
        as1 = false;
        pop = {};
        tracks::refreshTrackMenu (app);
        auto td = tt::selTrack (app);
        list.items.clear();
        plug.close();
        synth.close();
        if (req.mode == tracks::PopRequest::PluginSelect) { plug.show (app, app.model.selected, false); return; }   // [plugintype]
        if (req.mode == tracks::PopRequest::SynthSelect) { synth.showMakers (app, app.model.selected); return; }   // [synthpick]
        if (req.mode == tracks::PopRequest::NotesTo) { notesTo.show (app, app.model.selected); return; }   // [multitrack]
        if (req.mode == tracks::PopRequest::TrackType)
        {
            // [package] PLUGIN tracks hidden: the list ends at TORAIZ AS-1 (PLUGIN is last, rows stay types); a track
            // that already is PLUGIN keeps its row so the list can show it
            // [instruments] rows -> types (typeRows): INSTRUMENT always, after PLUGIN
            const bool plugRow = feat::on (feat::PluginTracks) || ttype::of (td) == ttype::Plugin;
            typeRows.clear();
            for (int i = 0; i < ttype::kCount; ++i) if (i != ttype::Plugin || plugRow) { typeRows.push_back (i); list.items.add (ttype::listName (i)); }
            list.open ("TRACK TYPE", rowOfType (ttype::of (td)));
        }
        else if (req.mode == tracks::PopRequest::SelectCh)
        {
            for (int i = 1; i <= 16; ++i) list.items.add ("CH." + juce::String (i));
            const auto r = plugnotes::routeOf (app, app.model.selected);      // [multitrack] a part: the plug-in's channel
            list.open ("SELECT CH", r.valid() ? r.ch : juce::jmax (0, app.tm.midi_ch - 1));
        }
        else if ((as1 = app.tm.kind == 3))   // [miditracks] stock AS-1: list popups (s_as1_bank / s_as1_prog, 2026-11-26)
        {
            const int bank = juce::jlimit (0, 9, app.tm.bank_msb);
            if (req.mode == tracks::PopRequest::Bank)
            {
                for (int i = 0; i < 10; ++i) list.items.add (as1presets::bankName (i));
                list.open ("BANK SELECT", bank);
            }
            else
            {
                for (int i = 0; i < 99; ++i)
                {
                    juce::String r = juce::String (as1presets::bankName (bank)) + " P" + juce::String (i + 1).paddedLeft ('0', 2);
                    if (const char* nm = as1presets::name (bank, i); nm[0] != 0) r << " " << nm;
                    list.items.add (r);
                }
                list.open ("PROGRAM CHANGE", juce::jlimit (0, 98, app.tm.program));
            }
        }
        else
        {
            num = {}; numV[0] = app.tm.bank_msb; numV[1] = app.tm.bank_lsb;
            if (req.mode == tracks::PopRequest::Program) numV[0] = app.tm.program;
            num.title = req.mode == tracks::PopRequest::Bank ? "BANK SELECT" : "PROGRAM CHANGE";
            num.nbox = req.mode == tracks::PopRequest::Bank ? 2 : 1;
            num.label[0] = num.nbox == 2 ? "MSB" : nullptr; num.label[1] = "LSB";
            showNum();
        }
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            trackmenu_walk (&app.tm, e, c);
            if (withDock && ! sp16_offscreen && app.tm.kind >= 2 && tt::midiDock) tt::midiDock (e, c);   // [tidy2]
            if (req.mode == tracks::PopRequest::PluginSelect) { plug.walk (e, c); return; }   // [plugintype]
            if (req.mode == tracks::PopRequest::SynthSelect) { synth.walk (e, c); return; }   // [synthpick]
            if (req.mode == tracks::PopRequest::NotesTo) { notesTo.walk (e, c); return; }   // [multitrack]
            if (pop.kind != POP_NONE) popup_walk (&pop, e, c);
            else if (isList()) list.walk (e, c); else numpop_walk (&num, e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (req.mode == tracks::PopRequest::SynthSelect)                   // [synthpick]
        {
            if (synth.typing() && kbd_shift (&synth.kb, n, down ? 1 : 0)) { repaintAll(); return true; }   // SHIFT = capitals (stock keyboard)
            if (! down) return false;
            if (! std::strcmp (n, "selector")) { if (synth.typing()) synth.kbOk (app); else if (synth.pick (app, synth.list.m.pop_cursor, app.held ("shift"))) { close(); return true; } repaintAll(); return true; }
            if (! std::strcmp (n, "back")) { if (synth.back (app)) close(); else repaintAll(); return true; }
            return false;
        }
        if (! down) return false;
        if (req.mode == tracks::PopRequest::NotesTo)                       // [multitrack]
        {
            if (! std::strcmp (n, "selector")) { if (notesTo.pick (app, notesTo.list.m.pop_cursor)) { tracks::refreshTrackMenu (app); close(); } return true; }
            if (! std::strcmp (n, "back")) { close(); return true; }
            return false;
        }
        if (req.mode == tracks::PopRequest::PluginSelect)                  // [plugintype]
        {
            if (! std::strcmp (n, "selector")) { if (plug.pick (app, plug.list.m.pop_cursor)) close(); return true; }
            if (! std::strcmp (n, "back")) { close(); return true; }
            return false;
        }
        if (pop.kind != POP_NONE)        // stock confirms take OK by touch only; BACK = CANCEL
        {
            if (! std::strcmp (n, "back")) confirmCancel();
            return ! std::strcmp (n, "back") || ! std::strcmp (n, "selector");
        }
        if (! std::strcmp (n, "selector")) { if (isList()) pick (list.m.pop_cursor); else ok(); return true; }
        if (! std::strcmp (n, "back")) { close(); return true; }
        return false;
    }
    void encoders (const panel_state_t& ps) override
    {
        const int d = ps.enc_delta[6];
        if (d != 0 && req.mode == tracks::PopRequest::PluginSelect) { plug.list.turn (d); repaintAll(); return; }   // [plugintype]
        if (req.mode == tracks::PopRequest::NotesTo) { if (d != 0) { notesTo.list.turn (d); repaintAll(); } return; }   // [multitrack]
        if (req.mode == tracks::PopRequest::SynthSelect) { if (d != 0 && ! synth.typing()) { synth.list.turn (d); repaintAll(); } return; }   // [synthpick]
        if (d == 0 || pop.kind != POP_NONE) return;
        if (isList()) { list.turn (d); if (programPop()) pcMove (list.m.pop_cursor); repaintAll(); return; }   // [pcscroll]
        numV[num.focus] = juce::jlimit (0, 127, numV[num.focus] + d);
        if (programPop()) pcMove (numV[0]);                                // [pcscroll]
        showNum();
    }
    bool touch (int x, int y) override
    {
        if (req.mode == tracks::PopRequest::SynthSelect)                   // [synthpick]
        {
            if (synth.typing()) { synth.kbTouch (app, x, y); repaintAll(); return true; }
            const int r = synth.list.rowAt (x, y);
            if (r >= 0) { if (synth.pick (app, r, app.held ("shift"))) { close(); return true; } }
            else if (r == -2) { close(); return true; }
            repaintAll();
            return true;
        }
        if (req.mode == tracks::PopRequest::NotesTo)                       // [multitrack]
        {
            const int r = notesTo.list.rowAt (x, y);
            if (r >= 0) { if (notesTo.pick (app, r)) { tracks::refreshTrackMenu (app); close(); } }
            else if (r == -2) close();
            return true;
        }
        if (req.mode == tracks::PopRequest::PluginSelect)                  // [plugintype]
        {
            const int r = plug.list.rowAt (x, y);
            if (r >= 0) { if (plug.pick (app, r)) close(); }
            else if (r == -2) close();
            return true;
        }
        if (pop.kind != POP_NONE)
        {
            char key[96];
            if (popup_hit (&pop, x, y, key, sizeof key))   // [integrate] sized popup (tidy/sys)
            {
                if (! std::strcmp (key, "bt_1_p0001_genbtn")) confirmCancel();
                else if (! std::strcmp (key, "bt_2_p0001_genbtn")) confirmOk();
            }
            return true;
        }
        if (isList())
        {
            const int r = list.rowAt (x, y);
            if (r >= 0) pick (r); else if (r == -2) close();
            return true;
        }
        const int h = numpop_hit (&num, x, y);
        if (h == 10 && programPop()) pcCancel();                           // [pcscroll] CANCEL: back to the old program
        else if (h == 10 || h == -2) close();
        else if (h == 11) ok();
        else if (h == 0 || h == 1) { num.focus = h; repaintAll(); }
        return true;
    }
    void listScroll (int dy) override
    {
        if (req.mode == tracks::PopRequest::PluginSelect && dragRows (listAcc, dy, plug.list.m.pop_top, plug.list.m.pop_n, 14)) repaintAll();   // [plugintype]
        if (req.mode == tracks::PopRequest::NotesTo && dragRows (listAcc, dy, notesTo.list.m.pop_top, notesTo.list.m.pop_n, 14)) repaintAll();   // [multitrack]
        if (req.mode == tracks::PopRequest::SynthSelect && ! synth.typing() && dragRows (listAcc, dy, synth.list.m.pop_top, synth.list.m.pop_n, 14)) repaintAll();   // [synthpick]
        if (pop.kind == POP_NONE && isList() && dragRows (listAcc, dy, list.m.pop_top, list.m.pop_n, 14)) repaintAll();   // [bugfix] TRACK TYPE, SELECT CH, AS-1 PROGRAM
    }
    void tick() override
    {
        if (req.mode == tracks::PopRequest::PluginSelect && plug.rescanned (app)) repaintAll();   // [plugintype] a scan came back
        if (req.mode == tracks::PopRequest::SynthSelect && synth.tickDetect (app, app.nowSec())) repaintAll();   // [mididetect]
        if (programPop() && pc.due (app.nowSec())) pcSend();              // [pcscroll] the newest scrolled program
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (req.mode == tracks::PopRequest::PluginSelect || req.mode == tracks::PopRequest::NotesTo) return TouchTarget::list();   // [plugintype] [multitrack]
        if (req.mode == tracks::PopRequest::SynthSelect && ! synth.typing()) return TouchTarget::list();   // [synthpick]
        if (pop.kind != POP_NONE)
        {
            char key[96];
            return popup_hit (&pop, x, y, key, sizeof key) ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] })
                                                                  : TouchTarget {};
        }
        if (isList()) return TouchTarget::list();
        const int h = numpop_hit (&num, x, y);
        return h >= 10 ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }) : TouchTarget {};
    }

private:
    bool withDock = false;                                                 // [tidy2]
    tt::PluginPicker plug;                                                 // [plugintype] SELECT PLUGIN over the hub
    SynthPicker synth;                                                     // [synthpick] SYNTH over the MIDI hub
    tt::NotesToPicker notesTo;                                             // [multitrack] NOTES TO over the MIDI hub
    int listAcc = 0;
    tracks::PopRequest req;
    tt::ListPop list;
    numpop_model_t num {};
    int numV[2] {};
    bool as1 = false;
    char buf[2][8] {};
    popup_t pop {};                               // [miditracks] the TRACK TYPE confirm
    ttype::Type pending = ttype::Sample;
    std::vector<int> typeRows;                                             // [instruments] TRACK TYPE row -> type
    int rowOfType (int ty) const { for (size_t i = 0; i < typeRows.size(); ++i) if (typeRows[i] == ty) return (int) i; return 0; }

    // [miditracks] stock (emulator 2026-11-26, private/ref/stock_pages/mt_tt_*.png): a MIDI / TORAIZ AS-1 track whose
    // steps hold MIDI-only locks (anything but NOTE / VELOCITY) asks before it becomes SAMPLE / THRU ("TRACK TYPE /
    // those locks (NOTE / VELOCITY stay, as on stock). Patterns looked at: every pattern of the scene (stock: UNVERIFIED).
    bool locksLost (ttype::Type nt)
    {
        const auto cur = ttype::of (tt::selTrack (app));
        return nt != cur && ttype::isMidiFamily (cur) && ! ttype::isMidiFamily (nt)
            && app.seq != nullptr && app.seq->trackLocks (app.model.selected, false) > 0;
    }
    // [multitrack] a NOTES TO track that becomes another type (AS-1 included) loses its route: asked too
    bool routeLost (ttype::Type nt) { return nt != ttype::Midi && plugnotes::routeOf (app, app.model.selected).valid(); }
    bool needsConfirm (ttype::Type nt) { return locksLost (nt) || routeLost (nt); }
    void confirmOpen (ttype::Type nt)
    {
        pending = nt; confirmRow = 0;                                   // [push2flow] Push's cursor starts on CANCEL
        pop = {}; pop.kind = POP_CONFIRM; pop.title = "TRACK TYPE";
        pop.lines[0] = "Parameters will be lost."; pop.lines[1] = "Are you sure you want to change?";
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "OK"; pop.focus = -1;
        logLine (juce::String ("TRACK TYPE confirm (") + (routeLost (nt) ? "NOTES TO route" : "MIDI locks") + ")");
        repaintAll();
    }
    void confirmCancel()
    {
        pop = {};
        list.open ("TRACK TYPE", rowOfType (ttype::of (tt::selTrack (app))));
        repaintAll();
    }
    void confirmOk()
    {
        pop = {};
        if (app.seq != nullptr && locksLost (pending)) app.seq->trackLocks (app.model.selected, true);
        tracks::setTrackType (app, pending);
        tracks::refreshTrackMenu (app);
        close();
    }

    bool isList() const { return req.mode == tracks::PopRequest::TrackType || req.mode == tracks::PopRequest::SelectCh || as1; }
    void close() { pcFlush(); app.go (req.back); }
    // ---- [pcscroll] PROGRAM CHANGE on every step (midi/PcScroll.h)
    pcscroll::Throttle pc;
    int pcTrack = 0;                                                       // the track the popup opened on
    bool programPop() const { return req.mode == tracks::PopRequest::Program; }
    juce::ValueTree pcOther() { return tracks::track (app, pcTrack).getOrCreateChildWithName ("MidiTrackData", nullptr).getOrCreateChildWithName ("MidiOtherData", nullptr); }
    void pcMove (int v)
    {
        auto o = pcOther();
        if ((int) o.getProperty ("programchange", -1) != v) { o.setProperty ("programchange", v, nullptr); tracks::refreshTrackMenu (app); }
        if (pc.move (app.nowSec(), v)) pcSend();
    }
    void pcSend()
    {
        miditrack::sendBankProgram (app.midi, pcTrack, tracks::track (app, pcTrack));
        logLine ("PROGRAM CHANGE " + juce::String (pc.sent) + " sent while scrolling (track " + juce::String (pcTrack + 1) + ")");
    }
    void pcFlush() { if (programPop() && pc.flush (app.nowSec())) pcSend(); }
    int pcOrig = -1;                                                       // the program stored at the open (-1 none)
    bool pcHadNode = true;                                                 // MidiOtherData was there at the open
    void pcCancel()
    {
        auto o = pcOther();
        const bool sentOther = pc.sent >= 0 && pc.sent != pcOrig;            // scrolling sent a different program
        pc.reset();                                                          // a waiting send is dropped
        if (pcOrig < 0)
        {
            o.removeProperty ("programchange", nullptr);                     // unset again; nothing known to send
            if (! pcHadNode && o.getNumProperties() == 0 && o.getNumChildren() == 0) o.getParent().removeChild (o, nullptr);
            logLine ("PROGRAM CHANGE cancelled: no program was stored, none sent (track " + juce::String (pcTrack + 1) + ")");
        }
        else
        {
            o.setProperty ("programchange", pcOrig, nullptr);
            if (sentOther) { pc.sent = pc.want = pcOrig; pcSend(); }
            logLine ("PROGRAM CHANGE cancelled: back to " + juce::String (pcOrig) + (sentOther ? " (sent again)" : ""));
        }
        tracks::refreshTrackMenu (app);
        app.go (req.back);                                                   // (close() would flush: nothing waits now)
    }
    // OK / a row picked: the program is stored; it goes out unless the scroll already sent it (no second patch load).
    // Not scrolled at all: sent as stock's OK does (a way to send the program again).
    void pcCommit (int v)
    {
        pcMove (v);                                                         // stores; sends now if nothing went out yet
        if (pc.flush (app.nowSec())) pcSend();                              // a waiting one: now
    }
    void showNum()
    {
        for (int i = 0; i < 2; ++i)
        {
            std::snprintf (num.value[i], sizeof num.value[i], "%03d", numV[i]);
        }
        repaintAll();
    }
    void pick (int row)
    {
        const int t = app.model.selected;
        if (req.mode == tracks::PopRequest::TrackType)
        {
            const auto nt = (ttype::Type) (row >= 0 && row < (int) typeRows.size() ? typeRows[(size_t) row] : 0);   // [instruments]
            if (needsConfirm (nt)) { confirmOpen (nt); return; }
            tracks::setTrackType (app, nt);
            if (ttype::isPluginLike (nt))                                   // [plugintrack] then SELECT PLUGIN ([instruments] engines first)
            {                                                               // [plugintype] over the PLUGIN hub
                req = { tracks::PopRequest::PluginSelect, PageId::TrackMenu };
                tracks::refreshTrackMenu (app);
                plug.show (app, t, false);
                repaintAll();
                return;
            }
        }
        else if (as1 && programPop())                    // [pcscroll] AS-1 PROGRAM CHANGE row picked
        {
            pcCommit (row);
            logLine ("PROGRAM CHANGE " + list.items[row]);
        }
        else if (as1)                                    // [miditracks] AS-1 bank = banksellsb, program = programchange
        {
            auto td = tt::selTrack (app);
            auto o = td.getOrCreateChildWithName ("MidiTrackData", nullptr).getOrCreateChildWithName ("MidiOtherData", nullptr);
            o.setProperty (req.mode == tracks::PopRequest::Bank ? "banksellsb" : "programchange", row, nullptr);
            miditrack::sendBankProgram (app.midi, t, td);
            logLine (juce::String (req.mode == tracks::PopRequest::Bank ? "BANK SELECT " : "PROGRAM CHANGE ") + list.items[row]);
        }
        else if (const auto r = plugnotes::routeOf (app, t); r.valid())   // [multitrack] a part: the plug-in's channel (the
        {                                                                  // stock MIDI OUT channel stays as it is)
            plugnotes::setRoute (app, t, { r.track, row });
            tracks::refreshTile (app, t);
            logLine ("track " + juce::String (t + 1) + " SELECT CH " + juce::String (row + 1) + " (NOTES TO T" + juce::String (r.track + 1) + ")");
        }
        else
        {
            tt::setOutChannel (app, t, row);
            tracks::refreshTile (app, t);
            logLine ("track " + juce::String (t + 1) + " SELECT CH " + juce::String (row + 1));
        }
        tracks::refreshTrackMenu (app);
        close();
    }
    void ok()
    {
        auto td = tt::selTrack (app);
        auto o = td.getOrCreateChildWithName ("MidiTrackData", nullptr).getOrCreateChildWithName ("MidiOtherData", nullptr);
        if (req.mode == tracks::PopRequest::Bank) { o.setProperty ("bankselmsb", numV[0], nullptr); o.setProperty ("banksellsb", numV[1], nullptr); }
        if (programPop()) pcCommit (numV[0]);                              // [pcscroll] not sent twice
        else miditrack::sendBankProgram (app.midi, app.model.selected, td);
        logLine (juce::String (num.title) + " " + juce::String (num.value[0]) + (num.nbox == 2 ? " " + juce::String (num.value[1]) : juce::String()));
        tracks::refreshTrackMenu (app);
        close();
    }
};

// ---- MIDI NOTE / CC1 / CC2: the hub with the page's dock (page 0 NOTE, 1 CC1, 2 CC2), or the CC full page ------------
class MidiPage final : public Page
{
public:
    MidiPage (AppContext& c, int pg, bool fullPage) : Page (c), page (pg), full (fullPage) {}
    const char* title() const override
    {
        static const char* dock[5] = { "TRACK MENU > NOTE", "TRACK MENU > CC1", "TRACK MENU > CC2", "TRACK MENU > CC3", "TRACK MENU > CC4" };
        return full ? (page == 0 ? "MIDI NOTE full page" : "MIDI CC full page") : dock[page];
    }
    bool popupOpen() const override { return list.m.pop_open != 0; }                 // [integrate] KEY item off under the list

    void enter() override
    {
        if (app.tm.home == nullptr) trackmenu_model_default (&app.tm, &app.model);
        tracks::refreshTrackMenu (app);
        app.tm.focus = page == 0 ? TM_PLAYBACK : trackmenu_cc_focus (page);      // [ccrows] CC1..CC4: that page's row framed
        lastTrack = app.model.selected;
        list.m.pop_open = 0;
        kbInit = false;                                   // [tidy2] the keyboard window follows NOTE on every entry (stock S12)
        if (! sp16_offscreen) tt::midiDock = [this] (emit_fn e, void* c) { walkDock (e, c); };      // [tidy2]
        if (app.tm.kind < 2) { app.go (PageId::TrackMenu); return; }
        fillView();
    }
    void treeEdited() override { tracks::refreshTrackMenu (app); if (app.tm.kind >= 2) fillView(); repaintAll(); }   // [pushpage]

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            if (full && page == 0) { kb.cc = cc; midikbd_walk (&kb, e, c); }       // [tidy2]
            else if (full) midicc_walk (&cc, e, c);
            else trackmenu_walk_frame (&app.tm, e, c);
            walkDock (e, c);
            if (list.m.pop_open) list.walk (e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (list.m.pop_open)
        {
            if (! std::strcmp (n, "selector")) { pickCc (list.m.pop_cursor); return true; }
            if (! std::strcmp (n, "back")) { listBack(); return true; }
            return false;
        }
        if (! std::strcmp (n, "back")) { app.go (full ? backId() : PageId::TrackMenu); return true; }
        return false;
    }

    void focusMoved (int id) override { tracks::hubFocusMoved (app, id); }
    // a dock: the plain selector walks the tiles; SHIFT + selector stays our CC1..CC4 step (below)
    bool focusList (focus::List& l) override { if (full || list.m.pop_open || ! tracks::hubFocusList (app, l)) return false; l.shiftWalks = false; return true; }

    void encoders (const panel_state_t& ps) override
    {
        if (list.m.pop_open) { if (const int d = ps.enc_delta[6]) { list.turn (d); repaintAll(); } return; }
        // [midicc34] the selector steps through the CC pages CC1 -> CC2 -> CC3 -> CC4 (no wrap): on a full page the plain
        if (const int d = ps.enc_delta[6]; d != 0 && page >= 1 && (full || app.held ("shift")))
        {
            const int to = juce::jlimit (1, 4, page + (d > 0 ? 1 : -1));
            if (to != page) { app.go (pageIdOf (to, full)); return; }
        }
        for (int k = 0; k < 6; ++k) if (const int d = ps.enc_delta[k]) turnKnob (k, d);
    }
    static PageId pageIdOf (int pg, bool fullPage)                         // [midicc34]
    {
        static const PageId dock[5] = { PageId::TmMidiNote, PageId::TmMidiCc1, PageId::TmMidiCc2, PageId::TmMidiCc3, PageId::TmMidiCc4 };
        static const PageId fp[5] = { PageId::MidiNoteFull, PageId::MidiCcFull1, PageId::MidiCcFull2, PageId::MidiCcFull3, PageId::MidiCcFull4 };
        return fullPage ? fp[pg] : dock[pg];
    }

    bool touch (int x, int y) override
    {
        if (list.m.pop_open)
        {
            const int r = list.rowAt (x, y);
            if (r >= 0) pickCc (r); else if (r == -2) listBack();
            return true;
        }
        if (full && page == 0)
        {
            barDrag = false;
            if (midicc_hit_back (x, y)) { app.go (backId()); return true; }
            if (midikbd_in_bar (x, y))                // on the frame: drag keeps the finger's offset; else jump there
            {
                const int cx = midikbd_frame_cx (kb.low);
                barOff = std::abs (x - cx) <= 70 ? x - cx : 0;
                barDrag = true;
                return touchDrag (x, y);
            }
            if (const int n = midikbd_hit_key (&kb, x, y); n >= 0) setNote (n);
            return y < 391;
        }
        if (full)
        {
            if (midicc_hit_back (x, y)) { app.go (backId()); return true; }
            if (const int a = midicc_hit_active (x, y); a >= 0) { toggleActive (a); return true; }
            if (const int p = midicc_hit_param (x, y); p >= 0 && miditrack::hasCcNo (page, p)) { openCcList (p); return true; }
            return false;
        }
        const int f = trackmenu_hit (&app.tm, x, y);
        const int own = page == 0 ? TM_PLAYBACK : trackmenu_cc_focus (page);
        // [ccrows] a tap on this page's own (framed) row / tile = the second tap: its full page (CC3 / CC4: ours)
        if (f == own && ! app.tm.bypass_mode) { app.go (pageIdOf (page, true)); return true; }
        tt::midiDockArmed = true;                                        // [tidy2] a popup opened now shows this dock
        const bool r = y < 391 && tracks::trackMenuTouch (app, x, y, PageId::TrackMenu);
        tt::midiDockArmed = false;
        return r;
    }
    bool touchDrag (int x, int y) override
    {
        if (! barDrag) return false;
        const int l = midikbd_low_at (x - barOff);
        if (l != kb.low) { kb.low = l; repaintAll(); }
        return true;
    }
    void touchUp() override { barDrag = false; }
    void listScroll (int dy) override { if (list.m.pop_open && dragRows (listAcc, dy, list.m.pop_top, list.m.pop_n, 14)) repaintAll(); }   // [bugfix] MIDI CC / INSTRUMENT lists
    TouchTarget touchTarget (int x, int y) override
    {
        if (list.m.pop_open) return TouchTarget::list();
        if (full && page == 0)
            return midicc_hit_back (x, y) ? TouchTarget::button ({ 18, 36, 71, 50 }) : TouchTarget {};
        if (full)
            return buttonIf ([&] (juce::Rectangle<int>& r, float&, juce::Rectangle<int>&)
                             { if (midicc_hit_back (x, y) || midicc_hit_active (x, y) >= 0 || midicc_hit_param (x, y) >= 0)
                               { r = { sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }; return true; } return false; });
        return buttonIf ([&] (juce::Rectangle<int>& r, float& a, juce::Rectangle<int>& h) { return tracks::trackMenuButton (app, x, y, r, a, h); });
    }

    void tick() override
    {
        if (app.model.selected != lastTrack) { lastTrack = app.model.selected; enter(); repaintAll(); }
        else if (lockStep() != lastHeld) { lastHeld = lockStep(); fillView(); }   // [midiguides] lock display ([integrate] NOTE too)
        if (md.update (app)) { fillView(); repaint ({ 0, 391, SCREEN_W, 89 }); }  // [motionrec]
    }
    motionui::Dock md;                                                          // [motionrec]
    bool motionCell (int cell, int& t, int& d) const override { t = md.t; d = cell >= 0 && cell < 6 ? md.dest[cell] : 0; return d != 0; }

private:
    int page; bool full;
    void walkDock (emit_fn e, void* c)
    {
        const char* lb[6]; for (int i = 0; i < 6; ++i) lb[i] = labels[i].toRawUTF8();
        static const char* heads[3] = { "p0524_headnote", "p0525_headcc1", "p0526_headcc2" };
        midi_walk_dock (lb, red, knob, page <= 2 ? heads[page] : nullptr, e, c);
        if (page >= 3) midi_walk_cc_tab (page, e, c);                          // [midicc34] code-drawn tab
        md.walk (e, c);                                                         // [motionrec]
    }
    int lastTrack = -1;
    juce::String labels[6];
    int red[6] {};
    knob_view_t knob[6] {};
    midicc_model_t cc {};
    tt::BigList list;                                 // [midiguides] CC list / INSTRUMENT lists (any length)
    int listParam = -1;
    int listMode = 0;                                 // [midiguides] 0 MIDI CC, 1 INSTRUMENT (manufacturers), 2 devices
    juce::String listMan;
    int lastHeld = -1;
    midikbd_model_t kb {};                            // [tidy2] the keyboard page (window low note kept per session)
    int barOff = 0;                                   // dragging the range bar: finger offset from the frame centre
    bool barDrag = false, kbInit = false;
    int kbRoot = -1;                                  // [unitfix3] rootNote the window was placed for
    PageId backId() const { return pageIdOf (page, false); }                                   // [midicc34]
    void setNote (int n)
    {
        if (const int hs = lockStep(); hs >= 0)
        {
            app.seq->setNoteParam (app.model.selected, hs, kNoteLockId[0], n);
            app.seq->stepKnobTurned();
        }
        else
        {
            auto t = td();
            t.getOrCreateChildWithName ("MidiTrackData", nullptr).getOrCreateChildWithName ("MidiNoteData", nullptr).setProperty ("note1", n, nullptr);
            miditrack::pushNote (app.midi, app.model.selected, t);
        }
        fillView();
    }

    juce::ValueTree td() { return tt::selTrack (app); }
    bool as1() { return ttype::of (td()) == ttype::As1; }
    // [integrate] NOTE dock knob -> step lock id (stock 0x80 NOTE, 0x84 VELOCITY, 0x86 LENGTH, 0x81..0x83 NOTE2..4)
    static constexpr int kNoteLockId[6] = { 0, 4, 6, 1, 2, 3 };

    void fillView()
    {
        auto t = td();
        const bool a = as1();
        for (auto& k : knob) k = {};
        if (page == 0)
        {
            auto n = miditrack::note (t);
            // [miditracks] stock (emulator 2026-11-26): every NOTE label is red (red = the parameter takes step locks, as
            // VOLUME / PAN / PITCH on HOME); a TORAIZ AS-1 track (mono) shows NOTE VELOCITY LENGTH only
            static const char* l[6] = { "NOTE", "VELOCITY", "LENGTH", "NOTE2", "NOTE3", "NOTE4" };
            for (int i = 0; i < 6; ++i) { labels[i] = a && i >= 3 ? "" : l[i]; red[i] = 1; }
            const int hs = lockStep();
            auto val = [&] (int k, const char* prop, int dflt)
            {
                if (hs >= 0)
                    if (const int32_t l = app.seq->noteParam (app.model.selected, hs, kNoteLockId[k]); l != seq::kNoLock) { red[k] = 2; return (int) l; }
                return (int) n.getProperty (prop, dflt);
            };
            const int vel = val (1, "velocity", 100);
            kb.note = val (0, "note1", 60);
            // [unitfix3] the keyboard follows the track's SET SCALE root (ScaleSettingMidi rootNote, which MASTER KEY also
            // moves): the root keys are marked and the window starts on the root (the white key at / below it) one
            // octave under the NOTE's root, so NOTE sits in the 2nd octave as stock's C-start window did (stock: C#5 ->
            // C4..B5; with root D: D4..). A root change re-places the window. Stock has no root on this page (ours).
            const int root = (int) t.getChildWithName ("ScaleSettingMidi").getProperty ("rootNote", 60);
            kb.root1 = ((root % 12) + 12) % 12 + 1;
            if (! kbInit || root != kbRoot)
            {
                kbInit = true; kbRoot = root;
                kb.low = midikbd_root_low (kb.note, kb.root1 - 1);
            }
            for (int i = 0; i < 3; ++i)               // NOTE2..4 keys (stock S12: half-lit), held-step locks first
            {
                const int iv = a ? 0 : val (3 + i, ("note" + juce::String (i + 2)).toRawUTF8(), 0);
                kb.chord[i] = iv != 0 ? kb.note + iv : -1;
            }
            setV (0, miditrack::noteName (kb.note));
            setV (1, juce::String (vel));
            knob[1].gauge = 1; knob[1].pos = (float) vel / 127.0f;
            setV (2, miditrack::lengthText (val (2, "length", 4)));
            if (! a) for (int i = 0; i < 3; ++i) setV (3 + i, miditrack::offsetText (val (3 + i, ("note" + juce::String (i + 2)).toRawUTF8(), 0)));
            if (a) for (int i = 3; i < 6; ++i) red[i] = 1;
        }
        else
        {
            auto c = miditrack::cc (t, page);
            const int hs = lockStep();
            for (int k = 0; k < 6; ++k)
            {
                red[k] = 1;
                int v = (int) c.getProperty (miditrack::valueProp (page, k), 0);
                if (hs >= 0)                                  // [midiguides] a held step shows its lock
                {
                    const int32_t l = lockOf (hs, k);                                    // [midicc34] CC3 / CC4: lanes
                    v = l != seq::kNoLock ? (int) l : MidiHub::value (t, page, k);
                    if (l != seq::kNoLock) red[k] = 2;               // [integrate] boxed, as the NOTE dock / HOME
                    if (l != seq::kNoLock && MidiHub::bound (t, page, k))          // hi-res locks: stock units 0..127
                        if (const auto b = MidiHub::binding (t, page, k); b.hires()) v = midi::lockToWire ((int) l, b.lo, b.hi);
                }
                labels[k] = ccrows::label (t, page, k);                            // [ccrows] shared with the hub rows
                if (! miditrack::hasCcNo (page, k)) { setV (k, juce::String (v)); continue; }
                if (MidiHub::bound (t, page, k))              // [midiguides] the guide's name, value names, centre
                {
                    const auto b = MidiHub::binding (t, page, k);
                    if (hs < 0) v = MidiHub::value (t, page, k);
                    const guide::Param* gp = guideParam (t, k);
                    char vb[16]; guide::copyUtf8 (vb, sizeof vb, guide::valueText (b, gp != nullptr ? &gp->usage : nullptr, v));
                    setV (k, juce::String::fromUTF8 (vb));
                    knob[k].gauge = b.centered ? 2 : 1;
                    knob[k].pos = (float) (v - b.lo) / (float) juce::jmax (1, b.hi - b.lo);
                    continue;
                }
                const int no = miditrack::ccNo (t, page, k);                       // [midicc34] CC3 / CC4 defaults
                setV (k, a ? miditrack::as1Value (no, v).toUpperCase() : juce::String (v));   // [uipolish] values in CAPS ("OFF", "HALF")
            }
            md.t = app.model.selected;                                           // [motionrec] marks + the lane's value
            for (int k = 0; k < 6; ++k)
            {
                md.dest[k] = mod::midiSlotDest (MidiHub::slotIndex (page, k));
                knob[k].vcolor = 0;
                if (hs >= 0 || ! md.has[k]) continue;
                const bool bend = page == 1 && k == 0;
                const int w = (int) std::lround (md.val[k]), v = bend ? w - 8192 : w;
                if (MidiHub::bound (t, page, k))
                {
                    const auto b = MidiHub::binding (t, page, k);
                    const guide::Param* gp = guideParam (t, k);
                    char vb[16]; guide::copyUtf8 (vb, sizeof vb, guide::valueText (b, gp != nullptr ? &gp->usage : nullptr, v));
                    setV (k, juce::String::fromUTF8 (vb));
                    knob[k].pos = (float) (v - b.lo) / (float) juce::jmax (1, b.hi - b.lo);
                }
                else if (miditrack::hasCcNo (page, k)) setV (k, a ? miditrack::as1Value (miditrack::ccNo (t, page, k), v).toUpperCase() : juce::String (v));
                else setV (k, juce::String (v));
                knob[k].vcolor = motionui::kCyan;
            }
        }
        if (page == 0) md.clear();                                                 // [motionrec] NOTE dock: no lanes
        // the full page
        cc.home = &app.model; cc.page = page; cc.midi_ch = app.tm.midi_ch;
        std::snprintf (cc.route, sizeof cc.route, "%s", app.tm.route);   // [multitrack]
        if (page > 0)
        {
            auto c = miditrack::cc (t, page);
            for (int k = 0; k < 6; ++k)
            {
                cc.active[k] = (int) c.getProperty (miditrack::activeProp (page, k), 0) ? 1 : 0;
                for (auto& l : cc.name[k]) l[0] = 0;
                cc.top[k][0] = 0;
                juce::String name;
                if (! miditrack::hasCcNo (page, k))       // [tidy2] stock tt_cc1_full.png: two lines "Pitch / Bend"
                {
                    guide::copyUtf8 (cc.name[k][0], 24, k == 0 ? "PITCH" : "AFTER");   // [uxleft] CAPS (UI_STYLE 3)
                    guide::copyUtf8 (cc.name[k][1], 24, k == 0 ? "BEND" : "TOUCH");
                    continue;
                }
                else if (MidiHub::bound (t, page, k))         // [midiguides] "CC #28/60" / "NRPN 1:3" + the guide name
                {
                    guide::copyUtf8 (cc.top[k], sizeof cc.top[k], guide::msgText (MidiHub::binding (t, page, k)));
                    name = juce::String::fromUTF8 (guide::upper (paramName (t, k)).c_str());   // [uxleft] CAPS
                }
                else
                {
                    const int no = miditrack::ccNo (t, page, k);                   // [midicc34]
                    std::snprintf (cc.top[k], sizeof cc.top[k], "CC #%d", no);
                    for (int l = 0; l < 3; ++l)                                  // [tidy3] stock's own lines (CcLines.h)
                        guide::copyUtf8 (cc.name[k][l], 24, guide::upper (cclines::line (a, no, l)));   // [uxleft] CAPS
                    continue;
                }
                wrap (name, cc.name[k]);
            }
        }
        repaintAll();
    }
    // stock wraps the CC name into up to 3 lines of ~10 characters ("Breath / Controller", "Oscillator 2 / Pulse / Width")
    static void wrap (const juce::String& s, char (*out)[24])
    {
        auto words = juce::StringArray::fromTokens (s, " ", "");
        int line = 0; juce::String cur;
        for (auto& w : words)
        {
            if (cur.isNotEmpty() && cur.length() + 1 + w.length() > 11 && line < 2)
            { guide::copyUtf8 (out[line++], 24, cur.toStdString()); cur = w; }
            else cur = cur.isEmpty() ? w : cur + " " + w;
        }
        if (cur.isNotEmpty()) guide::copyUtf8 (out[line], 24, cur.toStdString());
    }
    void setV (int k, const juce::String& s) { guide::copyUtf8 (knob[k].value, sizeof knob[k].value, s.toStdString()); }

    void turnKnob (int k, int d)
    {
        auto t = td();
        const int tr = app.model.selected;
        if (page == 0)
        {
            auto n = t.getOrCreateChildWithName ("MidiTrackData", nullptr).getOrCreateChildWithName ("MidiNoteData", nullptr);
            static const char* prop[6] = { "note1", "velocity", "length", "note2", "note3", "note4" };
            // [miditracks] NOTE2..4: -127..+127 semitones (stock emulator end stops 2026-11-26); AS-1 has none
            if (k >= 3 && as1()) return;
            static const int def[6] = { 60, 100, 4, 0, 0, 0 }, lo[6] = { 0, 1, 1, -127, -127, -127 }, hi[6] = { 127, 127, 256, 127, 127, 127 };
            if (const int hs = lockStep(); hs >= 0)
            {
                const int32_t l = app.seq->noteParam (tr, hs, kNoteLockId[k]);
                const int v = juce::jlimit (lo[k], hi[k], (l == seq::kNoLock ? (int) n.getProperty (prop[k], def[k]) : (int) l) + (k != 0 ? tracks::accel (d) : d));
                app.seq->setNoteParam (tr, hs, kNoteLockId[k], v);
                app.seq->stepKnobTurned();
                logLine (juce::String ("NOTE ") + prop[k] + " lock step " + juce::String (hs + 1) + " = " + juce::String (v));
                fillView();
                return;
            }
            const int v = juce::jlimit (lo[k], hi[k], (int) n.getProperty (prop[k], def[k]) + (k != 0 ? tracks::accel (d) : d));
            n.setProperty (prop[k], v, nullptr);
            miditrack::pushNote (app.midi, tr, t);
        }
        else
        {
            int lo, hi; miditrack::range (page, k, lo, hi);
            int step = page == 1 && k == 0 ? 128 : 1;  // PITCH BEND: 128 a detent ([miditracks] stock emulator: +1 = 128, +2 = 256)
            if (MidiHub::bound (t, page, k))           // [midiguides] the guide's range; ~128 detents end to end, SHIFT = 1
            {
                const auto b = MidiHub::binding (t, page, k);
                lo = b.lo; hi = b.hi; step = app.held ("shift") ? 1 : guide::detent (b);
            }
            const int cur = MidiHub::value (t, page, k);
            if (const int hs = lockStep(); hs >= 0)    // [midiguides] a held step: its lock (stock ids 0x85 / 0x87 / 0x8d..0x96)
            {
                const int32_t l = lockOf (hs, k);                                      // [midicc34]
                int v;
                if (const auto b = MidiHub::binding (t, page, k); MidiHub::bound (t, page, k) && b.hires())
                    v = juce::jlimit (0, 127, (l == seq::kNoLock ? midi::wireToLock (cur, b.lo, b.hi) : (int) l) + tracks::accel (d));   // stock units
                else v = juce::jlimit (lo, hi, (l == seq::kNoLock ? cur : (int) l) + tracks::accel (d) * step);
                setLock (hs, k, v);
                app.seq->stepKnobTurned();
                logLine ("MIDI CC" + juce::String (page) + " PARAMETER" + juce::String (k + 1) + " lock step " + juce::String (hs + 1) + " = " + juce::String (v));
                fillView();
                return;
            }
            const int v = juce::jlimit (lo, hi, cur + tracks::accel (d) * step);
            if (v == cur) return;
            miditrack::setValue (t, page, k, v);
            miditrack::sendParam (app.midi, tr, t, page, k);
            if (motionrec::active (app))                                           // [motionrec] the slot's wire value
                motionrec::touch (app, tr, mod::midiSlotDest (MidiHub::slotIndex (page, k)),
                                  (float) (MidiHub::value (t, page, k) + (MidiHub::binding (t, page, k).kind == midi::SlotBend ? 8192 : 0)));
        }
        fillView();
    }

    void toggleActive (int k)
    {
        auto t = td();
        auto c = miditrack::ccMake (t, page);                                    // [midicc34]
        const auto prop = miditrack::activeProp (page, k);
        const int on = (int) c.getProperty (prop, 0) ? 0 : 1;
        c.setProperty (prop, on, nullptr);
        if (on) miditrack::sendParam (app.midi, app.model.selected, t, page, k);   // [mod163] switched on: its value goes out, as on stock
        else miditrack::pushSlots (app.midi, app.model.selected, t);   // [midiguides] the step locks follow ACTIVE
        logLine ("MIDI CC" + juce::String (page) + " PARAMETER" + juce::String (k + 1) + (on ? " ACTIVE" : " not active"));
        fillView();
    }

    // [midiguides] the MIDI CC list. Stock rows unchanged, plus a first row "INSTRUMENT: <name>" (NONE) that picks the
    // track's instrument - [integrate] only while a guide file exists or the track has one picked; with one picked, its parameters come
    // first, grouped by section (header rows), then stock's CC rows under "MIDI CC".
    int lockStep() const { return app.seq != nullptr && ! app.held ("shift") ? app.seq->heldStep() : -1; }
    // [midicc34] a CC param's lock on step hs: CC1 / CC2 = stock's ids (0x85 / 0x87 / 0x8d..0x96), CC3 / CC4 = lane words
    int32_t lockOf (int hs, int k) const
    {
        const int j = MidiHub::slotIndex (page, k);
        return j < midi::kStockSlots ? app.seq->stepParam (app.model.selected, hs, midi::slotLockId (j))
                                     : app.seq->stepMidiLane (app.model.selected, hs, j - midi::kStockSlots);
    }
    void setLock (int hs, int k, int32_t v)
    {
        const int j = MidiHub::slotIndex (page, k);
        if (j < midi::kStockSlots) app.seq->setStepMidiParam (app.model.selected, hs, midi::slotLockId (j), v);
        else app.seq->setStepMidiLane (app.model.selected, hs, j - midi::kStockSlots, v);
    }
    const guide::Guide* trackGuide (const juce::ValueTree& t) { return guide::of (t); }
    static juce::String slotProp (int k, const char* what) { return "sp16Param" + juce::String (k + 1) + what; }
    std::string paramName (const juce::ValueTree& t, int k)
    {
        const auto key = miditrack::cc (t, page).getProperty (slotProp (k, "Guide")).toString().toStdString();
        const auto tab = key.find ('\t');
        return tab == std::string::npos ? key : key.substr (tab + 1);
    }
    const guide::Param* guideParam (const juce::ValueTree& t, int k)
    {
        const auto* g = trackGuide (t);
        return g != nullptr ? g->find (miditrack::cc (t, page).getProperty (slotProp (k, "Guide")).toString().toStdString()) : nullptr;
    }

    void openCcList (int k)
    {
        auto t = td();
        listParam = k; listMode = 0;
        list.clear();
        int value = -1;
        const auto rel = guide::trackGuide (t);
        const auto* g = trackGuide (t);
        if (guide::Library::instance().showInstrumentRow (rel))   // [integrate] only with guide files / a picked one
        {
            juce::String head = "INSTRUMENT: ";
            if (g != nullptr) head << juce::String::fromUTF8 ((g->manufacturer + " " + g->device).c_str());
            else head << (rel.isNotEmpty() ? rel.upToLastOccurrenceOf (".", false, false).replace ("/", " ") + " (MISSING)" : juce::String ("NONE"));
            list.add (head.toStdString(), -2);
        }
        const auto curKey = miditrack::cc (t, page).getProperty (slotProp (k, "Guide")).toString().toStdString();
        const bool isBound = MidiHub::bound (t, page, k);
        if (g != nullptr)
        {
            std::vector<std::string> secs;                  // sections in the order they first appear (files repeat them)
            for (const auto& p : g->params) if (std::find (secs.begin(), secs.end(), p.section) == secs.end()) secs.push_back (p.section);
            for (const auto& sec : secs)
            {
                list.add (guide::upper (sec.empty() ? std::string ("PARAMETERS") : sec), -1);
                for (size_t i = 0; i < g->params.size(); ++i)
                {
                    const auto& p = g->params[i];
                    if (p.section != sec) continue;
                    if (isBound && p.key() == curKey) value = (int) list.rows.size();
                    list.add ("    " + guide::upper (p.name) + " (" + guide::msgText (p.bind) + ")", 1000 + (int) i);   // [uxleft] CAPS
                }
            }
            list.add ("MIDI CC", -1);
        }
        int ccs[128];
        const int n = miditrack::ccChoices (t, page, k, ccs);
        const int cur = miditrack::ccNo (t, page, k);                              // [midicc34]
        const bool a = as1();
        for (int i = 0; i < n; ++i)
        {
            char b[96]; midinames::label (a, ccs[i], b, sizeof b);
            if (! isBound && ccs[i] == cur) value = (int) list.rows.size();
            list.add ((g != nullptr ? "    " : "") + guide::upper (b), ccs[i]);                  // [uxleft] CAPS (UI_STYLE 3)
        }
        list.open ("MIDI CC", juce::jmax (0, value));
        if (value < 0) list.m.pop_value = -1;
        repaintAll();
    }
    void openInstruments()
    {
        auto& lib = guide::Library::instance();
        lib.forget();                                   // [integrate] no folders made by opening a list
        lib.scan();
        listMode = 1;
        list.clear();
        list.add ("NONE", -3);
        const auto mans = lib.manufacturers();
        if (mans.isEmpty()) list.add ("(no guides in MIDI/Guides)", -1);
        const auto* g = trackGuide (td());
        int value = guide::trackGuide (td()).isEmpty() ? 0 : -1;
        for (int i = 0; i < mans.size(); ++i)
        {
            if (g != nullptr && mans[i] == juce::String::fromUTF8 (g->manufacturer.c_str())) value = (int) list.rows.size();
            list.add (mans[i].toStdString(), i);
        }
        list.open ("INSTRUMENT", juce::jmax (0, value));
        if (value < 0) list.m.pop_value = -1;
        repaintAll();
    }
    void openDevices (const juce::String& man)
    {
        auto& lib = guide::Library::instance();
        listMode = 2; listMan = man;
        list.clear();
        const auto rel = guide::trackGuide (td());
        int value = -1;
        const auto& es = lib.list();
        for (size_t i = 0; i < es.size(); ++i)
            if (es[i].manufacturer == man)
            {
                if (es[i].rel == rel) value = (int) list.rows.size();
                list.add (es[i].device.toStdString(), (int) i);
            }
        list.open (man.toStdString(), juce::jmax (0, value));
        if (value < 0) list.m.pop_value = -1;
        repaintAll();
    }
    void listBack()
    {
        if (listMode == 2) { openInstruments(); return; }
        if (listMode == 1 && listParam >= 0) { openCcList (listParam); return; }
        list.m.pop_open = 0; repaintAll();
    }
    void pickCc (int row)
    {
        if (row < 0 || row >= (int) list.tag.size()) return;
        const int tg = list.tag[(size_t) row];
        if (tg == -1) return;                                       // a header
        auto t = td();
        if (listMode == 1)
        {
            if (tg == -3) { setGuide (t, {}); openCcList (listParam); return; }
            openDevices (guide::Library::instance().manufacturers()[tg]);
            return;
        }
        if (listMode == 2)
        {
            setGuide (t, guide::Library::instance().list()[(size_t) tg].rel);
            openCcList (listParam);
            return;
        }
        if (tg == -2) { openInstruments(); return; }
        list.m.pop_open = 0;
        if (listParam < 0) { repaintAll(); return; }
        auto c = miditrack::ccMake (t, page);                                    // [midicc34]
        if (tg >= 1000)
        {
            const auto* g = trackGuide (t);
            if (g == nullptr || tg - 1000 >= (int) g->params.size()) { repaintAll(); return; }
            bindParam (c, listParam, g->params[(size_t) (tg - 1000)]);
            miditrack::setValue (t, page, listParam, g->params[(size_t) (tg - 1000)].bind.def);
            logLine ("MIDI CC" + juce::String (page) + " PARAMETER" + juce::String (listParam + 1) + " = "
                     + juce::String::fromUTF8 (g->params[(size_t) (tg - 1000)].name.c_str()) + " "
                     + juce::String (guide::msgText (g->params[(size_t) (tg - 1000)].bind)));
        }
        else
        {
            for (auto* w : { "Guide", "Bind", "Value" }) c.removeProperty (slotProp (listParam, w), nullptr);   // plain CC again
            c.setProperty (miditrack::ccNoProp (listParam), tg, nullptr);
            c.setProperty (miditrack::valueProp (page, listParam), juce::jlimit (0, 127, (int) c.getProperty (miditrack::valueProp (page, listParam), 0)), nullptr);
            logLine ("MIDI CC" + juce::String (page) + " PARAMETER" + juce::String (listParam + 1) + " = CC #" + juce::String (tg));
        }
        miditrack::pushSlots (app.midi, app.model.selected, t);
        fillView();
    }
    // a guide parameter onto a slot: our binding + name (the project plays without the file), stock's CC number = the
    // CC (MSB) for CC kinds so stock still sends something sensible (NRPN: stock's number is left as it was)
    void bindParam (juce::ValueTree c, int k, const guide::Param& p)
    {
        c.setProperty (slotProp (k, "Guide"), juce::String::fromUTF8 (p.key().c_str()), nullptr);
        c.setProperty (slotProp (k, "Bind"), juce::String (p.bind.text()), nullptr);
        if (p.bind.kind == guide::Cc7 || p.bind.kind == guide::Cc14) c.setProperty (miditrack::ccNoProp (k), (int) p.bind.a, nullptr);
    }
    void setGuide (juce::ValueTree t, const juce::String& rel)
    {
        auto d = t.getOrCreateChildWithName ("MidiTrackData", nullptr);
        if (rel.isEmpty()) d.removeProperty ("sp16Guide", nullptr); else d.setProperty ("sp16Guide", rel, nullptr);
        logLine ("track " + juce::String (app.model.selected + 1) + " INSTRUMENT " + (rel.isEmpty() ? juce::String ("NONE") : rel));
    }
};

// [striprows] SELECT PARAMETER of the TOUCH STRIP SETTING and AFTERTOUCH SETTING pages: the strip's grouped rows (stock's order,
// ours after them); pad = the aftertouch list: without the MIDI, LFO and SEQUENCE groups, + the selected INSTRUMENT track's
// parameters. What a package hides (mod::listHide) is not offered. tag = index into strip::allRows, or kInst + destination id.
struct ParamPicker
{
    static constexpr int kInst = 100000;
    tt::BigList list;
    bool open() const { return list.m.pop_open != 0; }
    void close() { list.m.pop_open = 0; }
    static int destOf (int tag)
    {
        if (tag >= kInst) return tag - kInst;
        int n = 0;
        const strip::PickRow* k = strip::allRows (n);
        return tag >= 0 && tag < n && ! k[tag].header ? k[tag].dest : 0;
    }
    template <typename Name, typename Cur> void show (bool pad, Name&& name, Cur&& isCurrent)
    {
        std::vector<int> shown ((size_t) mod::kMaxDests * 2);
        shown.resize ((size_t) mod::destList (2, shown.data(), (int) shown.size()));
        int n = 0, value = -1, header = -1;
        const strip::PickRow* k = strip::allRows (n);
        list.clear();
        for (int i = 0; i < n; ++i)
        {
            if (k[i].header) { header = i; continue; }
            const auto kind = mod::kindOf (k[i].dest);
            if (pad && (kind == mod::KNone || kind == mod::KMidi)) continue;
            if (k[i].target >= strip::kOwnDest && std::find (shown.begin(), shown.end(), (int) k[i].dest) == shown.end()) continue;
            if (header >= 0) { list.add (k[header].label, -1); header = -1; }
            if (isCurrent (k[i])) value = (int) list.rows.size();
            list.add (("    " + name (k[i]).fromFirstOccurrenceOf (" > ", false, false)).toStdString(), i);
        }
        if (pad)
        {
            bool first = true;
            for (const int id : shown)
            {
                if (mod::kindOf (id) != mod::KInst) continue;
                const auto l = munits::name (id);
                if (first) { list.add (l.upToFirstOccurrenceOf (" > ", false, false).toStdString(), -1); first = false; }
                if (isCurrent (strip::PickRow { 0, "", 0, (int16_t) id, 0, 0 })) value = (int) list.rows.size();
                list.add (("    " + l.fromFirstOccurrenceOf (" > ", false, false)).toStdString(), kInst + id);
            }
        }
        list.open ("SELECT PARAMETER", juce::jmax (0, value));
        if (value < 0) list.m.pop_value = -1;
    }
    void move (int i) { list.m.pop_cursor = juce::jlimit (0, juce::jmax (0, list.m.pop_n - 1), i); list.skip (1); list.scroll(); }
};

// ---- UTILITY > PROJECT > TOUCH STRIP SETTING (USER1) / (USER2) ------------------------------------------------------------------
class StripUserPage final : public Page
{
public:
    bool popupOpen() const override { return picker.open(); }  // [uitweaks] a popup: no header BPM box (Shell)
    StripUserPage (AppContext& c, int u) : Page (c), user (u) {}
    const char* title() const override { return user == 0 ? "UTILITY > PROJECT > TOUCH STRIP SETTING (USER1)" : "UTILITY > PROJECT > TOUCH STRIP SETTING (USER2)"; }

    void enter() override { cursor = 0; picker.close(); repaintAll(); }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            utility_model_t u {};
            u.home = &app.model; u.n = 0;
            utility_walk (&u, e, c);                                        // black, status bar, header (gear lit)
            fillRect (e, c, 18, 108, 764, 344, 0xff000000u);
            // [utilmenu] the category in the path (stock: "HOME > UTILITY > TOUCH STRIP SETTING (USER1)", title pictures)
            utility_walk_crumb (user == 0 ? "PROJECT > TOUCH STRIP SETTING (USER1)" : "PROJECT > TOUCH STRIP SETTING (USER2)", e, c);
            skin_sliced ("p0001_genbtn", "1nrm", 18, 108, 112, 64, e, c);
            text (e, c, "DELETE", 18, 144, 112, 12, 0xffffffffu, 1, 132);     // [tidy3] stock: 44 px wide, top 135
            skin_sliced ("p0401_listtitle", nullptr, 146, 108, 636, 28, e, c);
            text (e, c, "PARAMETER", 167, 108 + UTIL_TEXT_BASE, 300, UTIL_TEXT_SIZE, 0xffffffffu, 0);
            // [uipolish] A20: stock tt_user1.png - a 1 px frame (49,48,49) round the list + its scrollbar column (768..780,
            // empty: all 8 items fit), rows alternating 49,48,49 / 33,32,33, the cursor row 222,223,231
            fillRect (e, c, 146, 143, 636, 225, 0xff313031u);
            fillRect (e, c, 147, 144, 634, 223, 0xff000000u);
            for (int i = 0; i < 8; ++i)
            {
                const int y = 143 + 28 * i;
                fillRect (e, c, 147, i == 0 ? y + 1 : y, 621, i == 0 ? 27 : 28,
                          i == cursor ? 0xffdedfe7u : (i & 1) ? 0xff313031u : 0xff212021u);
                const auto it = strip::readItem (app.project, user, i);
                const auto lb = it.row != nullptr ? named (it.row) : juce::String ("-");
                text (e, c, lb.toRawUTF8(), 162, y + 24, 590, UTIL_TEXT_SIZE, i == cursor ? 0xff000000u : 0xffced3deu, 0);
            }
            const auto it = strip::readItem (app.project, user, cursor);
            knob_view_t k[6] {};
            const char* lb[6] { "", "BOTTOM VALUE", "", "TOP VALUE", "", "" };
            int red[6] {};
            if (it.row == nullptr) red[1] = red[3] = 3;                     // [tidy3] stock: labels greyed without a parameter
            if (it.row != nullptr)
            {
                std::snprintf (k[1].value, sizeof k[1].value, "%s", fmt (it.row, it.bottom).toRawUTF8());
                std::snprintf (k[3].value, sizeof k[3].value, "%s", fmt (it.row, it.top).toRawUTF8());
                k[1].gauge = k[3].gauge = 1;
                const float span = (float) juce::jmax (1, it.row->hi - it.row->lo);
                k[1].pos = (float) (it.bottom - it.row->lo) / span; k[3].pos = (float) (it.top - it.row->lo) / span;
            }
            else { std::snprintf (k[1].value, sizeof k[1].value, "0"); std::snprintf (k[3].value, sizeof k[3].value, "0"); k[1].dim = k[3].dim = 1;
                   k[1].gauge = k[3].gauge = 1; }                                // [tidy3] stock draws the empty gauges too
            midi_walk_dock (lb, red, k, nullptr, e, c);
            if (picker.open()) picker.list.walk (e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (! std::strcmp (n, "selector")) { if (picker.open()) choose (picker.list.m.pop_cursor); else openPicker(); return true; }
        if (! std::strcmp (n, "back")) { if (picker.open()) { picker.close(); repaintAll(); } else app.go (PageId::Utility); return true; }
        return false;
    }
    void encoders (const panel_state_t& ps) override
    {
        if (const int d = ps.enc_delta[6])
        {
            if (picker.open()) picker.list.turn (d);
            else cursor = juce::jlimit (0, 7, cursor + (d > 0 ? 1 : -1));
            repaintAll();
        }
        if (picker.open()) return;
        for (int k : { 1, 3 }) if (const int d = ps.enc_delta[k]) edge (k == 1, d);
    }
    bool touch (int x, int y) override
    {
        if (picker.open())
        {
            const int r = picker.list.rowAt (x, y);
            if (r >= 0) choose (r); else if (r == -2) { picker.close(); repaintAll(); }
            return true;
        }
        if (x >= 18 && x < 130 && y >= 108 && y < 172) { remove(); return true; }
        if (x >= 146 && x < 767 && y >= 143 && y < 143 + 8 * 28) { const int r = (y - 143) / 28; if (r == cursor) openPicker(); else { cursor = r; repaintAll(); } return true; }
        return false;
    }
    // [striprows] the picker is long now: a finger scrolls it, Push shows it as its list
    TouchTarget touchTarget (int, int) override { return picker.open() ? TouchTarget::list() : TouchTarget {}; }
    void listScroll (int dy) override { if (picker.open() && dragRows (listAcc, dy, picker.list.m.pop_top, picker.list.m.pop_n, 14)) repaintAll(); }
    bool pushList (PushList& l) override { return picker.open() && pushlist::fromPop (picker.list.m, l); }
    void pushListRow (int i, char* out, int n, bool& ok) override { if (picker.open()) pushlist::popRow (picker.list.m, i, out, n, ok); else { ok = false; if (n > 0) out[0] = 0; } }
    void pushListMove (int i) override { if (picker.open()) { picker.move (i); repaintAll(); } }

private:
    int user, cursor = 0;
    ParamPicker picker;

    static void fillRect (emit_fn e, void* c, int x, int y, int w, int h, uint32_t argb)
    { draw_op_t o; std::memset (&o, 0, sizeof o); o.kind = OP_FILL; o.x = x; o.y = y; o.w = w; o.h = h; o.argb = argb; e (c, &o); }
    static void text (emit_fn e, void* c, const char* s, int x, int base, int w, int size, uint32_t argb, int align, int xscale = 0)
    {
        draw_op_t o; std::memset (&o, 0, sizeof o);
        o.kind = OP_TEXT; o.text = s; o.x = x; o.y = base; o.w = w; o.h = size + 6; o.size = size; o.xscale = xscale ? xscale : UTIL_TEXT_XSCALE;
        o.argb = argb; o.align = align; e (c, &o);
    }
    // stock display units: PITCH in tenths of a semitone shown "-24.0" / "+24.0"; effect parameters as on their page; others as numbers
    juce::String fmt (const strip::PickRow* r, int v)
    {
        if (r->target >= strip::kOwnDest) return munits::text (app, r->dest, v);        // [striprows] ours: the effect page's text
        if (r->target == 0) return (v > 0 ? "+" : "") + juce::String (v / 10.0, 1);
        if (r->target >= 0x10000 && r->target < strip::kOwnTarget)                      // [striprows] stock's effect rows: the effect's
        {                                                                              // own units too ("20000", "1.0"), as on stock
            int lo, hi; munits::ownRange (r->dest, lo, hi);
            return munits::text (app, r->dest, munits::fromNorm ((double) (v - r->lo) / juce::jmax (1, r->hi - r->lo), lo, hi));
        }
        return juce::String (v);
    }
    // [midiguides] a MIDI CC row names the selected track's guide parameter: "MIDI CC1 > PARAMETER3 (Filter cutoff)"
    juce::String named (const strip::PickRow* r)
    {
        juce::String s (r->label);
        const int t = r->target;
        const bool own = t >= strip::kOwnTarget + 12 && t < strip::kOwnTarget + midi::kSlots;       // [midicc34] CC3 / CC4
        if (! own && (t < 0x8d || t > 0x96)) return s;
        const int j = own ? t - strip::kOwnTarget : 0;
        const int page = own ? mod::midiSlotPage (j) : t <= 0x90 ? 1 : 2, k = own ? mod::midiSlotParam (j) : t <= 0x90 ? t - 0x8d + 2 : t - 0x91;
        const auto td = tt::selTrack (app);
        if (! ttype::isMidiFamily (ttype::of (td)) || ! MidiHub::bound (td, page, k)) return s;
        auto key = miditrack::cc (td, page).getProperty ("sp16Param" + juce::String (k + 1) + "Guide").toString();   // (page 1..4)
        return s + " (" + key.fromFirstOccurrenceOf ("\t", false, false).toUpperCase() + ")";   // [uxleft] CAPS
    }
    juce::ValueTree item (int i)
    {
        return strip::ribbon (app.project, true).getOrCreateChildWithName ("UserSetting" + juce::String (user), nullptr)
            .getOrCreateChildWithName ("Item" + juce::String (i), nullptr);
    }
    void openPicker()
    {
        if (app.project == nullptr) return;
        const int cur = strip::itemTarget (item (cursor));                  // [midicc34]
        picker.show (false, [this] (const strip::PickRow& r) { return named (&r); }, [cur] (const strip::PickRow& r) { return r.target == cur; });
        repaintAll();
    }
    void choose (int row)
    {
        const int tag = row >= 0 && row < (int) picker.list.tag.size() ? picker.list.tag[(size_t) row] : -1;
        int n = 0;
        const strip::PickRow* k = strip::allRows (n);
        picker.close();
        if (tag < 0 || tag >= n || k[tag].header) { repaintAll(); return; }
        strip::writeItem (item (cursor), k[tag], k[tag].lo, k[tag].hi);        // stock: a fresh pick = the range ends
        logLine (juce::String ("TOUCH STRIP USER") + juce::String (user + 1) + " item " + juce::String (cursor + 1) + " = " + k[tag].label);
        repaintAll();
    }
    void remove()
    {
        if (app.project == nullptr) return;
        auto it = item (cursor);
        it.setProperty ("target", 255, nullptr);
        it.removeProperty ("sp16Target", nullptr);                            // [midicc34]
        it.setProperty ("bottomValue", juce::var(), nullptr);
        it.setProperty ("topValue", juce::var(), nullptr);
        logLine (juce::String ("TOUCH STRIP USER") + juce::String (user + 1) + " item " + juce::String (cursor + 1) + " DELETE");
        repaintAll();
    }
    void edge (bool bottom, int d)
    {
        const auto cur = strip::readItem (app.project, user, cursor);
        if (cur.row == nullptr) return;
        const int v = juce::jlimit (cur.row->lo, cur.row->hi, (bottom ? cur.bottom : cur.top) + tracks::accel (d));
        strip::writeItem (item (cursor), *cur.row, bottom ? v : cur.bottom, bottom ? cur.top : v);   // [striprows] as stock keeps them
        repaintAll();
    }
};
