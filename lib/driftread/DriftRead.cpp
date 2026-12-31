// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [driftread] see DriftRead.h
#include "DriftRead.h"
#include "base/PluginIds.h"
#include "base/Sha256.h"
#include "base/os/File.h"
#include "model/Project.h"
#include "model/PlaybackGrid.h"
#include "model/SliceTable.h"
#include "params/MidiFx.h"
#include "services/interop/sp16/Exporter.h"
#include "services/interop/sp16/Importer.h"
#include "services/interop/sp16/StepMatrix.h"
#include "services/library/Locations.h"
#include "services/store/Bundle.h"
#include "services/universal/sp16app/TristanFields.h"
#include "services/universal/sp16app/TristanSidecar.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <set>

namespace driftread
{
namespace
{
namespace fs = std::filesystem;
namespace sp = services::interop::sp16;
namespace tr = services::interop::sp16::tristan;
using model::LockSlot;
using model::TrackType;
using sp::Node;
using sp::Var;
using Bytes = std::vector<std::byte>;

bool midiType (TrackType t) { return t == TrackType::Midi || t == TrackType::As1; }
Node* find (Node& n, std::string_view type)
{
    const auto it = std::ranges::find (n.children, type, &Node::type);
    return it == n.children.end() ? nullptr : &*it;
}
Node& make (Node& n, std::string_view type)
{
    if (auto* c = find (n, type)) return *c;
    n.children.push_back ({ std::string (type), {}, {} });
    return n.children.back();
}
void set (Node& n, std::string_view key, Var v)
{
    for (auto& [k, old] : n.props) if (k == key) { old = std::move (v); return; }
    n.props.emplace_back (std::string (key), std::move (v));
}
void seed (Node& n, std::string_view key, Var v) { if (n.prop (key) == nullptr) n.props.emplace_back (std::string (key), std::move (v)); }

// ---- PLUGIN tracks: EMBER16 keeps them as a sample track with a PITCH lock for the root (60 = none) and its own words
struct PlugNote { std::uint8_t track, step; std::int8_t iv[3]; int lenQ; };           // one per step that plays, per pattern
struct PlugPattern { int scene, pattern; std::vector<PlugNote> notes; };

const model::StepLock* lockAt (const model::Pattern& p, int step, int track, LockSlot slot)
{
    for (auto& l : p.locks) if (l.step == step && l.track == track && l.slot == slot) return &l;
    return nullptr;
}
void plugToSample (model::Scene& scene, int s, int t, std::vector<PlugPattern>& out, int& chordsCut)
{
    auto& tk = scene.tracks[(std::size_t) t];
    for (int p = 0; p < base::kPatterns; ++p)
    {
        auto& pt = scene.patterns[(std::size_t) p];
        PlugPattern pp { s, p, {} };
        std::vector<model::StepLock> made;
        for (int st = 0; st < base::kStepsPerPattern; ++st)
        {
            auto& cell = pt.cells[(std::size_t) t][(std::size_t) st];
            if (cell.empty()) continue;
            auto value = [&] (LockSlot slot, double usual) { const auto* l = lockAt (pt, st, t, slot); return l != nullptr ? l->value : usual; };
            const int root = std::clamp ((int) std::lround (value (LockSlot::MidiNote, tk.midi.notes[0])), 0, 127);
            PlugNote n { (std::uint8_t) t, (std::uint8_t) st, { 0, 0, 0 }, 0 };
            int have = 0;
            for (std::size_t k = 1; k < model::kNoteSlots.size(); ++k)
            {
                const int iv = (int) std::lround (value (model::kNoteSlots[k], k < tk.midi.notes.size() ? tk.midi.notes[k] : 0));
                if (iv == 0) continue;
                if (have < 3) n.iv[have++] = (std::int8_t) std::clamp (iv, -63, 63); else ++chordsCut;
            }
            n.lenQ = std::clamp ((int) std::lround (value (LockSlot::MidiLength, tk.midi.length) * 4.0), 1, 4095);
            model::StepLock pitch; pitch.step = (std::uint8_t) st; pitch.track = (std::uint8_t) t; pitch.slot = LockSlot::Pitch; pitch.value = root - 60;
            made.push_back (pitch);
            int vel = (int) std::lround (value (LockSlot::MidiVelocity, 0));
            if (vel <= 0) vel = cell.velocity;                                   // a plug-in always plays the step's own
            cell.velocity = (std::uint8_t) std::clamp (vel, 1, 127);
            pp.notes.push_back (n);
        }
        std::erase_if (pt.locks, [t] (const model::StepLock& l)            // notes and MIDI values have no place on a sample track
        {
            return l.track == t && (l.slot == LockSlot::Pitch || (l.slot >= LockSlot::MidiNote && l.slot <= LockSlot::Cc2P6) || l.slot >= LockSlot::Note5);
        });
        for (auto& l : made) pt.setLock (l);
        if (! pp.notes.empty()) out.push_back (std::move (pp));
    }
    tk.type = TrackType::Sample;
    tk.playback.sample.clear();
    tk.playback.pitchCents = 0;
    tk.ampEnv.velocitySensitive = true;
}

// a step record's words in a blob of `steps` steps a track (track by track, 152 bytes a record)
struct StepBlob
{
    Bytes raw; int steps = 0;
    static constexpr int kMost = 256;
    bool load (const Var* v)
    {
        if (v == nullptr || v->t != Var::T::Binary || v->bin.empty()) return false;
        auto r = sp::inflateZlib (v->bin, sp::kRecordBytes * 16u * kMost);
        if (! r || r->empty() || r->size() % (sp::kRecordBytes * 16u) != 0) return false;
        raw = std::move (r.value()); steps = (int) (raw.size() / (sp::kRecordBytes * 16u));
        return true;
    }
    std::uint8_t* word (int track, int step, int w) { return reinterpret_cast<std::uint8_t*> (raw.data()) + (std::size_t) (track * steps + step) * sp::kRecordBytes + (std::size_t) w * 4u; }
    static std::uint32_t get (const std::uint8_t* p) { return p[0] | (std::uint32_t) p[1] << 8 | (std::uint32_t) p[2] << 16 | (std::uint32_t) p[3] << 24; }
    static void put (std::uint8_t* p, std::uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (std::uint8_t) (v >> (8 * i)); }
    void lock (int track, int step, int id, int tag, std::uint32_t v22)
    {
        auto* p = word (track, step, 3 + id);
        put (p, (get (p) & 0xc0000000u) | (v22 & 0x3fffffu) << 8 | (std::uint32_t) tag);
    }
    bool free (int track, int step, int id) { return ((get (word (track, step, 3 + id)) >> 8) & 0x3fffffu) == 0x3f8000u; }
    Var save() const { return Var::ofBinary (sp::deflateZlib (raw, 6)); }
};

// slices cut by hand: DriftOS keeps what differs from the equal grid, the SP-16 all cuts and the sample's end
Var sliceCuts (const model::SliceSettings& sl, std::int64_t frames)
{
    std::vector<std::int64_t> b;
    const int n = std::clamp (sl.gridCount, 1, model::slice::kTableSlices);
    const auto from = std::clamp<std::int64_t> (sl.gridStart, 0, std::max<std::int64_t> (0, frames - 1));
    for (int k = 0; k < n; ++k) b.push_back (from + model::playback::gridFrame (k + 1, n, frames - from));
    for (std::size_t i = 0; i + 1 < sl.grids.size(); i += 2)
        if (const auto tag = sl.grids[i]; tag >= 0 && tag < n) b[(std::size_t) tag] = sl.grids[i + 1]; else if (tag == model::slice::kAddedTag) b.push_back (sl.grids[i + 1]);
    for (auto& v : b) v = std::clamp<std::int64_t> (v, 0, frames - 1);
    std::ranges::sort (b);
    b.erase (std::unique (b.begin(), b.end()), b.end());
    if (b.size() > (std::size_t) model::slice::kTableSlices) b.resize ((std::size_t) model::slice::kTableSlices);
    b.push_back (frames);
    std::vector<Var> out;
    for (auto v : b) out.push_back (Var::ofInt ((std::int32_t) v));
    return Var::ofArray (std::move (out));
}

// what a step keeps itself in DriftOS and the exporter leaves out on a track with samples: how hard it was hit, its repeats.
// The SP-16 has a lock for each. And values a setting cannot have, so that one odd number does not cost the whole effect
void settle (model::Project& p)
{
    for (auto& sc : p.scenes)
    {
        for (auto& pt : sc.patterns)
            for (int t = 0; t < base::kTracks; ++t)
            {
                const bool midi = midiType (sc.tracks[(std::size_t) t].type);
                for (int st = 0; st < base::kStepsPerPattern; ++st)
                {
                    const auto& cell = pt.cells[(std::size_t) t][(std::size_t) st];
                    if (cell.empty() || cell.trig == model::Trig::Param) continue;
                    auto lock = [&] (LockSlot slot, double v)
                    {
                        if (lockAt (pt, st, t, slot) != nullptr) return;
                        model::StepLock l; l.step = (std::uint8_t) st; l.track = (std::uint8_t) t; l.slot = slot; l.value = v; pt.setLock (l);
                    };
                    if (! midi && cell.velocity != 127) lock (LockSlot::Velocity, cell.velocity);
                    if (! midi && cell.retrig > 1) lock (LockSlot::RetriggerCount, cell.retrig);
                }
            }
        auto fx = [] (model::EffectSlot& e) { if (e.type == model::EffectType::Transient) e.params[4] = 0.0; };
        fx (sc.masterFx); fx (sc.sendFx);
        for (auto& tk : sc.tracks)
        {
            for (auto& e : tk.insertFx) fx (e);
            for (auto& m : tk.midiFx)
                if (m.type != 0) for (int k = 0; k < params::midifx::kValues; ++k) m.values[(std::size_t) k] = params::midifx::clampValue ((params::midifx::Type) m.type, k, m.values[(std::size_t) k]);
        }
    }
}

int splitIndex (const Node& n, std::string_view type)
{
    const auto [name, i] = sp::splitSuffix (n.type);
    return name == type && i ? *i : -1;
}

// ---- where EMBER16 keeps what the SP-16's format has no place for. updateTristanExtras (DriftOS's own writer of EMBER16's
// settings) only touches settings that are there: so a setting this project uses gets its neutral value first
bool own (const model::EffectSlot& e) { return e.type != model::EffectType::Off && tr::ownEffect (tr::effectName (e.type)); }
bool noStock (const model::EffectSlot& e) { return e.type != model::EffectType::Off && ! tr::effectName (e.type).empty(); }
Node emptyFx (std::string type) { return { std::move (type), { { "effectType", Var::ofString ("Off") } }, {} }; }

void seedTrack (Node& n, const model::Track& t)
{
    if (t.insertFx[2].type != model::EffectType::Off && find (n, "InsertFx2") == nullptr) n.children.push_back (emptyFx ("InsertFx2"));
    for (int k = 0; k < 2; ++k)
        if (auto* fx = find (n, "InsertFx" + std::to_string (k)); fx != nullptr && (own (t.insertFx[(std::size_t) k]) || t.insertFx[(std::size_t) k].shiftParams))
            seed (*fx, "sp16Params", Var::ofArray ({}));
    if (t.send.postFader) seed (make (n, "SendData"), "sp16SendMode", Var::ofString ("PRE"));
    auto& lfo = make (n, "LfoData");
    if (t.ampEnv.decay != 0 || t.ampEnv.sustain != 0) { seed (lfo, "ampDecay", Var::ofInt (0)); seed (lfo, "ampSustain", Var::ofInt (0)); }
    if (t.playback.stretch == model::StretchMode::Grain) seed (lfo, "grainOn", Var::ofInt (0));
    if (t.playback.stretch == model::StretchMode::Wave) seed (lfo, "waveOn", Var::ofInt (0));
    if (! t.lfo.destination2.empty()) { seed (lfo, "destination2", Var::ofInt (0)); seed (lfo, "depth2", Var::ofInt (0)); }
    if (! t.lfo.envelopeDestination.empty()) { seed (lfo, "envDestination", Var::ofInt (0)); seed (lfo, "envDepth", Var::ofInt (0)); seed (lfo, "envDecay", Var::ofInt (0)); }
    if (t.masterKeyFollow != 0) seed (make (n, "ScaleSetting"), "keyFollow", Var::ofInt (t.masterKeyFollow == 1 ? 1 : 0));
    if (midiType (t.type))
    {
        if (t.midiScale.type == model::scales::kDrumMap) { auto& m = make (n, "ScaleSettingMidi"); seed (m, "sp16DrumOn", Var::ofInt (1)); seed (m, "sp16DrumMap", Var::ofString ("")); }
        const model::MidiTrack usual {};
        if (t.midi.mixValue != usual.mixValue || t.midi.mixCc != usual.mixCc) make (n, "Sp16MidiMix");
        auto& m = make (n, "MidiTrackData");
        if (t.midi.cc3 != usual.cc3) make (m, "Sp16MidiCc3Data");
        if (t.midi.cc4 != usual.cc4) make (m, "Sp16MidiCc4Data");
    }
    if (std::ranges::any_of (t.midiFx, [] (auto& f) { return f.type != 0; })) make (n, "Sp16MidiFx");
}
void seedPattern (Node& n, const model::Pattern& p, const model::Scene& scene, int index)
{
    const model::TrackLoops usual {};
    if (p.loops.length != usual.length || p.loops.start != usual.start || p.loops.rate != usual.rate || p.loops.reset != usual.reset)
        seed (n, "sp16appReset", Var::ofInt (0));
    if (p.follow.on()) seed (n, "sp16xFollow", Var::ofInt (0));
    if (std::ranges::any_of (p.trackFollow, [] (auto& r) { return r.on(); })) seed (n, "sp16xFollowTracks", Var::ofBinary (Bytes (64)));
    if (std::ranges::any_of (p.midiFxOff, [] (bool b) { return b; })) seed (n, "sp16appMfxOff", Var::ofInt (0));
    if (std::ranges::any_of (p.locks, [] (auto& l) { return l.change != model::LockChange::Revert; })) seed (n, "sp16appLockModes", Var::ofBinary ({}));
    if (std::ranges::any_of (scene.tracks, [index] (auto& t) { return std::ranges::any_of (t.motion, [index] (auto& m) { return m.pattern == index; }); }))
        seed (n, "sp16appMotion", Var::ofBinary ({ std::byte { 'M' }, std::byte { 1 } }));
    if (p.length > sp::kStepCount) seed (n, "sp16appPatternLength", Var::ofInt (sp::kStepCount));
    if (p.hasSequenceAfter (sp::kStepCount)) seed (n, "sp16appSteps", Var::ofBinary ({}));
}
void seedProject (Node& root, const model::Project& p)
{
    if (p.settings.masterKey >= 1) seed (root, "masterKey", Var::ofString (p.settings.masterKey == 1 ? "1B" : "1A"));
    for (auto& sn : root.children)
        if (const int s = splitIndex (sn, "SceneData"); s >= 0 && s < base::kScenes)
        {
            auto& sc = p.scenes[(std::size_t) s];
            if (sc.follow.on()) seed (sn, "sp16xFollow", Var::ofInt (0));
            for (const auto& [name, fx] : { std::pair { "MasterFx", &sc.masterFx }, std::pair { "SendFx", &sc.sendFx } })
                if (auto* bus = find (sn, name); bus != nullptr && find (*bus, "Sp16BusFx") == nullptr && noStock (*fx))
                {   // an effect the stock bus has stays the stock one
                    const auto* type = bus->prop ("effectType");
                    if (type == nullptr || type->t != Var::T::String || type->s == "Off" || type->s == "FxType_Off") bus->children.push_back (emptyFx ("Sp16BusFx"));
                }
            for (auto& c : sn.children)
                if (const int t = splitIndex (c, "TrackData"); t >= 0 && t < base::kTracks) seedTrack (c, sc.tracks[(std::size_t) t]);
                else if (const int k = splitIndex (c, "PatternData"); k >= 0 && k < base::kPatterns) seedPattern (c, sc.patterns[(std::size_t) k], sc, k);
        }
}

// JUCE's text form of a memory block: size, ".", 6 bits a character, the lowest first
std::string blockText (const Bytes& b)
{
    static constexpr char digits[] = ".ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+";
    auto out = std::to_string (b.size()) + ".";
    for (std::size_t i = 0, n = (b.size() * 8 + 5) / 6; i < n; ++i)
    {
        unsigned v = 0;
        for (std::size_t k = 0; k < 6; ++k) if (const auto at = i * 6 + k; at < b.size() * 8) v |= (std::to_integer<unsigned> (b[at / 8]) >> (at % 8) & 1u) << k;
        out += digits[v];
    }
    return out;
}
std::optional<Bytes> pluginState (const fs::path& folder, const std::string& id)
{
    static constexpr std::string_view content = "sha256:";
    if (! id.starts_with (content) || id.size() != content.size() + 64 || ! std::all_of (id.begin() + 7, id.end(), [] (unsigned char c) { return std::isxdigit (c) != 0; })) return {};
    auto r = base::os::readFile ((folder / "plugins" / (id.substr (content.size()) + ".clapstate")).string(), std::size_t { 16 } << 20);
    if (! r || base::Sha256::contentId (r.value()) != id) return {};
    return std::move (r.value());
}

// 1.61's step chance in word 25: 1..7 = these percentages (PadCore.h kProbPct)
int chanceCode (double pct)
{
    static constexpr int table[] = { 10, 25, 33, 50, 66, 75, 90 };
    int best = 0;
    for (int i = 1; i < 7; ++i) if (std::fabs (table[i] - pct) < std::fabs (table[best] - pct)) best = i;
    return best + 1;
}

// DriftOS reads a project under a plug-in's newest name. Who has the older file has it under its older id
struct Known { std::string id, name, file; };
Known known (const std::string& id, const std::string& name, const Options& o)
{
    for (auto& e : base::kPluginRenames)
        if (id == e.current && o.havePlugin)
        {
            if (o.havePlugin (std::string (e.file))) return { id, name, std::string (e.file) };
            if (o.havePlugin (std::string (e.oldFile))) return { std::string (e.previous), name, std::string (e.oldFile) };
        }
    return { id, name, "" };                                       // DriftOS keeps no file name: found by its id (PluginRack)
}

struct Finder
{
    const model::Project& project; const Options& o; const fs::path& folder;
    static bool isFile (const fs::path& p) { std::error_code ec; return fs::is_regular_file (p, ec); }
    std::string find (const model::SampleRef& ref) const
    {
        namespace lib = services::library;
        const auto at = lib::splitLocation (ref.path);
        std::vector<fs::path> tries;
        const bool safe = lib::safeRelativePath (at.path);
        if (at.kind == lib::LocationKind::Absolute) { if (! at.path.empty() && at.path[0] == '/') tries.emplace_back (at.path); }
        else if (! safe) return {};
        else if (at.kind == lib::LocationKind::Bundle) tries.push_back (folder / "samples" / at.path);
        else if (at.kind == lib::LocationKind::Library) for (auto& l : o.libraries) tries.push_back (fs::path (l) / at.path);
        else
        {
            for (auto& [name, dir] : o.externals) if (name == at.volume) tries.push_back (fs::path (dir) / at.path);
            for (auto& [name, dir] : o.externals) if (name.empty()) tries.push_back (fs::path (dir) / at.path);
        }
        // a later DriftOS keeps a copy beside the project, whatever place the project names
        if (const auto name = fs::path (at.path).filename().string(); ! name.empty() && name != "." && name != "..") tries.push_back (folder / "samples" / name);
        for (auto& t : tries) if (isFile (t)) return t.string();
        return {};
    }
};
}

bool looksLikeProject (const std::string& folder) { return Finder::isFile (fs::path (folder) / "manifest.cbor"); }

static Result readChecked (const std::string& folderName, const Options& o)
{
    Result out;
    const fs::path folder (folderName);
    if (! looksLikeProject (folderName)) { out.error = "This is not a DriftOS project."; return out; }
    services::store::OpenOptions oo; oo.threads = 1; oo.recover = false; oo.recordings = false;
    auto opened = services::store::openBundle (folder, oo);
    if (! opened) { out.error = "The DriftOS project cannot be read."; out.report = opened.error().message + " " + opened.error().detail; return out; }
    auto& project = *opened->project;
    if (opened->readOnly) out.notes.push_back ("Made with a newer DriftOS: check it by ear.");
    if (opened->damagedChunks.any()) out.notes.push_back ("Some damaged parts were left out.");

    // an SP-16 or EMBER16 project that DriftOS had opened: its original is kept inside, and what was not changed is taken from it
    std::optional<Node> original;
    const bool imported = project.origin.format == "sp16-prj";
    if (imported)
        if (auto bytes = base::os::readFile ((folder / "source" / "original.prj").string(), std::size_t { 64 } << 20); bytes)
            if (auto tree = sp::readContainer (bytes.value()); tree) original = std::move (tree.value());

    // ---- PLUGIN and DECK tracks
    struct Plug { int scene, track; bool fx; std::string id, name, state; bool bypass; };
    std::vector<Plug> plugs; std::vector<PlugPattern> plugNotes; int chordsCut = 0, decks = 0, frozen = 0, plugFx = 0, unknownFx = 0, cutsLost = 0, soundsLost = 0;
    std::set<std::string> lostFx;
    for (int s = 0; s < base::kScenes; ++s)
        for (int t = 0; t < base::kTracks; ++t)
        {
            auto& tk = project.scenes[(std::size_t) s].tracks[(std::size_t) t];
            if (tk.type == TrackType::Plugin)
            {
                frozen += tk.plugin.frozen.has_value();
                plugs.push_back ({ s, t, false, tk.plugin.id, tk.plugin.name, tk.plugin.state, tk.plugin.bypass });
                plugToSample (project.scenes[(std::size_t) s], s, t, plugNotes, chordsCut);
            }
            else if (tk.type == TrackType::Deck) { ++decks; tk.type = TrackType::Sample; }
            bool havePlugFx = false;
            for (std::size_t k = 0; k < tk.insertFx.size(); ++k)
            {
                auto& e = tk.insertFx[k];
                if (e.type == model::EffectType::Off) continue;
                if (e.type == model::EffectType::Plugin)
                {   // EMBER16 has one PLUGIN FX a track, after FX3
                    if (! havePlugFx && ! e.plugin.id.empty()) { havePlugFx = true; plugs.push_back ({ s, t, true, e.plugin.id, e.plugin.name, e.plugin.state, e.bypass }); }
                    else ++plugFx;
                }
                else if (k >= 3 || (tr::effectName (e.type).empty() && e.type != model::EffectType::Reverb)) ++unknownFx;
            }
        }

    settle (project);

    // ---- the SP-16 project
    const Finder finder { project, o, folder };
    std::map<std::string, std::string> urls, fileOf;
    std::set<std::string> used;
    sp::ExportOptions eo;
    eo.explicitLoopVelocity = true;
    eo.sampleUrl = [&] (const model::SampleRef& ref) -> std::optional<std::string>
    {
        if (const auto it = urls.find (ref.id); it != urls.end()) return it->second.empty() ? std::nullopt : std::optional (it->second);
        const auto file = fileOf[ref.id] = finder.find (ref);
        std::string u = file.empty() || ! o.url ? std::string() : o.url (file);
        if (u.empty())
        {
            out.missing.push_back (ref.name.empty() ? fs::path (ref.path).filename().string() : ref.name);
            // its place by name, so the track says which sample is missing and finds it when it is put there
            const auto at = services::library::splitLocation (ref.path);
            if (ref.id.starts_with ("sp16:$")) u = ref.id.substr (5);
            else if (at.kind == services::library::LocationKind::External && services::library::safeRelativePath (at.path))
                u = (at.volume == "INTERNAL" ? "$Int0/%Smp/" : "$Ext0/%Smp/") + at.path;
        }
        else ++out.samples;
        urls.emplace (ref.id, u);
        return u.empty() ? std::nullopt : std::optional (u);
    };
    auto ex = sp::exportTree (project, original ? &*original : nullptr, eo);
    if (! ex) { out.error = "The DriftOS project cannot be converted."; out.report = ex.error().message + " " + ex.error().detail; return out; }
    Node& tree = ex->tree;

    // ---- EMBER16's own settings
    sp::MigrationReport mine;
    if (! imported || project.origin.importer >= sp::kEmberSequenceImporterVersion)
    {
        seedProject (tree, project);
        auto now = std::make_unique<model::Project> (project);
        now->origin.format = "sp16-prj"; now->origin.importer = sp::kImporterVersion;
        if (auto r = sp::updateTristanExtras (tree, *now, mine); ! r) out.report += "extras: " + r.error().message + "\n";
    }

    // ---- PLUGIN tracks, step chance: straight into the tree
    for (auto& sn : tree.children)
    {
        const int s = splitIndex (sn, "SceneData");
        if (s < 0 || s >= base::kScenes) continue;
        const auto& sc = project.scenes[(std::size_t) s];
        for (const auto& [name, fx] : { std::pair { "MasterFx", &sc.masterFx }, std::pair { "SendFx", &sc.sendFx } })
            if (auto* bus = find (sn, name); bus != nullptr && fx->bypass && fx->type != model::EffectType::Off) set (*bus, "bBypass", Var::ofBool (true));   // the exporter has it on
        if (sc.masterFx.type != model::EffectType::Off && sc.sendFx.type != model::EffectType::Off) set (tree, "sp16BusFx", Var::ofString ("BOTH"));
        for (auto& c : sn.children)
        {
            if (const int t = splitIndex (c, "TrackData"); t >= 0 && t < base::kTracks)
            {
                const auto& tk = sc.tracks[(std::size_t) t];
                if (! tk.slices.grids.empty() || tk.slices.gridStart != 0)
                {
                    const auto f = fileOf.find (tk.playback.sample);
                    const long long len = f != fileOf.end() && ! f->second.empty() && o.frames ? o.frames (f->second) : 0;
                    if (len > 1 && len < INT32_MAX)
                    {
                        auto cuts = sliceCuts (tk.slices, len);
                        auto& sd = make (c, "SliceData");
                        set (sd, "nGrids", Var::ofInt ((std::int32_t) cuts.a.size() - 1)); set (sd, "grids", std::move (cuts));
                    }
                    else ++cutsLost;
                }
                for (auto& pl : plugs)
                    if (pl.scene == s && pl.track == t)
                    {
                        const std::string key = pl.fx ? "sp16xPluginFx" : "sp16xPlugin";
                        const auto k = known (pl.id, pl.name, o);
                        if (! pl.fx) set (c, "trackMode", Var::ofString ("Sample"));
                        set (c, key, Var::ofString (k.id)); set (c, key + "Name", Var::ofString (k.name)); set (c, key + "File", Var::ofString (k.file));
                        if (pl.bypass) set (c, key + "Bypass", Var::ofInt (1));
                        if (! pl.state.empty())
                        {
                            if (const auto st = pluginState (folder, pl.state)) set (c, key + "State", Var::ofString (blockText (*st)));
                            else ++soundsLost;
                        }
                        ++out.plugins;
                    }
            }
            const int p = splitIndex (c, "PatternData");
            if (p < 0 || p >= base::kPatterns) continue;
            const auto& pt = sc.patterns[(std::size_t) p];
            StepBlob near, later; bool dirtyNear = false, dirtyLater = false;
            const bool haveNear = near.load (c.prop ("Steps")) && near.steps == sp::kStepCount, haveLater = later.load (c.prop ("sp16appSteps"));
            auto put = [&] (int track, int step, int id, int tag, std::uint32_t v, bool onlyFree)
            {
                StepBlob* b = step < sp::kStepCount ? (haveNear ? &near : nullptr) : (haveLater && step - sp::kStepCount < later.steps ? &later : nullptr);
                const int at = step < sp::kStepCount ? step : step - sp::kStepCount;
                if (b == nullptr || (onlyFree && ! b->free (track, at, id))) return;
                b->lock (track, at, id, tag, v); (b == &near ? dirtyNear : dirtyLater) = true;
            };
            for (auto& pp : plugNotes)
                if (pp.scene == s && pp.pattern == p)
                    for (auto& n : pp.notes)
                    {   // SeqCore.h [plugnotes]: the marker + three intervals, then LENGTH in quarter steps
                        std::uint32_t iv = 0;
                        for (int k = 0; k < 3; ++k) iv |= (std::uint32_t) (n.iv[k] + 64) << (7 * k);
                        put (n.track, n.step, 0x13, 0xD3, iv, false);
                        put (n.track, n.step, 0x14, 0xD4, (std::uint32_t) n.lenQ, false);
                    }
            for (int t = 0; t < base::kTracks; ++t)
            {
                const int usual = sc.tracks[(std::size_t) t].seq.probability;
                for (int st = 0; st < base::kStepsPerPattern; ++st)
                {
                    if (pt.cells[(std::size_t) t][(std::size_t) st].empty()) continue;
                    const auto* l = lockAt (pt, st, t, LockSlot::Probability);
                    const double pct = l != nullptr ? l->value : usual;
                    if (pct < 95.0) put (t, st, 0x16, 0x16, (std::uint32_t) chanceCode (pct), true);
                }
            }
            if (dirtyNear) set (c, "Steps", near.save());
            if (dirtyLater) set (c, "sp16appSteps", later.save());
        }
    }
    const auto file = sp::writeContainer (tree);
    out.prj.resize (file.size());
    std::memcpy (out.prj.data(), file.data(), file.size());

    auto say = [&] (bool when, std::string s) { if (when) out.notes.push_back (std::move (s)); };
    // (at most 44 letters: one line of the popup)
    say (soundsLost > 0, std::to_string (soundsLost) + " plug-in sounds were not found.");
    say (decks > 0, "DECK tracks are empty here.");
    say (frozen > 0, "Frozen tracks play their plug-in again.");
    say (chordsCut > 0, "Plug-in chords have 4 notes at most.");
    say (cutsLost > 0, "Slices of missing samples are equal parts.");
    say (unknownFx > 0, "Some DriftOS effects were left out.");
    say (plugFx > 0, "Only one plug-in effect a track came along.");
    out.report += "read: " + std::to_string (opened->report.warnings.size()) + " warnings\n" + ex->report.toText() + "\n-- EMBER16's own --\n" + mine.toText();
    return out;
}
Result read (const std::string& folder, const Options& o)
{
    try { return readChecked (folder, o); }
    catch (const std::exception& e) { Result r; r.error = "The DriftOS project cannot be read."; r.report = e.what(); return r; }
    catch (...) { Result r; r.error = "The DriftOS project cannot be read."; return r; }
}
}
