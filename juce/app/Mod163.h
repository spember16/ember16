// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [mod163] The per-pattern mutes of a project saved with the 1.61 - 1.63 firmware mod (bloomtone's per-pattern mute): the
// "SP16MUT1" block behind the project's zlib stream (feat_persistence.py), always the last 280 bytes of the file:
//     8    "SP16MUT1"
//     256  MUTETAB  16 patterns x 16 tracks, one byte each: 1 = muted
//     16   MUTEFLAG one byte per pattern: 1 = the pattern has a snapshot
// The mod kept ONE table for the project, by pattern number (the same in every scene), and used it from the next pattern
// change on; the pattern open at load plays with the tracks' own mute settings.
// Read only: the block is written back as it came (ProjectInfo::trailer). Any byte that is not 0 / 1 = damaged: ignored.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>

namespace mod163
{
constexpr int kBlock = 8 + 256 + 16;
struct Mutes
{
    bool ok = false, damaged = false;
    uint16_t has = 0;                         // bit = pattern has a snapshot
    uint16_t mask[16] {};                     // muted tracks
    // what our side keeps to see that the mod saved the project again: "-" or the mask per pattern
    std::string text() const
    {
        std::string s;
        for (int k = 0; k < 16; ++k) { if (k) s += ","; s += (has >> k & 1u) ? std::to_string (mask[k]) : std::string ("-"); }
        return s;
    }
};
inline Mutes readMutes (const void* trailer, size_t n)
{
    Mutes m;
    if (trailer == nullptr || n < (size_t) kBlock) return m;
    const auto* b = static_cast<const uint8_t*> (trailer) + (n - (size_t) kBlock);
    if (std::memcmp (b, "SP16MUT1", 8) != 0) return m;
    for (int i = 8; i < kBlock; ++i) if (b[i] > 1) { m.damaged = true; return m; }
    for (int k = 0; k < 16; ++k)
    {
        if (b[8 + 256 + k]) m.has |= (uint16_t) (1u << k);
        for (int t = 0; t < 16; ++t) if (b[8 + 16 * k + t]) m.mask[k] |= (uint16_t) (1u << t);
    }
    m.ok = m.has != 0;
    return m;
}
}
