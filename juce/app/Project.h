// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// Stock project (.prj): "vltrgzip" + zlib-compressed juce::ValueTree. Reads, and saves back losslessly.  [project]
//
// Format facts (checked on the six stock demo projects with tools/prj_test.cpp): the payload is JUCE's binary
// ValueTree (writeToStream), compressed as zlib at level 1 (header 78 01); our writer re-creates those files byte for
// byte. Projects saved by our modified 1.6x firmwares carry extra bytes after the zlib stream (mastress.prj: 280 bytes,
// "SP16MUS1" + zeros); stock 1.60 ignores them and so do we, but SAVE writes them back unchanged.
//
// Sample paths (stock 1.60 VirtualPathRules): "$Int0/%Smp/..." -> /mnt/emmc/PIONEER DJ SAMPLER/Samples/...,
// "$Ext0/%Smp/..." -> /media/usb1/sda1/PIONEER DJ SAMPLER/Samples/... Projects are in ".../PIONEER DJ SAMPLER/Projects".
// Patterns: "Steps" = zlib of 16 tracks x 64 steps x 152-byte StepData; word 0 = the track index (-127 = empty step),
// word 1 = its position. The step sequencer (Sequencer.h) owns the patterns; `pat` here is only a legacy snapshot.
//
// Saving is safe by construction: the tree is serialised on the UI thread (the only thread that touches it); the file
// is written next to the target under a hidden temporary name, fsync'ed, read back and compared, and only then renamed
// over the target (atomic on Linux), then the folder is fsync'ed. A failure at any point leaves the old file as it was.
#pragma once
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <JuceHeader.h>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <vector>
#include <fcntl.h>
#include <unistd.h>
#include "Stretch.h"
#include "Pcm.h"                                 // [pcm] native sample storage
#include "Banks.h"                               // [songx] banks B-D at the file boundary

// One decoded sample file, shared by every track (in every scene) that uses it.
struct SampleData
{
    // [pcm] the whole sample in its native resolution (Pcm.h: int16 / packed int24 / float; mono = one channel, seen
    // as stereo; +1 spare zero frame: interpolation). Read it through pcm::View (getSample / read), never as floats.
    pcm::Buf audio;
    pcm::Buf lowBand;                             // only once an M.TMP track uses it: the low band (float; mono for a
                                                  // mono sample). [pcm] the high band = audio - lowBand, read on the fly
    std::vector<double> hits;                     // ditto: hit positions for transient locking
    double sampleRate = 44100.0;
    bool bands = false;
    // > 0 BPM; 0 = unknown (the voice falls back to its region rule); -1 = the sidecar says none (stock: stretch Off)
    double fileBpm = 0.0;
    int fileBits = 0;                             // [pcm] the file's bits per sample (0 = a recording / unknown)
    double recMono = 0.0;                         // [clock] a recording: monotonic seconds at its first frame (0 = not one)
    // [pcm] the real bytes held (sample + low band + hits)
    juce::int64 bytes() const { return audio.bytes() + lowBand.bytes() + (juce::int64) hits.size() * (juce::int64) sizeof (double); }
};

#include "Log.h"
#include "Resave.h"                               // [integrate] stock re-save safety sidecar
#include "Adjunct.h"                              // [sampling2] adjunctBpm: the .wav.dat sidecar tempo

// A track's settings as the engine uses them. audio / lowBand are VIEWS of the shared SampleData (no copy; [pcm] a
// pcm::View, free to copy); fill one with prj::fillTrack.
struct TrackInfo
{
    bool used = false;
    juce::String mode, trigger, url, stretch;
    juce::File file;
    int volume = 100, pan = 0, colour = -1, choke = -1;
    int pitchCent = 0;
    juce::int64 start = 0, length = 0, loopStart = 0;
    bool loop = false, reverse = false, velocityEffective = true;
    pcm::View audio;                              // [pcm]
    pcm::View lowBand;                            // [pcm] (the high band = audio - lowBand: no view of its own)
    std::vector<double> hits;
    double sampleRate = 44100.0;
    std::shared_ptr<SampleData> sample;           // keeps the referred audio alive
};

struct PatternInfo
{
    int length = 16;
    bool on[16][64] {};
};

struct SceneInfo
{
    double bpm = 0.0;                             // 0 = the project's tempo
    TrackInfo tracks[16];
};

