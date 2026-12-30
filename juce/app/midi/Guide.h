// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [midiguides] MIDI INSTRUMENT GUIDES: midi.guide CSV files (the public pencilresearch/midi dataset, CC BY-SA 4.0,
// https://github.com/pencilresearch/midi - format: its CONTRIBUTING.md "The MIDI Guide CSV Format" + template.csv) read
// from <storage>/PIONEER DJ SAMPLER/MIDI/Guides/ at run time (nothing bundled). Plain C++17 (no JUCE): Mac-tested by
// tools/guide_test.cpp. UI thread only (parse on pick / page entry); the audio thread sees only Binding words.
//
// Format facts (CONTRIBUTING.md, checked against template.csv, Moog/Sub Phatty.csv, Sequential/Take 5.csv):
//   * one CSV per device, <Manufacturer>/<Device>.csv; 18 columns in this order: manufacturer, device, section,
//     parameter_name, parameter_description, cc_msb, cc_lsb, cc_min_value, cc_max_value, cc_default_value, nrpn_msb,
//     nrpn_lsb, nrpn_min_value, nrpn_max_value, nrpn_default_value, orientation (0-based / centered), notes, usage.
//     We match columns by header NAME (order-proof), quoted fields may hold commas, BOM / CRLF tolerated.
//   * usage: "0-63: Off; 64-127: On" ('-' = same result over the range, '~' = every value differs, a single number =
//     that value). Real files break the rule ("16: 1', 32: 8'" - commas): such an entry list is dropped, the row kept.
//   * the same CC may appear in several rows (modes): every row is its own parameter.
// Our decisions (report):
//   * a row with CC and NRPN: the NRPN when its range is wider than the CC's (more resolution), else the CC.
//   * a 14-bit CC pair (cc_lsb set) whose cc_max_value is <= 127 (Sub Phatty: 0..127 with an LSB) is taken as the
//     coarse scale of a 14-bit value: range lo*128 .. hi*128+127; MSB = v >> 7 (= the file's 0..127), LSB = v & 127.
//     A pair with cc_max_value > 127 uses the file's range as is (also split v >> 7 / v & 127).
//   * NRPN: 99 = MSB, 98 = LSB, 6 = value MSB, + 38 = value LSB when the range goes above 127 (else 6 = the value).
//     No RPN null afterwards (bandwidth; UNVERIFIED whether some synth needs it).
//   * bad rows (no name, no CC / NRPN number, numbers out of 0..127 / 0..16383, min > max) are skipped and counted;
//     files above 4 MB or 4096 parameters are cut there (logged).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "MidiCore.h"                            // midi::packSlot / encodeSlot

