// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [song] The ARRANGER's data: stock's ArrangementData0 node (ProjectData child) = "length" (sections in use) +
// "Sections" = zlib (level 6, header 78 9c, as stock) of 999 records x 8 bytes:
//   byte 0 scene 0..15, byte 1 pattern 0..15, byte 2 repeat count, byte 3 0 (always 0 in every stock save we have),
//   bytes 4..7 float BPM (0 = the section has no fixed BPM: "--").
// Unused records are (0, 0, 1, 0, 0.0). Read from the six stock demo projects (private/proj/Demo*.prj, 47..55 sections;
// tools/arrangement_test.cpp round-trips them byte for byte). Stock: SectionSequencer (ModelInterface
// Plain C++ + JUCE core: no UI, no engine. UI thread only.
#pragma once
#include <JuceHeader.h>
#include <vector>
#include <cstring>

namespace arr
{
constexpr int kMaxSections = 999;
constexpr int kRecord = 8;
constexpr int kMaxRepeat = 32;               // stock (emulator: 300 detents up = 32)
constexpr double kMinBpm = 60.0, kMaxBpm = 220.0;   // stock section BPM (emulator: "--" + 1 detent = 60.0, below = "--", top 220.0)

struct Section
{
    int scene = 0, pattern = 0, repeat = 1, flags = 0;   // flags = byte 3, kept as read
    float bpm = 0.0f;                                    // 0 = no fixed BPM
    bool operator== (const Section& o) const
    { return scene == o.scene && pattern == o.pattern && repeat == o.repeat && flags == o.flags && bpm == o.bpm; }
};

struct Arrangement
{
    std::vector<Section> s;          // the used sections (stock "length")
    bool dirty = false;

    int size() const { return (int) s.size(); }

    // ---- stock tree <-> sections --------------------------------------------------------------------------------
    static juce::ValueTree node (juce::ValueTree root) { return root.getChildWithName ("ArrangementData0"); }

    bool load (juce::ValueTree root)
    {
        s.clear(); dirty = false;
        auto a = node (root);
        if (! a.isValid()) return false;
        const int n = juce::jlimit (0, kMaxSections, (int) a.getProperty ("length", 0));
        juce::MemoryBlock raw;
        if (auto* mb = a.getProperty ("Sections").getBinaryData())
        {
            juce::MemoryInputStream in (*mb, false);
            juce::GZIPDecompressorInputStream z (&in, false, juce::GZIPDecompressorInputStream::zlibFormat);
            z.readIntoMemoryBlock (raw);
        }
        const auto* b = static_cast<const uint8_t*> (raw.getData());
        const int have = (int) (raw.getSize() / kRecord);
        for (int i = 0; i < n && i < have; ++i)
        {
            const uint8_t* r = b + i * kRecord;
            Section x;
            x.scene = r[0] & 15; x.pattern = r[1] & 15; x.repeat = juce::jmax (1, (int) r[2]); x.flags = r[3];
            std::memcpy (&x.bpm, r + 4, 4);
            if (! std::isfinite (x.bpm) || x.bpm < 0.0f) x.bpm = 0.0f;
            s.push_back (x);
        }
        // [songx] banks: "sp16xBanks" = one byte per section, scene bank | pattern bank << 4 (stock reads bank A)
        if (auto* bk = a.getProperty ("sp16xBanks").getBinaryData())
            for (size_t i = 0; i < s.size() && i < bk->getSize(); ++i)
            {
                const uint8_t v = static_cast<const uint8_t*> (bk->getData())[i];
                s[i].scene += (v & 3) * 16; s[i].pattern += (v >> 4 & 3) * 16;
            }
        return true;
    }

    static juce::MemoryBlock pack (const std::vector<Section>& v)
    {
        juce::MemoryBlock raw ((size_t) kMaxSections * kRecord, true);
        auto* b = static_cast<uint8_t*> (raw.getData());
        for (int i = 0; i < kMaxSections; ++i)
        {
            Section x;
            if (i < (int) v.size()) x = v[(size_t) i];
            uint8_t* r = b + i * kRecord;
            r[0] = (uint8_t) (x.scene & 15); r[1] = (uint8_t) (x.pattern & 15);   // [songx] bank A slot (banks: sp16xBanks)
            r[2] = (uint8_t) x.repeat; r[3] = (uint8_t) x.flags;
            std::memcpy (r + 4, &x.bpm, 4);
        }
        juce::MemoryOutputStream mo;
        {
            juce::GZIPCompressorOutputStream z (mo);           // level 6 + zlib header = stock's 78 9c
            z.write (raw.getData(), raw.getSize());
        }
        return mo.getMemoryBlock();
    }

