// [push2xy] The pictures of the XY / EUCLID / MOD display modes (PushXy.h, PushEuclid.h, PushMod.h) as plain data in
// the View (compared bytewise, so ints and fixed arrays only; set through zeroInit). PushPics.h draws them.
#pragma once
#include <cstdint>

namespace push
{
struct PicData
{
    enum Kind : uint8_t { None, Xy, Euclid, Mod };
    Kind kind = None;
    int8_t firstCol = 0;                  // [pushlook2] the columns below it are the picture's
    bool moving = false;                  // the picture changes with time alone: Core polls frames at the busy rate
    // ---- XY: the field over columns 1-4, the point, its trail, the target the pads / scenes ask for
    static constexpr int kTrail = 10;
    int16_t px = 0, py = 0;               // the point as the engine has it, -1000..1000 from the centre (y up)
    int16_t tx = 0, ty = 0;               // where the Push pads / scene snapshot / encoders put it
    int16_t trailX[kTrail] {}, trailY[kTrail] {};
    uint8_t ntrail = 0;
    uint16_t depth = 1000;                // DEPTH 0..1000 (pad pressure)
    bool touch = false, hold = false;
    uint64_t held = 0;                    // pads held: bit row * 8 + column (row 0 = top)
    char cap[4][20] {};                   // X / Y / RELEASE / HOLD under the field (encoders 1-4)
    struct Row { char track[24], dest[16]; int16_t level; uint16_t colour; };
    Row row[3] {}; uint8_t nrow = 0;      // [pushlook2] what the pad moves: three tracks, 0..100
    // ---- EUCLID: one ring per column (the 8 tracks of the bank)
    struct Ring
    {
        bool on = false, live = false, rhythm = false;
        uint8_t n = 0;                    // steps in the cycle (<= 64)
        uint8_t cyc[64] {};               // seq kGen*: 0 rest, 1 hit, 2 accent, 3 ghost
        int16_t pos = -1;                 // where the track is in its loop, steps x 100, -1 stopped
        char text[20] {}, sub[8] {};      // "5/16", its ROTATE; a rhythm: its name
        uint16_t colour = 0;
        bool sel = false;
    };
    Ring ring[8];
    int8_t big = -1;                      // a track's upper button held: that ring drawn large over columns 7-8
    // ---- MOD: the live NOW of each row (-100..100), drawn as a thin bar under the amount arc
    int16_t now[8] {};
    bool nowOn[8] {}, single = false;     // single: one row's settings in columns 1-5
    int8_t sel = -1;
};
// [pushlook2] An insert / bus effect's picture, from the same values as the SP-16's page (fx/FxPageModel.h fillPage; pages/PushFx.h
// makes it, PushFxPics.h draws it). 0..1000 unless said otherwise
struct FxPic
{
    enum Kind : uint8_t { None, Curve, Room, Echo, Tape, Trem, Pan, Chorus, Flanger, Phaser, Ring, Wah, Dist, Sat, Lofi, Imager, Comp, Limit, Trans, Duck };
    Kind kind = None;
    bool soft = false, glue = false, maxi = false, filter = false;
    static constexpr int kCurve = 97;
    int16_t a[12] {};                     // the parameters' places
    int16_t curve[kCurve] {}, zero = 0;   // Curve (LO-FI: its filter): the response, bottom .. top; zero = 0 dB
    struct Band { int16_t x, y; bool on; char tag[3]; };
    Band band[5] {}; uint8_t bands = 0;
    int32_t ms = 0, ms2 = 0;              // the time as it sounds (DUCKER: ATTACK, RELEASE)
    int8_t source = -1;                   // DUCKER: its track
    char name[20] {};
    static constexpr int kSpec = 64;
    uint8_t spec[kSpec] {};               // the sound going in, 20 Hz .. 20 kHz (EQ, FILTER)
    // the last hits of the track (DUCKER: of its source), newest first: age in ms, how hard 0..127
    static constexpr int kHits = 4;
    int32_t hitMs[kHits] {}; uint8_t hit[kHits] {};
};
// [pushlook2] AFTERTOUCH SETTING
struct AtPic
{
    bool on = false, feel = false, project[8] {};
    struct Slot { char name[20], value[12], range[24], release[12]; int16_t lo, hi, now; bool used; };   // places on the parameter's range
    Slot slot[8] {};
    int8_t cur = -1; bool releases = false;
    uint16_t dest = 0;                    // the tracks with AT DEST on, a bit each
    int8_t base = 0;                      // the first track of the lower row
    int16_t raw = 0, out = 0;             // the finger, what the sound gets
    int16_t curve[65] {}, dead = 0;       // the feel: what each pressure gives; below dead: nothing
};
} // namespace push
