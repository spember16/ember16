// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [library] LIBRARY (user 2026-12-22): every sample under the two Samples folders as one list, sorted into groups from its file and
// folder names, with BPM and key where a loop's name has them. Plain C++ (no JUCE): tools/library_test.cpp.
//  - scan() reads the folders on a worker (28,000 files on a stick: ~2 s), nothing is written; the result never changes (the page
//    swaps in a new one), names in one block of memory, 16 bytes a sample.
//  - The names only suggest: what the user set (Marks: a sound's or a whole folder's group) wins, what no name tells is UNSORTED.
//  - Marks (stars, groups, recently used) live in one small file of ours; samples and folders are never touched.
#pragma once
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace lib
{
enum Group : uint8_t { All, Kick, Snare, Clap, Hat, Perc, DrumLoop, Bass, Chord, Melody, Vocal, Fx, Unsorted, kGroups };
inline const char* groupName (int g)
{
    static const char* const n[kGroups] = { "ALL", "KICK", "SNARE", "CLAP", "HAT", "PERC", "DRUM LOOP", "BASS", "CHORD", "MELODY", "VOCAL", "FX", "UNSORTED" };
    return n[g >= 0 && g < kGroups ? g : 0];
}
enum Flags : uint8_t { Loop = 1, Star = 2 };

// ---------------------------------------------------------------- names
// one word of a name, lower case: letters or digits only ("TS_DrumLoop120bpm" = ts drum loop 120 bpm)
template <class F> inline void words (const char* s, size_t n, F f)
{
    char w[24]; size_t k = 0; int kind = 0;                              // 1 lower, 2 digit, 3 upper
    auto flush = [&] { if (k > 0) { w[k] = 0; f (w, k); } k = 0; };
    for (size_t i = 0; i <= n; ++i)
    {
        const unsigned char c = i < n ? (unsigned char) s[i] : 0;
        const int t = c >= 'a' && c <= 'z' ? 1 : c >= '0' && c <= '9' ? 2 : c >= 'A' && c <= 'Z' ? 3 : c >= 0x80 ? 1 : 0;
        const bool cut = t == 0 || (kind == 2) != (t == 2) || (kind == 1 && t == 3)
                      || (kind == 3 && t == 3 && i + 1 < n && s[i + 1] >= 'a' && s[i + 1] <= 'z' && k > 1);   // "FXKick" = fx kick
        if (cut && k > 0) flush();
        kind = t;
        if (t != 0 && k + 1 < sizeof w) w[k++] = (char) std::tolower (c);
    }
}
struct Word { const char* w; uint8_t g; };
inline int groupOfWord (const char* w, size_t n)
{
    static const Word kW[] = {   // sorted by nothing: hashed once below
        { "kick", Kick }, { "kik", Kick }, { "kck", Kick }, { "bd", Kick }, { "bassdrum", Kick }, { "snare", Snare }, { "snr", Snare }, { "sd", Snare }, { "sn", Snare },
        { "rim", Snare }, { "rimshot", Snare }, { "clap", Clap }, { "clp", Clap }, { "snap", Clap }, { "hat", Hat }, { "hihat", Hat }, { "hh", Hat }, { "chh", Hat }, { "ohh", Hat },
        { "ch", Hat }, { "oh", Hat }, { "cymbal", Hat }, { "cym", Hat }, { "crash", Hat }, { "ride", Hat }, { "perc", Perc }, { "percussion", Perc }, { "tom", Perc }, { "conga", Perc },
        { "bongo", Perc }, { "shaker", Perc }, { "shkr", Perc }, { "tamb", Perc }, { "tambourine", Perc }, { "cowbell", Perc }, { "clave", Perc }, { "woodblock", Perc }, { "triangle", Perc },
        { "timbale", Perc }, { "guiro", Perc }, { "maraca", Perc }, { "bass", Bass }, { "bassline", Bass }, { "sub", Bass }, { "808", Bass }, { "reese", Bass }, { "chord", Chord }, { "stab", Chord }, { "pad", Chord },
        { "rhodes", Chord }, { "piano", Chord }, { "keys", Chord }, { "organ", Chord }, { "epiano", Chord }, { "melody", Melody }, { "melodic", Melody }, { "lead", Melody }, { "synth", Melody },
        { "arp", Melody }, { "pluck", Melody }, { "bell", Melody }, { "guitar", Melody }, { "sax", Melody }, { "flute", Melody }, { "string", Melody }, { "strings", Melody }, { "brass", Melody }, { "horn", Melody }, { "cello", Melody },
        { "violin", Melody }, { "trumpet", Melody }, { "riff", Melody }, { "songstarter", Melody }, { "music", Melody }, { "vocal", Vocal }, { "vox", Vocal }, { "voc", Vocal }, { "voice", Vocal }, { "acapella", Vocal }, { "speech", Vocal }, { "chant", Vocal },
        { "fx", Fx }, { "sfx", Fx }, { "riser", Fx }, { "sweep", Fx }, { "impact", Fx }, { "noise", Fx }, { "uplifter", Fx }, { "downlifter", Fx }, { "atmos", Fx }, { "atmosphere", Fx }, { "ambience", Fx },
        { "texture", Fx }, { "foley", Fx }, { "effect", Fx }, { "drum", DrumLoop }, { "drumloop", DrumLoop }, { "beat", DrumLoop }, { "break", DrumLoop }, { "breakbeat", DrumLoop }, { "top", DrumLoop } };
    static const std::map<std::string, uint8_t> m = [] { std::map<std::string, uint8_t> x; for (auto& e : kW) x[e.w] = e.g; return x; }();
    auto it = m.find (std::string (w, n));
    if (it == m.end() && n > 3 && w[n - 1] == 's') it = m.find (std::string (w, n - 1));
    return it == m.end() ? 0 : it->second;
}
// what the names say; a drum word beats the general ones ("Snare Loop", "Kick Bass"), the first of the rest wins ("Synth Bass" = BASS)
inline int groupOf (const char* s, size_t n)
{
    static const int8_t rank[kGroups] = { 99, 0, 1, 2, 3, 4, 9, 5, 6, 7, 5, 8, 99 };
    int best = 0;
    words (s, n, [&] (const char* w, size_t k) { const int g = groupOfWord (w, k); if (g && (best == 0 || rank[g] < rank[best])) best = g; });
    return best;
}
inline bool saysLoop (const char* s, size_t n) { bool l = false; words (s, n, [&] (const char* w, size_t k) { l |= ! std::strncmp (w, "loop", 4) && k <= 5; l |= k > 5 && ! std::strcmp (w + k - 4, "loop"); }); return l; }
// "120 bpm", "bpm120"; plain = also a number of its own (100 .. 189, not the last word: that is a take number)
inline int bpmOf (const char* s, size_t n, bool plain)
{
    int bpm = 0, last = 0, lone = 0; bool after = false;
    words (s, n, [&] (const char* w, size_t k)
    {
        if (lone && ! bpm && plain) bpm = -lone;                          // something follows the number
        lone = 0;
        if (std::isdigit ((unsigned char) w[0]))
        {
            const int v = k <= 3 ? std::atoi (w) : 0;
            if (after && v >= 50 && v <= 220) bpm = v;
            if (v >= 100 && v < 190) lone = v;
            last = v; after = false;
            return;
        }
        const bool b = ! std::strcmp (w, "bpm");
        if (b && last >= 50 && last <= 220) bpm = last;
        after = b && last == 0; last = 0;
    });
    return bpm < 0 ? -bpm : bpm;
}
// 0 none, else 1 + root * 2 + minor (as gkey::pack). Only a word that is nothing but a key: Am, F#m, Bbmaj, Cmin, G
inline int keyOf (const char* s, size_t n)
{
    static const int8_t kR[7] = { 9, 11, 0, 2, 4, 5, 7 };
    int found = 0;
    for (size_t i = 0; i < n; ++i)
    {
        if (i > 0 && (std::isalnum ((unsigned char) s[i - 1]) || s[i - 1] == '#')) continue;
        if (s[i] < 'A' || s[i] > 'G') continue;
        size_t j = i + 1; int r = kR[s[i] - 'A'];
        if (j < n && s[j] == '#') { r = (r + 1) % 12; ++j; } else if (j < n && s[j] == 'b') { r = (r + 11) % 12; ++j; }
        char t[8] {}; size_t k = 0;
        while (j < n && std::isalpha ((unsigned char) s[j]) && k < 7) t[k++] = s[j++];
        if (j < n && std::isalnum ((unsigned char) s[j])) continue;
        const bool one = k == 1 && t[0] == 'M';
        for (auto& c : t) c = (char) std::tolower ((unsigned char) c);
        if (k == 0 && s[i] == 'A' && i + 1 < n && s[i + 1] == ' ') continue;   // "A Background": the article
        if (k == 0 || one || ! std::strcmp (t, "maj") || ! std::strcmp (t, "major")) found = 1 + r * 2;
        else if (! std::strcmp (t, "m") || ! std::strcmp (t, "min") || ! std::strcmp (t, "minor")) found = 1 + r * 2 + 1;
    }
    return found;
}
inline const char* keyName (int k)
{
    static const char* const n[25] = { "", "C", "Cm", "C#", "C#m", "D", "Dm", "D#", "D#m", "E", "Em", "F", "Fm", "F#", "F#m", "G", "Gm", "G#", "G#m", "A", "Am", "A#", "A#m", "B", "Bm" };
    return n[k >= 0 && k < 25 ? k : 0];
}
// goes with the song: the same key, its relative, or one step round the circle of fifths
inline bool keyFits (int song, int k)
{
    if (song <= 0 || k <= 0) return false;
    auto wheel = [] (int x, bool& minor) { minor = ((x - 1) & 1) != 0; int r = (x - 1) / 2; if (minor) r = (r + 3) % 12; return r * 7 % 12; };
    bool a, b; const int d = (wheel (song, a) - wheel (k, b) + 12) % 12;
    return d == 0 || (a == b && (d == 1 || d == 11));
}
inline bool bpmFits (double song, int b)                                  // within 6 %, also at half and double time
{
    if (b <= 0 || song <= 0) return false;
    for (double m : { 0.5, 1.0, 2.0 }) if (std::abs (b * m / song - 1.0) <= 0.06) return true;
    return false;
}

// case ignored, numbers by value (a2 < a10)
inline int natural (const char* a, const char* b)
{
    for (;;)
    {
        if (std::isdigit ((unsigned char) *a) && std::isdigit ((unsigned char) *b))
        {
            while (*a == '0') ++a; while (*b == '0') ++b;
            const char *x = a, *y = b;
            while (std::isdigit ((unsigned char) *x)) ++x; while (std::isdigit ((unsigned char) *y)) ++y;
            if (x - a != y - b) return x - a < y - b ? -1 : 1;
            for (; a < x; ++a, ++b) if (*a != *b) return *a < *b ? -1 : 1;
            continue;
        }
        const int c = std::tolower ((unsigned char) *a), d = std::tolower ((unsigned char) *b);
        if (c != d) return c < d ? -1 : 1;
        if (c == 0) return 0;
        ++a; ++b;
    }
}

// ---------------------------------------------------------------- what the user marked
struct Marks
{
    std::set<std::string> stars, starDirs;                                // "0/Saved/x.wav": root index + path below it
    std::map<std::string, uint8_t> group, groupDir;
    std::vector<std::string> recent;                                      // newest first
    static constexpr size_t kRecent = 100;
    bool dirty = false;

    void use (const std::string& k)
    {
        recent.erase (std::remove (recent.begin(), recent.end(), k), recent.end());
        recent.insert (recent.begin(), k);
        if (recent.size() > kRecent) recent.resize (kRecent);
        dirty = true;
    }
    void renamed (const std::string& a, const std::string& b)             // b empty = gone; a folder takes what is in it along
    {
        auto map = [&] (const std::string& k) -> std::string { return k == a ? b : k.size() > a.size() && k[a.size()] == '/' && ! k.compare (0, a.size(), a) ? (b.empty() ? b : b + k.substr (a.size())) : k; };
        auto fixSet = [&] (std::set<std::string>& s) { std::set<std::string> n; for (auto& k : s) if (auto m = map (k); ! m.empty()) n.insert (m); s.swap (n); };
        auto fixMap = [&] (std::map<std::string, uint8_t>& s) { std::map<std::string, uint8_t> n; for (auto& k : s) if (auto m = map (k.first); ! m.empty()) n[m] = k.second; s.swap (n); };
        fixSet (stars); fixSet (starDirs); fixMap (group); fixMap (groupDir);
        std::vector<std::string> r; for (auto& k : recent) if (auto m = map (k); ! m.empty()) r.push_back (m); recent.swap (r);
        dirty = true;
    }
    static std::string text (const Marks& m)
    {
        std::string o = "EMBER16 LIBRARY 1\n";
        auto line = [&o] (char t, const std::string& k, int g = -1) { if (k.find ('\n') != std::string::npos) return; o += t; o += '\t'; if (g >= 0) { o += groupName (g); o += '\t'; } o += k; o += '\n'; };
        for (auto& k : m.starDirs) line ('D', k);
        for (auto& k : m.stars) line ('S', k);
        for (auto& k : m.groupDir) line ('F', k.first, k.second);
        for (auto& k : m.group) line ('G', k.first, k.second);
        for (auto& k : m.recent) line ('R', k);
        return o;
    }
    static Marks parse (const std::string& t)
    {
        Marks m; size_t a = 0;
        if (t.compare (0, 16, "EMBER16 LIBRARY ") != 0) return m;
        while (a < t.size())
        {
            size_t e = t.find ('\n', a); if (e == std::string::npos) break;   // (a torn last line does not count)
            const std::string l = t.substr (a, e - a); a = e + 1;
            if (l.size() < 3 || l[1] != '\t') continue;
            std::string k = l.substr (2); int g = 0;
            if (l[0] == 'F' || l[0] == 'G')
            {
                const size_t p = k.find ('\t'); if (p == std::string::npos) continue;
                for (int i = 1; i < kGroups; ++i) if (! k.compare (0, p, groupName (i))) g = i;
                if (g == 0) continue;
                k = k.substr (p + 1);
            }
            switch (l[0]) { case 'D': m.starDirs.insert (k); break; case 'S': m.stars.insert (k); break; case 'F': m.groupDir[k] = (uint8_t) g; break; case 'G': m.group[k] = (uint8_t) g; break;
                            case 'R': if (m.recent.size() < kRecent) m.recent.push_back (k); break; default: break; }
        }
        return m;
    }
    bool load (const char* path)
    {
        FILE* f = std::fopen (path, "rb"); if (f == nullptr) return false;
        std::string t; char b[4096]; for (size_t n; (n = std::fread (b, 1, sizeof b, f)) > 0 && t.size() < 8u << 20;) t.append (b, n);
        std::fclose (f); *this = parse (t); return true;
    }
    bool save (const char* path)                                          // a full new file, then renamed over the old one
    {
        const std::string tmp = std::string (path) + ".new", t = text (*this);
        FILE* f = std::fopen (tmp.c_str(), "wb"); if (f == nullptr) return false;
        const bool ok = std::fwrite (t.data(), 1, t.size(), f) == t.size() && std::fflush (f) == 0 && ::fsync (fileno (f)) == 0;
        if (std::fclose (f) != 0 || ! ok || std::rename (tmp.c_str(), path) != 0) { ::unlink (tmp.c_str()); return false; }
        dirty = false; return true;
    }
};

// ---------------------------------------------------------------- the list
struct Entry { uint32_t name, dir; uint8_t group, own, flags, key; uint8_t bpm; };   // own = the names' group (when a mark is taken back)
struct Dir { std::string path; int parent = -1; uint8_t root = 0; uint8_t names = 0; bool loop = false, star = false; int pack = -1; uint32_t count = 0; };   // path below the root, "" = the root itself; count = with everything below
struct List
{
    std::vector<char> text;
    std::vector<Entry> e;                                                 // by name (natural)
    std::vector<Dir> d;                                                   // [0], [1] = the roots
    std::vector<std::string> base;                                        // the roots' full paths
    std::vector<std::string> packs;                                       // the first folder below a root, by name
    std::vector<std::pair<int64_t, uint32_t>> taken;                      // recordings (below Saved): time, entry; newest first
    bool present[2] {};
    const char* name (uint32_t i) const { return text.data() + e[i].name; }
    std::string key (uint32_t i) const { return dirKey ((int) e[i].dir) + "/" + name (i); }
    std::string dirKey (int k) const { return std::to_string ((int) d[(size_t) k].root) + (d[(size_t) k].path.empty() ? "" : "/" + d[(size_t) k].path); }
    std::string file (uint32_t i) const { return dirPath ((int) e[i].dir) + "/" + name (i); }
    std::string dirPath (int k) const { const auto& x = d[(size_t) k]; return base[x.root] + (x.path.empty() ? "" : "/" + x.path); }
    const char* dirName (int k) const { const auto& p = d[(size_t) k].path; const size_t s = p.rfind ('/'); return p.c_str() + (s == std::string::npos ? 0 : s + 1); }
    // "0/Saved/x.wav" of a full path; "" = not below a root
    std::string keyOfPath (const std::string& f) const
    {
        for (size_t r = 0; r < base.size(); ++r) if (! base[r].empty() && f.size() > base[r].size() && ! f.compare (0, base[r].size(), base[r]) && f[base[r].size()] == '/') return std::to_string (r) + f.substr (base[r].size());
        return {};
    }
    int find (const std::string& k) const                                 // entry of a key, -1 (folder, then a binary search by name)
    {
        const size_t s = k.rfind ('/'); if (s == std::string::npos) return -1;
        const std::string dk = k.substr (0, s); const char* n = k.c_str() + s + 1;
        auto it = std::lower_bound (e.begin(), e.end(), n, [this] (const Entry& a, const char* b) { return natural (text.data() + a.name, b) < 0; });
        for (; it != e.end() && natural (text.data() + it->name, n) == 0; ++it) if (! std::strcmp (text.data() + it->name, n) && dirKey ((int) it->dir) == dk) return (int) (it - e.begin());
        return -1;
    }
    int findDir (const std::string& k) const { for (size_t i = 0; i < d.size(); ++i) if (d[i].root == (uint8_t) (k[0] - '0') && dirKey ((int) i) == k) return (int) i; return -1; }

    void apply (const Marks& m)                                           // groups + stars from the marks (UI thread or the worker before it hands over)
    {
        std::vector<uint8_t> dg (d.size(), 0);
        for (size_t i = 0; i < d.size(); ++i)                             // (a parent always comes before its children)
        {
            const auto k = dirKey ((int) i); const auto g = m.groupDir.find (k);
            dg[i] = g != m.groupDir.end() ? g->second : d[i].parent >= 0 ? dg[(size_t) d[i].parent] : 0;
            d[i].star = m.starDirs.count (k) != 0;
        }
        for (auto& x : e) { x.group = dg[x.dir] ? dg[x.dir] : x.own; x.flags &= (uint8_t) ~Star; }
        for (auto& g : m.group) if (const int i = find (g.first); i >= 0) e[(size_t) i].group = g.second;
        for (auto& s : m.stars) if (const int i = find (s); i >= 0) e[(size_t) i].flags |= Star;
    }
};

inline bool isSample (const char* n)
{
    const char* p = std::strrchr (n, '.'); if (p == nullptr || n[0] == '.') return false;
    for (const char* x : { ".wav", ".aif", ".aiff", ".flac", ".mp3" }) if (! ::strcasecmp (p, x)) return true;
    return false;
}

// reads both folders; nullptr = stopped. Worker thread
inline std::shared_ptr<List> scan (const std::string roots[2], const Marks& marks, const std::atomic<bool>& stop, std::atomic<int>* progress = nullptr)
{
    auto L = std::make_shared<List>();
    L->base = { roots[0], roots[1] };
    std::vector<int> todo;
    for (int r = 0; r < 2; ++r) { Dir x; x.root = (uint8_t) r; L->d.push_back (x); struct stat st; if (! roots[r].empty() && ::stat (roots[r].c_str(), &st) == 0 && S_ISDIR (st.st_mode)) { L->present[r] = true; todo.push_back (r); } }
    std::vector<std::pair<int64_t, std::string>> taken;
    for (size_t t = 0; t < todo.size(); ++t)                              // breadth first: parents before children
    {
        if (stop.load()) return nullptr;
        const int k = todo[t]; const std::string full = L->dirPath (k);
        DIR* h = ::opendir (full.c_str()); if (h == nullptr) continue;
        while (dirent* n = ::readdir (h))
        {
            if (n->d_name[0] == '.') continue;
            int type = n->d_type;
            if (type == DT_UNKNOWN) { struct stat st; type = ::lstat ((full + "/" + n->d_name).c_str(), &st) == 0 ? (S_ISDIR (st.st_mode) ? DT_DIR : S_ISREG (st.st_mode) ? DT_REG : 0) : 0; }
            const size_t len = std::strlen (n->d_name);
            if (type == DT_DIR)
            {
                if (std::count (L->d[(size_t) k].path.begin(), L->d[(size_t) k].path.end(), '/') > 14) continue;
                Dir x; const auto& p = L->d[(size_t) k];
                x.path = p.path.empty() ? n->d_name : p.path + "/" + n->d_name; x.parent = k; x.root = p.root;
                const int g = groupOf (n->d_name, len); x.names = (uint8_t) (g ? g : p.names); x.loop = p.loop || saysLoop (n->d_name, len);
                L->d.push_back (x); todo.push_back ((int) L->d.size() - 1);
                continue;
            }
            if (type != DT_REG || ! isSample (n->d_name)) continue;
            const size_t stem = (size_t) (std::strrchr (n->d_name, '.') - n->d_name);
            const auto& p = L->d[(size_t) k];
            Entry x {}; x.name = (uint32_t) L->text.size(); x.dir = (uint32_t) k;
            L->text.insert (L->text.end(), n->d_name, n->d_name + len + 1);
            bool loop = p.loop || saysLoop (n->d_name, stem);
            int b = bpmOf (n->d_name, stem, loop);
            if (b == 0 && loop) b = bpmOf (L->dirName (k), std::strlen (L->dirName (k)), false);
            loop |= b > 0;
            const int g = groupOf (n->d_name, stem);
            x.own = (uint8_t) (g ? g : p.names ? p.names : Unsorted); x.bpm = (uint8_t) std::min (b, 255);
            x.flags = loop ? Loop : 0; x.key = loop ? (uint8_t) keyOf (n->d_name, stem) : 0;
            L->e.push_back (x);
            if (! p.path.compare (0, 5, "Saved")) { struct stat st; const std::string f = full + "/" + n->d_name; if (::stat (f.c_str(), &st) == 0) taken.push_back ({ (int64_t) st.st_mtime, std::to_string ((int) p.root) + "/" + p.path + "/" + n->d_name }); }
        }
        ::closedir (h);
        if (progress != nullptr) progress->store ((int) L->e.size());
    }
    if (stop.load()) return nullptr;
    const char* tx = L->text.data();
    std::stable_sort (L->e.begin(), L->e.end(), [tx] (const Entry& a, const Entry& b) { return natural (tx + a.name, tx + b.name) < 0; });
    for (auto& x : L->e) for (int k = (int) x.dir; k >= 0; k = L->d[(size_t) k].parent) ++L->d[(size_t) k].count;
    std::map<std::string, int> pk;
    for (auto& x : L->d) if (! x.path.empty() && x.count > 0) pk.emplace (x.path.substr (0, x.path.find ('/')), 0);
    { std::vector<std::string> n; for (auto& p : pk) n.push_back (p.first); std::sort (n.begin(), n.end(), [] (auto& a, auto& b) { return natural (a.c_str(), b.c_str()) < 0; }); for (size_t i = 0; i < n.size(); ++i) pk[n[i]] = (int) i; L->packs = n; }
    for (auto& x : L->d) if (! x.path.empty()) { const auto it = pk.find (x.path.substr (0, x.path.find ('/'))); x.pack = it == pk.end() ? -1 : it->second; }
    std::sort (taken.rbegin(), taken.rend());
    for (size_t i = 0; i < taken.size() && i < 50; ++i) if (const int k = L->find (taken[i].second); k >= 0) L->taken.push_back ({ taken[i].first, (uint32_t) k });
    L->apply (marks);
    return L;
}

// ---------------------------------------------------------------- the list kept from last time
// Reading a stick for the first time after power-on takes ~7 s for 28,000 files (its folders are all over it); the kept list is there at once and
// is checked behind it. One file of ours (~1.3 MB), a full new one renamed over the old; anything odd in it = no list, the folders are read.
// It belongs to one set of folders: sig = the names at the top of both Samples folders (another stick = another sig)
inline uint64_t mix64 (uint64_t h, const void* p, size_t n) { const auto* b = static_cast<const uint8_t*> (p); for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull; return h; }
inline uint64_t topSig (const std::string roots[2])
{
    uint64_t h = 1469598103934665603ull;
    for (int r = 0; r < 2; ++r)
    {
        uint64_t s = 0; h = mix64 (h, roots[r].data(), roots[r].size());
        if (DIR* d = roots[r].empty() ? nullptr : ::opendir (roots[r].c_str())) { s = 1; while (dirent* n = ::readdir (d)) if (n->d_name[0] != '.') s += mix64 (7 + (uint64_t) r, n->d_name, std::strlen (n->d_name)); ::closedir (d); }   // (any order)
        h = mix64 (h, &s, sizeof s);
    }
    return h;
}
struct Pack
{
    std::string o; const std::string* i = nullptr; size_t at = 0; bool ok = true;
    void raw (const void* p, size_t n) { o.append (static_cast<const char*> (p), n); }
    void num (uint64_t v) { raw (&v, sizeof v); }
    void str (const std::string& s) { num (s.size()); raw (s.data(), s.size()); }
    bool get (void* p, size_t n) { if (! ok || n > i->size() - at) return ok = false; std::memcpy (p, i->data() + at, n); at += n; return true; }
    uint64_t num() { uint64_t v = 0; get (&v, sizeof v); return v; }
    size_t count (size_t each) { const uint64_t n = num(); if (n > (i->size() - at) / (each ? each : 1)) { ok = false; return 0; } return (size_t) n; }
    std::string str() { const size_t n = count (1); std::string s (n, 0); if (n) get (&s[0], n); return s; }
};
inline std::string listBytes (const List& L, uint64_t sig)
{
    Pack p; p.raw ("E16LIST2", 8); p.num (sig);
    p.num (L.text.size()); p.raw (L.text.data(), L.text.size());
    p.num (L.e.size()); for (auto x : L.e) { x.group = x.own; x.flags &= (uint8_t) ~Star; p.raw (&x, sizeof x); }      // (the marks have their own file)
    p.num (L.d.size()); for (auto& x : L.d) { p.str (x.path); p.num ((uint64_t) (int64_t) x.parent); p.num ((uint64_t) x.root | (uint64_t) x.names << 8 | (uint64_t) x.loop << 16); p.num ((uint64_t) (int64_t) x.pack); p.num (x.count); }
    p.num (L.packs.size()); for (auto& x : L.packs) p.str (x);
    p.num (L.taken.size()); for (auto& x : L.taken) { p.num ((uint64_t) x.first); p.num (x.second); }
    p.num ((uint64_t) L.present[0] | (uint64_t) L.present[1] << 1);
    p.num (mix64 (1469598103934665603ull, p.o.data(), p.o.size()));
    return p.o;
}
inline std::shared_ptr<List> listFrom (const std::string& b, const std::string roots[2], uint64_t sig, const Marks& marks)
{
    if (b.size() < 32 || b.compare (0, 8, "E16LIST2") != 0) return nullptr;
    uint64_t sum; std::memcpy (&sum, b.data() + b.size() - 8, 8); if (sum != mix64 (1469598103934665603ull, b.data(), b.size() - 8)) return nullptr;
    Pack p; p.i = &b; p.at = 8; if (p.num() != sig) return nullptr;
    auto L = std::make_shared<List>(); L->base = { roots[0], roots[1] };
    L->text.resize (p.count (1)); if (! L->text.empty()) p.get (L->text.data(), L->text.size());
    L->e.resize (p.count (sizeof (Entry))); for (auto& x : L->e) p.get (&x, sizeof x);
    const size_t nd = p.count (40); for (size_t k = 0; k < nd && p.ok; ++k) { Dir x; x.path = p.str(); x.parent = (int) (int64_t) p.num(); const auto v = p.num(); x.root = (uint8_t) (v & 1); x.names = (uint8_t) (v >> 8); x.loop = (v >> 16 & 1) != 0; x.pack = (int) (int64_t) p.num(); x.count = (uint32_t) p.num(); p.ok &= x.parent < (int) k; L->d.push_back (x); }
    for (size_t k = p.count (8); k > 0 && p.ok; --k) L->packs.push_back (p.str());
    for (size_t k = p.count (16); k > 0 && p.ok; --k) { const auto a = (int64_t) p.num(); L->taken.push_back ({ a, (uint32_t) p.num() }); }
    const auto pr = p.num(); L->present[0] = pr & 1; L->present[1] = pr >> 1 & 1;
    if (! p.ok || nd < 2 || L->text.empty() || L->text.back() != 0) return nullptr;
    for (auto& x : L->e) if (x.name >= L->text.size() || x.dir >= nd || x.own >= kGroups) return nullptr;
    for (auto& x : L->taken) if (x.second >= L->e.size()) return nullptr;
    L->apply (marks);
    return L;
}
inline std::string readFile (const char* path) { std::string t; if (FILE* f = std::fopen (path, "rb")) { char b[65536]; for (size_t n; (n = std::fread (b, 1, sizeof b, f)) > 0 && t.size() < 64u << 20;) t.append (b, n); std::fclose (f); } return t; }
inline bool writeFile (const char* path, const std::string& t)
{
    const std::string tmp = std::string (path) + ".new"; FILE* f = std::fopen (tmp.c_str(), "wb"); if (f == nullptr) return false;
    const bool ok = std::fwrite (t.data(), 1, t.size(), f) == t.size() && std::fflush (f) == 0 && ::fsync (fileno (f)) == 0;
    if (std::fclose (f) != 0 || ! ok || std::rename (tmp.c_str(), path) != 0) { ::unlink (tmp.c_str()); return false; }
    return true;
}

// ---------------------------------------------------------------- what the page shows
struct Filter
{
    int group = All, kind = 0;                                            // kind: 0 all, 1 one-shot, 2 loop
    bool fitBpm = false, fitKey = false, starred = false;
    int where = -1, pack = -1;                                            // root; List::packs
    double songBpm = 120; int songKey = 0;
    std::string text;                                                     // every word in the file's or its folders' names
};
inline bool contains (const char* hay, const std::string& low)            // low: lower case
{
    const char c0 = low[0];
    for (; *hay; ++hay)
        if (std::tolower ((unsigned char) *hay) == c0) { size_t i = 1; for (; i < low.size() && hay[i] && std::tolower ((unsigned char) hay[i]) == low[i]; ++i) {} if (i == low.size()) return true; }
    return false;
}
inline void select (const List& L, const Filter& f, std::vector<uint32_t>& out)
{
    out.clear();
    std::vector<std::string> w;
    { std::string c; for (char ch : f.text + " ") { if (ch == ' ') { if (! c.empty() && w.size() < 8) w.push_back (c); c.clear(); } else c += (char) std::tolower ((unsigned char) ch); } }
    std::vector<uint8_t> dm (L.d.size(), 0);                              // the words a folder (or one above it) has
    if (! w.empty()) for (size_t i = 0; i < L.d.size(); ++i) { if (L.d[i].parent >= 0) dm[i] = dm[(size_t) L.d[i].parent]; const char* n = L.dirName ((int) i); for (size_t k = 0; k < w.size(); ++k) if (contains (n, w[k])) dm[i] |= (uint8_t) (1u << k); }
    const uint8_t all = (uint8_t) ((1u << w.size()) - 1u);
    for (uint32_t i = 0; i < L.e.size(); ++i)
    {
        const auto& e = L.e[i];
        if (f.group != All && e.group != f.group) continue;
        const bool loop = (e.flags & Loop) != 0;
        if (f.kind != 0 && loop != (f.kind == 2)) continue;
        if (f.starred && ! (e.flags & Star)) continue;
        const auto& d = L.d[e.dir];
        if (f.where >= 0 && d.root != f.where) continue;
        if (f.pack >= 0 && d.pack != f.pack) continue;
        if (f.fitBpm && loop && ! bpmFits (f.songBpm, e.bpm)) continue;    // (one-shots fit every tempo)
        if (f.fitKey && loop && ! keyFits (f.songKey, e.key)) continue;
        if (! w.empty()) { uint8_t m = dm[e.dir]; for (size_t k = 0; k < w.size() && m != all; ++k) if (! (m >> k & 1) && contains (L.name (i), w[k])) m |= (uint8_t) (1u << k); if (m != all) continue; }
        out.push_back (i);
    }
}
inline void recent (const List& L, const Marks& m, std::vector<uint32_t>& out)   // used, then recorded
{
    out.clear();
    for (auto& k : m.recent) if (const int i = L.find (k); i >= 0) out.push_back ((uint32_t) i);
    for (auto& t : L.taken) if (std::find (out.begin(), out.end(), t.second) == out.end()) out.push_back (t.second);
}
// a folder: its folders, then its samples
inline void children (const List& L, int dir, std::vector<int>& dirs, std::vector<uint32_t>& files)
{
    dirs.clear(); files.clear();
    for (size_t i = 0; i < L.d.size(); ++i) if (L.d[i].parent == dir) dirs.push_back ((int) i);
    std::sort (dirs.begin(), dirs.end(), [&L] (int a, int b) { if (L.d[(size_t) a].star != L.d[(size_t) b].star) return L.d[(size_t) a].star; return natural (L.dirName (a), L.dirName (b)) < 0; });
    for (uint32_t i = 0; i < L.e.size(); ++i) if ((int) L.e[i].dir == dir) files.push_back (i);
}
}
