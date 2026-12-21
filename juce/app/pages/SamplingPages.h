// [sampling] TRACK MENU > SAMPLING/EDIT and LIVE SAMPLING (SHIFT + TRACK). Drawing: src/sampling.c; audio side:
// Sampler.h (in the engine) + SamplingService.h (buffer, takes, WAV writer). Stock behaviour: docs/SAMPLING.md.
#pragma once
#include "../Page.h"
#include "../Log.h"
#include "../SamplingService.h"
#include "TrackShared.h"
#include "../SampleEdit.h"                   // [sampleedit] ZERO SNAP, TRIM, NORMALIZE
#include "SampleTools.h"                     // [sampleedit]
extern "C" {
#include "../../../src/sampling.h"
#include "../../../src/project.h"
#include "../../../src/utility.h"
}

namespace smpui
{
// MONITOR LEVEL 0..127 -> gain. UNVERIFIED (stock: SimplePlayer volume): our track volume curve (100 = -1.2 dB)
inline float monitorGain (int v) { return v <= 0 ? 0.0f : (float) (1.44 * std::pow (v / 127.0, 2.08)); }
inline float peakMilliDb (float pk) { return pk < 1.0e-6f ? -100000.0f : (float) (20000.0 * std::log10 ((double) pk)); }
// MT-style default tempo of a region (stock's EDIT popup opened 14.75 s as 8.00 bars / 130.1 BPM): the power-of-two
// beat count that puts the tempo in 90 <= BPM < 180
inline double naturalBpm (double secs)
{
    if (secs <= 0) return 120.0;
    double beats = 1;
    while (60.0 * beats / secs < 90.0 && beats < 4096) beats *= 2;
    while (60.0 * beats / secs >= 180.0 && beats > 1.0 / 64) beats /= 2;
    return 60.0 * beats / secs;
}
inline juce::String shortName (const juce::String& s) { return s.length() > 40 ? s.substring (0, 40) : s; }

// the shared tiny name-entry handling of stock's soft keyboard popups (keys as ProjectPage)
struct NameKeys
{
    static void type (popup_t& p, const char* s)
    {
        const int len = (int) std::strlen (p.text), add = (int) std::strlen (s);
        if (len + add > 64 || len + add >= (int) sizeof p.text) return;            // stock: 1..64 characters
        std::memmove (p.text + p.caret + add, p.text + p.caret, (size_t) (len - p.caret + 1));
        std::memcpy (p.text + p.caret, s, (size_t) add);
        p.caret += add;
    }
    static void back (popup_t& p)
    {
        if (p.caret <= 0) return;
        const int len = (int) std::strlen (p.text);
        std::memmove (p.text + p.caret - 1, p.text + p.caret, (size_t) (len - p.caret + 1));
        --p.caret;
    }
    // [ui] a key of LS_L_130 ("130/bt_n_...") as a kbd_* code (project.h), KBD_NONE if not a keyboard key
    static int code (const juce::String& k) { return k.startsWith ("130/") ? kbd_key_code (k.toRawUTF8()) : KBD_NONE; }
    // a key of LS_L_130: true when it was a keyboard key (stock: 1..64 characters)
    static bool key (popup_t& p, const juce::String& k, int maxLen = 64)
    {
        const int c = code (k);
        if (c == KBD_NONE) return k.startsWith ("130/");
        kbd_apply (&p, c, maxLen);
        return true;
    }
    // [ui] stock: capitals while the panel SHIFT is held (both edges repaint); true when the keys changed
    static bool shift (popup_t& p, const char* button, bool down) { return kbd_shift (&p, button, down ? 1 : 0) != 0; }
    static int measure (const char* s, int size, int xscale)
    {
        static juce::Typeface::Ptr tf = [] {
            juce::MemoryBlock mb;
            return juce::File ("/root/gui/pdj/fontdata/decker.ttf").loadFileAsData (mb)
                       ? juce::Typeface::createSystemTypefaceFor (mb.getData(), mb.getSize()) : juce::Typeface::Ptr();
        }();
        if (tf == nullptr) return (int) std::strlen (s) * size / 2;
        juce::Font f (juce::FontOptions (tf).withPointHeight ((float) size).withHorizontalScale ((float) xscale / 100.0f)
                          .withFeatureDisabled ("kern"));   // [miditracks] as JuceRenderer: caret = drawn text
        return juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, juce::String::fromUTF8 (s)));
    }
};
}

// ==================================================================================================== SAMPLING/EDIT
//  REC: empty -> record; recording / waiting -> stop; a sample loaded -> it leaves the editor and recording starts.
//  Lamp on while recording, blinking 500 ms while waiting (threshold / PLAY). Knobs 1-5 locked while recording.
//  The header's track box reads "RECORDED TEMP." (red) from the start of a recording until it is saved / left.
//  SOFT LIMITER toggles the limiter on what is recorded (ours; stock's position UNVERIFIED).
//  EDIT (not destructive): the BAR / BPM popup of the selection (BAR step 0.25, BPM step 1, SHIFT 0.1, 30..440; the last
//  one edited is the master, the other follows: BAR = length * BPM / (fs * 240)); written into the saved file (acid).
//  SAVE CHANGES: "SAVE CHANGES" / "Save as:" (REC00000.. on a fresh recording, else the sample's name) / CANCEL /
//  SAVE&REPLACE (save, then the track plays the new file) / SAVE (save only); existing name -> WARNING popup.
//  Leaving with unsaved changes: "Exit without saving?" (OK leaves, CANCEL stays).
//  Dock: SOURCE LINE IN / RSMPL, REC THRESHOLD OFF / -60..-20dB / PLAY, REC LENGTH OFF / 1..8 (bars),
//  SELECTION START / END (samples; 5 px of the view per detent, SHIFT = 1 sample), MONITOR LEVEL 0..127 (LINE IN only).
//  Selector turn = zoom x2 per detent (SHIFT: vertical zoom in stock, not built), touch: S / E handles, overview tap,
//  the start / end strips beside the overview.
// [sampleedit] ours: SHIFT + EDIT = the SAMPLE TOOLS popup (stock's SETTING list look): ZERO SNAP ON / OFF (machine
//  setting; SELECTION START / END land on zero crossings, "ZERO SNAP" under the waveform while ON), SELECTION = the
//  track's PLAYBACK START - END, TRIM (the selection into <name>_trim.wav; the track plays it), NORMALIZE SELECTION /
//  WHOLE (<name>_norm.wav; the track plays it, its region kept). A confirm popup, then a progress popup (BACK cancels);
//  the file work runs on its own thread (SampleEdit.h), the new file is decoded there, then put on the track under
//  the engine's hold (ProjectService::assignData).
class SamplingEditPage final : public Page
{
public:
    bool popupOpen() const override { return pop.kind != POP_NONE; }  // [uitweaks] a popup: no header BPM box (Shell)
    explicit SamplingEditPage (AppContext& c) : Page (c) { std::memset (&m, 0, sizeof m); }

    const char* title() const override { return "TRACK MENU > SAMPLING/EDIT"; }

