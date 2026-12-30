// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [sampling] The UI side of sampling: owns the input stage the engine runs (smp::InputTap: LINE IN capture, input
// meter, recorder, monitor), the one 32 s record buffer, the unsaved LIVE SAMPLING takes, and a background writer
// thread for WAV files. UI thread only (except the writer thread's own job).
//
//    USB only when the project is on USB and the stick is there; 24-bit WAV, 44.1 kHz, stereo, the selection only;
//    an existing name = "Already sample of the same name exists." (no overwrite). Default name on a fresh recording =
//    first free n from 0 (emulator: take "bpm120_4beat_1" saved as "bpm120_4beat_0").
#pragma once
#include <JuceHeader.h>
#include <deque>
#include <functional>
#include <memory>
#include "Engine.h"
#include "Project.h"
#include "Sampler.h"
#include "Log.h"
#include "NetTime.h"                            // [clock] recording stamps
extern "C" {
#include "../../src/sp16.h"
}

static_assert (smp::kLimitFrames == (int) (prj::kSampleLimitSec * smp::kRate), "Sampler.h kLimitFrames = prj::kSampleLimitSec at 44.1 kHz");
// [pcm] the record buffer follows UTILITY MAX SAMPLE LENGTH (32 s = 11.3 MB, 64 s = 22.6 MB; resized while idle)
inline int recLimitFrames() { return prj::sampleLimitSec() > prj::kSampleLimitSec ? smp::kMaxLimitFrames : smp::kLimitFrames; }

class SamplingService final : private juce::Thread
{
public:
    smp::InputTap tap { &audio_capture_pull };

    explicit SamplingService (Engine& e) : juce::Thread ("sp16 sample writer"), engine (e) {}
    ~SamplingService() override
    {
        engine.setInputTap (nullptr);
        engine.setInputPull (nullptr);                               // [integrate]
        engine.waitAudioBlock(); engine.waitAudioBlock();
        signalThreadShouldExit(); notify(); stopThread (10000);
    }

    // open LINE IN and put the input stage into the engine (app start)
    void start (bool haveAudio)
    {
        captureOk = haveAudio && audio_capture_open() == 0;
        logLine (juce::String ("sampling: LINE IN capture ") + (captureOk ? "ok" : "MISSING"));
#ifdef SP16_TEST_FAKE_INPUT
        engine.setInputPull (&fakeInput);                            // [integrate] TEST BUILD ONLY: a 126 BPM drum loop
        logLine ("TEST: LINE IN = a synthetic 126.0 BPM loop");
#else
        engine.setInputPull (captureOk ? &audio_capture_pull : nullptr);   // [integrate] the engine pulls once per block
#endif
        engine.setInputTap (&tap);
        startThread();
    }
    bool hasInput() const { return captureOk; }
#ifdef SP16_TEST_FAKE_INPUT
    // [integrate] TEST BUILD ONLY (-DSP16_TEST_FAKE_INPUT=1, never in the final build): kick every beat at 126 BPM, hat on
    // the off-8th (audio thread; no allocation)
    static int fakeInput (float* l, float* r, int n)
    {
        static long pos = 0;
        const double beat = 60.0 / 126.0 * 44100.0;
        for (int i = 0; i < n; ++i, ++pos)
        {
            const double inBeat = std::fmod ((double) pos, beat), t = inBeat / 44100.0;
            float v = (float) (0.7 * std::exp (-t / 0.12) * std::sin (2.0 * 3.14159265 * 55.0 * t * (1.0 + 2.0 * std::exp (-t / 0.12))));
            const double th = std::fmod ((double) pos + beat * 0.5, beat) / 44100.0;
            v += (float) (0.12 * std::exp (-th / 0.02) * (((pos * 1103515245 + 12345) >> 16 & 0x7fff) / 16384.0 - 1.0));
            l[i] = r[i] = v;
        }
        return n;
    }
#endif