    // writes only when edited (an untouched arrangement keeps stock's bytes)
    void save (juce::ValueTree root)
    {
        if (! dirty) return;
        dirty = false;
        auto a = node (root);
        if (! a.isValid())
        {
            a = juce::ValueTree ("ArrangementData0");
            int at = 0;                                     // after the last SceneData, as stock orders them
            for (int c = 0; c < root.getNumChildren(); ++c) if (root.getChild (c).getType().toString().startsWith ("SceneData")) at = c + 1;
            root.addChild (a, at, nullptr);
        }
        a.setProperty ("length", size(), nullptr);
        a.setProperty ("Sections", pack (s), nullptr);
        juce::MemoryBlock bk (s.size(), true);                                  // [songx] banks of the sections
        bool any = false;
        for (size_t i = 0; i < s.size(); ++i)
        {
            const uint8_t v = (uint8_t) ((s[i].scene / 16 & 3) | (s[i].pattern / 16 & 3) << 4);
            static_cast<uint8_t*> (bk.getData())[i] = v; any = any || v != 0;
        }
        if (any) a.setProperty ("sp16xBanks", bk, nullptr); else a.removeProperty ("sp16xBanks", nullptr);
    }

    // ---- edits (stock SectionSequencer semantics) --------------------------------------------------------------
    // insert before index i (i == size() = append at END OF ARRANGEMENT); false when full
    bool insert (int i, int scene, int pattern)
    {
        if (size() >= kMaxSections) return false;
        i = juce::jlimit (0, size(), i);
        Section x; x.scene = scene & 63; x.pattern = pattern & 63;   // [songx] banks
        s.insert (s.begin() + i, x);
        dirty = true;
        return true;
    }
    bool insertCopy (int i, const Section& x)
    {
        if (size() >= kMaxSections) return false;
        s.insert (s.begin() + juce::jlimit (0, size(), i), x);
        dirty = true;
        return true;
    }
    bool remove (int i)
    {
        if (i < 0 || i >= size()) return false;
        s.erase (s.begin() + i);
        dirty = true;
        return true;
    }
    bool valid (int i) const { return i >= 0 && i < size(); }
    void setScene (int i, int v)   { if (valid (i) && s[(size_t) i].scene != v)   { s[(size_t) i].scene = juce::jlimit (0, 63, v); dirty = true; } }
    void setPattern (int i, int v) { if (valid (i) && s[(size_t) i].pattern != v) { s[(size_t) i].pattern = juce::jlimit (0, 63, v); dirty = true; } }
    void setRepeat (int i, int v)  { if (valid (i) && s[(size_t) i].repeat != v)  { s[(size_t) i].repeat = juce::jlimit (1, kMaxRepeat, v); dirty = true; } }
    void setBpm (int i, float v)   { if (valid (i) && s[(size_t) i].bpm != v)     { s[(size_t) i].bpm = v; dirty = true; } }

    // ---- timeline ----------------------------------------------------------------------------------------------
    // section i's start and length in steps (16ths) given the pattern lengths (steps, per scene x pattern)
    template <typename LenFn> int startStep (int i, LenFn&& len) const
    {
        int at = 0;
        for (int k = 0; k < i && k < size(); ++k) at += len (s[(size_t) k].scene, s[(size_t) k].pattern) * s[(size_t) k].repeat;
        return at;
    }
    template <typename LenFn> int lengthSteps (int i, LenFn&& len) const
    {
        return valid (i) ? len (s[(size_t) i].scene, s[(size_t) i].pattern) * s[(size_t) i].repeat : 0;
    }
};

// stock's BAR.STEP text (emulator, Demo 01): POSITION "001.01" (bar and step 1-based, 3 + 2 digits), LENGTH "4.00" /
// "16.00" (whole bars + steps, no leading zeros)
inline juce::String barStep (int steps, bool position)
{
    if (position) return juce::String::formatted ("%03d.%02d", steps / 16 + 1, steps % 16 + 1);
    return juce::String::formatted ("%d.%02d", steps / 16, steps % 16);
}
} // namespace arr
