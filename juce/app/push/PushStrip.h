// [push2r4] Push 2's own settings EMBER16 reads at connect and the touch strip it drives (docs/PUSH2_MAPPING.md 2.4,
// 3.21; [P2] = Ableton push-interface doc/AbletonPush2MIDIDisplayInterface.asc, "Touch Strip", "Statistics",
// "Aftertouch"). Plain C++.
//  - At connect: Get Touch Strip Configuration (0x18), Get Aftertouch Mode (0x1F), Request Statistics (0x1A). Each is
//    asked again every kRetryMs until its reply comes, at most kTries times (UDP loss). Different ids, so they can be in
//    flight together and with the palette reads (0x04).
//  - The strip is taken over only once Push said what it had (0x18 reply): no reply = Push keeps its own strip.
//  - Set Touch Strip Configuration (0x17) is sent only when the wanted flags change; Set Touch Strip LEDs (0x19) only
//    when the 16 packed bytes change, at most every kLedMs.
//  - restoreMessages(): what EMBER16 changed, back to what Push had (0x17 / 0x1E), for the release while the carrier
//    still reaches Push (Home (a): PUSH 2 switched off). The Bridge restores the aftertouch mode itself at BYE.
//  - USB power (0x1A reply p = 0): Push caps its LEDs and backlight; the Core shows a warning.
// UNVERIFIED on hardware: the strip replies / LED rendering and the 0x1A reply through the Bridge.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include "PushLink.h"
#include "PushProto.h"

