// [push2] Push as a second SP-16 panel (spec 3.0 "SP-16 MIRROR", 1.1): what the Push modes hand to the panel is merged
// into the 5 ms panel_state_t in Shell::pollPanel(), right after panel_take(), where the test builds' driveInput() sits.
// Pages, PadModes and the sequencer then see ordinary panel input, app.held ("shift") included.
//  - buttons: ORed with the real panel. A press and its release inside one poll still give one poll with the button
//    down (the release is applied at the next merge), as driveInput's releaseNext.
//  - encoders: Push ticks (about 210 a turn) -> panel detents, one per `ticksPerDetent` (2.1, PUSH KNOB SPEED), into
//    enc_delta and enc_fast (pages read either; no acceleration on Push turns) and enc_fast_n.
//  - pads: SP-16 pad events with Push's velocity kept beside them (velocity(e)): Shell prefers it to
//    padsense_velocity(value). A pad the real panel holds belongs to the real panel: Push presses / releases of that
//    index are dropped. pad_events[32] is never overrun (the rest waits for the next poll).
//  - strip: Push's strip value replaces the real one while Push touches it (contact bit 15).
//  - pressure: 0..127 -> pad_value 0..1023 for the pads Push holds (atUi.poll reads it).
//  - releaseAll(): BYE, a lost heartbeat, a disconnect: everything Push holds goes up at the next merge.
// Plain C++: panel_state_t comes from src/sp16.h (a C header). Button ids are resolved by name through the function
// Shell passes (AppContext::buttonIndex); the tests pass their own table.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
extern "C" {
#include "../../../src/sp16.h"
}

namespace push
{
class Panel
{
public:
    using ButtonIndex = int (*) (const char*);
    explicit Panel (ButtonIndex resolver = nullptr) : index (resolver) {}
    void setResolver (ButtonIndex r) { index = r; }
    int ticksPerDetent = 7;                                    // PUSH KNOB SPEED: SLOW 10 / NORMAL 7 / FAST 4 (2.1)

    // ---- from the Push modes ---------------------------------------------------------------------------------------
    void button (const char* name, bool down)
    {
        const int i = index != nullptr ? index (name) : -1;
        if (i < 0 || i >= PANEL_BUTTONS) return;
        if (down) { held[i] = 1; pressedSince[i] = 1; releaseLater[i] = 0; }
        else if (held[i]) { if (pressedSince[i]) releaseLater[i] = 1; else held[i] = 0; }
    }
    bool buttonHeld (const char* name) const { const int i = index != nullptr ? index (name) : -1; return i >= 0 && i < PANEL_BUTTONS && held[i]; }
    // knob 0..5 = SP-16 knobs 1-6, 6 = the big selector; fine = every tick one detent (Select held, 2.1)
    // shiftLayer (DEVICE bank 2, 3.5): the poll that carries these detents reads SHIFT as held (shiftLayerThisPoll(),
    // which the Shell ORs into app.held("shift")), but no SHIFT press / release reaches ps.buttons: no shift EDGE
    void encoder (int knob, int ticks, bool fine, bool shiftLayer = false)
    {
        if (knob < 0 || knob > 6 || ticks == 0) return;
        if (shiftLayer) detShift[knob] = true;
        if (fine) { detents[knob] += ticks; acc[knob] = 0; return; }
        acc[knob] += ticks;
        const int n = acc[knob] / ticksPerDetent;               // toward zero: a direction change starts over
        if (n != 0) { detents[knob] += n; acc[knob] -= n * ticksPerDetent; }
    }
    // The selector / tempo-like controls that move one detent per tick, whatever the speed
    void detent (int knob, int n) { if (knob >= 0 && knob <= 6) detents[knob] += n; }
    void pad (int k, bool down, int velocity127)
    {
        if (k < 0 || k > 15 || nq >= kQueue) return;
        q[nq++] = { (uint8_t) k, (uint8_t) down, (uint8_t) (velocity127 < 1 ? 1 : velocity127 > 127 ? 127 : velocity127) };
    }
    void pressure (int k, int value127) { if (k >= 0 && k < 16) press[k] = value127 < 0 ? 0 : value127 > 127 ? 127 : value127; }
    void strip (int pos127) { stripPos = pos127 < 0 ? 0 : pos127 > 127 ? 127 : pos127; }
    void stripTouch (bool on) { stripOn = on; }
    void releaseAll()
    {
        for (int i = 0; i < PANEL_BUTTONS; ++i) if (held[i]) { if (pressedSince[i]) releaseLater[i] = 1; else held[i] = 0; }
        for (int k = 0; k < 16; ++k) if (padHeld[k]) pad (k, false, 1);
        stripOn = false;
        for (int k = 0; k < 7; ++k) acc[k] = 0;
    }
    bool active() const
    {
        if (nq > 0 || stripOn) return true;
        for (int i = 0; i < 7; ++i) if (detents[i] != 0) return true;
        for (int i = 0; i < PANEL_BUTTONS; ++i) if (held[i] || releaseLater[i]) return true;
        for (int k = 0; k < 16; ++k) if (padHeld[k]) return true;
        return false;
    }