    void enter() override
    {
        m.home = &app.model;
        track = app.model.selected;
        thr = smp::kThrOff; lenBars = 0; source = 0;
        fresh = modified = false; popup = Pop::None; pop = {}; editOpen = false; recording = false; m.rec_lamp = 0; drag = 0;
        toolsOpen = false;                                                   // [sampleedit]
        bar = 0; bpmMaster = false;
        m.vzoom = 0; m.guide_v = app.held ("shift") ? 1 : 0;              // [sampling2]
        softLimiter = app.project != nullptr && (bool) app.project->tree.getProperty ("bSoftLimitter", false);   // [sampling2] the one switch
        if (svc() != nullptr) svc()->tap.rec.setLimiter (softLimiter);
        if (svc() != nullptr) svc()->ensureBuffer();
        loadTrack();
        applyMonitor();
        refresh(); repaintAll();
    }
    void leave() override
    {
        if (auto* s = svc()) { if (busyRec()) s->tap.rec.cancel(); s->tap.setMonitor (0.0f); }
        stopSel();
        audio.reset();
        drag = 0;
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c)
        {
            const int bd = app.model.bpm_dim;                                // [sampling2] stock: BPM greyed while recording
            if (m.recording) app.model.bpm_dim = 30;
            sampedit_walk (&m, e, c);
            app.model.bpm_dim = bd;
            if (app.settings.zeroSnap && audio != nullptr && ! m.recording) setools::zeroSnapMark (e, c, SE_X + SE_W);   // [sampleedit]
            if (editOpen) walkEdit (e, c);
            if (toolsOpen) walkTools (e, c);                                 // [sampleedit]
            if (pop.kind != POP_NONE) popup_walk (&pop, e, c);
        });
    }

    bool button (const char* n, bool down) override
    {
        if (kbd_shift (&pop, n, down)) repaint ({ 0, 312, SCREEN_W, 168 });   // [ui] stock: capitals while SHIFT is held
        if (! std::strcmp (n, "shift")) { m.guide_v = down ? 1 : 0; repaint ({ 750, 130, 50, 140 }); return false; }   // [sampling2]
        if (! down) return false;
        const bool sel = ! std::strcmp (n, "selector"), back = ! std::strcmp (n, "back");
        if (pop.kind != POP_NONE)
        {
            if (back) { if (seJob != nullptr) { seJob->cancel = true; return true; } popCancel(); return true; }   // [sampleedit] BACK cancels
            if (seJob != nullptr) return true;                               // [sampleedit] file work: every button waits
            if (sel && pop.kind == POP_MESSAGE) { popOk (0); return true; }
            return sel || back || ! std::strcmp (n, "home");                 // modal: HOME waits
        }
        if (toolsOpen && ! std::strcmp (n, "home")) { toolsOpen = false; repaintAll(); }   // [sampleedit] as EDIT: HOME closes it, then asks below
        if (toolsOpen)                                                       // [sampleedit]
        {
            if (back) { toolsOpen = false; repaintAll(); return true; }
            if (sel) { toolsPress(); return true; }
            return false;
        }
        if (editOpen && ! std::strcmp (n, "home")) { editOpen = false; editEditing = false; }   // [tidy4] stock: HOME leaves the EDIT popup
        if (editOpen)
        {
            if (back) { editOpen = false; editEditing = false; repaintAll(); return true; }
            if (sel) { editPress(); return true; }
            return false;
        }
        if (sel && audio != nullptr && ! busyRec()) { playSel(); return true; }   // [tidy2]
        if (back) { leaveTo (PageId::TrackMenu); return true; }
        if (! std::strcmp (n, "home")) { if (busyRec() || modified) { leaveTo (PageId::Home); return true; } return false; }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        const bool shift = app.held ("shift");
        if (editOpen)
        {
            if (const int d = ps.enc_delta[6]) editTurn (d, shift);
            return;
        }
        if (toolsOpen)                                                       // [sampleedit]
        {
            if (const int d = ps.enc_delta[6]) { toolsCursor = juce::jlimit (0, kTools - 1, toolsCursor + (d > 0 ? 1 : -1)); repaintAll(); }
            return;
        }
        if (pop.kind != POP_NONE) return;
        bool dock = false;
        const bool rec = busyRec();
        if (const int d = ps.enc_delta[0]; d && ! rec) { source = juce::jlimit (0, 1, source + d); applyMonitor(); dock = true; }
        if (const int d = ps.enc_delta[1]; d && ! rec) { thr = juce::jlimit (smp::kThrOff, smp::kThrPlay, thr + d); dock = true; repaintMeter(); }
        if (const int d = ps.enc_delta[2]; d && ! rec) { lenBars = juce::jlimit (0, 8, lenBars + d); dock = true; }
        if (audio != nullptr && ! rec)
        {
            const juce::int64 step = tracks::posKnobStep (view.span(), 541.0, shift);
            if (const int d = ps.enc_fast[3]) { setSel (snapKnob (selStart, selStart + d * step), selEnd); dock = true; }   // [knobfiles] stock's
            if (const int d = ps.enc_fast[4]) { setSel (selStart, snapKnob (selEnd, selEnd + d * step)); dock = true; }   // accelerated value ([sampleedit] snap)
        }
        if (const int d = ps.enc_delta[5]; d && source == 0) { monitor = juce::jlimit (0, 127, monitor + d); applyMonitor(); dock = true; }
        if (const int d = ps.enc_delta[6]; d && shift && (audio != nullptr || rec))
        {   // [sampling2] stock (emulator): SHIFT + selector = vertical zoom, 5 steps x1 .. x3 (SamplingEditViewDataManager
            m.vzoom = juce::jlimit (0, 4, m.vzoom + d);
            repaintWave();
        }
        else if (const int d = ps.enc_delta[6]; d && audio != nullptr && ! rec)
        {
            const double c = anchor == 1 ? (double) selStart : anchor == 2 ? (double) selEnd : view.centre();
            view.setZoom (view.zoom + d, c);
            columns(); repaintWave();
        }
        if (dock) { refresh(); repaint ({ 0, 391, SCREEN_W, 89 }); repaintWave(); }
    }

    bool touch (int x, int y) override
    {
        if (pop.kind != POP_NONE) { if (seJob == nullptr) touchPopup (x, y); return true; }   // [sampleedit] file work: no touch
        if (toolsOpen)                                                       // [sampleedit] tap = cursor, tap again = do it
        {
            if (utility_popup_close_at (x, y)) { toolsOpen = false; repaintAll(); return true; }
            const int r = utility_popup_row_at (kTools, x, y);
            if (r >= 0) { if (r == toolsCursor) toolsPress(); else { toolsCursor = r; repaintAll(); } }
            else if (r == -2) { toolsOpen = false; repaintAll(); }
            return true;
        }
        if (editOpen)
        {
            if (utility_popup_close_at (x, y)) { editOpen = false; editEditing = false; repaintAll(); return true; }
            const int r = utility_popup_row_at (2, x, y);
            if (r >= 0) { if (r == editCursor) editPress(); else { editEditing = false; editCursor = r; repaintAll(); } }
            return true;
        }
        if (sp16_in (x, y, 18, 36, 71, 50)) { leaveTo (PageId::TrackMenu); return true; }
        switch (sampedit_button_at (x, y))
        {
            case 1: pressRec(); return true;
            case 2:
                      // switches board line 134 = GPIO5_IO06 LMT_xOFF/ON: 1 = on, input muted 5 ms before / 10 ms after;
                      // this button is the same switch (as TrackShared.h THRU): tree + mixout's bus limiter + our take limiter
                softLimiter = ! softLimiter; if (auto* s = svc()) s->tap.rec.setLimiter (softLimiter);
                if (app.project != nullptr) app.project->tree.setProperty ("bSoftLimitter", softLimiter, nullptr);
                app.engine.bus().setSoftLimiter (softLimiter);
                logLine (juce::String ("SAMPLING: SOFT LIMITER ") + (softLimiter ? "ON" : "OFF") + " (bSoftLimitter)"); refresh(); repaint ({ 18, 178, 112, 64 }); return true;
            case 3: if (app.held ("shift")) { openTools(); return true; } openEdit(); return true;   // [sampleedit] SHIFT + EDIT = SAMPLE TOOLS
            case 4: openSave(); return true;
            default: break;
        }
        if (audio == nullptr || busyRec()) return false;
        if (const int h = sampedit_handle_at (&m, x, y))
        {
            drag = h; grabDx = x - (h == 1 ? m.start_x : m.end_x); m.drag = h;
            anchor = anchor == h ? 0 : h;                                  // stock: a tap on a flag toggles the zoom anchor
            repaintWave(); return true;
        }
        if (const int a = sampedit_arrow_at (x, y)) { view.centreAt (a < 0 ? 0.0 : (double) frames()); columns(); repaintWave(); return true; }
        if (sampedit_overview_at (x, y)) { view.centreAt (ovTime (x)); columns(); repaintWave(); ovDrag = true; return true; }
        return false;
    }
    bool touchDrag (int x, int) override
    {
        if (drag != 0 && audio != nullptr)
        {
            auto t = (juce::int64) std::llround (juce::jlimit (view.v0, view.v1, view.t ((float) (x - grabDx))));
            if (app.settings.zeroSnap) t = sedit::snapNearest (audio->audio, rate(), t);   // [sampleedit]
            if (drag == 1) setSel (t, selEnd); else setSel (selStart, t);
            refresh(); repaint ({ 0, 391, SCREEN_W, 89 }); repaintWave();
            return true;
        }
        if (ovDrag) { view.centreAt (ovTime (x)); columns(); repaintWave(); return true; }
        return false;
    }
    void touchUp() override { if (drag) { drag = 0; m.drag = anchor; repaintWave(); } ovDrag = false; }   // [tidy4] stock: the anchored flag stays lit

    TouchTarget touchTarget (int x, int y) override
    {
        auto hitRect = [] { return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] }); };
        if (pop.kind != POP_NONE)
        {
            char key[96];
            return popup_hit (&pop, x, y, key, sizeof key) ? hitRect() : TouchTarget {};   // [sys]
        }
        if (editOpen || toolsOpen)                                           // [sampleedit] the tools popup too
        {
            if (utility_popup_close_at (x, y)) return hitRect();
            return utility_popup_row_at (toolsOpen ? kTools : 2, x, y) >= 0 ? TouchTarget::list() : TouchTarget {};
        }
        if (sp16_in (x, y, 18, 36, 71, 50) || sampedit_button_at (x, y)) return hitRect();
        return {};
    }

    void tick() override
    {
        tickTools();                                                         // [sampleedit] file work / progress
        if (app.model.selected != track && ! busyRec() && ! modified && pop.kind == POP_NONE && ! editOpen && ! toolsOpen)
        {   // another track picked (TRACK pads): the page follows it (unsaved changes are dropped, as a leave would)
            track = app.model.selected; fresh = modified = false; loadTrack(); refresh(); repaintAll();
        }
        auto* s = svc();
        if (s == nullptr) return;
        if (++ticks % 4 == 0) updateMeter();                               // 20 ms
        const auto st = s->tap.rec.state();
        if (st == smp::Recorder::Waiting)
        {
            const bool lamp = std::fmod (app.nowSec(), 1.0) < 0.5;          // stock: 500 ms on / off while waiting
            if (lamp != (m.rec_lamp != 0)) { m.rec_lamp = lamp; repaint ({ 18, 108, 112, 64 }); }
        }
        else if (st == smp::Recorder::Recording)
        {
            if (! m.rec_lamp) { m.rec_lamp = 1; repaint ({ 18, 108, 112, 64 }); }
            if (app.nowSec() - lastWave >= 0.5) { lastWave = app.nowSec(); recColumns(); repaintWave(); repaint ({ 0, 391, SCREEN_W, 89 }); }   // stock: 500 ms
        }
        else if (st == smp::Recorder::Done && recording) finishRec();
        if (wlGen != wavelook::gen())                                       // [wavelook] a pyramid came / the style changed
        {
            wlGen = wavelook::gen();
            if (audio != nullptr && ! busyRec()) { columns(); repaintWave(); }
        }
        tickPlayhead();                                                     // [pbplay]
    }
    int wlGen = 0;                                                          // [wavelook]

