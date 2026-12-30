// [push2] The Push 2 display frame (docs/PUSH2_MAPPING.md 6.3, from Ableton's push-interface docs, "Display Interface
// Protocol") and its network form for Home (b). Plain C++, no JUCE.
//
// USB (what Push takes on its display interface, bulk endpoint 0x01):
//   - a 16-byte frame header  FF CC AA 88 00 00 00 00 00 00 00 00 00 00 00 00  (not XORed);
//   - 160 lines x 2,048 bytes: 960 pixels x 2 bytes, little endian, then 128 filler bytes (= 327,680 bytes);
//   - a pixel is bbbbb gggggg rrrrr (BLUE in the high bits);
//   - signal shaping: every 32-bit word of the pixel data XOR 0xFFE7F3E7 (little endian), so the bytes are XORed with
//     E7 F3 E7 FF repeating. Every line is a multiple of 4 bytes, so the pattern restarts at each line.
//   - Push shows a frame once all of it has arrived; no frame for 2 s = black.
// Pixels in this layer are always Push-native (BGR565): bgr565 (r, g, b) builds one.
//
// Network (Home (b): EMBER16 draws, the EMBERLINE Bridge owns the display interface on the computer; stream
// PUSH2-DSP on UDP 6990, VBAN SERIAL header as the other PUSH2-* streams, PushProto.h):
//   payload  'D' 1  seq(u16 LE)  y(u8)  x0(u16 LE)  n(u16 LE)  enc(u8)  data
//     enc 0 = raw: n pixels, u16 LE each
//     enc 1 = RLE: runs of (count u8 1..255, pixel u16 LE) adding up to n pixels
//   y = 0xFF: COMMIT (no data): show the frame seq as it now stands.
//   EMBER16 sends only the lines that changed since its last frame plus a rolling refresh of kRefreshLines lines a
//   frame (a lost packet heals within 160 / kRefreshLines frames); the Bridge resends its last whole frame to Push at
//   least once a second (the 2 s blackout rule) and needs nothing else.
//   [push2anim] A changed line goes as its changed SPAN only (x0 / n: the receiver has always honoured them), the
//   refresh lines whole. A frame with no change at all (the Core's "heal" frames after the screen settles) refreshes
//   kHealLines lines, so a few of them heal the whole screen and then the display goes quiet (no frames at all).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace push
{
constexpr int kDispW = 960, kDispH = 160, kLineBytes = 2048, kFrameHeader = 16;
constexpr int kFrameBytes = kDispH * kLineBytes;                // 327,680: the pixel part of one frame
constexpr uint8_t kFrameHeaderBytes[kFrameHeader] = { 0xff, 0xcc, 0xaa, 0x88, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
constexpr uint8_t kXor[4] = { 0xe7, 0xf3, 0xe7, 0xff };
constexpr int kDisplayVid = 0x2982, kDisplayPid = 0x1967, kDisplayInterface = 0, kDisplayEndpoint = 0x01;

inline constexpr uint16_t bgr565 (int r, int g, int b)
{
    return (uint16_t) (((b >> 3) & 31) << 11 | ((g >> 2) & 63) << 5 | ((r >> 3) & 31));
}
inline void unpack565 (uint16_t p, int& r, int& g, int& b)
{
    r = (p & 31) << 3; r |= r >> 5;
    g = (p >> 5 & 63) << 2; g |= g >> 6;
    b = (p >> 11 & 31) << 3; b |= b >> 5;
}

// One line (960 pixels) -> its 2,048 shaped bytes
inline void encodeLine (const uint16_t* px, uint8_t* out)
{
    for (int x = 0; x < kDispW; ++x)
    {
        out[2 * x] = (uint8_t) (px[x] ^ kXor[(2 * x) & 3]);
        out[2 * x + 1] = (uint8_t) ((px[x] >> 8) ^ kXor[(2 * x + 1) & 3]);
    }
    for (int i = 2 * kDispW; i < kLineBytes; ++i) out[i] = kXor[i & 3];      // filler: zeros, shaped
}
// A whole frame's pixel part (kFrameBytes); the header goes first, in its own transfer or the same buffer
inline void encodeFrame (const uint16_t* px, uint8_t* out)
{
    for (int y = 0; y < kDispH; ++y) encodeLine (px + y * kDispW, out + y * kLineBytes);
}
// Header + pixels in one buffer (16 + 327,680 bytes): what a sender without separate transfers needs
inline std::vector<uint8_t> frameBytes (const uint16_t* px)
{
    std::vector<uint8_t> v (kFrameHeader + kFrameBytes);
    std::memcpy (v.data(), kFrameHeaderBytes, kFrameHeader);
    encodeFrame (px, v.data() + kFrameHeader);
    return v;
}

// ---- network form ---------------------------------------------------------------------------------------------------
constexpr const char* kStreamDsp = "PUSH2-DSP";
constexpr int kDspHead = 10, kDspCommit = 0xff, kRefreshLines = 4, kHealLines = 16;

// Packs line y (pixels from..to-1 of `line`, default the whole line) into packets of at most maxPayload bytes; emit
// (payload, len) for each.
template <typename Emit> inline int packLine (uint16_t seq, int y, const uint16_t* line, int maxPayload, Emit&& emit,
                                              int from = 0, int to = kDispW)
{
    uint8_t pkt[2048];
    if (maxPayload > (int) sizeof pkt) maxPayload = (int) sizeof pkt;
    int packets = 0, x = std::max (0, from);
    const int end = std::min (kDispW, to);
    while (x < end)
    {
        // greedy RLE from x while the packet has room; raw instead when that holds more pixels
        int p = kDspHead, n = 0, xi = x;
        while (xi < end && p + 3 <= maxPayload)
        {
            int run = 1;
            while (xi + run < end && run < 255 && line[xi + run] == line[xi]) ++run;
            pkt[p] = (uint8_t) run; pkt[p + 1] = (uint8_t) line[xi]; pkt[p + 2] = (uint8_t) (line[xi] >> 8);
            p += 3; n += run; xi += run;
        }
        const int rawN = std::min (end - x, (maxPayload - kDspHead) / 2);
        uint8_t enc = 1;
        if (rawN > n)
        {
            enc = 0; n = rawN; p = kDspHead;
            for (int i = 0; i < n; ++i) { pkt[p++] = (uint8_t) line[x + i]; pkt[p++] = (uint8_t) (line[x + i] >> 8); }
        }
        pkt[0] = 'D'; pkt[1] = 1; pkt[2] = (uint8_t) seq; pkt[3] = (uint8_t) (seq >> 8); pkt[4] = (uint8_t) y;
        pkt[5] = (uint8_t) x; pkt[6] = (uint8_t) (x >> 8); pkt[7] = (uint8_t) n; pkt[8] = (uint8_t) (n >> 8); pkt[9] = enc;
        emit ((const uint8_t*) pkt, p);
        ++packets;
        x += n;
    }
    return packets;
}
inline int commitPacket (uint8_t* out, uint16_t seq)
{
    out[0] = 'D'; out[1] = 1; out[2] = (uint8_t) seq; out[3] = (uint8_t) (seq >> 8); out[4] = kDspCommit;
    std::memset (out + 5, 0, 5);
    return kDspHead;
}

// The receiving end (the Bridge; the tests). apply() writes a packet into fb; returns 1 on COMMIT, 0 on a line, -1 bad.
class FrameAssembler
{
public:
    FrameAssembler() : fb ((size_t) kDispW * kDispH, 0) {}
    std::vector<uint16_t> fb;
    uint16_t seq = 0;
    int bad = 0;
    int apply (const uint8_t* p, int len)
    {
        if (len < kDspHead || p[0] != 'D' || p[1] != 1) { ++bad; return -1; }
        const uint16_t s = (uint16_t) (p[2] | p[3] << 8);
        const int y = p[4], x0 = p[5] | p[6] << 8, n = p[7] | p[8] << 8, enc = p[9];
        if (y == kDspCommit) { seq = s; return 1; }
        if (y >= kDispH || x0 + n > kDispW) { ++bad; return -1; }
        uint16_t* dst = fb.data() + y * kDispW + x0;
        const uint8_t* d = p + kDspHead;
        const int dl = len - kDspHead;
        if (enc == 0)
        {
            if (dl != 2 * n) { ++bad; return -1; }
            for (int i = 0; i < n; ++i) dst[i] = (uint16_t) (d[2 * i] | d[2 * i + 1] << 8);
            return 0;
        }
        int got = 0;
        for (int i = 0; i + 3 <= dl; i += 3)
        {
            const int run = d[i];
            const uint16_t v = (uint16_t) (d[i + 1] | d[i + 2] << 8);
            if (run == 0 || got + run > n) { ++bad; return -1; }
            for (int k = 0; k < run; ++k) dst[got + k] = v;
            got += run;
        }
        if (got != n) { ++bad; return -1; }
        return 0;
    }
};

// [push2anim] the changed runs of one line (gaps shorter than kSpanGap merged: a packet costs 38 header bytes and a flat gap little as RLE)
struct LineSpans { static constexpr int kMax = 8; int n = 0; int16_t a[kMax] {}, b[kMax] {}; };
constexpr int kSpanGap = 120;
// The sending end's line diff: which lines to send for a new frame (changed + the rolling refresh)
class FrameDiff
{
public:
    FrameDiff() : last ((size_t) kDispW * kDispH, 0) {}
    void invalidate() { fresh = true; }
    // fills send[y] = true for the lines to send; returns how many; remembers px as sent. [push2anim] from / to (when
    // given): the span of line y to send (a changed line: its changed pixels; a refresh line: all of it). A frame
    // with no change refreshes kHealLines lines (a heal frame), else kRefreshLines.
    int lines (const uint16_t* px, bool* send, int16_t* from = nullptr, int16_t* to = nullptr, LineSpans* spans = nullptr)
    {
        int n = 0, nChanged = 0;
        bool changed[kDispH];
        for (int y = 0; y < kDispH; ++y)
        {
            const uint16_t* a = px + y * kDispW; const uint16_t* b = last.data() + y * kDispW;
            changed[y] = fresh || std::memcmp (a, b, kDispW * 2) != 0;
            nChanged += changed[y];
            if (from != nullptr)
            {
                int x0 = 0, x1 = kDispW;
                if (changed[y] && ! fresh)
                {
                    while (x0 < kDispW && a[x0] == b[x0]) ++x0;
                    while (x1 > x0 && a[x1 - 1] == b[x1 - 1]) --x1;
                }
                from[y] = (int16_t) x0; to[y] = (int16_t) x1;
            }
            if (spans != nullptr)
            {
                LineSpans& L = spans[y];
                L.n = 0;
                if (changed[y] && fresh) { L.n = 1; L.a[0] = 0; L.b[0] = kDispW; }
                else if (changed[y])
                {
                    int x = 0;
                    while (x < kDispW)
                    {
                        while (x < kDispW && a[x] == b[x]) ++x;
                        if (x >= kDispW) break;
                        int e = x + 1, gap = 0;
                        for (int k = x + 1; k < kDispW; ++k)
                        {
                            if (a[k] != b[k]) { e = k + 1; gap = 0; }
                            else if (++gap >= kSpanGap) break;
                        }
                        if (L.n == LineSpans::kMax) { L.b[L.n - 1] = (int16_t) e; }
                        else { L.a[L.n] = (int16_t) x; L.b[L.n] = (int16_t) e; ++L.n; }
                        x = e;
                    }
                }
            }
        }
        const int refreshN = nChanged == 0 ? kHealLines : kRefreshLines;
        for (int y = 0; y < kDispH; ++y)
        {
            const bool refresh = (y - refreshPos + kDispH) % kDispH < refreshN;
            send[y] = changed[y] || refresh;
            if (refresh && from != nullptr) { from[y] = 0; to[y] = kDispW; }
            if (refresh && spans != nullptr) { spans[y].n = 1; spans[y].a[0] = 0; spans[y].b[0] = kDispW; }
            n += send[y];
        }
        std::memcpy (last.data(), px, (size_t) kDispW * kDispH * 2);
        refreshPos = (refreshPos + refreshN) % kDispH;
        fresh = false;
        return n;
    }
private:
    std::vector<uint16_t> last;
    int refreshPos = 0;
    bool fresh = true;
};
} // namespace push