    // ---- the record buffer (allocated + pre-faulted here, never on the audio thread)
    bool ensureBuffer()
    {
        const int lim = recLimitFrames();                            // [pcm] 32 / 64 s
        if (rec.getNumSamples() == lim) return true;
        if (tap.rec.state() == smp::Recorder::Waiting || tap.rec.state() == smp::Recorder::Recording) return false;
        if (rec.getNumSamples() > 0) { tap.rec.setBuffer (nullptr, nullptr, 0); engine.waitAudioBlock(); engine.waitAudioBlock(); }   // not used while resized
        rec.setSize (2, lim, false, true, false);
        for (int c = 0; c < 2; ++c)                                  // write every page now (calloc'd pages are lazy):
            juce::FloatVectorOperations::fill (rec.getWritePointer (c), 0.0f, lim);   // no fault on the audio thread
        if (pre.getNumSamples() == 0)                                // [sampling2] LIVE pre-roll ring: half a beat at 30 BPM
        {
            pre.setSize (2, smp::kRate, false, true, false);
            for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::fill (pre.getWritePointer (c), 0.0f, smp::kRate);
            tap.rec.setPreroll (pre.getWritePointer (0), pre.getWritePointer (1), smp::kRate);
        }
        return tap.rec.setBuffer (rec.getWritePointer (0), rec.getWritePointer (1), lim);
    }
    const juce::AudioBuffer<float>& buffer() const { return rec; }

    // frames [a, b) of the record buffer -> a new sample (stereo, its own memory; one spare frame as loadSample)
    std::shared_ptr<SampleData> copyTake (int a, int b) const
    {
        a = juce::jlimit (0, rec.getNumSamples(), a); b = juce::jlimit (a, rec.getNumSamples(), b);
        auto s = std::make_shared<SampleData>();
        s->audio.allocate (pcm::F32, 2, b - a);                    // [pcm] a recording stays float (+ the spare frame)
        for (int c = 0; c < 2; ++c) s->audio.put (c, 0, rec.getReadPointer (c) + a, b - a);
        s->sampleRate = smp::kRate;
        s->recMono = nettime::monoNow() - (double) (b - a) / smp::kRate;   // [clock] called as the take ends: its first frame
        return s;
    }

    // ---- files
    // <Samples>/Saved/<project name | _Unknown>; USB when the project is on USB and the stick is mounted
    static juce::File savedDir (const ProjectInfo* p)
    {
        const bool usb = p != nullptr && prj::isOnUsb (p->file) && juce::File (prj::usbRoot()).isDirectory();
        const auto name = p != nullptr && p->file != juce::File() ? p->file.getFileNameWithoutExtension() : juce::String ("_Unknown");
        return prj::samplesDir (usb).getChildFile ("Saved").getChildFile (name);
    }
    static bool nameTaken (const juce::File& dir, const juce::String& base)
    {
        for (auto ext : { ".wav", ".aiff", ".aif" }) if (dir.getChildFile (base + ext).exists()) return true;
        return false;
    }
    // stock REC%05d: the first number without a .wav / .aiff / .aif of that name
    static juce::String nextRecName (const juce::File& dir)
    {
        for (int i = 0; i < 100000; ++i)
        {
            const auto n = "REC" + juce::String (i).paddedLeft ('0', 5);
            if (! nameTaken (dir, n)) return n;
        }
        return "REC99999";
    }
    // live take: <base>_<n>.wav, first free n from 0
    static juce::File nextLiveFile (const juce::File& dir, const juce::String& base)
    {
        for (int i = 0; i < 100000; ++i)
            if (auto f = dir.getChildFile (base + "_" + juce::String (i) + ".wav"); ! f.exists()) return f;
        return dir.getChildFile (base + "_x.wav");
    }