    // ---- into the panel state (UI thread, 5 ms) ---------------------------------------------------------------------
    // [pushpage] page != nullptr: Push has its own page. What turns or works a page (knobs, selector, BACK, SHIFT) goes there
    // and never to the SP-16's panel; the rest (PLAY, REC, TRACK, PATTERN, strip ...) is the SP-16's as before. SHIFT for
    // Push's SP-16 combinations (Shift + Record = SHIFT + TRACK): needsShift().
    bool needsShift() const
    {
        if (! buttonHeld ("shift")) return false;
        for (const char* n : { "track", "pattern", "rec" }) if (const int i = index != nullptr ? index (n) : -1; i >= 0 && (held[i] || upNow[i])) return true;
        return false;
    }
    void merge (panel_state_t& ps, panel_state_t* page = nullptr)
    {
        std::memset (upNow, 0, sizeof upNow);
        const int own[3] = { index != nullptr ? index ("back") : -1, index != nullptr ? index ("selector") : -1, index != nullptr ? index ("shift") : -1 };
        for (int i = 0; i < PANEL_BUTTONS; ++i)
        {
            if (releaseLater[i]) upNow[i] = 1;
            if (held[i]) (page != nullptr && (i == own[0] || i == own[1] || i == own[2]) ? *page : ps).buttons[i] = 1;
            pressedSince[i] = 0;
            if (releaseLater[i]) { releaseLater[i] = 0; held[i] = 0; }   // seen down for one poll: up at the next
        }
        shiftNow = false;
        for (int k = 0; k < 7; ++k)
            if (detents[k] != 0)
            {
                shiftNow |= detShift[k];
                detShift[k] = false;
                auto& to = page != nullptr ? *page : ps;
                to.enc_delta[k] += detents[k];
                to.enc_fast[k] += detents[k];
                to.enc_fast_n[k] += std::abs (detents[k]);
                detents[k] = 0;
            }
        nPush = 0;
        int used = 0;
        for (; used < nq && ps.n_pad_events < 32; ++used)
        {
            const auto& e = q[used];
            if (ps.pad_on[e.k]) { if (! e.down) padHeld[e.k] = false; continue; }   // the real pad owns that index
            if (e.down == padHeld[e.k]) continue;                                    // no double press / release
            padHeld[e.k] = e.down;
            const int n = ps.n_pad_events++;
            ps.pad_events[n].pad = e.k; ps.pad_events[n].down = e.down;
            ps.pad_events[n].value = (uint16_t) (e.vel * 1023 / 127);
            pushEvent[nPush] = n; pushVel[nPush] = e.vel; ++nPush;
        }
        if (used > 0) { std::memmove (q, q + used, sizeof (q[0]) * (size_t) (nq - used)); nq -= used; }
        for (int k = 0; k < 16; ++k)
            if (padHeld[k] && ! ps.pad_on[k])
            {
                ps.pad_on[k] = 1;                                // a held Push pad reads as held (aftertouch, REPEAT)
                ps.pad_value[k] = (uint16_t) (press[k] * 1023 / 127);
                ps.pad_pressure[k] = ps.pad_value[k];
            }
        if (stripOn) ps.strip_value = 0x8000 | stripPos;
    }
    // Push's velocity (1..127) for pad event e of the state merge() just filled, -1 = a real pad
    int velocity (int e) const { for (int i = 0; i < nPush; ++i) if (pushEvent[i] == e) return pushVel[i]; return -1; }
    bool padIsHeld (int k) const { return k >= 0 && k < 16 && padHeld[k]; }
    bool shiftLayerThisPoll() const { return shiftNow; }
private:
    static constexpr int kQueue = 64;
    struct Q { uint8_t k, down, vel; };
    ButtonIndex index;
    uint8_t held[PANEL_BUTTONS] {}, pressedSince[PANEL_BUTTONS] {}, releaseLater[PANEL_BUTTONS] {}, upNow[PANEL_BUTTONS] {};
    int acc[7] {}, detents[7] {};
    bool detShift[7] {}, shiftNow = false;
    Q q[kQueue] {};
    int nq = 0;
    bool padHeld[16] {};
    int press[16] {};
    int pushEvent[32] {}, pushVel[32] {}, nPush = 0;
    int stripPos = 0;
    bool stripOn = false;
public:
    bool stripHeld() const { return stripOn; }                  // [pushpage]
};
} // namespace push