// The loaded project. `tree` is stock's whole ProjectData ValueTree, kept as read: the source of truth for every field
// (read and change values through it; SAVE writes it back, so nothing we do not understand is lost). Everything else
// is a snapshot for the engine (the audio thread never touches the tree): `tracks` / `pat` = the current scene and
// pattern; `scenes` = all scenes (samples shared by path, each file decoded once).
struct ProjectInfo
{
    juce::File file;                              // opened from / last saved to; none for a new, unsaved project
    juce::ValueTree tree;
    juce::MemoryBlock trailer;                    // bytes after the zlib stream (see top), written back unchanged
    double bpm = 120.0;
    int scene = 0, pattern = 0;
    TrackInfo tracks[16];
    PatternInfo pat;
    SceneInfo scenes[64];                         // [songx] banks A-D (was 16)
    int numScenes = 0;
    // The scene whose tracks play. scenes[s].tracks are complete snapshots (samples already decoded and shared), so a
    // scene change is one atomic store (prj::setLiveScene), safe from any thread incl. audio. An engine reading
    // liveTracks() must not carry a voice's position over to another scene's track (stop / retrigger its voices).
    std::atomic<int> liveScene { 0 };
    TrackInfo* liveTracks() { return scenes[liveScene.load()].tracks; }
    std::map<juce::String, std::shared_ptr<SampleData>> samples;   // by full path
    int missingSamples = 0;
    // [ondemand] SAMPLE LOADING = ON DEMAND (SceneLoader.h): fillTrack only takes samples already in `samples` (a miss
    // leaves the track silent until the loader brings it; no decode, no band split on the calling thread)
    bool onDemand = false;
};