private:
    enum class Pop { None, Save, Exists, Exit, Message, Tool };            // [sampleedit] Tool: TRIM / NORMALIZE confirm
    sampedit_model_t m;
    popup_t pop {};
    Pop popup = Pop::None;
    juce::String popTitle, popLines[3];
    int track = 0, ticks = 0;
    int source = 0, thr = smp::kThrOff, lenBars = 0, monitor = 100;
    bool softLimiter = false, recording = false, fresh = false, modified = false;
    std::shared_ptr<SampleData> audio;                                      // what the editor shows / saves
    // [tidy2] selector press = play the selection S..E once / stop (stock SamplingEditViewController encoder press
    juce::AudioBuffer<float> selPlay;
    pcm::View selView;                                                      // [pcm] what the engine previews (selPlay)
    void stopSel() { if (selPlay.getNumSamples() > 0) { app.engine.stopPreview(); app.engine.waitAudioBlock(); selPlay.setSize (2, 0); } }
    void playSel()
    {
        if (app.engine.isPreviewing() && selPlay.getNumSamples() > 0) { stopSel(); logLine ("SAMPLING: selection stop"); return; }
        stopSel();
        const auto a = juce::jlimit<juce::int64> (0, frames(), juce::jmin (selStart, selEnd)), b = juce::jlimit<juce::int64> (0, frames(), juce::jmax (selStart, selEnd));
        if (b - a < 2) return;
        selPlay.setSize (2, (int) (b - a) + 1);
        selPlay.clear();
        for (int ch = 0; ch < 2; ++ch) audio->audio.read (ch, a, (int) (b - a), selPlay.getWritePointer (ch));   // [pcm]
        selView = pcm::View::ofFloat (selPlay.getReadPointer (0), selPlay.getReadPointer (1), selPlay.getNumSamples());
        app.engine.startPreview (&selView, audio->sampleRate / 44100.0, 1.0f);
        selFrom = a;                                                        // [pbplay]
        logLine ("SAMPLING: play selection " + juce::String (a) + ".." + juce::String (b));
    }
    // [pbplay] stock's playhead in SAMPLING mode follows the simple player (SimplePlayInfo, parameterLoadedSampling
    // are repainted when x moves.
    juce::int64 selFrom = 0;
    int shownDx = PH_NONE, shownOx = PH_NONE;
    double lastPh = 0;
    void playXs (int& dx, int& ox) const
    {
        dx = ox = PH_NONE;
        const int f = selPlay.getNumSamples() > 0 && audio != nullptr && ! busyRec() ? app.engine.previewFrame() : -1;
        if (f < 0 || frames() <= 0) return;
        const double t = juce::jmin ((double) (selFrom + f), (double) frames());
        dx = juce::roundToInt (view.x (t));
        ox = juce::roundToInt (SE_X + t * SE_W / (double) frames());
        if (dx < SE_X - 2 || dx > SE_X + SE_W + 1) dx = PH_NONE;
    }
    void tickPlayhead()
    {
        const double now = app.nowSec();
        if (now - lastPh < 0.066) return;
        lastPh = now;
        int dx, ox;
        playXs (dx, ox);
        m.play_x = dx; m.ov_play_x = ox;
        if (dx != shownDx)
        {
            if (shownDx != PH_NONE) repaint ({ PH_X0 (shownDx), SE_LANE_Y0, PH_W, 201 });
            if (dx != PH_NONE) repaint ({ PH_X0 (dx), SE_LANE_Y0, PH_W, 201 });
            shownDx = dx;
        }
        if (ox != shownOx)
        {
            if (shownOx != PH_NONE) repaint ({ PH_X0 (shownOx), SE_OV_Y, PH_W, SE_OV_H });
            if (ox != PH_NONE) repaint ({ PH_X0 (ox), SE_OV_Y, PH_W, SE_OV_H });
            shownOx = ox;
        }
    }
    juce::String audioName, trackText;
    juce::int64 selStart = 0, selEnd = 1;
    int anchor = 0, drag = 0, grabDx = 0;
    bool ovDrag = false;
    double lastWave = 0;
    PageId leaveTarget = PageId::TrackMenu;
    // EDIT popup
    bool editOpen = false, editEditing = false, bpmMaster = false;
    int editCursor = 0;
    double bar = 0, bpm = 120, editValue = 0;
    // zoom (stock: x2 per detent; SamplingEditViewDataManager)
    struct View
    {
        double v0 = 0, v1 = 1; int zoom = 0; juce::int64 frames = 1;
        double span() const { return v1 - v0; }
        double centre() const { return 0.5 * (v0 + v1); }
        void reset (juce::int64 n) { frames = juce::jmax<juce::int64> (1, n); zoom = 0; v0 = 0; v1 = (double) frames; }
        void setZoom (int z, double c)
        {
            zoom = juce::jmax (0, z);
            double w = (double) frames / std::pow (2.0, zoom);
            while (zoom > 0 && w < SE_W / 4.0) { --zoom; w = (double) frames / std::pow (2.0, zoom); }
            const double a = juce::jlimit (0.0, juce::jmax (0.0, (double) frames - w), c - w * 0.5);
            v0 = a; v1 = a + w;
        }
        void centreAt (double c) { setZoom (zoom, c); }
        float x (double t) const { return (float) (SE_X + (t - v0) * SE_W / span()); }
        double t (float xx) const { return v0 + (xx - SE_X) * span() / SE_W; }
    } view;

    SamplingService* svc() const { return app.sampling; }
    bool busyRec() const { auto* s = svc(); return s != nullptr && (s->tap.rec.state() == smp::Recorder::Waiting || s->tap.rec.state() == smp::Recorder::Recording); }
    juce::int64 frames() const { return audio != nullptr ? audio->audio.getNumSamples() : 0; }
    double rate() const { return audio != nullptr && audio->sampleRate > 0 ? audio->sampleRate : (double) smp::kRate; }
    double ovTime (int x) const { return (x - SE_X) * (double) frames() / SE_W; }

    void loadTrack()
    {
        audio.reset(); audioName = {};
        auto* p = app.project;
        if (p != nullptr && p->tracks[track].sample != nullptr && p->tracks[track].mode == "Sample")
        {
            audio = p->tracks[track].sample;
            audioName = p->tracks[track].file.getFileNameWithoutExtension();
        }
        selStart = 0; selEnd = juce::jmax<juce::int64> (1, frames());
        view.reset (frames());
        anchor = 0; m.drag = 0;                                           // [tidy4]
        columns();
    }

    void setSel (juce::int64 s, juce::int64 e)
    {
        const juce::int64 n = juce::jmax<juce::int64> (1, frames());
        if (s != selStart) { selStart = juce::jlimit<juce::int64> (0, selEnd - 1, s); }
        else { selEnd = juce::jlimit<juce::int64> (selStart + 1, n, e); }
        modified = true;
    }

    void applyMonitor()
    {
        if (auto* s = svc()) s->tap.setMonitor (source == 0 ? smpui::monitorGain (monitor) : 0.0f);   // stock: LINE IN only
    }

    // ---- recording
    void pressRec()
    {
        auto* s = svc();
        if (s == nullptr || pop.kind != POP_NONE) return;
        if (busyRec()) { s->tap.rec.stop(); logLine ("SAMPLING: REC stop"); return; }
        if (! s->ensureBuffer()) { logLine ("SAMPLING: no record buffer"); return; }
        s->tap.rec.reset();
        audio.reset(); audioName = {};                                     // the loaded sample leaves the editor
        const double tempo = app.engine.getTempo();
        const long len = smp::barsToFrames (lenBars, tempo);
        if (! s->tap.rec.start (source == 1 ? smp::Recorder::Resample : smp::Recorder::LineIn, thr, len, softLimiter))
        { logLine ("SAMPLING: REC refused"); return; }
        recording = true; fresh = true; modified = true; lastWave = 0;
        bar = 0; bpmMaster = false;                                          // a new take: no EDIT values yet
        view.reset (1);
        logLine ("SAMPLING: REC " + juce::String (source ? "RSMPL" : "LINE IN") + " threshold " + thrText() + " length "
                 + (lenBars ? juce::String (lenBars) + " bar(s) = " + juce::String ((juce::int64) len) + " frames" : juce::String ("OFF (32 s limit)")));
        refresh(); repaintAll();
    }

    void finishRec()
    {
        auto* s = svc();
        recording = false; m.rec_lamp = 0;
        const int n = s->tap.rec.frames();
        if (n >= 128)
        {
            audio = s->copyTake (0, n);
            audioName = {};
            logLine ("SAMPLING: recorded " + juce::String (n) + " frames (" + juce::String (n / (double) smp::kRate, 2) + " s)"
                     + (s->tap.rec.stoppedAtLimit() ? ", stopped at the 32 s sample limit" : ""));
        }
        else { audio.reset(); fresh = false; modified = false; logLine ("SAMPLING: recording cancelled (nothing recorded)"); }
        s->tap.rec.reset();
        selStart = 0; selEnd = juce::jmax<juce::int64> (1, frames());
        view.reset (frames());
        columns(); refresh(); repaintAll();
    }

    // ---- EDIT popup (BAR / BPM)
    void openEdit()
    {
        if (audio == nullptr || busyRec()) return;
        const double secs = (double) (selEnd - selStart) / rate();
        if (bar <= 0 || ! bpmMaster) { bpm = smpui::naturalBpm (secs); bar = std::round (secs * bpm / 240.0 * 4.0) / 4.0; }
        else bar = secs * bpm / 240.0;
        editOpen = true; editEditing = false; editCursor = 0;
        logLine ("SAMPLING: EDIT BAR " + juce::String (bar, 2) + " BPM " + juce::String (bpm, 1));
        repaintAll();
    }
    void editPress()
    {
        if (! editEditing) { editEditing = true; editValue = editCursor == 0 ? bar : bpm; repaintAll(); return; }
        editEditing = false;
        const double secs = (double) (selEnd - selStart) / rate();
        if (editCursor == 0) { bar = editValue; bpm = bar > 0 ? juce::jlimit (30.0, 440.0, bar * 240.0 / secs) : bpm; bpmMaster = false; }
        else { bpm = editValue; bar = secs * bpm / 240.0; bpmMaster = true; }
        modified = true;
        logLine ("SAMPLING: EDIT BAR " + juce::String (bar, 2) + " BPM " + juce::String (bpm, 1));
        repaintAll();
    }
    void editTurn (int d, bool shift)
    {
        if (! editEditing) { editCursor = juce::jlimit (0, 1, editCursor + (d > 0 ? 1 : -1)); repaintAll(); return; }
        const double secs = (double) (selEnd - selStart) / rate();
        if (editCursor == 0)
        {   // stock: barMin = ceil(len*30/(fs*240)*4)/4, barMax = floor(len*440/(fs*240)*4)/4
            const double lo = std::ceil (secs * 30.0 / 240.0 * 4.0) / 4.0, hi = std::floor (secs * 440.0 / 240.0 * 4.0) / 4.0;
            editValue = juce::jlimit (lo, juce::jmax (lo, hi), editValue + 0.25 * d);
        }
        else editValue = juce::jlimit (30.0, 440.0, std::round ((editValue + (shift ? 0.1 : 1.0) * d) * 10.0) / 10.0);
        repaintAll();
    }
    void walkEdit (emit_fn e, void* c)
    {
        static const char* const labels[2] = { "BAR", "BPM" };
        char v0[16], v1[16];
        std::snprintf (v0, sizeof v0, "%.2f", editEditing && editCursor == 0 ? editValue : bar);
        std::snprintf (v1, sizeof v1, "%.1f", editEditing && editCursor == 1 ? editValue : bpm);
        const char* vals[2] = { v0, v1 };
        utility_popup_walk ("EDIT", labels, vals, 2, editCursor, editEditing ? 1 : 0, e, c);
    }

    // ---- SAVE CHANGES
    juce::File saveDir() const { return SamplingService::savedDir (app.project); }
    void openSave()
    {
        if (audio == nullptr || busyRec()) { logLine ("SAMPLING: SAVE CHANGES: non edit"); return; }
        const auto name = fresh || audioName.isEmpty() ? SamplingService::nextRecName (saveDir()) : audioName;
        pop = {};
        popup = Pop::Save; popTitle = "SAVE CHANGES"; popLines[0] = "Save as:";
        pop.kind = POP_NAME; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLines[0].toRawUTF8();
        pop.buttons[0] = "CANCEL"; pop.buttons[1] = "SAVE&REPLACE"; pop.button3 = "SAVE";
        pop.measure = &smpui::NameKeys::measure;
        std::snprintf (pop.text, sizeof pop.text, "%s", name.toRawUTF8());
        pop.caret = (int) std::strlen (pop.text);
        pop.layer = 0; pop.caps = app.held ("shift") ? 1 : 0;               // [ui] stock: lower case first ("123" key)
        repaintAll();
    }
    void message (Pop kind, const juce::String& title, std::initializer_list<juce::String> lines, bool twoButtons)
    {
        pop = {};
        popup = kind; popTitle = title;
        int i = 0; for (auto& l : popLines) l = {};
        for (auto& l : lines) if (i < 3) popLines[i++] = l;
        pop.kind = twoButtons ? POP_CONFIRM : POP_MESSAGE; pop.title = popTitle.toRawUTF8();
        for (i = 0; i < 3; ++i) pop.lines[i] = popLines[i].isEmpty() ? nullptr : popLines[i].toRawUTF8();
        pop.buttons[0] = twoButtons ? "CANCEL" : "OK"; pop.buttons[1] = "OK";
        logLine (title + ": " + popLines[0] + " " + popLines[1]);
        repaintAll();
    }
    void closePop() { pop = {}; popup = Pop::None; repaintAll(); }
    void popCancel()
    {
        if (popup == Pop::Exists) { openSaveAgain(); return; }
        closePop();
    }
    void openSaveAgain() { const juce::String keep (lastName); openSave(); std::snprintf (pop.text, sizeof pop.text, "%s", keep.toRawUTF8()); pop.caret = (int) std::strlen (pop.text); repaintAll(); }
    juce::String lastName;
    void popOk (int button)                                                 // button: 0 left, 1 middle / OK, 2 right
    {
        switch (popup)
        {
            case Pop::Save:
                if (button == 0) { closePop(); return; }
                save (juce::String::fromUTF8 (pop.text).trim(), button == 1);
                return;
            case Pop::Exists: openSaveAgain(); return;
            case Pop::Exit:
                if (button == 0) { closePop(); return; }
                closePop(); fresh = modified = false; app.go (leaveTarget); return;
            case Pop::Tool:                                                 // [sampleedit] TRIM / NORMALIZE confirmed
            {
                if (button == 0) { closePop(); return; }
                auto f = std::move (toolOk); toolOk = nullptr; closePop(); if (f) f(); return;
            }
            default: closePop(); return;
        }
    }
    void touchPopup (int x, int y)
    {
        char key[96];
        if (! popup_hit (&pop, x, y, key, sizeof key)) return;          // [sys]
        const juce::String k (key);
        if (k == "bt_1_p0001_genbtn") { if (pop.kind == POP_MESSAGE) popOk (1); else if (popup == Pop::Save) popOk (0); else popCancel(); return; }
        if (k == "bt_2_p0001_genbtn") { popOk (1); return; }
        if (k == "bt_3_p0001_genbtn") { popOk (2); return; }
        if (pop.kind == POP_NAME && smpui::NameKeys::key (pop, k)) repaint ({ 0, 0, SCREEN_W, SCREEN_H });
    }

    void save (const juce::String& name, bool replace)
    {
        auto* s = svc();
        if (s == nullptr || audio == nullptr) return;
        lastName = name;
        if (name.isEmpty()) { logLine ("SAMPLING: FileName is Empty"); return; }
        const auto dir = saveDir();
        if (SamplingService::nameTaken (dir, name))
        {
            message (Pop::Exists, "WARNING", { "Already sample of the same name exists.", "Please use a different name." }, false);
            return;
        }
        const auto f = dir.getChildFile (name + ".wav");
        const int a = (int) selStart, b = (int) selEnd;
        // stock writes <name>.wav.dat (SampleAdjunctData bar / bpm / sampleNum); without EDIT it had bar = REC LENGTH
        // (1) and bpm 0 (emulator, REC LENGTH 1)
        // stock (emulator): REC LENGTH n, no EDIT -> bar n, bpm 0; REC LENGTH OFF, no EDIT -> bar 0, bpm = the MT-style
        // natural tempo (123456 frames -> 171.46); after EDIT: both (UNVERIFIED)
        const bool edited = bar > 0;
        const double secsSel = (double) (b - a) / rate();
        const double savedBpm = edited ? bpm : lenBars > 0 ? 0.0 : smpui::naturalBpm (secsSel);
        const double savedBar = edited ? bar : (double) lenBars;
        auto data = audio;
        const int t = track;
        closePop();
        message (Pop::Message, "SAVE CHANGES", { "SAVING........" }, false);   // UNVERIFIED: stock's wording here
        pop.kind = POP_PROGRESS;
        s->writeWav (f, data, a, b, 24, savedBpm, savedBar, [this, f, data, a, b, replace, t, savedBpm, savedBar] (juce::String err)
        {
            closePop();
            if (err.isNotEmpty()) { message (Pop::Message, "WARNING", { "CANNOT SAVE SAMPLE" }, false); return; }
            modified = false;
            if (replace) { fresh = false; audioName = f.getFileNameWithoutExtension(); }   // stock (emulator): after SAVE the
                                                                                           // box still reads RECORDED TEMP.
            if (replace && app.projects != nullptr)
            {   // the track plays the saved selection (no re-decode: the frames we just wrote)
                auto part = std::make_shared<SampleData>();
                part->audio.copyOf (data->audio, a, b - a);                // [pcm] in its own format
                part->sampleRate = data->sampleRate;
                part->fileBpm = savedBpm > 0 ? savedBpm : savedBar > 0 ? 60.0 * 44100.0 * savedBar * 4.0 / (double) (b - a) : 0.0;   // [sampling2] as its sidecar reads back
                if (prj::overSampleLimit ((b - a) / data->sampleRate))          // [pads] SAMPLE LIMIT, as BROWSE
                {
                    message (Pop::Message, "SAMPLE LIMIT", { "Sample is longer than " + juce::String (prj::sampleLimitSec(), 0) + " sec." }, false);
                    logLine ("SAMPLING: " + f.getFileName() + " saved, not assigned: over the 32 s sample limit");
                    refresh(); return;
                }
                app.projects->assignData (t, f, prj::toUrl (f), part);
                if (t == track) { audio = part; selStart = 0; selEnd = b - a; view.reset (frames()); columns(); }
            }
            refresh(); repaintAll();
        });
    }

    void leaveTo (PageId id)
    {
        if (busyRec()) return;                                              // stock: locked while recording
        if (modified && audio != nullptr)
        {
            leaveTarget = id;
            message (Pop::Exit, "WARNING", { "Any unsaved changes made to the audio will be discarded.", "Exit without saving?" }, true);   // [sampling2] stock order (emulator)
            return;
        }
        app.go (id);
    }

    // ---- [sampleedit] SAMPLE TOOLS (SHIFT + EDIT) -------------------------------------------------------------------
    static constexpr int kTools = 5;
    bool toolsOpen = false;
    int toolsCursor = 0;
    std::shared_ptr<fops::Job> seJob;                                       // the file work (its own thread)
    std::function<void (fops::Job&)> seDone;                                // then, on the UI thread (tick)
    std::function<void()> toolOk;                                           // the confirmed action
    void openTools()
    {
        if (busyRec()) return;
        toolsOpen = true; editOpen = false;
        logLine ("SAMPLING: SAMPLE TOOLS");
        repaintAll();
    }
    void walkTools (emit_fn e, void* c) const
    {
        static const char* const labels[kTools] = { "ZERO SNAP", "SELECTION", "TRIM", "NORMALIZE", "NORMALIZE" };
        const char* vals[kTools] = { app.settings.zeroSnap ? "ON" : "OFF", "= PLAYBACK START-END", "SELECTION > NEW FILE",
                                     "SELECTION > NEW FILE", "WHOLE > NEW FILE" };
        utility_popup_walk ("SAMPLE TOOLS", labels, vals, kTools, toolsCursor, 0, e, c);
    }
    void toolsPress()
    {
        switch (toolsCursor)
        {
            case 0:
                app.settings.zeroSnap = ! app.settings.zeroSnap;
                if (! app.settings.saveOurs()) logLine ("settings not saved");
                logLine (juce::String ("SAMPLING: ZERO SNAP ") + (app.settings.zeroSnap ? "ON" : "OFF"));
                repaintAll(); return;
            case 1: selectionFromRegion(); return;
            case 2: askTool (true, false); return;
            case 3: askTool (false, false); return;
            default: askTool (false, true); return;
        }
    }
    // a knob moved a selection flag from cur to target: ZERO SNAP's choice (SampleEdit.h) or target
    juce::int64 snapKnob (juce::int64 cur, juce::int64 target) const
    {
        return audio != nullptr ? sedit::knobTarget (audio->audio, rate(), cur, target, app.settings.zeroSnap, app.held ("shift")) : target;   // SHIFT: one sample, no snap
    }
    bool trackSample() const                                                // the editor shows the track's own file
    {
        auto* p = app.project;
        return p != nullptr && audio != nullptr && ! fresh && p->tracks[track].sample == audio && p->tracks[track].file.existsAsFile();
    }
    void selectionFromRegion()
    {
        if (! trackSample()) { toolsOpen = false; message (Pop::Message, "SELECTION", { "No sample file on this track." }, false); return; }
        const auto& tr = app.project->tracks[track];
        const juce::int64 n = frames(), a = juce::jlimit<juce::int64> (0, n - 1, tr.start);
        selStart = a; selEnd = juce::jlimit<juce::int64> (a + 1, n, tr.start + tr.length);
        modified = true;
        toolsOpen = false;
        logLine ("SAMPLING: selection = PLAYBACK " + juce::String (selStart) + ".." + juce::String (selEnd));
        refresh(); repaintAll();
    }
    static juce::String secText (juce::int64 n, double rate) { return juce::String ((double) n / rate, 2) + " s"; }
    void askTool (bool trim, bool whole)
    {
        const juce::String title = trim ? "TRIM" : "NORMALIZE";
        toolsOpen = false;
        if (audio == nullptr) { message (Pop::Message, title, { "No sample on this track." }, false); return; }
        if (! trackSample()) { message (Pop::Message, title, { "Save the recording first (SAVE CHANGES)." }, false); return; }
        const auto src = app.project->tracks[track].file;
        const juce::int64 n = frames(), a = whole ? 0 : selStart, b = whole ? n : selEnd;
        if (trim && a == 0 && b >= n) { message (Pop::Message, title, { "The selection is the whole sample:", "move SELECTION START / END first." }, false); return; }
        if (b - a < sedit::kMinLen) { message (Pop::Message, title, { "The selection is too short." }, false); return; }
        const auto dst = sedit::uniqueFile (sedit::outFolder (src, prj::toUrl (src).isNotEmpty(), saveDir()), src.getFileNameWithoutExtension(), trim ? "_trim" : "_norm");
        toolOk = [this, trim, src, dst, a, b] { runTool (trim, src, dst, a, b); };
        message (Pop::Tool, title, { trim ? "Keep " + juce::String (a) + " - " + juce::String (b) + " (" + secText (b - a, rate()) + ") in a new file:"
                                          : (whole ? juce::String ("Whole sample: peak to -0.1 dB in a new file:") : "Selection " + juce::String (a) + " - " + juce::String (b) + ": peak to -0.1 dB, new file:"),
                                     dst.getFileName(), "The original file stays unchanged." }, true);
    }
    void runTool (bool trim, const juce::File& src, const juce::File& dst, juce::int64 a, juce::int64 b)
    {
        auto* p = app.project;
        if (p == nullptr || audio == nullptr) return;
        const int t = track;
        const juce::String title = trim ? "TRIM" : "NORMALIZE";
        // the tempo the new file keeps (its sidecar): TRIM after EDIT = the EDIT tempo of this selection, else the
        // sample's own (sidecar / whole-file guess; < 0 = "none": the new file's sidecar says none too; 0 = no sidecar)
        const double sbpm = trim && bar > 0 ? bpm : audio->fileBpm > 0 ? audio->fileBpm : audio->fileBpm < 0 ? -1.0 : 0.0;
        const bool mt = p->tracks[t].stretch == "MT";
        const juce::int64 oldFrames = frames();
        auto out = std::make_shared<std::shared_ptr<SampleData>>();
        auto nr = std::make_shared<sedit::NormResult>();
        message (Pop::Message, title, { "Writing " + dst.getFileName(), "BACK cancels" }, false);
        pop.kind = POP_PROGRESS; pop.progress = 0; pop.buttons[0] = pop.buttons[1] = nullptr;   // no button: BACK cancels
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        seJob = fops::launch ([trim, src, dst, a, b, sbpm, mt, out, nr] (fops::Job& j)
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            j.error = trim ? sedit::trimFile (fm, src, a, b, dst, sbpm, &j) : sedit::normalizeFile (fm, src, a, b, dst, sbpm, &j, nr.get());
            if (j.error.isNotEmpty() || j.cancel.load()) return;
            ProjectInfo scratch;                                            // decode here, not on the UI thread
            *out = prj::loadSample (scratch, dst, mt, fm);
            if (*out == nullptr) j.error = "Cannot read " + dst.getFileName() + ".";
        });
        seDone = [this, trim, title, t, src, dst, a, b, out, nr, oldFrames, t0] (fops::Job& j)
        {
            const auto ms = juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) + " ms";
            if (j.cancel.load())
            {
                if (dst.existsAsFile() && j.error.isEmpty()) { dst.deleteFile(); dst.getSiblingFile (dst.getFileName() + ".dat").deleteFile(); }
                logLine ("SAMPLING: " + title + " cancelled"); message (Pop::Message, title, { "Cancelled. Nothing changed." }, false); return;
            }
            if (j.error.isNotEmpty()) { logLine ("SAMPLING: " + title + " FAILED: " + j.error); message (Pop::Message, title, { "CANNOT WRITE THE FILE", j.error }, false); return; }
            auto* p = app.project;
            const auto url = prj::toUrl (dst);
            if (p == nullptr || app.projects == nullptr || p->tracks[t].file != src || url.isEmpty())
            {   // the track changed meanwhile (or the file is not under Samples): the file stays, the track as it is
                logLine ("SAMPLING: " + title + " wrote " + dst.getFullPathName() + " (track not changed)");
                message (Pop::Message, title, { "Written: " + dst.getFileName(), "The track was not changed." }, false); return;
            }
            const auto& tr = p->tracks[t];
            sedit::Region r { tr.start, tr.loopStart, tr.length };
            int nsl = -1, nlk = 0;
            if (trim)
            {
                r = sedit::trimmedRegion (tr.loopStart, a, b - a);
                nsl = sedit::trimSlices (tracks::track (app, t).getChildWithName ("SliceData"), oldFrames, a, b - a);
                if (app.seq != nullptr)                                     // [sampleedit] the held-step region locks follow
                {
                    const juce::int64 oldStart = tr.start, n = b - a;
                    nlk = app.seq->remapRegionLocks (t, [oldStart, a, n] (juce::int64& s, juce::int64& l, juce::int64& len)
                                                     { sedit::trimStepLocks (s, l, len, oldStart, a, n); });
                }
            }
            const juce::int64 rg[3] = { r.start, r.loopStart, r.length };
            if (! app.projects->assignData (t, dst, url, *out, -1, nullptr, rg))
            { message (Pop::Message, title, { "Written: " + dst.getFileName(), "Track " + juce::String (t + 1) + " cannot take it." }, false); return; }
            app.engine.trackChanged (t);
            logLine ("SAMPLING: " + title + " track " + juce::String (t + 1) + ": " + src.getFileName() + " [" + juce::String (a) + ", " + juce::String (b)
                     + ") -> " + url + " (" + juce::String ((*out)->audio.getNumSamples()) + " frames"
                     + (trim ? ", LOOP START " + juce::String (r.loopStart) + ", " + juce::String (nsl) + " slice(s), " + juce::String (nlk) + " step(s) with region locks moved"
                             : ", peak " + juce::String (nr->peakDb, 2) + " dB, gain " + juce::String (nr->gainDb, 2) + " dB") + ", " + ms + ")");
            if (t == track) { fresh = modified = false; bar = 0; bpmMaster = false; loadTrack(); }
            message (Pop::Message, title, { dst.getFileName() + (trim ? " (" + secText (b - a, rate()) + ")" : " (gain " + juce::String (nr->gainDb, 1) + " dB)"),
                                            "Track " + juce::String (t + 1) + " now plays it. The original is unchanged." }, false);
        };
    }
    void tickTools()
    {
        if (seJob == nullptr) return;
        if (pop.kind == POP_PROGRESS && pop.progress != seJob->percent()) { pop.progress = seJob->percent(); repaintAll(); }
        if (! seJob->finished.load()) return;
        auto j = seJob; seJob.reset();
        auto d = std::move (seDone); seDone = nullptr;
        if (pop.kind == POP_PROGRESS) closePop();                           // (a popup opened meanwhile stays)
        if (d) d (*j);
        refresh(); repaintAll();
    }

    // ---- view model
    juce::String thrText() const { return thr <= smp::kThrOff ? juce::String ("OFF") : thr >= smp::kThrPlay ? juce::String ("PLAY") : juce::String (thr) + "dB"; }
    void refresh()
    {
        m.home = &app.model;
        const bool rec = recording || busyRec();
        m.recording = rec;
        m.soft_limiter = softLimiter;
        m.edit_on = audio != nullptr && ! rec;
        m.save_on = audio != nullptr && ! rec;
        trackText = fresh ? juce::String ("RECORDED TEMP.") : audioName;      // stock: the sample's name, red while fresh
        m.track_text = trackText.toRawUTF8();
        m.track_text_red = fresh;
        m.thr_db = thr;
        auto k = [this, rec] (int i, const char* label, juce::String v, bool dim)
        {
            m.knob[i].label = label;
            std::snprintf (m.knob[i].value, sizeof m.knob[i].value, "%s", v.toRawUTF8());
            m.knob[i].gauge = 0; m.knob[i].dim = dim ? 1 : 0;
            (void) rec;
        };
        k (0, "p0660_parametername", source ? "RSMPL" : "LINE IN", rec);
        k (1, "p0661_parametername", thrText(), rec);
        k (2, "p0756_parametername", lenBars ? juce::String (lenBars) : juce::String ("OFF"), rec);
        k (3, "p0662_parametername", juce::String (selStart), rec || audio == nullptr);
        k (4, "p0663_parametername", juce::String (rec && svc() != nullptr ? (juce::int64) svc()->tap.rec.frames() : audio != nullptr ? selEnd : (juce::int64) 1),
           rec || audio == nullptr);                                         // stock: the frames so far while recording
        k (5, "p0757_parametername", juce::String (monitor), source != 0);
        m.knob[1].gauge = 1; m.knob[1].pos = thr <= smp::kThrOff ? 0.0f : (float) (thr - smp::kThrOff) / (float) (smp::kThrPlay - smp::kThrOff);
        m.handles = audio != nullptr && ! rec;
        if (audio != nullptr && ! rec)
        {
            m.start_x = juce::roundToInt (view.x ((double) selStart));
            m.end_x = juce::roundToInt (view.x ((double) selEnd));
            m.ov_start_x = SE_X + (int) (selStart * SE_W / juce::jmax<juce::int64> (1, frames()));
            m.ov_end_x = SE_X + (int) (selEnd * SE_W / juce::jmax<juce::int64> (1, frames()));
        }
        playXs (m.play_x, m.ov_play_x);                                     // [pbplay]
    }

    // waveform columns of the editor audio over the view (per channel min/max) and the overview
    void columns()
    {
        if (audio == nullptr) { m.has_wave = 0; std::memset (m.dhas, 0, sizeof m.dhas); return; }
        fillColumns (audio->audio, (juce::int64) audio->audio.getNumSamples(), view.v0, view.v1, audio);
        refresh();
    }
    void recColumns()                                                       // while recording: the buffer so far
    {
        auto* s = svc();
        const juce::int64 n = s->tap.rec.frames();
        const double shown = juce::jmax<double> ((double) n, smp::kRate * 1.0);
        fillColumns (s->buffer(), n, 0.0, shown, nullptr);
        m.handles = 0;
        m.win_x0 = SE_X + juce::roundToInt (SE_W * 0.7); m.win_x1 = SE_X + SE_W;   // stock: a box at the end while recording
    }
    void fillColumns (const juce::AudioBuffer<float>& rb, juce::int64 n, double v0, double v1, const std::shared_ptr<SampleData>& owner)
    {
        fillColumns (pcm::View::ofFloat (rb.getReadPointer (0), rb.getReadPointer (1), rb.getNumSamples()), n, v0, v1, owner);
    }
    void fillColumns (const pcm::View& buf, juce::int64 n, double v0, double v1, const std::shared_ptr<SampleData>& owner)   // [pcm]
    {
        m.has_wave = 1; m.stereo = 1; m.win_x0 = m.win_x1 = 0;
        const double span = juce::jmax (1.0, v1 - v0);
        m.wl = nullptr;
        if (wavelook::on())                                                 // [wavelook] TWO TONE columns instead
        {
            m.wl = wavelook::emitter();
            wavelook::columns (owner, buf, n, v0, v0 + span, SE_W, false, 0.012f, m.tdet[0], m.tdet[1]);
            wavelook::columns (owner, buf, n, 0.0, juce::jmax<double> ((double) n, span), SE_W, true, 0.03f, m.tov, nullptr);
            return;
        }
        for (int x = 0; x < SE_W; ++x)
        {
            const auto a = (juce::int64) std::floor (v0 + x * span / SE_W), b = juce::jmax (a + 1, (juce::int64) std::floor (v0 + (x + 1) * span / SE_W));
            m.dhas[x] = 0;
            for (int c = 0; c < 2; ++c) { m.dmin[c][x] = 0; m.dmax[c][x] = 0; }
            if (n <= 0 || a >= n) continue;
            m.dhas[x] = 1;
            const juce::int64 s0 = juce::jmax<juce::int64> (0, a), s1 = juce::jmin (n, b), step = juce::jmax<juce::int64> (1, (s1 - s0) / 256);
            for (int c = 0; c < 2; ++c)
            {
                float lo = buf.getSample (c, s0), hi = lo;
                for (auto s = s0; s < s1; s += step) { const float d = buf.getSample (c, s); lo = juce::jmin (lo, d); hi = juce::jmax (hi, d); }
                m.dmin[c][x] = juce::jlimit (-1.0f, 1.0f, lo); m.dmax[c][x] = juce::jlimit (-1.0f, 1.0f, hi);
            }
        }
        const double total = juce::jmax<double> ((double) n, span);
        for (int x = 0; x < SE_W; ++x)
        {
            const auto a = (juce::int64) (total * x / SE_W), b = juce::jmax (a + 1, (juce::int64) (total * (x + 1) / SE_W));
            float pk = 0;
            const juce::int64 step = juce::jmax<juce::int64> (1, (b - a) / 64);
            for (int c = 0; c < 2; ++c)
            {
                for (auto s = a; s < juce::jmin (b, n); s += step) pk = juce::jmax (pk, std::abs (buf.getSample (c, s)));
            }
            m.opk[x] = juce::jmin (1.0f, pk);
        }
    }

    void updateMeter()
    {
        float l, r;
        svc()->tap.takePeaks (l, r);
        bool moved = false;
        const float pk[2] = { l, r };
        for (int c = 0; c < 2; ++c)
        {
            const float target = meter_px (smpui::peakMilliDb (pk[c]));
            const float b0 = m.in_bar[c], p0 = m.in_peak[c];
            meter_step (&m.in_bar[c], &m.in_peak[c], target, 0.02f);
            moved |= std::abs (m.in_bar[c] - b0) >= 0.5f || std::abs (m.in_peak[c] - p0) >= 0.5f;
        }
        if (moved) repaintMeter();
    }
    void repaintMeter() { repaint ({ 146, 108, 54, 276 }); }
    void repaintWave() { refresh(); repaint ({ 146, 100, 654, 290 }); }
};