namespace guide
{
enum Kind : uint8_t { None = 0, Cc7 = midi::SlotCc7, Cc14 = midi::SlotCc14, Nrpn = midi::SlotNrpn };

// what a CC slot sends: everything the output needs, no file required (saved in the project as text)
struct Binding
{
    uint8_t kind = None;
    uint8_t a = 0, b = 0;            // Cc7: a = CC; Cc14: a = MSB CC, b = LSB CC; Nrpn: a = NRPN MSB, b = NRPN LSB
    int lo = 0, hi = 127, def = 0;
    bool centered = false;
    bool hires() const { return hi > 127; }
    bool valid() const { return kind != None; }
    int clamp (int v) const { return v < lo ? lo : v > hi ? hi : v; }
    // "k,a,b,lo,hi,def,c" (project property)
    std::string text() const
    {
        char s[64];
        std::snprintf (s, sizeof s, "%d,%d,%d,%d,%d,%d,%d", kind, a, b, lo, hi, def, centered ? 1 : 0);
        return s;
    }
    static Binding parse (const char* s)
    {
        Binding r;
        int v[7] {};
        if (s == nullptr || std::sscanf (s, "%d,%d,%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]) != 7) return r;
        if (v[0] < Cc7 || v[0] > Nrpn || v[1] < 0 || v[1] > 127 || v[2] < 0 || v[2] > 127 || v[3] < 0 || v[4] > 16383 || v[3] > v[4]) return r;
        r.kind = (uint8_t) v[0]; r.a = (uint8_t) v[1]; r.b = (uint8_t) v[2]; r.lo = v[3]; r.hi = v[4];
        r.def = v[5] < v[3] ? v[3] : v[5] > v[4] ? v[4] : v[5]; r.centered = v[6] != 0;
        return r;
    }
    // packed for the audio thread (MidiCore TrackOut::slot): see midi::packSlot
    uint32_t packed() const { return midi::packSlot (kind, hires(), a, b); }
};

struct Usage { int lo, hi; char how; std::string text; };   // how: '=' single, '-' same, '~' continuous

struct Param
{
    std::string section, name;
    Binding bind;
    std::vector<Usage> usage;
    std::string key() const { return section + "\t" + name; }
};

struct Guide
{
    std::string manufacturer, device;
    std::vector<Param> params;
    int badRows = 0, rows = 0;
    std::string firstBad;              // the first skipped line's reason (log)
    const Param* find (const std::string& key) const
    {
        for (const auto& p : params) if (p.key() == key) return &p;
        return nullptr;
    }
};

// ---- text helpers ------------------------------------------------------------------------------------------------
// valid UTF-8 only: bad bytes become '?'
inline std::string cleanUtf8 (const std::string& s)
{
    std::string o; o.reserve (s.size());
    const auto* p = (const unsigned char*) s.data();
    const size_t n = s.size();
    for (size_t i = 0; i < n;)
    {
        const unsigned c = p[i];
        int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (len == 0 || i + (size_t) len > n) { o += '?'; ++i; continue; }
        bool ok = true;
        for (int k = 1; k < len; ++k) if ((p[i + (size_t) k] & 0xC0) != 0x80) ok = false;
        if (! ok) { o += '?'; ++i; continue; }
        if (c < 0x20 && c != '\t') o += ' '; else o.append (s, i, (size_t) len);
        i += (size_t) len;
    }
    return o;
}
// copy at most cap-1 bytes into out, never cutting a UTF-8 sequence
inline void copyUtf8 (char* out, int cap, const std::string& s)
{
    if (cap <= 0) return;
    size_t n = s.size() < (size_t) (cap - 1) ? s.size() : (size_t) (cap - 1);
    while (n > 0 && n < s.size() && ((unsigned char) s[n] & 0xC0) == 0x80) --n;
    std::memcpy (out, s.data(), n); out[n] = 0;
}
inline std::string trim (const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    return s.substr (a, b - a);
}
inline std::string upper (const std::string& s)
{
    std::string o = s;
    for (auto& c : o) if (c >= 'a' && c <= 'z') c = (char) (c - 32);
    return o;
}
// integer field: "" -> dflt (ok), digits -> value, anything else -> bad
inline bool num (const std::string& f, int dflt, int& v)
{
    const auto t = trim (f);
    if (t.empty()) { v = dflt; return true; }
    char* end = nullptr;
    const long x = std::strtol (t.c_str(), &end, 10);
    if (end == t.c_str() || *end != 0 || x < -100000 || x > 100000) return false;
    v = (int) x; return true;
}

// usage: "0-63: Off; 64-127: On". false = malformed (the caller drops the list, keeps the row)
inline bool parseUsage (const std::string& s, std::vector<Usage>& out)
{
    out.clear();
    size_t i = 0;
    while (i < s.size())
    {
        size_t j = s.find (';', i);
        if (j == std::string::npos) j = s.size();
        const auto item = trim (s.substr (i, j - i));
        i = j + 1;
        if (item.empty()) continue;
        const size_t c = item.find (':');
        if (c == std::string::npos) { out.clear(); return false; }
        const auto range = trim (item.substr (0, c)), text = trim (item.substr (c + 1));
        Usage u { 0, 0, '=', text };
        const size_t d = range.find_first_of ("-~", 1);
        if (d == std::string::npos) { if (! num (range, -1, u.lo) || u.lo < 0) { out.clear(); return false; } u.hi = u.lo; }
        else
        {
            u.how = range[d];
            if (! num (range.substr (0, d), -1, u.lo) || ! num (range.substr (d + 1), -1, u.hi) || u.lo < 0 || u.hi < u.lo) { out.clear(); return false; }
        }
        if (text.empty() || text.find (':') != std::string::npos) { out.clear(); return false; }   // ':' is reserved
        out.push_back (u);
    }
    return true;
}

// one CSV record from text at pos (RFC 4180 quotes; "" = a quote); false at the end
inline bool record (const std::string& t, size_t& pos, std::vector<std::string>& f)
{
    f.clear();
    if (pos >= t.size()) return false;
    std::string cur;
    bool q = false;
    while (pos < t.size())
    {
        const char c = t[pos++];
        if (q)
        {
            if (c == '"') { if (pos < t.size() && t[pos] == '"') { cur += '"'; ++pos; } else q = false; }
            else cur += c;
        }
        else if (c == '"') q = true;
        else if (c == ',') { f.push_back (cur); cur.clear(); }
        else if (c == '\n' || c == '\r')
        {
            if (c == '\r' && pos < t.size() && t[pos] == '\n') ++pos;
            break;
        }
        else cur += c;
    }
    f.push_back (cur);
    return true;
}

constexpr size_t kMaxFile = 4u << 20;
constexpr int kMaxParams = 4096;

// parse a whole file's text; returns false when it is not a midi.guide CSV (no header with parameter_name)
inline bool parse (const std::string& text, Guide& g)
{
    g = {};
    size_t pos = 0;
    if (text.size() >= 3 && (unsigned char) text[0] == 0xEF && (unsigned char) text[1] == 0xBB && (unsigned char) text[2] == 0xBF) pos = 3;
    std::vector<std::string> f;
    enum { Man, Dev, Sec, Name, CcM, CcL, CcMin, CcMax, CcDef, NM, NL, NMin, NMax, NDef, Ori, Use, NCols };
    static const char* names[NCols] = { "manufacturer", "device", "section", "parameter_name", "cc_msb", "cc_lsb", "cc_min_value",
                                        "cc_max_value", "cc_default_value", "nrpn_msb", "nrpn_lsb", "nrpn_min_value",
                                        "nrpn_max_value", "nrpn_default_value", "orientation", "usage" };
    int col[NCols];
    for (auto& c : col) c = -1;
    while (record (text, pos, f))                                    // header: the first non-empty record
    {
        if (f.size() == 1 && trim (f[0]).empty()) continue;
        for (size_t i = 0; i < f.size(); ++i)
        {
            const auto h = trim (f[i]);
            for (int k = 0; k < NCols; ++k) if (h == names[k]) col[k] = (int) i;
        }
        break;
    }
    if (col[Name] < 0 || (col[CcM] < 0 && col[NM] < 0)) return false;
    auto get = [&] (int k) -> std::string { return col[k] >= 0 && col[k] < (int) f.size() ? f[(size_t) col[k]] : std::string(); };
    int line = 1;
    while (record (text, pos, f))
    {
        ++line;
        if (f.size() == 1 && trim (f[0]).empty()) continue;
        ++g.rows;
        auto bad = [&] (const char* why)
        {
            if (g.badRows++ == 0) g.firstBad = "line " + std::to_string (line) + ": " + why;
        };
        if ((int) g.params.size() >= kMaxParams) { bad ("over 4096 parameters"); continue; }
        Param p;
        p.name = cleanUtf8 (trim (get (Name)));
        p.section = cleanUtf8 (trim (get (Sec)));
        if (p.name.empty()) { bad ("no parameter_name"); continue; }
        int cm, cl, cmin, cmax, cdef, nm, nl, nmin, nmax, ndef;
        if (! num (get (CcM), -1, cm) || ! num (get (CcL), -1, cl) || ! num (get (CcMin), 0, cmin) || ! num (get (CcMax), -1, cmax)
            || ! num (get (CcDef), -1, cdef) || ! num (get (NM), -1, nm) || ! num (get (NL), -1, nl) || ! num (get (NMin), 0, nmin)
            || ! num (get (NMax), -1, nmax) || ! num (get (NDef), -1, ndef))
        { bad ("not a number"); continue; }
        const bool haveCc = cm >= 0, haveN = nm >= 0 || nl >= 0;
        if (! haveCc && ! haveN) { bad ("no CC / NRPN number"); continue; }
        if ((haveCc && (cm > 127 || cl > 127)) || (haveN && (nm > 127 || nl > 127))) { bad ("number above 127"); continue; }
        Binding cc, nr;
        if (haveCc)
        {
            cc.a = (uint8_t) cm;
            if (cl >= 0)
            {
                cc.kind = Cc14; cc.b = (uint8_t) cl;
                if (cmax < 0) cmax = 127;
                if (cmax <= 127) { cc.lo = cmin * 128; cc.hi = cmax * 128 + 127; cc.def = cdef < 0 ? cc.lo : cdef * 128; }
                else { cc.lo = cmin; cc.hi = cmax; cc.def = cdef < 0 ? cmin : cdef; }
            }
            else { cc.kind = Cc7; cc.lo = cmin; cc.hi = cmax < 0 ? 127 : cmax; cc.def = cdef < 0 ? cc.lo : cdef; }
            if (cc.lo < 0 || cc.hi > 16383 || cc.lo > cc.hi || (cc.kind == Cc7 && cc.hi > 127)) { if (! haveN) { bad ("CC range"); continue; } cc.kind = None; }
        }
        if (haveN)
        {
            nr.kind = Nrpn; nr.a = (uint8_t) (nm < 0 ? 0 : nm); nr.b = (uint8_t) (nl < 0 ? 0 : nl);
            nr.lo = nmin; nr.hi = nmax < 0 ? 127 : nmax; nr.def = ndef < 0 ? nr.lo : ndef;
            if (nr.lo < 0 || nr.hi > 16383 || nr.lo > nr.hi) { if (cc.kind == None) { bad ("NRPN range"); continue; } nr.kind = None; }
        }
        p.bind = (nr.kind != None && (cc.kind == None || nr.hi - nr.lo > cc.hi - cc.lo)) ? nr : cc;
        p.bind.def = p.bind.clamp (p.bind.def);
        p.bind.centered = trim (get (Ori)) == "centered";
        if (! parseUsage (cleanUtf8 (get (Use)), p.usage)) p.usage.clear();
        if (g.manufacturer.empty()) { g.manufacturer = cleanUtf8 (trim (get (Man))); g.device = cleanUtf8 (trim (get (Dev))); }
        g.params.push_back (std::move (p));
    }
    return true;
}

inline bool load (const char* path, Guide& g, std::string& log)
{
    FILE* fp = std::fopen (path, "rb");
    if (fp == nullptr) { log = "cannot open"; return false; }
    std::string t;
    char buf[16384];
    size_t n;
    while ((n = std::fread (buf, 1, sizeof buf, fp)) > 0 && t.size() < kMaxFile) t.append (buf, n);
    std::fclose (fp);
    const bool cut = t.size() >= kMaxFile;
    if (cut) { t.resize (kMaxFile); const size_t nl = t.rfind ('\n'); if (nl != std::string::npos) t.resize (nl + 1); }
    if (! parse (t, g)) { log = "not a midi.guide CSV (no parameter_name / cc_msb / nrpn_msb header)"; return false; }
    log = std::to_string (g.params.size()) + " parameters, " + std::to_string (g.badRows) + " bad rows skipped"
        + (g.firstBad.empty() ? std::string() : " (" + g.firstBad + ")") + (cut ? ", file cut at 4 MB" : "");
    return true;
}

// ---- [drumguides] drum note maps: the dataset's <Device>.triggers.csv (CONTRIBUTING.md "triggers" format: one row per
// sound - manufacturer, device, section, sound_name, sound_description, midi_channel, note_number_min_value,
// note_number_max_value, note_number_default_value, comments, velocity_usage). Read by the SET SCALE > DRUM MAP page
// (MAP knob): pad k = the k-th sound in file order, its default note; the pad label = a short form of sound_name.
struct DrumSound { std::string name; int note = -1; };
struct DrumMap
{
    std::string manufacturer, device;
    std::vector<DrumSound> sounds;
    int badRows = 0;
    const DrumSound* byNote (int n) const { for (const auto& d : sounds) if (d.note == n) return &d; return nullptr; }
};
constexpr int kMaxSounds = 128;

inline bool parseTriggers (const std::string& text, DrumMap& d)
{
    d = {};
    size_t pos = 0;
    if (text.size() >= 3 && (unsigned char) text[0] == 0xEF && (unsigned char) text[1] == 0xBB && (unsigned char) text[2] == 0xBF) pos = 3;
    std::vector<std::string> f;
    enum { Man, Dev, Name, NMin, NMax, NDef, NCols };
    static const char* names[NCols] = { "manufacturer", "device", "sound_name", "note_number_min_value", "note_number_max_value",
                                        "note_number_default_value" };
    int col[NCols];
    for (auto& c : col) c = -1;
    while (record (text, pos, f))
    {
        if (f.size() == 1 && trim (f[0]).empty()) continue;
        for (size_t i = 0; i < f.size(); ++i) { const auto h = trim (f[i]); for (int k = 0; k < NCols; ++k) if (h == names[k]) col[k] = (int) i; }
        break;
    }
    if (col[Name] < 0 || (col[NDef] < 0 && col[NMin] < 0)) return false;
    auto get = [&] (int k) -> std::string { return col[k] >= 0 && col[k] < (int) f.size() ? f[(size_t) col[k]] : std::string(); };
    while (record (text, pos, f))
    {
        if (f.size() == 1 && trim (f[0]).empty()) continue;
        if ((int) d.sounds.size() >= kMaxSounds) { ++d.badRows; continue; }
        DrumSound s;
        s.name = cleanUtf8 (trim (get (Name)));
        int def, mn, mx;
        if (! num (get (NDef), -1, def) || ! num (get (NMin), -1, mn) || ! num (get (NMax), -1, mx)) { ++d.badRows; continue; }
        if (def < 0 && mn >= 0 && mx > mn) continue;                   // a chromatic range (e.g. LM DRUM "Chromatic mode"): no pad note
        s.note = def >= 0 ? def : mn;
        if (s.name.empty() || s.note < 0 || s.note > 127) { ++d.badRows; continue; }
        if (d.manufacturer.empty()) { d.manufacturer = cleanUtf8 (trim (get (Man))); d.device = cleanUtf8 (trim (get (Dev))); }
        d.sounds.push_back (std::move (s));
    }
    return true;
}

inline bool loadTriggers (const char* path, DrumMap& d, std::string& log)
{
    FILE* fp = std::fopen (path, "rb");
    if (fp == nullptr) { log = "cannot open"; return false; }
    std::string t;
    char buf[16384];
    size_t n;
    while ((n = std::fread (buf, 1, sizeof buf, fp)) > 0 && t.size() < kMaxFile) t.append (buf, n);
    std::fclose (fp);
    if (! parseTriggers (t, d)) { log = "not a drum map (no sound_name / note_number header)"; return false; }
    log = std::to_string (d.sounds.size()) + " sounds, " + std::to_string (d.badRows) + " bad rows skipped";
    return true;
}

// a sound name for the 7-character pad label: the first of "A / B" alternatives, upper case, common drum words
// shortened ("Closed hi-hat" -> "CL HAT", "Bass drum" -> "KICK", "Conga high" -> "CONGA H"), then cut to 7
inline std::string drumShort (const std::string& name)
{
    std::string s = name.substr (0, name.find (" / "));
    std::string u;
    for (char c : s) u += (c >= 'a' && c <= 'z') ? (char) (c - 32) : c;
    static const char* rep[][2] = { { "BASS DRUM", "KICK" }, { "KICK DRUM", "KICK" }, { "SNARE DRUM", "SNARE" },
        { "CLOSED HI-HAT", "CL HAT" }, { "CLOSED HIHAT", "CL HAT" }, { "CLOSED HAT", "CL HAT" }, { "OPEN HI-HAT", "OP HAT" },
        { "OPEN HIHAT", "OP HAT" }, { "OPEN HAT", "OP HAT" }, { "PEDAL HI-HAT", "PED HAT" }, { "HAND CLAP", "CLAP" },
        { "HANDCLAP", "CLAP" }, { "RIM SHOT", "RIM" }, { "RIMSHOT", "RIM" }, { "SIDESTICK", "SSTICK" },
        { "REVERSE CYMBAL", "REV CYM" }, { "CYMBAL", "CYM" }, { "TAMBOURINE", "TAMB" },
        { " HIGH", " H" }, { " LOW", " L" }, { " MID", " M" }, { "HI-HAT", "HAT" } };
    for (auto& r : rep)
    {
        const std::string a = r[0], b = r[1];
        for (size_t at = 0; (at = u.find (a, at)) != std::string::npos; at += b.size()) u.replace (at, a.size(), b);
    }
    return u.size() > 7 ? u.substr (0, 7) : u;
}

// ---- display -------------------------------------------------------------------------------------------------------
// the value as the guide names it: a usage entry that is not continuous ('~') names v, else the number (centred
// parameters show the offset from the middle, "+12" / "-3" / "0")
inline std::string valueText (const Binding& b, const std::vector<Usage>* usage, int v)
{
    if (usage != nullptr)
        for (const auto& u : *usage)
            if (v >= u.lo && v <= u.hi && u.how != '~') return u.text;
    char s[16];
    if (b.centered)
    {
        const int mid = (b.lo + b.hi + 1) / 2, d = v - mid;
        std::snprintf (s, sizeof s, d > 0 ? "+%d" : "%d", d);
    }
    else std::snprintf (s, sizeof s, "%d", v);
    return s;
}
// "CC #74", "CC #28/60", "NRPN 1:3"
inline std::string msgText (const Binding& b)
{
    char s[24];
    if (b.kind == Cc7) std::snprintf (s, sizeof s, "CC #%d", b.a);
    else if (b.kind == Cc14) std::snprintf (s, sizeof s, "CC #%d/%d", b.a, b.b);
    else if (b.kind == Nrpn) std::snprintf (s, sizeof s, "NRPN %d:%d", b.a, b.b);
    else s[0] = 0;
    return s;
}
// knob step for a range: about 128 detents end to end (fine = 1)
inline int detent (const Binding& b) { const int s = (b.hi - b.lo + 1) / 128; return s < 1 ? 1 : s; }
}