namespace prj
{
inline const char* internalRoot() { return PLAT_EMMC_DIR "/PIONEER DJ SAMPLER"; }
inline const char* usbRoot()      { return PLAT_STICK_DIR "/PIONEER DJ SAMPLER"; }
inline juce::File projectsDir (bool usb) { return juce::File (usb ? usbRoot() : internalRoot()).getChildFile ("Projects"); }
inline juce::File samplesDir (bool usb)  { return juce::File (usb ? usbRoot() : internalRoot()).getChildFile ("Samples"); }
inline bool isOnUsb (const juce::File& f) { return f.getFullPathName().startsWith (PLAT_MEDIA_DIR); }

inline juce::File resolve (const juce::String& url)
{
    auto rest = url;
    juce::String root;
    if (rest.startsWith ("$Int0/"))      { root = internalRoot(); rest = rest.substring (6); }
    else if (rest.startsWith ("$Ext0/")) { root = usbRoot(); rest = rest.substring (6); }
    else return juce::File (url);
    if (rest.startsWith ("%Smp/")) rest = "Samples/" + rest.substring (5);
    else if (rest.startsWith ("%Tmp/")) rest = "System/.tmp/" + rest.substring (5);
    return juce::File (root).getChildFile (rest);
}

// A sample file -> stock's path form ("$Ext0/%Smp/kit/a.wav"); empty if it is not inside a Samples folder.
inline juce::String toUrl (const juce::File& f)
{
    for (bool usb : { true, false })
    {
        const auto dir = samplesDir (usb);
        if (f.isAChildOf (dir))
            return juce::String (usb ? "$Ext0" : "$Int0") + "/%Smp/" + f.getRelativePathFrom (dir).replaceCharacter ('\\', '/');
    }
    return {};
}

// ---------------------------------------------------------------- file format
struct RawFile { juce::MemoryBlock payload, trailer; bool ok = false; };

inline bool inflate (const void* data, size_t n, juce::MemoryBlock& out)
{
    juce::MemoryInputStream raw (data, n, false);
    juce::GZIPDecompressorInputStream z (&raw, false, juce::GZIPDecompressorInputStream::zlibFormat);
    out.reset();
    z.readIntoMemoryBlock (out);
    return out.getSize() > 0;
}

// The decompressed ValueTree bytes and whatever follows the zlib stream (found as the stream's Adler-32 footer,
// confirmed by inflating exactly up to it).
inline RawFile readRaw (const juce::MemoryBlock& file)
{
    RawFile r;
    if (file.getSize() < 9 || std::memcmp (file.getData(), "vltrgzip", 8) != 0) return r;
    const auto* d = static_cast<const uint8_t*> (file.getData());
    if (! inflate (d + 8, file.getSize() - 8, r.payload)) return r;
    uint32_t a = 1, b = 0;
    auto* p = static_cast<const uint8_t*> (r.payload.getData());
    for (size_t i = 0; i < r.payload.getSize(); ++i) { a = (a + p[i]) % 65521u; b = (b + a) % 65521u; }
    const uint32_t adler = (b << 16) | a;
    const uint8_t want[4] = { (uint8_t) (adler >> 24), (uint8_t) (adler >> 16), (uint8_t) (adler >> 8), (uint8_t) adler };
    const size_t n = file.getSize();
    if (std::memcmp (d + n - 4, want, 4) == 0) { r.ok = true; return r; }
    for (size_t i = 10; i + 4 <= n; ++i)                          // something follows the stream
    {
        if (std::memcmp (d + i, want, 4) != 0) continue;
        juce::MemoryBlock check;
        if (inflate (d + 8, i + 4 - 8, check) && check == r.payload) { r.trailer.append (d + i + 4, n - i - 4); r.ok = true; break; }
    }
    return r;                                                     // no footer: truncated / damaged -> not ok
}

inline juce::ValueTree readTree (const juce::File& f, juce::MemoryBlock* trailer = nullptr)
{
    juce::MemoryBlock mb;
    if (! f.loadFileAsData (mb)) return {};
    auto r = readRaw (mb);
    if (! r.ok) return {};
    if (trailer != nullptr) *trailer = r.trailer;
    return juce::ValueTree::readFromData (r.payload.getData(), r.payload.getSize());
}

// UI thread (the tree's thread): the bytes SAVE will write.
inline juce::MemoryBlock serialise (const juce::ValueTree& tree)
{
    juce::MemoryOutputStream out;
    banks::toDisk (tree).writeToStream (out);      // [songx] banks B-D under our own names
    return out.getMemoryBlock();
}

// Any thread: the whole file as stock writes it (zlib level 1), plus the kept trailer.
inline juce::MemoryBlock encode (const juce::MemoryBlock& payload, const juce::MemoryBlock& trailer)
{
    juce::MemoryOutputStream out;
    out.write ("vltrgzip", 8);
    {
        juce::GZIPCompressorOutputStream z (out, 1, 0);
        z.write (payload.getData(), payload.getSize());
        z.flush();
    }
    out.write (trailer.getData(), trailer.getSize());
    return out.getMemoryBlock();
}

// Any thread: write `payload` as `dest` safely (see the top of the file). Returns "" or an error message.
inline juce::String writeFile (const juce::File& dest, const juce::MemoryBlock& payload, const juce::MemoryBlock& trailer)
{
    const auto bytes = encode (payload, trailer);
    const auto dir = dest.getParentDirectory();
    if (! dir.isDirectory() && ! dir.createDirectory()) return "cannot create " + dir.getFullPathName();
    const auto tmp = dir.getChildFile ("." + dest.getFileName() + ".sp16tmp");
    tmp.deleteFile();
    {
        juce::FileOutputStream os (tmp);
        if (! os.openedOk()) return "cannot create " + tmp.getFullPathName();
        if (! os.write (bytes.getData(), bytes.getSize())) { tmp.deleteFile(); return "write failed (storage full?)"; }
        os.flush();                                               // also fsync()s the file
        if (os.getStatus().failed()) { tmp.deleteFile(); return "write failed: " + os.getStatus().getErrorMessage(); }
    }
    juce::MemoryBlock back;                                       // verify: what is on disk reads back identically
    if (! tmp.loadFileAsData (back) || back != bytes) { tmp.deleteFile(); return "read-back mismatch"; }
    const auto rr = readRaw (back);
    if (! rr.ok || rr.payload != payload) { tmp.deleteFile(); return "read-back mismatch (payload)"; }
    if (std::rename (tmp.getFullPathName().toRawUTF8(), dest.getFullPathName().toRawUTF8()) != 0)
    {
        tmp.deleteFile();
        return "rename failed";
    }
    const int fd = ::open (dir.getFullPathName().toRawUTF8(), O_RDONLY);    // make the rename itself durable
    if (fd >= 0) { (void) ::fsync (fd); ::close (fd); }
    return {};
}

// ---------------------------------------------------------------- loading
// [pads] SAMPLE LIMIT (user's choice 2026-11-25; stock 1.60 itself loads and plays a 40 s file fully, measured):
// BROWSE refuses to assign a sample longer than this many seconds at its own sample rate (BrowsePage message popup).
// A project that already uses a longer sample (made elsewhere) loads it unchanged and logs one line per sample.
// One constant, so a later memory-budget rule can replace it.
// [pcm] kSampleLimitSec = the stock-safe default; UTILITY MAX SAMPLE LENGTH 64 s raises the limit (sampleLimitSec()):
// BROWSE / FILES / SAMPLING / LIVE SAMPLING / CHOP then take samples up to 64 s. Use overSampleLimit (the setting),
// not the constant. A sample over kSampleLimitSec is marked "[64]" in the log (stock shows / plays it its own way:
// OPTIMIZATION_NOTES item 18 [pcm]).
constexpr double kSampleLimitSec = 32.0, kLongSampleSec = 64.0;
inline std::atomic<double>& sampleLimitSetting() { static std::atomic<double> s { kSampleLimitSec }; return s; }
inline double sampleLimitSec() { return sampleLimitSetting().load(); }
inline bool isLongSample (double secs) { return secs > kSampleLimitSec; }     // [pcm] over stock's 32 s: the "64" mark
inline double sampleSeconds (const juce::AudioFormatReader& r) { return r.sampleRate > 0 ? (double) r.lengthInSamples / r.sampleRate : 0.0; }
// [integrate] FLAC / MP3 read (user 2026-11-26; our recordings stay WAV). An MP3 reader's lengthInSamples is an estimate
// (JUCE: file size / frame size without a VBR header), so an .mp3 is decoded to count its real frames (1152 per MP3
// frame, read in order until the decoder runs out; stops after `stopAfter` frames when > 0). The reader's
// lengthInSamples is set to that count (the counting runs on its own reader: `r` is left at its start). WAV / AIFF /
// FLAC keep the header's exact length.
inline juce::int64 realLength (juce::AudioFormatReader& r, const juce::File& f, juce::AudioFormatManager& formats, juce::int64 stopAfter = 0)
{
    if (! f.hasFileExtension ("mp3") || r.lengthInSamples <= 0) return r.lengthInSamples;
    std::unique_ptr<juce::AudioFormatReader> c (formats.createReaderFor (f));
    if (c == nullptr) return r.lengthInSamples;
    c->lengthInSamples = (juce::int64) 1 << 40;                // read() is not clamped to it: the decoder says when it ends
    float a[1152], b[1152];
    float* ch[2] = { a, b };
    juce::int64 n = 0;
    while (c->read (ch, 2, n, 1152) && (stopAfter <= 0 || n <= stopAfter) && n < ((juce::int64) 1 << 27)) n += 1152;
    if (n > 0) r.lengthInSamples = n;
    return r.lengthInSamples;
}
inline bool overSampleLimit (double secs) { return secs > sampleLimitSec(); }   // [pcm] the setting (32 / 64 s)
inline void sampleLimitLog (const juce::String& s) { std::fprintf (stderr, "[sp16-mod] app: %s\n", s.toRawUTF8()); }   // [pads]
inline int& sampleDecodes() { static thread_local int n = 0; return n; }   // [ondemand] tests: decodes on this thread

// [pcm] Decode `n` frames of a reader into native storage: JUCE's own float decode (as before) in chunks, each value
// stored as int16 / int24 only when it converts back to that exact float (Pcm.h Buf::put), else the whole file goes
// float (the frames already stored convert back exactly). Peak memory = the storage + one 16k-frame chunk.
inline void decodeNative (juce::AudioFormatReader& r, int n, pcm::Buf& out)
{
    const int nch = r.numChannels <= 1 ? 1 : 2;
    pcm::Fmt fmt = pcm::nativeFor ((int) r.bitsPerSample, r.usesFloatingPointData);
    if (r.getFormatName().containsIgnoreCase ("MP3")) fmt = pcm::F32;          // a decoder: its floats are not ints
    out.allocate (fmt, nch, n);
    if (fmt == pcm::F32)
    {   // float as before: one read straight into the storage (a decoder - MP3 - reads exactly as it did)
        float* ch[2] = { out.getWritePointer (0), out.getWritePointer (1) };
        juce::AudioBuffer<float> ref (ch, nch, n);
        r.read (&ref, 0, n, 0, true, nch > 1);
        return;
    }
    constexpr int kChunk = 16384;
    juce::AudioBuffer<float> tmp (2, kChunk);
    for (int at = 0; at < n; at += kChunk)
    {
        const int m = std::min (kChunk, n - at);
        tmp.clear();
        r.read (&tmp, 0, m, at, true, true);
        for (int c = 0; c < nch; ++c)
            if (! out.put (c, at, tmp.getReadPointer (c), m))
            {   // not exactly representable: float from here on (the frames so far convert back exactly)
                pcm::Buf f;
                f.allocate (pcm::F32, nch, n);
                for (int k = 0; k < nch; ++k) out.read (k, 0, at, f.getWritePointer (k));
                out = std::move (f);
                for (int k = 0; k < nch; ++k) out.put (k, at, tmp.getReadPointer (k), m);
                sampleLimitLog ("pcm: " + juce::String (pcm::fmtName (fmt)) + " storage not exact at frame "
                                  + juce::String (at) + ": kept as float");
                fmt = pcm::F32;
                break;
            }
    }
}
// [pcm] the M.TMP low band of a sample (float; one channel for a mono sample): splitBands' low, bit for bit
inline void makeLowBand (const pcm::View& x, pcm::Buf& low, double sampleRate)
{
    const int n = x.getNumSamples();
    low.allocate (pcm::F32, x.isMono() ? 1 : 2, n);
    for (int c = 0; c < (x.isMono() ? 1 : 2); ++c) splitLow (x, c, low.getWritePointer (c), n, sampleRate);
}
// Decode a sample once per project (by path). Not real-time safe; background or UI thread while `p` is not shared,
// or while the engine holds the tracks that will refer to it.
inline std::shared_ptr<SampleData> loadSample (ProjectInfo& p, const juce::File& f, bool needBands, juce::AudioFormatManager& formats)
{
    const auto key = f.getFullPathName();
    std::shared_ptr<SampleData> s;
    if (auto it = p.samples.find (key); it != p.samples.end()) s = it->second;
    else
    {
        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
        if (r != nullptr) realLength (*r, f, formats);                                               // [integrate] MP3
        if (r == nullptr || r->lengthInSamples <= 0 || r->lengthInSamples > (1 << 27)) return nullptr;
        if (const double secs = sampleSeconds (*r); overSampleLimit (secs))                          // [pads] kept as is
            sampleLimitLog (f.getFileName() + " is " + juce::String (secs, 1) + " s, longer than the "
                              + juce::String (sampleLimitSec(), 0) + " s sample limit: loaded unchanged (project made elsewhere)");
        else if (isLongSample (secs))                                                                // [pcm] the "64" mark
            sampleLimitLog ("sample [64] " + f.getFileName() + " " + juce::String (secs, 1) + " s (> 32 s; stock 1.60 played 64 s in the emulator)");
        s = std::make_shared<SampleData>();
        ++sampleDecodes();                                        // [ondemand]
        s->sampleRate = r->sampleRate;
        s->fileBits = (int) r->bitsPerSample;
        const int n = (int) r->lengthInSamples;
        decodeNative (*r, n, s->audio);                           // [pcm] native storage (+ the spare zero frame)
        double bar = 0.0;
        s->fileBpm = adjunctBpm (f, n, s->sampleRate, &bar);      // [sampling2]
        if (bar > 0.0 && sidecarWrites().load())                  // [integrate] stock writes the sidecar on load
            std::fprintf (stderr, "[sp16-mod] app: sample %s: .dat %s (bar %g)\n", f.getFileName().toRawUTF8(),
                          writeAdjunct (f, bar, n) ? "written" : "not written", bar);
        p.samples[key] = s;
    }
    if (needBands && ! s->bands)
    {
        makeLowBand (s->audio, s->lowBand, s->sampleRate);       // [pcm]
        s->hits = findOnsets (s->audio, s->audio.getNumSamples(), s->sampleRate);
        s->bands = true;
    }
    return s;
}

// [scenecut] tr already shows s exactly as attach (tr, s) would (same sample, same audio, its current M.TMP bands and
// onsets). A re-attach would free and rebuild tr.hits, which a playing M.TMP voice reads through its posted parameters.
inline bool attachedTo (const TrackInfo& tr, const std::shared_ptr<SampleData>& s)
{
    if (s == nullptr || tr.sample != s) return false;
    const auto au = ! s->audio.empty() ? s->audio.view() : pcm::View();
    const auto lb = ! s->lowBand.empty() ? s->lowBand.view() : pcm::View();
    return tr.audio.getNumSamples() == au.getNumSamples() && tr.audio.raw (0) == au.raw (0)
        && tr.lowBand.getNumSamples() == lb.getNumSamples() && tr.lowBand.raw (0) == lb.raw (0) && tr.hits.size() == s->hits.size();
}

// Point a track's buffers at a shared sample (no copy); nullptr = no sample.
inline void attach (TrackInfo& tr, const std::shared_ptr<SampleData>& s)
{
    tr.audio = s && ! s->audio.empty() ? s->audio.view() : pcm::View();             // [pcm] views (no copy)
    tr.lowBand = s && ! s->lowBand.empty() ? s->lowBand.view() : pcm::View();
    tr.hits = s ? s->hits : std::vector<double>();
    tr.sampleRate = s ? s->sampleRate : 44100.0;
    tr.sample = s;
}

// A TrackData node -> typed snapshot (+ its sample, decoded once per project).
inline void fillTrack (ProjectInfo& p, TrackInfo& tr, const juce::ValueTree& td, juce::AudioFormatManager& formats)
{
    tr.used = false;
    // [scenecut] the sample is attached once it is known (below): the same sample keeps its views and onsets
    auto pb = td.getChildWithName ("PlaybackData");
    tr.mode = td.getProperty ("trackMode").toString();
    tr.trigger = td.getProperty ("triggerMode").toString();
    tr.volume = (int) td.getProperty ("volume", 100);
    tr.pan = (int) td.getProperty ("pan", 0);
    tr.colour = (int) td.getProperty ("colourIndex", -1);
    tr.choke = (int) td.getProperty ("chokeGroup", -1);
    tr.url = pb.getProperty ("audioSourceUrl").toString();
    tr.start = (juce::int64) pb.getProperty ("startSample", 0);
    tr.length = (juce::int64) pb.getProperty ("lengthSample", 0);
    tr.loopStart = (juce::int64) pb.getProperty ("loopStartSample", 0);
    tr.loop = (bool) pb.getProperty ("bLoop", false);
    tr.reverse = (bool) pb.getProperty ("bReverse", false);
    tr.pitchCent = (int) pb.getProperty ("pitchCent", 0);
    tr.stretch = pb.getProperty ("stretchMode").toString();
    tr.velocityEffective = (bool) td.getChildWithName ("AmpEnvelopeData").getProperty ("bVelocityEffective", true);
    tr.file = juce::File();
    if (tr.url.isEmpty() || tr.mode != "Sample") { attach (tr, nullptr); return; }
    tr.file = resolve (tr.url);
    std::shared_ptr<SampleData> s;
    if (p.onDemand)                                               // [ondemand] cache only: a miss = not loaded yet
    {
        auto it = p.samples.find (tr.file.getFullPathName());
        if (it == p.samples.end()) { attach (tr, nullptr); return; }
        s = it->second;                                           // M.TMP without bands yet plays as OFF until the loader splits it
    }
    else s = loadSample (p, tr.file, tr.stretch == "MT", formats);
    if (s == nullptr) { attach (tr, nullptr); ++p.missingSamples; return; }
    if (s->fileBpm < 0.0 && tr.stretch != "Off")
    {                                                             // writes TIME STRETCH Off into the track (tempo 0)
        pb.setProperty ("stretchMode", "Off", nullptr);
        tr.stretch = "Off";
    }
    if (! attachedTo (tr, s)) attach (tr, s);                    // [scenecut]
    const juce::int64 n = tr.audio.getNumSamples();   // [pcm] (a view: same length rule)
    if (tr.start < 0 || tr.start >= n) tr.start = 0;
    if (tr.length <= 0 || tr.start + tr.length > n) tr.length = n - tr.start;
    tr.used = tr.length > 0;
}

inline void fillPattern (PatternInfo& pi, const juce::ValueTree& pd)
{
    pi = PatternInfo();
    pi.length = juce::jlimit (1, 64, (int) pd.getProperty ("Length", 16));
    if (auto* steps = pd.getProperty ("Steps").getBinaryData())
    {
        juce::MemoryBlock out;
        inflate (steps->getData(), steps->getSize(), out);
        if (out.getSize() >= 16 * 64 * 152)
        {
            auto* w = static_cast<const juce::int32*> (out.getData());
            for (int t = 0; t < 16; ++t)
                for (int s = 0; s < 64; ++s)
                    pi.on[t][s] = juce::ByteOrder::swapIfBigEndian (w[(t * 64 + s) * 38]) >= 0;   // word 0 = track, -127 empty
        }
    }
}

// Make `scene` / `pattern` the engine's current snapshot. The referred buffers change: call before the engine has
// the project, or while it holds all tracks (Engine::holdAll).
inline void selectScene (ProjectInfo& p, int scene, int pattern, juce::AudioFormatManager& formats)
{
    p.scene = juce::jlimit (0, juce::jmax (0, p.numScenes - 1), scene);
    p.pattern = juce::jlimit (0, banks::kPatterns - 1, pattern);   // [songx]
    auto sc = p.tree.getChildWithName ("SceneData" + juce::String (p.scene));
    p.bpm = (double) p.tree.getProperty ("projectBpm", 120.0);
    if (double sb = (double) sc.getProperty ("bpm", 0.0); sb > 0.0) p.bpm = sb;
    const int missing = p.missingSamples;
    for (int t = 0; t < 16; ++t)
        fillTrack (p, p.tracks[t], sc.getChildWithName ("TrackData" + juce::String (t)), formats);
    p.missingSamples = missing;                                   // already counted per scene by load()
    fillPattern (p.pat, sc.getChildWithName ("PatternData" + juce::String (p.pattern)));
}

// [scenecut] Scene change in two steps, so only the tracks whose sample changes need a hold (vtree::cutMask):
// readSceneTracks reads scene s's tracks as selectScene would, into `out` (starts from copies of the live ones, so the
// same sample keeps the same views; the live snapshot is not touched). adoptScene then makes them the snapshot: a
// track that still shows the same sample takes the new settings only (its audio / lowBand / hits stay as they are,
// a playing voice reads them); every other track is replaced whole (call with those tracks held).
inline void readSceneTracks (ProjectInfo& p, int s, TrackInfo* out, juce::AudioFormatManager& formats)
{
    auto sc = p.tree.getChildWithName ("SceneData" + juce::String (s));
    const int missing = p.missingSamples;
    for (int t = 0; t < 16; ++t)
    {
        out[t] = p.tracks[t];
        fillTrack (p, out[t], sc.getChildWithName ("TrackData" + juce::String (t)), formats);
    }
    p.missingSamples = missing;                                   // already counted per scene by load()
}
inline void takeSettings (TrackInfo& dst, const TrackInfo& src)  // every field but the sample's buffers (TrackInfo)
{
    dst.used = src.used; dst.mode = src.mode; dst.trigger = src.trigger; dst.url = src.url; dst.stretch = src.stretch;
    dst.file = src.file; dst.volume = src.volume; dst.pan = src.pan; dst.colour = src.colour; dst.choke = src.choke;
    dst.pitchCent = src.pitchCent; dst.start = src.start; dst.length = src.length; dst.loopStart = src.loopStart;
    dst.loop = src.loop; dst.reverse = src.reverse; dst.velocityEffective = src.velocityEffective;
}
inline void adoptScene (ProjectInfo& p, int scene, int pattern, TrackInfo* next)
{
    p.scene = juce::jlimit (0, juce::jmax (0, p.numScenes - 1), scene);
    p.pattern = juce::jlimit (0, banks::kPatterns - 1, pattern);   // [songx]
    auto sc = p.tree.getChildWithName ("SceneData" + juce::String (p.scene));
    p.bpm = (double) p.tree.getProperty ("projectBpm", 120.0);
    if (double sb = (double) sc.getProperty ("bpm", 0.0); sb > 0.0) p.bpm = sb;
    for (int t = 0; t < 16; ++t)
    {
        if (next[t].sample != nullptr && attachedTo (p.tracks[t], next[t].sample)) takeSettings (p.tracks[t], next[t]);
        else p.tracks[t] = std::move (next[t]);
    }
    fillPattern (p.pat, sc.getChildWithName ("PatternData" + juce::String (p.pattern)));
}

// Audio-thread safe (no allocation, no lock): make scene s the one liveTracks() returns.
inline void setLiveScene (ProjectInfo& p, int s) { if (s >= 0 && s < p.numScenes) p.liveScene.store (s); }

// Loads the tree, every scene's tracks and patterns, and every sample (each file once). Fine on a background
// thread while `p` is not shared yet. Returns false if the file is not a readable project.
// [ondemand] onDemand: only the scene the project was saved on is decoded; the others get their settings and whatever
// samples they share with it (SceneLoader.h brings the rest; each sample's .wav.dat is written when it loads, like stock).
inline bool loadTree (juce::ValueTree root, const juce::MemoryBlock& trailer, ProjectInfo& p, juce::AudioFormatManager& formats, bool onDemand);
inline bool load (const juce::File& f, ProjectInfo& p, juce::AudioFormatManager& formats, bool onDemand = false)
{
    juce::MemoryBlock trailer;
    auto root = readTree (f, &trailer);
    if (! root.isValid() || root.getType().toString() != "ProjectData") return false;
    p.file = f;
    if (const auto scf = resave::sidecarOf (f); scf.existsAsFile())   // [integrate] stock re-saved it: our extras back
    {
        const auto sc = readTree (scf);
        const auto r = resave::restore (root, sc);
        if (sc.isValid() && r.unitsN > 0)
            logLine ("open " + f.getFileName() + ": sidecar " + (r.restored ? "restored " + juce::String (r.put) + " extras (" + r.why + ")"
                                                                        : juce::String ("not used: ") + r.why));
    }
    return loadTree (root, trailer, p, formats, onDemand);
}

// [bugfix] a project from a tree already read (load above, or the in-memory blank one at start: BlankProject.h);
// p.file is the caller's
inline bool loadTree (juce::ValueTree root, const juce::MemoryBlock& trailer, ProjectInfo& p, juce::AudioFormatManager& formats, bool onDemand)
{
    if (! root.isValid() || root.getType().toString() != "ProjectData") return false;
    banks::fromDisk (root);                       // [songx] our bank names -> SceneData16.. / PatternData16..
    p.tree = root;
    p.trailer = trailer;
    p.missingSamples = 0;
    p.numScenes = 0;
    while (p.numScenes < banks::kScenes && banks::sceneNode (root, p.numScenes).isValid()) ++p.numScenes;   // [integrate]
    if (p.numScenes == 0) return false;
    p.onDemand = false;
    const int first = onDemand ? juce::jlimit (0, p.numScenes - 1, (int) root.getProperty ("sceneIndex", 0)) : -1;   // [ondemand]
    for (int k = first < 0 ? 0 : -1; k < p.numScenes; ++k)
    {
        const int s = k < 0 ? first : k;                          // [ondemand] the current scene first, then cache only
        if (k == first) continue;
        auto& si = p.scenes[s];
        auto sc = banks::sceneNode (root, s);                     // [integrate]
        si.bpm = (double) sc.getProperty ("bpm", 0.0);
        for (int t = 0; t < 16; ++t) fillTrack (p, si.tracks[t], sc.getChildWithName ("TrackData" + juce::String (t)), formats);
        if (k < 0) p.onDemand = true;
    }
    selectScene (p, (int) root.getProperty ("sceneIndex", 0), (int) root.getProperty ("patternIndex", 0), formats);
    p.liveScene.store (p.scene);
    return true;
}

// [pcm] the project's sample RAM now (native storage) vs what float storage needed (8 B / frame stereo, x3 with the
// M.TMP bands), per storage format, + the samples over 32 s (the "64" mark). One log line at every project open.
inline juce::String sampleRamLine (const ProjectInfo& p)
{
    juce::int64 now = 0, before = 0;
    int nf[4] {}, mono = 0, bands = 0, longs = 0;
    juce::String longNames;
    for (auto& kv : p.samples)
    {
        if (kv.second == nullptr) continue;
        const auto& s = *kv.second;
        now += s.bytes();
        before += ((juce::int64) s.audio.getNumSamples() + 1) * 8 * (s.bands ? 3 : 1) + (juce::int64) s.hits.size() * 8;
        nf[s.audio.fmt & 3]++; mono += s.audio.isMono() ? 1 : 0; bands += s.bands ? 1 : 0;
        if (s.sampleRate > 0 && isLongSample (s.audio.getNumSamples() / s.sampleRate))
        { ++longs; if (longNames.length() < 120) longNames << " " << juce::File (kv.first).getFileName(); }
    }
    return "samples RAM: " + juce::String ((int) p.samples.size()) + " samples " + juce::String ((double) now / 1048576.0, 1) + " MB (float storage "
         + juce::String ((double) before / 1048576.0, 1) + " MB): 16-bit " + juce::String (nf[pcm::S16]) + ", 24-bit " + juce::String (nf[pcm::S24] + nf[pcm::S24W])
         + ", float " + juce::String (nf[pcm::F32]) + ", mono " + juce::String (mono) + ", M.TMP bands " + juce::String (bands)
         + (longs > 0 ? ", [64] over 32 s: " + juce::String (longs) + longNames : juce::String());
}
inline juce::int64 sampleRamBytes (const ProjectInfo& p) { juce::int64 b = 0; for (auto& kv : p.samples) if (kv.second) b += kv.second->bytes(); return b; }
inline int longSamples (const ProjectInfo& p)
{
    int n = 0;
    for (auto& kv : p.samples) if (kv.second && kv.second->sampleRate > 0 && isLongSample (kv.second->audio.getNumSamples() / kv.second->sampleRate)) ++n;
    return n;
}

// ---------------------------------------------------------------- project files
struct ProjectEntry { juce::File file; bool usb = false; };

// OPEN / DELETE list: *.prj in the USB and internal Projects folders: USB first, then internal (UNVERIFIED: stock's
// emulator list held only USB entries), each sorted by name CASE-SENSITIVELY like stock ([integrate] emulator
// 2026-11-26: Bcase, ZZCASE, aacase, mv050 .. = byte order, capitals first; ours was case-insensitive).
inline std::vector<ProjectEntry> listProjects (bool packages = false)   // [tidy3] packages: + *.tpkg (stock OPEN list)
{
    std::vector<ProjectEntry> out;
    for (bool usb : { true, false })
    {
        auto files = projectsDir (usb).findChildFiles (juce::File::findFiles, false, packages ? "*.prj;*.tpkg" : "*.prj");
        std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
                   { return a.getFileName().compare (b.getFileName()) < 0; });   // [integrate] case-sensitive
        for (auto& f : files) if (! f.getFileName().startsWithChar ('.')) out.push_back ({ f, usb });
    }
    return out;
}