// ==================================================================================================== LIVE SAMPLING
//  SHIFT + TRACK opens it (title HOME > LIVESAMPLING_HOME), TRACK / HOME leave. The 16 HOME tiles; sample tracks
//  without a sample have the red RECORDABLE frame and a progress bar (an unsaved take counts as a sample: no frame).
//  A pad on a RECORDABLE track starts a take on it: at once while stopped; while playing at the beat (Sampler.h). REC
//  LENGTH 1/4, 1/2, 1, 2, 4 (default), 8, 16, 32 Beat, MANUAL (the same pad again stops); the bar fills in red.
//  The take replaces the track's sample at once (unsaved, name in red: "bpm<BPM>_<tag>_<n>", tag Qbeat / Hbeat /
//  1beat .. 32beat, none in MANUAL); LOOP AFTER REC ON (default) = the track loops and plays on. SAVE writes the
//  selected track's take (16-bit WAV, Samples/Saved/<project>/<base>_<n>.wav) and the name turns white; UNLOAD clears
//  the selected track's sample. INPUT MONITOR OFF / ON (input to the main out). Ours: every take stops at the 32 s
//  sample limit (stock 64 s).
// [sampling2] stock (emulator, 2026-11-26):
//  - 1/4, 1/2 Beat and MANUAL: the tiles read RECORDABLE (dark red) / RECORDING (red) instead of the bar; the bar's
//    ticks: 1 Beat none, 2 and 8 Beat p2701 (2 parts), 4 and 16 Beat p2702 (4), 32 Beat p2703 (8).
//  - while a take runs: SCENE / PATTERN / song icon greyed, UNLOAD / SAVE greyed, REC LENGTH and POSITION dim; LOOP
//    AFTER REC, INPUT MONITOR and the BPM popup stay usable.
//  - SHIFT + tile adds the tile to a selection (white select frames p1431); a plain tap selects one. The selector press
//    with one tile selected opens the waveform view (LIVESAMPLING_WAVEFORM, LS_L_700_1), with several it drops back to
//  - the waveform view: the selected sample track's audio, TRACK prev / next buttons and the selector step through the
//    (setNudgeSamplesInRing): ours rotates the unsaved take by that much (direction UNVERIFIED: + = starts later).
//  - lamps: AppContext::LiveLamps (PadModes::lamps).
class LiveSamplingPage final : public Page
{
public:
    bool popupOpen() const override { return pop.kind != POP_NONE; }  // [uitweaks] a popup: no header BPM box (Shell)
    explicit LiveSamplingPage (AppContext& c) : Page (c) { std::memset (&m, 0, sizeof m); }

