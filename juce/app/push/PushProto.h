// [push2] Ableton Push 2: the protocol layer (docs/PUSH2_MAPPING.md sections 2.1-2.5, 5.3-5.4). Plain C++ (no JUCE), so
// tools/push_test.cpp builds it with bare clang++.
//  - the control numbers ([MAP] Push2-map.json, every number checked against it in the spec, section 11);
//  - the inbound MIDI parser (2.1 rules: 90 nn 00 = release, relative encoders, pitch bend or CC 1 strip, channel or poly
//    pressure, running status, sysex collected whole);
//  - the sysex builders EMBER16 needs in Home (b) (palette 0x03 / 0x04 / 0x05, aftertouch mode 0x1E / 0x1F);
//  - the EMBER16 palette (2.5) computed from PadCore.h kLampBright;
//  - the B1 network framing between the EMBERLINE Bridge and EMBER16 (5.3 / 5.4): VBAN SERIAL packets named PUSH2-IN,
//    PUSH2-OUT, PUSH2-CTL. The Bridge has no Push code yet: these functions ARE the wire format it must speak.
#pragma once
#include <cstdint>
#include <cstring>
#include <cstdio>

namespace push
{
// ---- [MAP] numbers ---------------------------------------------------------------------------------------------------
namespace cc
{
constexpr int TapTempo = 3, Metronome = 9, Tempo = 14, Swing = 15, LowerFirst = 20, LowerLast = 27, Master = 28,
              StopClip = 29, Setup = 30, Layout = 31, Convert = 35, SceneBottom = 36, SceneTop = 43, Left = 44,
              Right = 45, Up = 46, Down = 47, Select = 48, Shift = 49, Note = 50, Session = 51, AddDevice = 52,
              AddTrack = 53, OctaveDown = 54, OctaveUp = 55, Repeat = 56, Accent = 57, Scale = 58, User = 59, Mute = 60,
              Solo = 61, PageLeft = 62, PageRight = 63, Pedal1 = 64, Pedal2 = 69, Enc1 = 71, Enc8 = 78, MasterEnc = 79,
              Play = 85, Record = 86, New = 87, Duplicate = 88, Automate = 89, FixedLength = 90, UpperFirst = 102,
              UpperLast = 109, Device = 110, Browse = 111, Mix = 112, Clip = 113, Quantize = 116, DoubleLoop = 117,
              Delete = 118, Undo = 119, ModWheel = 1;
}
namespace note
{
constexpr int TouchEnc1 = 0, TouchEnc8 = 7, TouchMaster = 8, TouchSwing = 9, TouchTempo = 10, TouchStrip = 12,
              PadFirst = 36, PadLast = 99;
}
// The 8x8 grid ([MAP] layout.XY, spec 2.2): row 0 = top, col 0 = left.
inline int padNote (int row, int col) { return note::PadFirst + 8 * (7 - row) + col; }
inline bool isPad (int n) { return n >= note::PadFirst && n <= note::PadLast; }
inline int padRow (int n) { return 7 - (n - note::PadFirst) / 8; }
inline int padCol (int n) { return (n - note::PadFirst) % 8; }
// SP-16 pad k (0 = bottom-left of the 4x4) in Push's bottom-left quadrant (2.2)
inline int sp16PadNote (int k) { return note::PadFirst + 8 * (k / 4) + (k % 4); }
// Scene button i (0 = top .. 7 = bottom) = CC 43 .. 36 (2.3 note: keyed by position, not by the printed label)
inline int sceneCc (int i) { return cc::SceneTop - i; }
inline bool isScene (int c) { return c >= cc::SceneBottom && c <= cc::SceneTop; }
inline int sceneIndex (int c) { return cc::SceneTop - c; }
inline bool isEncoderCc (int c) { return c == cc::Tempo || c == cc::Swing || (c >= cc::Enc1 && c <= cc::MasterEnc); }

// ---- events ------------------------------------------------------------------------------------------------------------
struct Event
{
    enum Type : uint8_t { None, PadDown, PadUp, PadPressure, ChannelPressure, ButtonDown, ButtonUp, Encoder, TouchOn,
                          TouchOff, Strip, Sysex };
    Type type = None;
    int num = 0;        // pad note 36..99 / button CC / encoder CC / touch note
    int value = 0;      // velocity 1..127, pressure 0..127, encoder delta (+ right), strip 0..127 (position, 0 bottom)
};

// Inbound parser: bytes from Push (any chunking) -> events. Status bytes of any channel are accepted: Push sends on
// channel 1, a forwarder may re-channel (B2 / B3 use channel 16; the demux in front of us chose the bytes already).
// Realtime bytes (F8..FF) are skipped wherever they appear. A sysex message is kept whole (up to kSysexMax bytes) and
// reported once as an Event::Sysex; sysex() gives its bytes until the next feed.
class Parser
{
public:
    static constexpr int kSysexMax = 64;
    template <typename Fn> void feed (const uint8_t* p, int n, Fn&& emit)
    {
        for (int i = 0; i < n; ++i)
        {
            const uint8_t b = p[i];
            if (b >= 0xf8) continue;                                     // realtime: never inside our state
            if (b == 0xf0) { inSysex = true; sysLen = 0; sysOver = false; put (b); continue; }
            if (inSysex)
            {
                if (b == 0xf7) { put (b); inSysex = false; if (! sysOver) { Event e; e.type = Event::Sysex; e.value = sysLen; emit (e); } continue; }
                if (b & 0x80) { inSysex = false; }                       // a status inside sysex ends it (malformed): fall through
                else { put (b); continue; }
            }
            if (b & 0x80)
            {
                if (b >= 0xf0) { status = 0; continue; }                 // other system common: drop, no running status
                status = b; have = 0; continue;
            }
            if (status == 0) continue;
            d[have++] = b;
            const int hi = status & 0xf0;
            const int need = (hi == 0xc0 || hi == 0xd0) ? 1 : 2;
            if (have < need) continue;
            have = 0;
            Event e;
            switch (hi)
            {
                case 0x90:
                case 0x80:
                {
                    const bool on = hi == 0x90 && d[1] > 0;              // 2.1: also accept 90 nn 00 as a release
                    e.num = d[0];
                    if (isPad (d[0])) { e.type = on ? Event::PadDown : Event::PadUp; e.value = d[1]; }
                    else if (d[0] <= note::TouchTempo || d[0] == note::TouchStrip) e.type = on ? Event::TouchOn : Event::TouchOff;
                    else continue;
                    break;
                }
                case 0xb0:
                    e.num = d[0];
                    if (d[0] == cc::ModWheel) { e.type = Event::Strip; e.value = d[1]; }          // strip as CC 1 (config bit 2)
                    else if (isEncoderCc (d[0])) { e.type = Event::Encoder; e.value = d[1] < 64 ? d[1] : d[1] - 128; if (e.value == 0) continue; }
                    else { e.type = d[1] ? Event::ButtonDown : Event::ButtonUp; e.value = d[1]; }
                    break;
                case 0xa0: e.type = Event::PadPressure; e.num = d[0]; e.value = d[1]; if (! isPad (d[0])) continue; break;
                case 0xd0: e.type = Event::ChannelPressure; e.value = d[0]; break;
                case 0xe0: e.type = Event::Strip; e.value = ((d[1] << 7) | d[0]) >> 7; break;     // 14-bit 0..16320 -> 0..127
                default: continue;                                       // C0 program change: nothing on Push
            }
            emit (e);
        }
    }
    const uint8_t* sysex() const { return sys; }
    int sysexLen() const { return sysLen; }
    void reset() { status = 0; have = 0; inSysex = false; sysLen = 0; }
private:
    void put (uint8_t b) { if (sysLen < kSysexMax) sys[sysLen++] = b; else sysOver = true; }
    uint8_t status = 0, d[2] {};
    int have = 0;
    bool inSysex = false, sysOver = false;
    uint8_t sys[kSysexMax] {};
    int sysLen = 0;
};

// ---- sysex ([P2] "Command List", spec 2.4) ----------------------------------------------------------------------------
constexpr uint8_t kSysexHead[6] = { 0xf0, 0x00, 0x21, 0x1d, 0x01, 0x01 };
inline int sysexCmd (uint8_t* out, uint8_t id, const uint8_t* args, int n)
{
    std::memcpy (out, kSysexHead, 6);
    out[6] = id;
    if (n > 0) std::memcpy (out + 7, args, (size_t) n);
    out[7 + n] = 0xf7;
    return 8 + n;
}
// 0x03 Set LED Color Palette Entry: index, r g b w as LSB (7 bits) + MSB (1 bit) each ([P2], checked 2026-12-17)
inline int setPaletteEntry (uint8_t* out, int idx, int r, int g, int b, int w)
{
    const uint8_t a[9] = { (uint8_t) (idx & 0x7f), (uint8_t) (r & 0x7f), (uint8_t) ((r >> 7) & 1), (uint8_t) (g & 0x7f),
                           (uint8_t) ((g >> 7) & 1), (uint8_t) (b & 0x7f), (uint8_t) ((b >> 7) & 1), (uint8_t) (w & 0x7f),
                           (uint8_t) ((w >> 7) & 1) };
    return sysexCmd (out, 0x03, a, 9);
}
inline int getPaletteEntry (uint8_t* out, int idx) { const uint8_t a = (uint8_t) (idx & 0x7f); return sysexCmd (out, 0x04, &a, 1); }
inline int reapplyPalette (uint8_t* out) { return sysexCmd (out, 0x05, nullptr, 0); }
inline int setAftertouchMode (uint8_t* out, bool poly) { const uint8_t a = poly ? 1 : 0; return sysexCmd (out, 0x1e, &a, 1); }
inline int getAftertouchMode (uint8_t* out) { return sysexCmd (out, 0x1f, nullptr, 0); }
// The reply to 0x04: F0 00 21 1D 01 01 04 ii rL rM gL gM bL bM wL wM F7 -> true + the entry
struct PaletteEntry { int idx = -1, r = 0, g = 0, b = 0, w = 0; };
inline bool parsePaletteReply (const uint8_t* p, int n, PaletteEntry& e)
{
    if (n != 17 || std::memcmp (p, kSysexHead, 6) != 0 || p[6] != 0x04 || p[16] != 0xf7) return false;
    e.idx = p[7]; e.r = p[8] | (p[9] & 1) << 7; e.g = p[10] | (p[11] & 1) << 7; e.b = p[12] | (p[13] & 1) << 7; e.w = p[14] | (p[15] & 1) << 7;
    return true;
}

// ---- the EMBER16 palette (2.5) ------------------------------------------------------------------------------------------
// Indices EMBER16 writes: 1-16 track colours full, 17-32 the same at 25 %, 33-50 state colours. 0 and 122-127 are Push's
// guaranteed defaults and never written.
namespace col
{
constexpr int Off = 0, TrackFull = 1, TrackDim = 17, Play = 33, PlayDim = 34, Rec = 35, RecDim = 36, Queued = 37,
              QueuedDim = 38, White = 39, WhiteDim = 40, Cyan = 41, CyanDim = 42, Blue = 43, Orange = 44, Root = 45,
              InKey = 46, OffKey = 47, Muted = 48, Solo = 49, MuteOn = 50, Last = 50;
// [P2]'s guaranteed defaults (the only ones a carrier without sysex may use)
constexpr int PushWhite = 122, PushLightGrey = 123, PushDarkGrey = 124, PushBlue = 125, PushGreen = 126, PushRed = 127;
// white-LED levels ([P2] "Default Color Palettes"): EMBER16 uses off / available / on
constexpr int WOff = 0, WDark = 16, WLight = 48, WFull = 127;
inline int track (int colour) { return TrackFull + (colour & 15); }
inline int trackDim (int colour) { return TrackDim + (colour & 15); }
}
// PadCore.h kLampBright (panel bytes 0..74), copied so this header stays JUCE-free and padsense-free; push_test checks it
// against PadCore.h so the two cannot drift.
constexpr uint8_t kLampBright[16][3] = {
    { 69, 6, 0 }, { 74, 21, 0 }, { 74, 36, 0 }, { 74, 53, 0 }, { 74, 74, 0 }, { 67, 74, 6 }, { 40, 74, 0 }, { 22, 74, 0 },
    { 11, 74, 18 }, { 7, 43, 47 }, { 3, 23, 74 }, { 12, 9, 74 }, { 32, 0, 74 }, { 48, 0, 74 }, { 72, 0, 74 }, { 74, 8, 26 } };
struct Rgb { uint8_t r, g, b; };
inline Rgb paletteRgb (int idx)
{
    if (idx >= col::TrackFull && idx < col::TrackFull + 16)
    {
        const auto& c = kLampBright[idx - col::TrackFull];
        return { (uint8_t) ((c[0] * 255 + 37) / 74), (uint8_t) ((c[1] * 255 + 37) / 74), (uint8_t) ((c[2] * 255 + 37) / 74) };
    }
    if (idx >= col::TrackDim && idx < col::TrackDim + 16)
    {
        const Rgb f = paletteRgb (idx - 16);
        return { (uint8_t) ((f.r + 2) / 4), (uint8_t) ((f.g + 2) / 4), (uint8_t) ((f.b + 2) / 4) };
    }
    static const Rgb state[] = {
        { 0, 255, 0 }, { 0, 64, 0 }, { 255, 0, 0 }, { 64, 0, 0 }, { 255, 160, 0 }, { 64, 40, 0 }, { 255, 255, 255 },
        { 48, 48, 48 }, { 0, 220, 255 }, { 0, 50, 64 }, { 30, 80, 255 }, { 255, 110, 0 }, { 40, 120, 255 }, { 70, 70, 70 },
        { 0, 0, 0 }, { 30, 30, 30 }, { 0, 60, 255 }, { 255, 200, 0 } };
    if (idx >= col::Play && idx <= col::Last) return state[idx - col::Play];
    return { 0, 0, 0 };
}
// Where the palette cannot be written (no sysex on the carrier, 2.5 last paragraph): the nearest guaranteed index.
inline int fallbackIndex (int idx)
{
    if (idx <= 0 || idx >= col::PushWhite) return idx < 0 ? 0 : idx;
    if (idx < col::TrackDim) return col::PushLightGrey;               // a track colour: "has steps"
    if (idx < col::Play) return col::PushDarkGrey;
    switch (idx)
    {
        case col::Play: case col::PlayDim: return col::PushGreen;
        case col::Rec: case col::RecDim: return col::PushRed;
        case col::Queued: case col::QueuedDim: case col::Orange: case col::MuteOn: return col::PushRed;
        case col::Blue: case col::Root: case col::Solo: case col::Cyan: case col::CyanDim: return col::PushBlue;
        case col::White: return col::PushWhite;
        case col::OffKey: return 0;
        default: return col::PushDarkGrey;
    }
}

// ---- B1: the Bridge carrier on the network (5.3 / 5.4) -----------------------------------------------------------------
// One UDP datagram = a 28-byte VBAN header + payload. Sub-protocol SERIAL (0x20 in the top 3 bits of byte 4).
//   byte 4  0x20 | bps index (0 here: not a serial line)          byte 5  0 (unused for SERIAL)
//   byte 6  0 (channel ident)                                    byte 7  format: kSerialMidi in the high nibble
//   bytes 8..23 stream name (NUL padded)                          bytes 24..27 frame counter, little endian
// UNVERIFIED: byte 7's MIDI value against VBANProtocol_Specifications rev 13 (the spec section 5.3 says so); both ends
// use these constants, so a fix is one line here and one in the Bridge.
// Streams (three, all on UDP kNetPort):
//   PUSH2-IN   Bridge -> EMBER16: raw MIDI bytes from Push's User port, sysex included, any number of whole messages.
//   PUSH2-OUT  EMBER16 -> Bridge: raw MIDI bytes for Push (channels kept: LED animation; sysex: palette, AT mode).
//   PUSH2-DSP  EMBER16 -> Bridge: display frames (PushFrame.h), only while the Bridge's HELLO says it holds the display
//   PUSH2-CTL  both ways, text or binary control:
//              Bridge  -> "HELLO 1 <bridge version> <push fw> <ext power 0/1> <display 0/1>"  every 5 s while Push is in User
//                         mode; display 1 = the Bridge holds Push's display interface (Live does not), frames welcome
//              Bridge  -> "BYE"                                                 Push went back to Live
//              Bridge  -> "HELD" + 8 bytes pad bitmap (bit n = pad note 36 + n) + 2 bytes touch bitmap (bits 0..10 =
//                         touch notes 0..10, bit 11 = strip) + 16 bytes button bitmap (bit c = CC c held)  every 100 ms
//              EMBER16 -> "READY <ember16 version>"                             the answer to each HELLO
// Port: NOT VBAN's 6980. NETWORK AUDIO broadcasts to 255.255.255.255:6980 by default (Settings vbanTarget), so a socket
// on 6980 would wake for every one of the unit's own audio packets (and any LAN VBAN sender). Push gets its own port.
constexpr int kNetPort = 6990, kVbanHeader = 28, kVbanMaxData = 1436, kSerialProto = 0x20, kSerialMidi = 0x10;
constexpr const char* kStreamIn = "PUSH2-IN";
constexpr const char* kStreamOut = "PUSH2-OUT";
constexpr const char* kStreamCtl = "PUSH2-CTL";
constexpr int kHeldBytes = 4 + 8 + 2 + 16;

inline int netPacket (uint8_t* out, const char* stream, uint32_t frame, const uint8_t* data, int n)
{
    if (n < 0 || n > kVbanMaxData) return 0;
    std::memset (out, 0, kVbanHeader);
    out[0] = 'V'; out[1] = 'B'; out[2] = 'A'; out[3] = 'N';
    out[4] = kSerialProto;
    out[7] = kSerialMidi;
    std::strncpy ((char*) out + 8, stream, 16);
    out[24] = (uint8_t) frame; out[25] = (uint8_t) (frame >> 8); out[26] = (uint8_t) (frame >> 16); out[27] = (uint8_t) (frame >> 24);
    if (n > 0) std::memcpy (out + kVbanHeader, data, (size_t) n);
    return kVbanHeader + n;
}
enum class Stream { Unknown, In, Out, Ctl, Dsp };
// Validates a datagram; on success gives the stream and the payload.
inline Stream netParse (const uint8_t* p, int n, const uint8_t*& data, int& len)
{
    if (n < kVbanHeader || std::memcmp (p, "VBAN", 4) != 0 || (p[4] & 0xe0) != kSerialProto) return Stream::Unknown;
    char name[17] {};
    std::memcpy (name, p + 8, 16);
    data = p + kVbanHeader; len = n - kVbanHeader;
    if (! std::strcmp (name, kStreamIn)) return Stream::In;
    if (! std::strcmp (name, kStreamOut)) return Stream::Out;
    if (! std::strcmp (name, kStreamCtl)) return Stream::Ctl;
    if (! std::strcmp (name, "PUSH2-DSP")) return Stream::Dsp;              // PushFrame.h kStreamDsp: display frames
    return Stream::Unknown;
}
// The held-state heartbeat (PUSH2-CTL "HELD")
struct Held
{
    uint64_t pads = 0;        // bit n = note 36 + n
    uint16_t touches = 0;     // bits 0..10 = encoder touch notes, bit 11 = strip
    uint8_t buttons[16] {};   // bit c = CC c
    bool button (int c) const { return c >= 0 && c < 128 && (buttons[c >> 3] >> (c & 7) & 1); }
};
inline int heldPayload (uint8_t* out, const Held& h)
{
    std::memcpy (out, "HELD", 4);
    for (int i = 0; i < 8; ++i) out[4 + i] = (uint8_t) (h.pads >> (8 * i));
    out[12] = (uint8_t) h.touches; out[13] = (uint8_t) (h.touches >> 8);
    std::memcpy (out + 14, h.buttons, 16);
    return kHeldBytes;
}
inline bool parseHeld (const uint8_t* p, int n, Held& h)
{
    if (n != kHeldBytes || std::memcmp (p, "HELD", 4) != 0) return false;
    h.pads = 0;
    for (int i = 0; i < 8; ++i) h.pads |= (uint64_t) p[4 + i] << (8 * i);
    h.touches = (uint16_t) (p[12] | p[13] << 8);
    std::memcpy (h.buttons, p + 14, 16);
    return true;
}
} // namespace push
