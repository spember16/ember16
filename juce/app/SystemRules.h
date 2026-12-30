// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [system] The pure rules behind System.h (no JUCE, Mac-testable: tools/system_test.cpp): stock's backlight table,
// the screen saver / auto standby timers and the POWER button edge.
#pragma once
#include <cmath>
#include <cstdio>

namespace sys
{
// raw backlight values per LCD BRIGHTNESS level (stock table); 0 = the screen saver's dark level
inline int backlightRaw (int level)
{
    static const int t[6] = { 10, 0x13, 0x2c, 0x5b, 0x9e, 0xf8 };
    return level >= 1 && level <= 5 ? t[level] : 10;
}

// Pure timing rules (Mac-testable): idle time -> screen saver / standby, wake on input.
struct IdleRules
{
    static constexpr double kScreenSaverSec = 300.0;
    static constexpr double kStandbySec = 14400.0;
    double lastInput = 0.0;
    bool dark = false, standbyDue = false;

    // an input arrived at `now`: returns true when the screen has to come back from the saver
    bool input (double now) { lastInput = now; const bool wake = dark; dark = false; return wake; }
    // returns +1 when the saver starts now, 0 otherwise; sets standbyDue when standby should happen. While busy the
    // timers restart (stock restarts its timer when the callback finds the app busy).
    int tick (double now, bool screenSaverOn, bool autoStandbyOn, bool busy)
    {
        if (busy) { lastInput = now; return 0; }
        int r = 0;
        if (! dark && screenSaverOn && now - lastInput >= kScreenSaverSec) { dark = true; r = 1; }
        if (autoStandbyOn && now - lastInput >= kStandbySec) standbyDue = true;
        return r;
    }
};

// POWER button edge detector, polarity-agnostic: the level seen steadily for `armSec` after start is "released"
// (hardware: active-low, the bit reads 1 when released; the emulator has no POWER button and reads 0); a press is the
// other level held for 50 ms. Nothing counts before the released level is known, so a bit that reads "pressed" from the
// first frame never fires.
struct PowerButton
{
    static constexpr double kArmSec = 1.0, kDebounceSec = 0.05;
    int idle = -1, last = -1;
    double since = 0.0;
    bool pressed = false;
    // feed every panel poll; returns true once per press
    bool feed (int bit, double now)
    {
        if (bit != last) { last = bit; since = now; }
        if (idle < 0) { if (now - since >= kArmSec) idle = bit; return false; }
        const bool down = bit != idle && now - since >= kDebounceSec;
        if (down && ! pressed) { pressed = true; return true; }
        if (bit == idle && now - since >= kDebounceSec) pressed = false;
        return false;
    }
};

// [powerdown] a button held `holdSec` (USB STOP: stock's 1500 ms timer, started on the press, cancelled by the
// release): true once per hold
struct HoldButton
{
    double holdSec = 1.5, since = -1.0;
    bool fired = false;
    bool feed (bool down, double now)
    {
        if (! down) { since = -1.0; fired = false; return false; }
        if (since < 0.0) since = now;
        if (! fired && now - since >= holdSec) { fired = true; return true; }
        return false;
    }
};

// [usblamp] the USB indicator as the SP-16's manual has it (p. 6, 7): lit with a drive in, flashing while the unit talks to it, and while USB STOP is
// held until it can be pulled (then off). traffic = the drive's own count of finished reads + writes (-1 = not known). user 2026-12-30
struct UsbLamp
{
    double busyFrom = -1.0, busyUntil = -1.0; long long seen = -1;
    int feed (double now, bool mounted, bool stopped, bool holding, long long traffic)
    {
        if (! mounted || stopped) { seen = -1; busyUntil = -1.0; return 0; }
        if (traffic >= 0) { if (seen >= 0 && traffic != seen) { if (now >= busyUntil) busyFrom = now; busyUntil = now + 0.5; } seen = traffic; }
        if (holding) return (long long) (now / 0.12) % 2 == 0 ? 1 : 0;
        if (now < busyUntil) return (long long) ((now - busyFrom) / 0.25) % 2 == 0 ? 0 : 1;      // dark first: a short write shows too
        return 1;
    }
    // "reads .. writes .." of /sys/class/block/<partition>/stat -> finished transfers, -1 = no such file
    static long long count (const char* stat)
    {
        unsigned long long v[5] {}; return stat != nullptr && std::sscanf (stat, "%llu %llu %llu %llu %llu", v, v + 1, v + 2, v + 3, v + 4) == 5 ? (long long) (v[0] + v[4]) : -1;
    }
};

} // namespace sys