    const char* title() const override { return "LIVE SAMPLING"; }

    void enter() override
    {
        m.home = &app.model; m.rec_track = -1;
        wave = false; multi = 0;
        app.liveLamps.on = true; app.liveLamps.enterAt = app.nowSec(); app.liveLamps.rec = -1;   // [sampling2]
        if (auto* s = svc())
        {
            s->ensureBuffer(); s->tap.setMonitor (inputMonitor ? smpui::monitorGain (100) : 0.0f);
            s->tap.rec.setBeatFrames (15.0 / juce::jmax (20.0, app.engine.getTempo()) * smp::kRate); s->tap.rec.setPrerollOn (true);   // [sampling2] a 1/16 step
        }
        refresh(); repaintAll();
        logLine ("LIVE SAMPLING");
    }
    void leave() override
    {
        app.liveLamps.on = false; app.liveLamps.rec = -1;
        if (auto* s = svc())
        {
            if (recTrack >= 0)
            {
                s->tap.rec.stop();
                for (int i = 0; i < 4 && s->tap.rec.state() != smp::Recorder::Done; ++i) app.engine.waitAudioBlock();
                if (s->tap.rec.state() == smp::Recorder::Done) finishTake();
                else { s->tap.rec.cancel(); recTrack = -1; m.rec_track = -1; }
            }
            flushNudge();
            s->tap.setMonitor (0.0f);
            s->tap.rec.setPrerollOn (false);
        }
    }