// Characters a project name may not contain (FAT on USB sticks + path separators).
inline juce::String cleanName (const juce::String& s) { return s.removeCharacters ("\\/:*?\"<>|").trim(); }

// Our record of the last project opened or saved: one line, the full path, in our own file (not in
// sp16app_settings.xml, so remembering a project never freezes stock's sync choices into our settings).
inline juce::File lastProjectRecord() { return juce::File (PLAT_DATA_DIR "/sp16app_lastproject.txt"); }
inline juce::String lastProject() { return lastProjectRecord().loadFileAsString().trim(); }
inline void rememberProject (const juce::File& f)
{
    if (f.getFullPathName() != lastProject()) lastProjectRecord().replaceWithText (f.getFullPathName() + "\n");
}

// The project the app opens at start: our record of the last one opened or saved (lastProject()), else
// the most recently changed project whose samples all exist. Stock keeps a RecentProjects list
// is not settled from the binary - UNVERIFIED) and reopens its newest entry; we never write stock's list.
// [drivesafety] everything written to this file's drive so far is on it when this returns (worker thread: may take a moment). A stick pulled
// seconds after a save left the project unreadable (a user, 2026-12-31): Linux still held the small writes that follow it
inline void settleDrive (const juce::File& f)
{
#if JUCE_LINUX
    if (const int fd = ::open (f.getParentDirectory().getFullPathName().toRawUTF8(), O_RDONLY | O_CLOEXEC); fd >= 0) { (void) ! ::syncfs (fd); ::close (fd); }
#else
    (void) f;
#endif
}
inline juce::File pickProject (const juce::String& lastUsed)
{
    if (lastUsed.isNotEmpty() && juce::File (lastUsed).existsAsFile()) return juce::File (lastUsed);
    // [startfast] the newest first, and the first playable one is it: reading them all took half a minute on a unit with many projects (a user's
    // log 2026-12-31: the last project was damaged). Same choice as before (equal times: the list's order)
    auto all = listProjects();
    std::vector<std::pair<juce::int64, const ProjectEntry*>> byAge;
    for (auto& e : all) byAge.push_back ({ e.file.getLastModificationTime().toMilliseconds(), &e });
    std::stable_sort (byAge.begin(), byAge.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });
    for (auto& a : byAge)
    {
        const auto& e = *a.second;
        auto tree = readTree (e.file);
        if (! tree.isValid()) continue;
        int missing = 0, total = 0;
        std::function<void (const juce::ValueTree&)> walk = [&] (const juce::ValueTree& n)
        {
            if (missing > 0) return;
            if (n.getProperty ("audioSourceUrl").toString().isNotEmpty())
            {
                ++total;
                if (! resolve (n.getProperty ("audioSourceUrl").toString()).existsAsFile()) ++missing;
            }
            for (auto c : n) walk (c);
        };
        walk (tree);
        if (total > 0 && missing == 0) return e.file;
    }
    return {};
}
}