namespace push
{
// ---- builders / parsers ([P2]) -----------------------------------------------------------------------------------------
// 0x17 flags: bit 0 LEDs by host, 1 host sends sysex, 2 mod wheel, 3 point (else bar), 4 bar from centre, 5 autoreturn,
// 6 autoreturn to centre. 0x68 = Push's default (Push draws a point, springs back to the centre, pitch bend).
namespace strip
{
constexpr int kDefault = 0x68;     // PITCH: Push draws, springs to the centre
constexpr int kHostLeds = 0x03;    // EMBER16 draws (0x19), pitch bend, no autoreturn (REPEAT / USER rows / HOLD)
constexpr int kLeds = 31;          // LED 0 = bottom, 30 = top; brightness 0..7
}
inline int setStripConfig (uint8_t* out, int flags) { const uint8_t a = (uint8_t) (flags & 0x7f); return sysexCmd (out, 0x17, &a, 1); }
inline int getStripConfig (uint8_t* out) { return sysexCmd (out, 0x18, nullptr, 0); }
// 0x19: b0..b14 = LED 2k (bits 2..0) + LED 2k+1 (bits 5..3); b15 = LED 30 (bits 2..0). out: 24 bytes
inline int setStripLeds (uint8_t* out, const uint8_t* leds31)
{
    uint8_t a[16];
    for (int k = 0; k < 15; ++k) a[k] = (uint8_t) ((leds31[2 * k] & 7) | (leds31[2 * k + 1] & 7) << 3);
    a[15] = (uint8_t) (leds31[30] & 7);
    return sysexCmd (out, 0x19, a, 16);
}
inline int requestStats (uint8_t* out, int runId) { const uint8_t a = (uint8_t) (runId & 0x7f); return sysexCmd (out, 0x1a, &a, 1); }
// a reply F0 00 21 1D 01 01 id args.. F7: its id, args at p + 7, nArgs (-1 = not a Push reply)
inline int replyArgs (const uint8_t* p, int n, int& id)
{
    if (n < 8 || std::memcmp (p, kSysexHead, 6) != 0 || p[n - 1] != 0xf7) return -1;
    id = p[6];
    return n - 8;
}

// ---- Push's settings at connect + the strip ---------------------------------------------------------------------------
class PushHw
{
public:
    static constexpr double kHealSec = 1.5;
    static constexpr int kRetryMs = 250, kTries = 4, kLedMs = 30, kRunId = 0x45;   // run ID: ours ('E'); 0 back = rebooted
    void connect (bool sysex)
    {
        *this = PushHw();
        on = sysex;
        for (auto& q : qs) q.left = on ? kTries : 0;
    }
    void disconnect() { on = false; }
    // a sysex from Push: true = one of ours (consumed)
    bool sysex (const uint8_t* p, int n)
    {
        int id = 0;
        const int na = replyArgs (p, n, id);
        if (na < 1) return false;
        // a late reply (after the retries gave up) still counts. 0x18: every get goes out before any 0x17. 0x1F: a retried
        // get is answered after EMBER16's poly set (1): then the restore is skipped (prevAt 1 = nothing to give back)
        if (id == 0x18) { if (on && prevStrip < 0) prevStrip = p[7]; qs[0].left = 0; return true; }
        if (id == 0x1f) { if (on && prevAt < 0) prevAt = p[7]; qs[1].left = 0; return true; }
        if (id == 0x1a && na >= 2) { if (on) { power = p[7]; runId = p[8]; powerNew = true; } qs[2].left = 0; return true; }
        return false;
    }
    // the queries (and their retries); call every tick while connected. Returns messages sent.
    int tick (Transport& t, int dtMs)
    {
        if (! on) return 0;
        int sent = 0;
        for (int i = 0; i < 3; ++i)
        {
            auto& q = qs[i];
            if (q.left <= 0) continue;
            if (q.asked && (q.waitMs += dtMs) < kRetryMs) continue;
            uint8_t m[16];
            t.send (m, i == 0 ? getStripConfig (m) : i == 1 ? getAftertouchMode (m) : requestStats (m, kRunId));
            ++sent;
            if (q.asked) --q.left;
            q.asked = true; q.waitMs = 0;
        }
        return sent;
    }
    bool stripKnown() const { return prevStrip >= 0; }
    // the wanted strip: flags + (host-drawn) the 31 LED levels; sent only on change, the LEDs rate-limited
    void strip (Transport& t, int flags, const uint8_t* leds31, double now)
    {
        if (! on || prevStrip < 0) return;
        uint8_t m[32];
        if (now - healAt >= kHealSec) { healAt = now; sentCfg = -1; }   // a lost 0x17 / 0x19 (UDP) heals: both again
        if (flags != sentCfg) { t.send (m, setStripConfig (m, flags)); sentCfg = flags; ledsSent = false; ++cfgSends; }
        if (! (flags & 1) || leds31 == nullptr) return;
        if (ledsSent && std::memcmp (leds31, lastLeds, sizeof lastLeds) == 0) return;
        if (ledsSent && now - ledAt < kLedMs / 1000.0) return;          // the next paint sends the newest
        std::memcpy (lastLeds, leds31, sizeof lastLeds);
        t.send (m, setStripLeds (m, leds31));
        ledsSent = true; ledAt = now; ++ledSends;
    }
    // what EMBER16 changed, back as Push had it (only what was read and changed)
    std::vector<uint8_t> restoreMessages (bool aftertouchSet) const
    {
        std::vector<uint8_t> v;
        uint8_t m[16];
        if (prevStrip >= 0 && sentCfg >= 0 && sentCfg != prevStrip) { const int n = setStripConfig (m, prevStrip); v.insert (v.end(), m, m + n); }
        if (aftertouchSet && prevAt >= 0 && prevAt != 1) { const int n = setAftertouchMode (m, prevAt != 0); v.insert (v.end(), m, m + n); }
        return v;
    }
    bool onUsbPower() const { return power == 0; }
    bool takePowerNews() { const bool b = powerNew; powerNew = false; return b; }
    int prevStrip = -1, prevAt = -1, power = -1, runId = -1;
    int sentCfg = -1, cfgSends = 0, ledSends = 0;
private:
    struct Query { int left = 0, waitMs = 0; bool asked = false; };
    Query qs[3];                     // 0x18, 0x1F, 0x1A
    bool on = false, ledsSent = false, powerNew = false;
    uint8_t lastLeds[strip::kLeds] {};
    double ledAt = -1e9, healAt = -1e9;
};

// The LEDs EMBER16 draws for an SP-16 strip MODE (spec 3.21): pos 0..127, shown = touched or a HOLD value kept.
//  PITCH (+ HOLD): a point at the value (7). REPEAT: the zone of the stock rates (pos 0..15 1/4, 16..64 1/8,
//  65..111 1/16, 112..127 1/32) at 7. USER1 / USER2: a bar from the bottom at 3, the value LED at 7. Not shown: dark,
//  PITCH: the centre point dim (as the SP-16's idle centre).
inline void stripLeds (int mode, int pos, bool shown, uint8_t* out31)
{
    std::memset (out31, 0, strip::kLeds);
    pos = pos < 0 ? 0 : pos > 127 ? 127 : pos;
    const int li = pos * 30 / 127;
    if (! shown) { if (mode == 0) out31[15] = 2; return; }
    if (mode == 0) { out31[li] = 7; return; }
    if (mode == 1)
    {
        const int z = pos <= 15 ? 0 : pos <= 64 ? 1 : pos <= 111 ? 2 : 3;
        const int a = z * strip::kLeds / 4, b = (z + 1) * strip::kLeds / 4;
        for (int i = a; i < b; ++i) out31[i] = 7;
        return;
    }
    for (int i = 0; i < li; ++i) out31[i] = 3;
    out31[li] = 7;
}
} // namespace push