    void paint (JuceRenderer& r, juce::Graphics& g) override
    {
        r.run (g, [this] (emit_fn e, void* c) { livesamp_walk (&m, e, c); if (pop.kind != POP_NONE) popup_walk (&pop, e, c); });
    }

    bool button (const char* n, bool down) override
    {
        if (! down) return false;
        if (pop.kind != POP_NONE) { if (! std::strcmp (n, "selector") || ! std::strcmp (n, "back")) closePop(); return true; }
        if (! std::strcmp (n, "selector"))
        {
            if (wave) return true;                                             // stock: stays
            if (multiCount() > 1) { multi = 0; refresh(); repaintAll(); return true; }
            if (isSampleTrack (app.model.selected)) { multi = 0; wave = true; waveColumns(); refresh(); repaintAll(); logLine ("LIVE SAMPLING: waveform view"); }
            return true;
        }
        if (! std::strcmp (n, "back")) { if (wave) { wave = false; refresh(); repaintAll(); return true; } app.go (PageId::Home); return true; }
        return false;
    }

    void encoders (const panel_state_t& ps) override
    {
        if (pop.kind != POP_NONE) return;
        const bool rec = recTrack >= 0;
        bool dock = false;
        if (const int d = ps.enc_delta[0]; d && ! rec) { lenIndex = juce::jlimit (0, 8, lenIndex + d); dock = true; repaint ({ 0, 100, 720, 290 }); }
        if (const int d = ps.enc_delta[1]) { loopAfter = d > 0; dock = true; }
        if (const int d = ps.enc_delta[2]; d && ! rec && hasTake (app.model.selected))
        {   // [sampling2] POSITION: stock +-220 samples per detent (SHIFT +-22), applied once the knob rests
            nudgePending += d * (app.held ("shift") ? 22 : 220); nudgeTrack = app.model.selected; nudgeAt = app.nowSec();
        }
        if (const int d = ps.enc_delta[5]) { inputMonitor = d > 0; if (auto* s = svc()) s->tap.setMonitor (inputMonitor ? smpui::monitorGain (100) : 0.0f); dock = true; }
        if (const int d = ps.enc_delta[6]; d && ! rec)
        {
            if (wave) stepTrack (d);
            else { app.model.selected = (app.model.selected + d + 16) % 16; multi = 0; }
            dock = true; repaintAll();
        }
        if (dock) { refresh(); repaint ({ 0, 391, SCREEN_W, 89 }); }
    }

