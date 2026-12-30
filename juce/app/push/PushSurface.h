// [push2] What Push shows: the LED cache with a diff flush, the rolling keyframe, and the palette takeover (spec 2.5 /
// 2.6 / 5.1 step 3). Plain C++.
//  - Modes write the wanted colour of every LED each refresh (set / setCc); flush() sends only what differs from what
//    Push was last sent, at most `budget` messages a call (2.6: 200 per 10 ms on the network).
//  - Every 100 ms of connected time, 1/16 of the LEDs are re-sent whatever their state (a lost UDP LED message heals in
//    1.6 s, 5.3 "Loss handling").
//  - Palette: where sysex reaches Push, every entry EMBER16 writes is first read (0x04, one request in flight at a time,
//    [P2] "wait for the reply"), then written with Push's own w (white level) and reapplied once (0x05). The Bridge
//    writes the saved entries back at BYE (5.1 step 5); restoreMessages() gives the same bytes for Home (a).
//  - Without sysex the colours map to Push's guaranteed indices (fallbackIndex).
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include "PushLink.h"

namespace push
{
class Surface
{
public:
    static constexpr int kNone = 0xff;                         // "not known": always (re)sent
    // ---- what the modes want -----------------------------------------------------------------------------------------
    // colour = an EMBER16 palette index (col::) for pads and RGB buttons, a white level (col::W*) for white buttons
    void setNote (int n, int colour) { if (n >= 0 && n < 128) want[0][n] = (uint8_t) (colour & 0x7f); }
    void setCc (int c, int colour) { if (c >= 0 && c < 128) want[1][c] = (uint8_t) (colour & 0x7f); }
    int wantNote (int n) const { return want[0][n & 127]; }
    int wantCc (int c) const { return want[1][c & 127]; }
    void clearAll() { std::memset (want, 0, sizeof want); }
    // Only the LEDs that exist ([MAP]): pads 36..99, the buttons that light. Others are never sent.
    static bool noteLit (int n) { return isPad (n); }
    static bool ccLit (int c)
    {
        static const uint8_t lit[] = { 3, 9, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 35, 36, 37, 38, 39, 40, 41,
                                       42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62,
                                       63, 85, 86, 87, 88, 89, 90, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112,
                                       113, 116, 117, 118, 119 };
        for (uint8_t x : lit) if (x == c) return true;
        return false;
    }
    // The RGB buttons (spec 2.3 LED column); every other lit button is white
    static bool ccRgb (int c)
    {
        return (c >= cc::LowerFirst && c <= cc::LowerLast) || (c >= cc::UpperFirst && c <= cc::UpperLast) || isScene (c)
            || c == cc::Mute || c == cc::Solo || c == cc::StopClip || c == cc::Automate || c == cc::Record || c == cc::Play;
    }
    // ---- connection ----------------------------------------------------------------------------------------------------
    // A (re)connect: everything is unknown on Push, the palette takeover starts again.
    void connect (unsigned carrierCaps)
    {
        caps = carrierCaps;
        std::memset (sent, kNone, sizeof sent);
        keyPos = 0; keyClock = 0;
        pal = (caps & kCapSysex) ? PalState::Reading : PalState::Off;
        palNext = 1; palWaiting = false; palSaved.clear(); palWaitMs = 0; palTries = 0;
    }
    static constexpr int kPalRetryMs = 250, kPalTries = 4;
    void disconnect() { caps = 0; pal = PalState::Off; }
    bool usesPalette() const { return pal == PalState::Done; }
    bool paletteGaveUp() const { return pal == PalState::Off && caps != 0 && (caps & kCapSysex); }
    bool paletteBusy() const { return pal == PalState::Reading; }
    // A sysex from Push (the 0x04 replies)
    void sysex (const uint8_t* p, int n)
    {
        PaletteEntry e;
        if (pal != PalState::Reading || ! palWaiting || ! parsePaletteReply (p, n, e) || e.idx != palNext) return;
        palSaved.push_back (e);
        palWaiting = false; palTries = 0;
        ++palNext;
    }
    // ---- output --------------------------------------------------------------------------------------------------------
    // Called from the UI tick while connected. dtMs = time since the last call (keyframe clock). Returns messages sent.
    int flush (Transport& t, int budget, int dtMs)
    {
        if (caps == 0) return 0;
        int sentN = 0;
        uint8_t buf[512];
        int len = 0;
        const auto put = [&] (const uint8_t* p, int n) { if (len + n > (int) sizeof buf) { t.send (buf, len); len = 0; } std::memcpy (buf + len, p, (size_t) n); len += n; };
        if (pal == PalState::Reading && palWaiting && (palWaitMs += dtMs) >= kPalRetryMs)
        {   // a lost request or reply (UDP): ask again; after kPalTries the takeover gives up and the fallback colours stay
            palWaiting = false; palWaitMs = 0;
            if (++palTries >= kPalTries) { pal = PalState::Off; palSaved.clear(); std::memset (sent, kNone, sizeof sent); }
        }
        if (pal == PalState::Reading)
        {
            if (! palWaiting && palNext <= col::Last)
            {
                uint8_t m[16];
                put (m, getPaletteEntry (m, palNext));
                palWaiting = true; palWaitMs = 0;
                ++sentN;
            }
            else if (palNext > col::Last)
            {
                for (const auto& e : palSaved)
                {
                    const Rgb c = paletteRgb (e.idx);
                    uint8_t m[20];
                    put (m, setPaletteEntry (m, e.idx, c.r, c.g, c.b, e.w));
                }
                uint8_t m[8];
                put (m, reapplyPalette (m));
                sentN += (int) palSaved.size() + 1;
                pal = PalState::Done;
                std::memset (sent, kNone, sizeof sent);        // colours sent before the palette: send again
            }
        }
        if (keyClock += dtMs; keyClock >= 100)                  // rolling keyframe: 16 slices of the 256 ids
        {
            keyClock = 0;
            for (int i = 0; i < 16; ++i) { const int id = keyPos * 16 + i; sent[id >> 7][id & 127] = kNone; }
            keyPos = (keyPos + 1) & 15;
        }
        for (int kind = 0; kind < 2; ++kind)
            for (int i = 0; i < 128 && sentN < budget; ++i)
            {
                if (kind == 0 ? ! noteLit (i) : ! ccLit (i)) continue;
                const uint8_t w = want[kind][i];
                if (sent[kind][i] == w) continue;
                const bool rgb = kind == 0 || ccRgb (i);
                const int colour = rgb && pal != PalState::Done ? fallbackIndex (w) : w;
                const uint8_t m[3] = { (uint8_t) (kind == 0 ? 0x90 : 0xb0), (uint8_t) i, (uint8_t) colour };   // channel 0: static
                put (m, 3);
                sent[kind][i] = w;
                ++sentN;
            }
        if (len > 0) t.send (buf, len);
        return sentN;
    }
    // Native animation (2.6: channels 1..15 + START / clock to Push) is not used yet: EMBER16 times its own blinking.
    // The saved entries' write-back (Home (a) at release; the Bridge does the same at BYE in Home (b)).
    std::vector<uint8_t> restoreMessages() const
    {
        std::vector<uint8_t> v;
        uint8_t m[20];
        for (const auto& e : palSaved) { const int n = setPaletteEntry (m, e.idx, e.r, e.g, e.b, e.w); v.insert (v.end(), m, m + n); }
        if (! palSaved.empty()) { const int n = reapplyPalette (m); v.insert (v.end(), m, m + n); }
        return v;
    }
private:
    enum class PalState { Off, Reading, Done };
    unsigned caps = 0;
    uint8_t want[2][128] {}, sent[2][128] {};
    int keyPos = 0, keyClock = 0;
    PalState pal = PalState::Off;
    int palNext = 1;
    bool palWaiting = false;
    int palWaitMs = 0, palTries = 0;
    std::vector<PaletteEntry> palSaved;
};
} // namespace push