    // Write frames [a, b) of `s` as a WAV (bits 16 / 24; JUNK + fmt + [clock] bext + LIST INFO + data) on the writer thread.
    // bars >= 0: also stock's sidecar "<name>.wav.dat" = JUCE binary ValueTree SampleAdjunctData { bar (double),
    // bpm (double), sampleNum (int) } (emulator: stock wrote REC00000.wav.dat with bar 1.0, bpm 0, sampleNum 87834).
    // (LIVE SAMPLING too: emulator, bar 0, bpm = the take's tempo). bars < 0: no sidecar. done(error) on the UI thread.
    // [clock] + the recording stamp (NetTime.h wavMeta: BWF bext + RIFF INFO ICRD): a recording's first frame, else the
    // save time; `what` heads the bext description ("SAMPLING", "LIVE SAMPLING")
    void writeWav (const juce::File& f, std::shared_ptr<SampleData> s, int a, int b, int bits, double bpm, double bars,
                   std::function<void (juce::String)> done, const juce::String& what = "EMBER16")
    {
        const juce::ScopedLock sl (lock);
        jobs.push_back ([f, s, a, b, bits, bpm, bars, done, what]
        {
            juce::String err;
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            const int n = juce::jmax (0, b - a);
            const juce::int64 need = (juce::int64) n * 2 * bits / 8 + (1 << 20);
            if (! f.getParentDirectory().createDirectory()) err = "cannot create folder";
            else if (f.getParentDirectory().getBytesFreeOnVolume() < need) err = "not enough free space";
            else
            {
                const auto tmp = f.getSiblingFile ("." + f.getFileName() + ".part");
                tmp.deleteFile();
                const double rate = s->sampleRate > 0 ? s->sampleRate : smp::kRate;
                const double start = s->recMono > 0.0 ? nettime::wallAt (s->recMono) + a / rate : nettime::wallNow();   // [clock]
                const auto opts = juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (2).withBitsPerSample (bits)
                                      .withMetadataValues (nettime::Clock::get().wavMeta (start, rate, what + " " + f.getFileNameWithoutExtension()));
                std::unique_ptr<juce::OutputStream> os (tmp.createOutputStream().release());
                juce::WavAudioFormat wav;
                std::unique_ptr<juce::AudioFormatWriter> w;
                if (os != nullptr) w = wav.createWriterFor (os, opts);   // takes the stream on success
                if (w == nullptr) err = "cannot open file";
                else
                {
                    // [pcm] native storage -> float per chunk (exact), then the same writer as before
                    std::vector<float> fl (8192), fr (8192);
                    bool ok = true;
                    for (int i = 0; i < n && ok; i += 8192)
                    {
                        const int m = juce::jmin (8192, n - i);
                        s->audio.read (0, a + i, m, fl.data()); s->audio.read (1, a + i, m, fr.data());
                        const float* part[2] = { fl.data(), fr.data() };
                        ok = w->writeFromFloatArrays (part, 2, m);
                    }
                    w.reset();                                        // header finalised, file closed
                    if (ok && bars >= 0.0)                                // stock's sidecar <file>.dat (SampleAdjunctData)
                    {
                        juce::ValueTree adj ("SampleAdjunctData");
                        adj.setProperty ("bar", bars, nullptr);
                        adj.setProperty ("bpm", bpm, nullptr);
                        adj.setProperty ("sampleNum", n, nullptr);
                        juce::MemoryOutputStream mo;
                        adj.writeToStream (mo);
                        ok = f.getSiblingFile (f.getFileName() + ".dat").replaceWithData (mo.getData(), mo.getDataSize());
                    }
                    if (! ok) err = "write failed";
                    else if (! tmp.moveFileTo (f)) err = "cannot rename";
                    else { const int fd = ::open (f.getParentDirectory().getFullPathName().toRawUTF8(), O_RDONLY); if (fd >= 0) { ::fsync (fd); ::close (fd); } }
                }
                if (err.isNotEmpty()) tmp.deleteFile();
            }
            logLine ("sampling: write " + f.getFullPathName() + " " + juce::String (n) + " frames " + juce::String (bits) + "-bit: "
                     + (err.isEmpty() ? juce::String ("ok") : err) + " (" + juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) + " ms)");
            juce::MessageManager::callAsync ([done, err] { if (done) done (err); });
        });
        notify();
    }
    bool writing() const { const juce::ScopedLock sl (lock); return busy || ! jobs.empty(); }
    // [integrate] a take recording (ends by 32 s at most) or a WAV being written. An armed take still waiting for its
    // threshold / PLAY writes nothing and may wait forever, so it does not count.
    bool storageBusy() const
    {
        return writing() || tap.rec.state() == smp::Recorder::Recording;
    }

    // ---- LIVE SAMPLING takes (unsaved: in memory, named like stock, path Int0:Lrc)
    struct Take { std::shared_ptr<SampleData> data; juce::String name; bool saved = false; };
    Take live[16];
    int liveCounter = 0;                                   // stock +0x5b4: running take number

private:
    Engine& engine;
    bool captureOk = false;
    juce::AudioBuffer<float> rec;
    juce::AudioBuffer<float> pre;                                      // [sampling2] LIVE pre-roll ring (Sampler.h)
    juce::CriticalSection lock;
    std::deque<std::function<void()>> jobs;
    bool busy = false;

    void run() override
    {
        thread_role ("worker");                                                 // [pretest] role
        while (! threadShouldExit())
        {
            std::function<void()> j;
            {
                const juce::ScopedLock sl (lock);
                if (! jobs.empty()) { j = std::move (jobs.front()); jobs.pop_front(); busy = true; }
            }
            if (j) { j(); const juce::ScopedLock sl (lock); busy = false; }
            else wait (500);
        }
    }
};