    bool wantsPads() const override { return true; }
    void pad (int i, float vel) override
    {
        refresh();
        if (recTrack == i && lenIndex == 8) { svc()->tap.rec.stop(); logLine ("LIVE SAMPLING: MANUAL stop"); return; }
        if (recTrack >= 0) return;                                           // one take at a time
        if (! (m.recordable >> i & 1u))                                      // stock (emulator): a track with a sample
        {                                                                    // (saved or an unsaved take) plays and is
            if (isSampleTrack (i))                                           // selected (sound + hit flash in the emulator)
            {
                app.model.selected = i; multi = 0; if (wave) waveColumns(); refresh(); repaintAll();
                if (app.project != nullptr && app.project->tracks[i].sample != nullptr) app.engine.triggerPad (i, vel);   // [sampling2]
            }
            return;
        }
        multi = 0;
        startTake (i);
    }

    bool touch (int x, int y) override
    {
        if (pop.kind != POP_NONE)
        {
            char key[96];
            if (popup_hit (&pop, x, y, key, sizeof key) && juce::String (key) == "bt_1_p0001_genbtn") closePop();   // [sys]
            return true;
        }
        if (const int b = livesamp_button_at (x, y))
        {
            if (recTrack >= 0) return true;
            if (b == 1) unloadSelected(); else saveSelected();
            return true;
        }
        if (wave)
        {
            if (const int d = livesamp_track_button_at (x, y); d && recTrack < 0) { stepTrack (d); refresh(); repaintAll(); }
            return true;
        }
        if (const int t = livesamp_tile_at (x, y); t >= 0 && recTrack < 0)
        {
            if (! isSampleTrack (t)) return true;                              // stock: only sample tracks
            if (app.held ("shift"))                                            // [sampling2] stock: SHIFT + tile = multi-select
            {
                if (multi == 0) multi = 1u << app.model.selected;
                multi ^= 1u << t;
                if (multi == 0) multi = 1u << app.model.selected;
            }
            else if (t == app.model.selected && multi == 0)                   // [tidy4] stock: a tap on the selected tile
            {                                                                  // opens LIVESAMPLING_WAVEFORM (as the selector)
                wave = true; waveColumns(); logLine ("LIVE SAMPLING: waveform view");
            }
            else { app.model.selected = t; multi = 0; }
            refresh(); repaintAll();
            return true;
        }
        return false;
    }
    TouchTarget touchTarget (int x, int y) override
    {
        if (pop.kind != POP_NONE)                                          // [integrate] the sized OK popup (tidy/sys)
        {
            char key[96];
            return popup_hit (&pop, x, y, key, sizeof key) ? TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] })
                                                            : TouchTarget {};
        }
        if (livesamp_button_at (x, y) || (wave && livesamp_track_button_at (x, y)))
            return TouchTarget::button ({ sp16_hit[0], sp16_hit[1], sp16_hit[2], sp16_hit[3] });
        return {};
    }

    void tick() override
    {
        auto* s = svc();
        if (s == nullptr) return;
        if (++ticks % 4 == 0) updateMeters();
        if (wlGen != wavelook::gen()) { wlGen = wavelook::gen(); if (wave) { waveColumns(); repaint ({ 18, 140, 700, 245 }); } }   // [wavelook]
        if (ticks % 40 == 0) s->tap.rec.setBeatFrames (15.0 / juce::jmax (20.0, app.engine.getTempo()) * smp::kRate);   // [sampling2] a 1/16 step
        if (nudgePending != 0 && app.nowSec() - nudgeAt > 0.15) flushNudge();
        if (recTrack >= 0)
        {
            const auto st = s->tap.rec.state();
            if (st == smp::Recorder::Recording && app.liveLamps.rec != recTrack) { app.liveLamps.rec = recTrack; app.liveLamps.recAt = app.nowSec(); }
            if (st == smp::Recorder::Done) finishTake();
            else if (st == smp::Recorder::Recording && ticks % 10 == 0)
            {
                const int tf = s->tap.rec.targetFrames();
                m.progress = lenIndex == 8 ? -1 : juce::jlimit (0, 100, tf > 0 ? (int) (100LL * s->tap.rec.frames() / tf) : 0);
                repaint ({ 0, 100, 720, 290 });
            }
        }
    }

