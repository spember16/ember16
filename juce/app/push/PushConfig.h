// [push2] Push choices, one place. The defaults answer the spec's open questions (docs/PUSH2_MAPPING.md section 10) with
// the recommended choice until the user decides; each one is a single field here. They are machine settings: when the
// Setup > PUSH rows land (spec 3.20) they are kept in EMBER16's own settings file (Settings.h, sp16app_settings.xml),
// never in the project (.prj stays stock).
#pragma once

namespace push
{
struct Config
{
    // Q1 Session pads: OneTrack = the pad makes ONE track play that pattern's steps from the next BAR (Live's clip
    // launch; transient: any pattern / scene change resets it, never saved, stock 1.60 never sees it;
    // Sequencer::launchTrack, tested against the real sequencer in UISWEEP_ONLY=pushnav). WholePattern = the pad queues
    // the whole pattern row (as its scene button). [push2nav] 2026-12-20: OneTrack (approved design item 3).
    enum class SessionLaunch { OneTrack, WholePattern };
    SessionLaunch sessionLaunch = SessionLaunch::OneTrack;
    // Q2 Shift: true = Push Shift is the SP-16 SHIFT (SHIFT layer, SHIFT + REC undo ...) and fine control is on Select;
    // false = Live's meaning (Shift = fine), the SP-16 SHIFT then has no Push button in these modes.
    bool shiftIsSp16Shift = true;
    // Q3 Home (b) carrier: the EMBERLINE Bridge on the network (B1, NetTransport), wired network assumed. Other carriers
    // (B2 MIDI wrapper, B3 Live routing) are other Transports, not a switch here.
    // Q5 The SP-16 screen follows Push's pad mode (Session -> SCENE MANAGER, Drums -> SEQUENCE full page) ...
    bool screenFollows = true;
    // ... except while someone plays on the SP-16 itself: no page switch when the SP-16's own panel was used within the
    // last localHoldSec seconds.
    double localHoldSec = 4.0;
    // Q6 (exchange folder) does not touch this layer.
    // PUSH KNOB SPEED (spec 2.1): Push encoder ticks per SP-16 knob detent: SLOW 10 / NORMAL 7 / FAST 4
    int ticksPerDetent = 7;
    // [push2flow] ENCODER FEEL (the user, live 2026-12-20: "acceleration is far too strong": a MIX volume went 120 -> 0
    // in a few seconds, at 2 ticks a step = 105 steps a turn). A Push message carries the ticks moved since the last one
    // (~210 a turn); one value step per stepTicks() ticks (NORMAL 3: ~70 steps a turn, a 0-127 sweep in ~1.8 turns, as
    // Live), linear: a fast turn travels as far as a slow one. encAccel ON keeps every tick up to accelCap() a message
    // (16: only a glitch is cut); OFF counts one tick a message (a fast spin moves less). Fine (touch-and-hold, Select
    // held; MIX also Shift held) = 4x finer. Settings: pushEncSpeed, pushEncAccel.
    enum class EncSpeed { Slow, Normal, Fast };
    EncSpeed encSpeed = EncSpeed::Normal;
    bool encAccel = true;                                      // off: every message counts one tick, whatever the spin
    int stepTicks() const { return encSpeed == EncSpeed::Slow ? 4 : encSpeed == EncSpeed::Fast ? 2 : 3; }
    int accelCap() const { return encAccel ? 16 : 1; }
    int shape (int ticks) const { const int c = accelCap(); return ticks > c ? c : ticks < -c ? -c : ticks; }
    // Drums: a step pad held this long is a hold (STEP DETAIL, later), not a tap: no toggle on release
    double stepHoldSec = 0.4;
    // [push2look] the Push screen theme (PUSH2_UX 3.1): DARK (default; Push's body is black) or DAY (the profile's
    // "Push screen theme")
    bool screenDay = false;
    // [push2w2] Push Setup (Setup button): Push's own pad curve (0 SOFT, 1 NORMAL, 2 HARD), LED brightness 0..127, display
    // backlight 0..255 ([P2] sysex 0x20 / 0x06 / 0x08), sent on change. [push2dec] Machine settings, kept in EMBER16's own
    // settings file (Settings.h pushPadCurve ...; never the project): `hwSet` = the user changed one of the three on the
    // Setup page once, so the saved values go to Push at every connect; never changed = Push / Live's own values stay.
    int padCurve = 1, ledBrightness = 127, displayBrightness = 255;
    bool hwSet = false;
    // [push2dec] Quantize (Live: Quantize To + Amount; Shift + Quantize = the settings): grid index (PushEdit.h
    // quantGridBeats: 0 1/4, 1 1/8, 2 1/8T, 3 1/16, 4 1/16T, 5 1/32) and amount 0..100 %. Settings: pushQuantize*.
    int quantGrid = 3, quantAmount = 100;
    // [push2anim] the profile's "Push screen animation": FULL (default: eased values, fades, page slides, the playhead
    // sweep, beat pulse, live pictures; <= 30 frames a second while something moves) / REDUCED (no easing, fades or
    // slides; the playhead, beat counter and pictures update <= 10 times a second) / OFF (the static screen). Any
    // setting: no change on screen = no frames sent.
    enum class ScreenAnim { Full, Reduced, Off };
    ScreenAnim screenAnim = ScreenAnim::Full;
};
} // namespace push