private:
    livesamp_model_t m;
    popup_t pop {};
    juce::String popTitle, popLine, waveName;
    int ticks = 0, lenIndex = 4, recTrack = -1;                              // stock default 4 Beat
    bool loopAfter = true, inputMonitor = false, wave = false;
    unsigned multi = 0;                                                      // [sampling2] SHIFT + tile selection
    int nudgePending = 0, nudgeTrack = -1; double nudgeAt = 0;
    static constexpr int kNum[9] = { 1, 1, 1, 2, 4, 8, 16, 32, 0 }, kDen[9] = { 4, 2, 1, 1, 1, 1, 1, 1, 1 };
    static constexpr int kTicks[9] = { 0, 0, 0, 2, 4, 2, 4, 8, 0 };          // [sampling2] stock (emulator)

    SamplingService* svc() const { return app.sampling; }
    bool isSampleTrack (int t) const { return app.project != nullptr && app.project->tracks[t].mode == "Sample"; }
    bool hasTake (int t) const { auto* s = svc(); return s != nullptr && s->live[t].data != nullptr && ! s->live[t].saved; }
    int multiCount() const { int c = 0; for (int t = 0; t < 16; ++t) c += (int) (multi >> t & 1u); return c; }
    unsigned targets() const { return multi != 0 ? multi : 1u << app.model.selected; }
    static const char* lenText (int i)
    {
        static const char* const t[9] = { "1/4 Beat", "1/2 Beat", "1 Beat", "2 Beat", "4 Beat", "8 Beat", "16 Beat", "32 Beat", "MANUAL" };
        return t[juce::jlimit (0, 8, i)];
    }
    static const char* lenTag (int i)
    {
        static const char* const t[9] = { "Qbeat", "Hbeat", "1beat", "2beat", "4beat", "8beat", "16beat", "32beat", "" };
        return t[juce::jlimit (0, 8, i)];
    }

    void stepTrack (int d)                                                   // the next sample track that way
    {
        int t = app.model.selected;
        for (int k = 0; k < 16; ++k) { t = (t + (d > 0 ? 1 : 15)) % 16; if (isSampleTrack (t)) break; }
        app.model.selected = t;
        if (wave) waveColumns();
    }

    void startTake (int t)
    {
        auto* s = svc();
        if (s == nullptr || ! isSampleTrack (t)) { logLine ("LIVE SAMPLING: track " + juce::String (t + 1) + " is not a sample track"); return; }
        if (! s->ensureBuffer()) return;
        s->tap.rec.reset();
        const double tempo = app.engine.getTempo();
        const long len = smp::beatsToFrames (kNum[lenIndex], kDen[lenIndex], tempo);
        if (len > recLimitFrames())                                         // [pcm] 32 / 64 s
            logLine ("LIVE SAMPLING: " + juce::String (lenText (lenIndex)) + " at " + juce::String (tempo, 1) + " BPM is "
                     + juce::String (len / (double) smp::kRate, 1) + " s: stops at the " + juce::String (prj::sampleLimitSec(), 0) + " s sample limit");
        s->tap.rec.setBeatFrames (15.0 / juce::jmax (20.0, tempo) * smp::kRate);   // [sampling2] a 1/16 step
        s->tap.rec.setLatency (smp::roundTripFrames (smp::outPeriod(), smp::outPeriods()));   // [testerfix] round trip (Sampler.h)
        const bool lim = app.project != nullptr && (bool) app.project->tree.getProperty ("bSoftLimitter", false);   // [sampling2] the one SOFT LIMITER
        if (! s->tap.rec.start (smp::Recorder::LineIn, smp::kThrOff, len, lim, true)) return;
        recTrack = t; app.model.selected = t;
        m.rec_track = t; m.progress = lenIndex == 8 ? -1 : 0;
        logLine ("LIVE SAMPLING: REC track " + juce::String (t + 1) + " " + lenText (lenIndex) + " = " + juce::String ((juce::int64) len)
                 + " frames" + (app.engine.isPlaying() ? " (at the beat)" : ""));
        refresh(); repaintAll();
    }

    void finishTake()
    {
        auto* s = svc();
        const int t = recTrack >= 0 ? recTrack : app.model.selected;
        const int n = s->tap.rec.frames();
        recTrack = -1; m.rec_track = -1; app.liveLamps.rec = -1;
        s->tap.rec.reset();
        if (n < 128 || app.projects == nullptr) { logLine ("LIVE SAMPLING: take dropped (" + juce::String (n) + " frames)"); refresh(); repaintAll(); return; }
        auto data = s->copyTake (0, n);
        const double tempo = app.engine.getTempo();
        data->fileBpm = tempo;                                               // [sampling2] stock finalize +0x58: the take's tempo
        juce::String base = "bpm" + juce::String ((int) std::lround (tempo));      // stock: 120.5 -> "bpm121"
        if (lenTag (lenIndex)[0]) base << "_" << lenTag (lenIndex);
        const juce::String name = base + "_" + juce::String (s->liveCounter++);
        auto& tk = s->live[t];
        tk.data = data; tk.name = name; tk.saved = false; base_[t] = base;
        assignTake (t, data, name);
        takeBpm[t] = tempo;
        if (loopAfter) app.engine.triggerPad (t, 1.0f);                      // stock: plays on, looping (velocity 127)
        logLine ("LIVE SAMPLING: take " + name + " on track " + juce::String (t + 1) + ", " + juce::String (n) + " frames"
                 + (s->tap.rec.stoppedAtLimit() ? " (32 s limit)" : ""));
        if (wave) waveColumns();
        refresh(); repaintAll();
    }
    void assignTake (int t, std::shared_ptr<SampleData> data, const juce::String& name)
    {
        const auto file = juce::File (prj::internalRoot()).getChildFile ("LiveRec").getChildFile (name + ".wav");   // stock Int0:Lrc
        app.projects->assignData (t, file, "$Int0/LiveRec/" + name + ".wav", data, loopAfter ? 1 : -1, "MT");   // stock (emu): M.TMP badge
    }

    // [sampling2] POSITION: rotate the unsaved take (a new buffer; the old one stays valid for the voice until swapped)
    void flushNudge()
    {
        const int t = nudgeTrack, d = nudgePending;
        nudgePending = 0;
        auto* s = svc();
        if (d == 0 || t < 0 || s == nullptr || ! hasTake (t) || app.projects == nullptr) return;
        auto& tk = s->live[t];
        const int n = tk.data->audio.getNumSamples();
        if (n < 2) return;
        const int k = ((d % n) + n) % n;
        auto r = std::make_shared<SampleData>();
        r->audio.rotatedOf (tk.data->audio, k);                            // [pcm] in its own format
        r->sampleRate = tk.data->sampleRate; r->fileBpm = tk.data->fileBpm;
        tk.data = r;
        assignTake (t, r, tk.name);
        if (loopAfter) app.engine.triggerPad (t, 1.0f);
        logLine ("LIVE SAMPLING: POSITION " + juce::String (d) + " samples on track " + juce::String (t + 1));
        if (wave) waveColumns();
        repaintAll();
    }

    juce::String base_[16];
    double takeBpm[16] {};
    void saveSelected()
    {
        auto* s = svc();
        reserved.clear();                                                    // [sampling2] names taken by this SAVE
        for (int t = 0; t < 16; ++t)
            if (targets() >> t & 1u) saveTrack (s, t);
    }
    juce::StringArray reserved;
    void saveTrack (SamplingService* s, int t)
    {
        auto& tk = s->live[t];
        if (tk.data == nullptr || tk.saved) return;
        const auto dir = SamplingService::savedDir (app.project);
        const auto base = base_[t].isNotEmpty() ? base_[t] : tk.name;
        auto f = SamplingService::nextLiveFile (dir, base);
        for (int n = 0; reserved.contains (f.getFullPathName()) && n < 100000; ++n)   // several takes in one SAVE
            if (auto g = dir.getChildFile (base + "_" + juce::String (n) + ".wav"); ! g.exists() && ! reserved.contains (g.getFullPathName())) f = g;
        reserved.add (f.getFullPathName());
        auto data = tk.data;
        popTitle = "SAVE SAMPLE"; popLine = "SAVING........";
        pop = {}; pop.kind = POP_PROGRESS; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLine.toRawUTF8();
        repaintAll();
        // stock sidecar: bar 0, bpm = the take's tempo
        s->writeWav (f, data, 0, data->audio.getNumSamples(), 16, takeBpm[t], 0.0, [this, t, f, data] (juce::String err)
        {
            pop = {};
            auto* s2 = svc();
            if (err.isNotEmpty()) { message ("WARNING", "CANNOT SAVE SAMPLE"); return; }
            if (s2->live[t].data == data)
            {
                s2->live[t].saved = true; s2->live[t].name = f.getFileNameWithoutExtension();
                if (app.projects != nullptr) app.projects->assignData (t, f, prj::toUrl (f), data);   // tree: the saved file
            }
            refresh(); repaintAll();
        });
    }
    void unloadSelected()
    {
        if (app.projects == nullptr) return;
        for (int t = 0; t < 16; ++t)
        {
            if (! (targets() >> t & 1u) || ! isSampleTrack (t)) continue;
            app.projects->unload (t);
            if (auto* s = svc()) s->live[t] = {};
            logLine ("LIVE SAMPLING: UNLOAD track " + juce::String (t + 1));
        }
        multi = 0; wave = false;
        refresh(); repaintAll();
    }
    void message (const juce::String& title, const juce::String& line)
    {
        popTitle = title; popLine = line;
        pop = {}; pop.kind = POP_MESSAGE; pop.title = popTitle.toRawUTF8(); pop.lines[0] = popLine.toRawUTF8(); pop.buttons[0] = "OK";
        logLine (title + ": " + line);
        repaintAll();
    }
    void closePop() { pop = {}; repaintAll(); }

    // the waveform view's columns: the selected track's whole sample over 671 px (per channel min / max)
    int wlGen = 0;                                                          // [wavelook]
    void waveColumns()
    {
        const int t = app.model.selected;
        m.wave_has = 0;
        auto* p = app.project;
        if (p == nullptr || p->tracks[t].sample == nullptr) return;
        const auto& a = p->tracks[t].sample->audio;
        const juce::int64 n = a.getNumSamples();
        if (n <= 0) return;
        m.wl = nullptr;
        if (wavelook::on())                                                 // [wavelook] TWO TONE columns instead
        {
            m.wl = wavelook::emitter();
            wavelook::columns (p->tracks[t].sample, a, n, 0.0, (double) n, LS_WAVE_W, false, 0.012f, m.twave[0], m.twave[1]);
            m.wave_has = 1;
            return;
        }
        for (int x = 0; x < LS_WAVE_W; ++x)
        {
            const auto s0 = n * x / LS_WAVE_W, s1 = juce::jmax (s0 + 1, n * (x + 1) / LS_WAVE_W);
            const juce::int64 step = juce::jmax<juce::int64> (1, (s1 - s0) / 256);
            for (int c = 0; c < 2; ++c)
            {
                float lo = a.getSample (c, s0), hi = lo;                  // [pcm]
                for (auto i = s0; i < s1 && i < n; i += step) { const float d = a.getSample (c, i); lo = juce::jmin (lo, d); hi = juce::jmax (hi, d); }
                m.wmin[c][x] = juce::jlimit (-1.0f, 1.0f, lo); m.wmax[c][x] = juce::jlimit (-1.0f, 1.0f, hi);
            }
        }
        m.wave_has = 1;
    }

    void refresh()
    {
        m.home = &app.model;
        auto* s = svc();
        m.recordable = 0; m.temp = 0;
        for (int t = 0; t < 16; ++t)
        {
            const bool sample = isSampleTrack (t);
            const bool hasFile = app.project != nullptr && app.project->tracks[t].sample != nullptr;
            const bool temp = s != nullptr && s->live[t].data != nullptr && ! s->live[t].saved;
            if (sample && ! hasFile) m.recordable |= 1u << t;               // [sampling2] stock: an unsaved take is no longer RECORDABLE
            if (temp) m.temp |= 1u << t;
            if (temp) std::snprintf (app.model.track[t].name, sizeof app.model.track[t].name, "%s", s->live[t].name.toRawUTF8());
        }
        const bool rec = recTrack >= 0;
        m.ticks = kTicks[juce::jlimit (0, 8, lenIndex)];
        m.text_mode = lenIndex <= 1 || lenIndex == 8;
        m.recording = rec ? 1 : 0;
        m.multi = multi;
        const int sel = app.model.selected;
        bool anyTake = false, anySample = false;
        for (int t = 0; t < 16; ++t)
            if (targets() >> t & 1u) { anyTake |= s != nullptr && s->live[t].data != nullptr && ! s->live[t].saved; anySample |= isSampleTrack (t); }
        m.clear_on = ! rec && anySample;                                     // stock: a selected sample track
        m.save_on = ! rec && anyTake;
        m.wave = wave ? 1 : 0;
        if (wave)
        {
            const bool temp = m.temp >> sel & 1u;
            waveName = temp ? s->live[sel].name : (app.project != nullptr ? app.project->tracks[sel].file.getFileNameWithoutExtension() : juce::String());
            m.wave_name = waveName.toRawUTF8(); m.wave_red = temp ? 1 : 0;
        }
        auto k = [this] (int i, const char* label, const juce::String& v, bool dim)
        {
            m.knob[i].label = label; m.knob[i].gauge = 0; m.knob[i].dim = dim ? 1 : 0;
            std::snprintf (m.knob[i].value, sizeof m.knob[i].value, "%s", v.toRawUTF8());
        };
        for (auto& kn : m.knob) { kn.label = nullptr; kn.value[0] = 0; }
        k (0, "p0756_parametername", lenText (lenIndex), rec);              // stock: dim while a take runs
        k (1, "p0841_parametername", loopAfter ? "ON" : "OFF", false);
        k (2, "p0685_parametername", "< >", rec || ! hasTake (sel));       // stock: lit with a take
        k (5, "p0834_parametername", inputMonitor ? "ON" : "OFF", false);
    }

    void updateMeters()
    {
        float l, r;
        svc()->tap.takePeaks (l, r);
        const float in = livesamp_meter_px (smpui::peakMilliDb (juce::jmax (l, r)));
        float ml, mr;
        app.engine.takeMeterPeaks (ml, mr);                                  // HOME's master meter is not shown here
        const float out = livesamp_meter_px (smpui::peakMilliDb (juce::jmax (ml, mr)));
        const float b0 = m.in_bar[0], o0 = m.out_bar[0], p0 = m.in_bar[1], q0 = m.out_bar[1];
        // [sampling2] bar + 2-row peak hold (stock captures); the movement = HOME's meter_step scaled to 103 px (UNVERIFIED)
        float ib = m.in_bar[0] * (238.0f / 103.0f), ip = m.in_bar[1] * (238.0f / 103.0f);
        float ob = m.out_bar[0] * (238.0f / 103.0f), op = m.out_bar[1] * (238.0f / 103.0f);
        meter_step (&ib, &ip, in * (238.0f / 103.0f), 0.02f);
        meter_step (&ob, &op, out * (238.0f / 103.0f), 0.02f);
        m.in_bar[0] = ib * (103.0f / 238.0f); m.in_bar[1] = ip * (103.0f / 238.0f);
        m.out_bar[0] = ob * (103.0f / 238.0f); m.out_bar[1] = op * (103.0f / 238.0f);
        if (std::abs (m.in_bar[0] - b0) >= 0.5f || std::abs (m.out_bar[0] - o0) >= 0.5f
            || std::abs (m.in_bar[1] - p0) >= 0.5f || std::abs (m.out_bar[1] - q0) >= 0.5f) repaint ({ 730, 196, 50, 115 });
    }
};
