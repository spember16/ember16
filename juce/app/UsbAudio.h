// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [usbaudio] USB AUDIO OUT (UTILITY, Linux 6.12 only): the SP-16 is a USB audio interface on its USB-B port, so a DAW
// records EMBER16's master or its stems. The kernel's Epson S1R72V27 driver (newkernel patch 0012) runs a configfs
// gadget with the stock IDs (2b73:0015 "PIONEER DJ" / "PIONEER DJ TSP-16 MIDI"; bcdDevice 0x0231 OFF, 0x0232 MASTER,
// 0x0233 STEMS): USB MIDI always,
// plus a UAC2 function (f_uac2) with one isochronous IN stream (device -> computer, no OUT stream) when the setting is on:
//   OFF     USB MIDI only (as stock)
//   MASTER  2 ch:  MAIN L R (after the analog-filter path, as EMBERLINE's SP16-MASTER, commit 48d3aa4)
//   STEMS   34 ch: MASTER L R, TRACK 1 L R .. TRACK 16 L R (tracks post volume / pan / mute, pre master, as EMBERLINE's
//           TRACKS streams and RENDER AUDIO's stems). No FX RETURN / PHONES / INPUT (the user, 2026-12-19: the FX
//           return is in the master anyway).
// 44.1 kHz (the SP-16's crystal; the clock source reports 44100 only), 24-bit in 3 bytes. Size limit: the S1R72V27 has
// no DMA, the CPU writes every packet into the chip's FIFO in the USB IRQ (core 0) within one 125 us microframe;
// 40 ch x 24-bit (720-byte packets, up to ~95 us to write) missed a microframe every 10-20 s and the computer then
// dropped ~60 ms (unit 2026-12-19). 34 ch = 612-byte packets: with the app playing (UI + GPU on core 0) it still
// missed microframes (89 in ~280 s, holes every 5-10 s; docs/USB_AUDIO_OUT.md): not clean yet.
// Clock: the computer pulls one packet per USB microframe; u_audio sizes the packets from the nominal rate times its
// "Playback Pitch 1000000" control. The writer thread steers that pitch so the computer takes exactly what the SP-16's
// crystal makes (the FIFO between them stays at its target fill): no resampling on the SP-16. A change of mode
// re-enumerates the device (the channel count is in the descriptors); USB MIDI drops for about a second then.
// The audio thread only copies samples into a lock-free FIFO (as vban::Tap); the writer thread packs the samples and
// writes the gadget's ALSA playback PCM. A full FIFO drops (counted), so the audio thread never waits on USB.
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <vector>
#include <memory>
#include "../../src/threads.h"   // thread_role
#include "Log.h"
#if defined(__linux__)
 #include <alsa/asoundlib.h>
 #include <sys/mount.h>
 #include <sys/stat.h>
 #include <dirent.h>
 #include <unistd.h>
#endif

namespace usbaudio
{
enum Mode { Off = 0, Master = 1, Stems = 2 };
constexpr int kStemCh = 34;                                   // master + 16 stereo tracks
inline const char* modeName (int m) { static const char* n[3] = { "OFF", "MASTER 2CH", "STEMS 34CH" }; return n[m < 0 || m > 2 ? 0 : m]; }
inline int channels (int mode) { return mode == Master ? 2 : mode == Stems ? kStemCh : 0; }
inline int sampleBytes (int) { return 3; }                      // 24-bit (16-bit is supported by the writer)

// ---- the configfs gadget ---------------------------------------------------------------------------------------
namespace gadget
{
constexpr const char* kRoot = "/sys/kernel/config/usb_gadget/sp16";
#if defined(__linux__)
inline bool put (const juce::String& path, const juce::String& v)
{
    if (auto* f = std::fopen (path.toRawUTF8(), "w")) { const bool ok = std::fputs (v.toRawUTF8(), f) >= 0; return (std::fclose (f) == 0) && ok; }
    return false;
}
// the device controller's name (the S1R72V27: "8000000.usb"), "" = none (stock kernel, or no driver)
inline juce::String udcName()
{
    juce::String n;
    if (DIR* d = opendir ("/sys/class/udc"))
    {
        while (auto* e = readdir (d)) if (e->d_name[0] != '.') { n = e->d_name; break; }
        closedir (d);
    }
    return n;
}
inline void down()
{
    const juce::String g (kRoot);
    if (! juce::File (g).isDirectory()) return;
    put (g + "/UDC", "\n");
    for (const char* l : { "uac2.usb0", "midi.usb0" }) ::unlink ((g + "/configs/c.1/" + l).toRawUTF8());
    ::rmdir ((g + "/configs/c.1/strings/0x409").toRawUTF8());
    ::rmdir ((g + "/configs/c.1").toRawUTF8());
    for (const char* f : { "uac2.usb0", "midi.usb0" }) ::rmdir ((g + "/functions/" + f).toRawUTF8());
    ::rmdir ((g + "/strings/0x409").toRawUTF8());
    ::rmdir (g.toRawUTF8());
}
// (re)build the gadget: MIDI, + UAC2 with `ch` capture channels (0 = MIDI only). true = bound to the controller.
inline bool up (int ch)
{
    const juce::String udc = udcName();
    if (udc.isEmpty()) return false;
    if (! juce::File ("/sys/kernel/config/usb_gadget").isDirectory()) ::mount ("none", "/sys/kernel/config", "configfs", 0, nullptr);
    down();
    const juce::String g (kRoot);
    if (::mkdir (kRoot, 0755) != 0) { logLine ("usb audio: cannot create the gadget"); return false; }
    // OFF = stock's device exactly (bcdDevice 0x0231); MASTER / STEMS their own bcdDevice (user 2026-12-19), so a
    // computer (Windows caches by VID / PID / bcdDevice) binds each interface set afresh
    put (g + "/idVendor", "0x2b73"); put (g + "/idProduct", "0x0015"); put (g + "/bcdUSB", "0x0200");
    put (g + "/bcdDevice", ch == 0 ? "0x0231" : ch == 2 ? "0x0232" : "0x0233");
    if (ch > 0) { put (g + "/bDeviceClass", "0xef"); put (g + "/bDeviceSubClass", "0x02"); put (g + "/bDeviceProtocol", "0x01"); }   // IAD
    ::mkdir ((g + "/strings/0x409").toRawUTF8(), 0755);
    put (g + "/strings/0x409/manufacturer", "PIONEER DJ");
    put (g + "/strings/0x409/product", "PIONEER DJ TSP-16 MIDI");
    ::mkdir ((g + "/configs/c.1").toRawUTF8(), 0755);
    ::mkdir ((g + "/configs/c.1/strings/0x409").toRawUTF8(), 0755);
    put (g + "/configs/c.1/bmAttributes", "0x80"); put (g + "/configs/c.1/MaxPower", "100");
    if (ch > 0)
    {
        const juce::String u = g + "/functions/uac2.usb0";
        ::mkdir (u.toRawUTF8(), 0755);
        // more than 2 channels: p_nchannels (newkernel patch 0015; f_uac2's mask alone stops at 27 spatial channels),
        // bmChannelConfig 0 = channels without speaker positions. 2: front left / right.
        put (u + "/p_chmask", "3");
        if (ch > 2 && ! put (u + "/p_nchannels", juce::String (ch))) { logLine ("usb audio: kernel without p_nchannels: STEMS needs newkernel patch 0015"); down(); return false; }
        put (u + "/p_srate", "44100"); put (u + "/p_ssize", juce::String (sampleBytes (ch)));
        put (u + "/p_hs_bint", "1");
        put (u + "/c_chmask", "0");                                       // no OUT stream
        put (u + "/p_mute_present", "0"); put (u + "/p_volume_present", "0");   // no feature unit, no interrupt endpoint
        put (u + "/c_mute_present", "0"); put (u + "/c_volume_present", "0");
        put (u + "/function_name", "SP-16"); put (u + "/if_ctrl_name", "SP-16");
        put (u + "/p_it_name", "SP-16 OUT"); put (u + "/p_ot_name", "SP-16 OUT");
        put (u + "/clksrc_in_name", "SP-16 CLOCK"); put (u + "/clksrc_out_name", "SP-16 CLOCK");
        if (::symlink (u.toRawUTF8(), (g + "/configs/c.1/uac2.usb0").toRawUTF8()) != 0) logLine ("usb audio: cannot link uac2");
    }
    {
        const juce::String m = g + "/functions/midi.usb0";
        ::mkdir (m.toRawUTF8(), 0755);
        put (m + "/in_ports", "1"); put (m + "/out_ports", "1"); put (m + "/buflen", "256"); put (m + "/qlen", "32");
        put (m + "/id", "gmidi");                                         // ALSA card id hw:gmidi (stock's card id)
        if (::symlink (m.toRawUTF8(), (g + "/configs/c.1/midi.usb0").toRawUTF8()) != 0) logLine ("usb audio: cannot link midi");
    }
    const bool ok = put (g + "/UDC", udc);
    logLine ("usb: gadget " + juce::String (ch > 0 ? "MIDI + UAC2 " + juce::String (ch) + " ch 44.1 kHz " + juce::String (8 * sampleBytes (ch)) + "-bit" : juce::String ("MIDI"))
             + (ok ? " on " + udc : juce::String (" NOT bound to ") + udc));
    return ok;
}
#else
inline juce::String udcName() { return {}; }
inline void down() {}
inline bool up (int) { return false; }
#endif
}

// ---- the stream -----------------------------------------------------------------------------------------------
class Tap final : private juce::Thread
{
public:
    static constexpr int kBlock = 512;
    explicit Tap (int mode) : juce::Thread ("sp16 usbaudio"), nch (channels (mode)), ss (sampleBytes (channels (mode))), stems (mode == Stems)
    {
        buf.resize ((size_t) kCap * (size_t) nch);
        fifo = std::make_unique<juce::AbstractFifo> (kCap);
        startThread();
    }
    ~Tap() override { open.store (false); stopThread (2000); }

    // audio thread: a track's piece of the block (post volume / pan / mute gain); L == nullptr = silence (vban::Tap)
    void trackPiece (int t, int at, const float* L, const float* R, int n, float g)
    {
        if (! stems || t < 0 || t > 15 || at + n > kBlock) return;
        float* l = tb[t][0] + at; float* r = tb[t][1] + at;
        if (L == nullptr) std::memset (l, 0, sizeof (float) * (size_t) n); else for (int i = 0; i < n; ++i) l[i] = L[i] * g;
        if (R == nullptr) std::memset (r, 0, sizeof (float) * (size_t) n); else for (int i = 0; i < n; ++i) r[i] = R[i] * g;
    }
    // audio thread, after the block (Engine::vbanPush's place): the master; deferMaster = it comes from pushMaster
    // (after the analog-filter path). Returns true when that push is owed.
    bool pushBlock (const float* L, const float* R, int n, bool deferMaster = false)
    {
        if (pendN > 0) flush();                                   // the last block never got its master: send it as is
        if (! open.load (std::memory_order_relaxed)) return false;
        n = juce::jmin (n, kBlock);
        pendN = n;
        if (! deferMaster) setMaster (L, R, n);
        if (! deferMaster) flush();
        return deferMaster;
    }
    void pushMaster (const float* L, const float* R, int n)       // [dsfline] audio thread (Engine::aux)
    {
        if (pendN <= 0) return;
        setMaster (L, R, juce::jmin (n, pendN));
        flush();
    }
    // UI: counters for the log / UTILITY info
    std::atomic<int> dropped { 0 }, xruns { 0 }, discarded { 0 };   // FIFO full (audio thread) / ALSA xruns / thrown away while the computer did not read
    std::atomic<int> pitchPpm { 0 };
    std::atomic<bool> streaming { false };
    int channelCount() const { return nch; }

private:
    static constexpr int kCap = 4096;                             // frames (~93 ms)
    static constexpr int kTarget = 1024;                          // FIFO fill the pitch loop holds (~23 ms)
    const int nch, ss;                                            // channels, bytes per sample
    const bool stems;
    std::vector<float> buf;                                       // interleaved frames
    std::unique_ptr<juce::AbstractFifo> fifo;
    std::atomic<bool> open { true };
    float tb[16][2][kBlock] {};
    float mL[kBlock] {}, mR[kBlock] {};
    int pendN = 0;                                                // audio thread only

    void setMaster (const float* L, const float* R, int n)
    {
        if (L == nullptr) std::memset (mL, 0, sizeof (float) * (size_t) n); else std::memcpy (mL, L, sizeof (float) * (size_t) n);
        if (R == nullptr) std::memset (mR, 0, sizeof (float) * (size_t) n); else std::memcpy (mR, R, sizeof (float) * (size_t) n);
    }
    void flush()                                                  // audio thread: the block into the FIFO, interleaved
    {
        const int n = pendN;
        pendN = 0;
        if (n <= 0) return;
        int a, as, b, bs;
        fifo->prepareToWrite (n, a, as, b, bs);
        if (as + bs < n) { dropped.fetch_add (n, std::memory_order_relaxed); return; }
        int k = 0;
        for (int part = 0; part < 2; ++part)
        {
            const int at = part ? b : a, len = part ? bs : as;
            float* d = buf.data() + (size_t) at * (size_t) nch;
            for (int j = k; j < k + len; ++j)
            {
                *d++ = mL[j]; *d++ = mR[j];
                if (! stems) continue;
                for (int t = 0; t < 16; ++t) { *d++ = tb[t][0][j]; *d++ = tb[t][1][j]; }
            }
            k += len;
        }
        fifo->finishedWrite (n);
    }

   #if defined(__linux__)
    static void put24 (uint8_t* p, float v)
    {
        v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;
        const float y = v * 8388607.0f;
        const int32_t s = (int32_t) (y + (y < 0.0f ? -0.5f : 0.5f));
        p[0] = (uint8_t) s; p[1] = (uint8_t) (s >> 8); p[2] = (uint8_t) (s >> 16);
    }
    static void put16 (uint8_t* p, float v)
    {
        v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;
        const float y = v * 32767.0f;
        const int32_t s = (int32_t) (y + (y < 0.0f ? -0.5f : 0.5f));
        p[0] = (uint8_t) s; p[1] = (uint8_t) (s >> 8);
    }
    // the gadget's card: id "UAC2Gadget" (f_uac2's default card name)
    snd_pcm_t* pcm = nullptr;
    snd_ctl_t* ctl = nullptr;
    snd_ctl_elem_value_t* pitchVal = nullptr;
    snd_pcm_uframes_t period = 0, bufferSize = 0;
    bool openPcm()
    {
        int e = snd_pcm_open (&pcm, "hw:CARD=UAC2Gadget,DEV=0", SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
        if (e < 0) { pcm = nullptr; return false; }
        e = snd_pcm_set_params (pcm, ss == 2 ? SND_PCM_FORMAT_S16_LE : SND_PCM_FORMAT_S24_3LE, SND_PCM_ACCESS_RW_INTERLEAVED, (unsigned) nch, 44100, 0, 40000);
        if (e < 0) { logLine (juce::String ("usb audio: pcm params: ") + snd_strerror (e)); snd_pcm_close (pcm); pcm = nullptr; return false; }
        snd_pcm_get_params (pcm, &bufferSize, &period);
        if (snd_ctl_open (&ctl, "hw:CARD=UAC2Gadget", 0) == 0)
        {
            snd_ctl_elem_value_malloc (&pitchVal);
            snd_ctl_elem_value_set_interface (pitchVal, SND_CTL_ELEM_IFACE_PCM);
            snd_ctl_elem_value_set_name (pitchVal, "Playback Pitch 1000000");
        }
        logLine ("usb audio: " + juce::String (nch) + " ch, ALSA buffer " + juce::String ((int) bufferSize) + " / period "
                 + juce::String ((int) period) + " frames" + (ctl != nullptr ? ", pitch steering" : ", NO pitch control"));
        return true;
    }
    void closePcm()
    {
        if (pitchVal != nullptr) { snd_ctl_elem_value_free (pitchVal); pitchVal = nullptr; }
        if (ctl != nullptr) { snd_ctl_close (ctl); ctl = nullptr; }
        if (pcm != nullptr) { snd_pcm_close (pcm); pcm = nullptr; }
    }
    void setPitch (int ppm)
    {
        if (ctl == nullptr || pitchVal == nullptr) return;
        snd_ctl_elem_value_set_integer (pitchVal, 0, 1000000 + ppm);
        if (snd_ctl_elem_write (ctl, pitchVal) >= 0) pitchPpm.store (ppm, std::memory_order_relaxed);
    }
    int readPitch()                                               // what u_audio uses (ppm), for the log
    {
        if (ctl == nullptr || pitchVal == nullptr || snd_ctl_elem_read (ctl, pitchVal) < 0) return 99999;
        return (int) snd_ctl_elem_value_get_integer (pitchVal, 0) - 1000000;
    }
    void run() override
    {
        thread_role ("usbaudio");
        std::vector<uint8_t> out;
        double integ = 0.0, fillAvg = kTarget;
        int lastPpm = 0;
        juce::int64 lastAdj = 0, lastLog = 0, lastWrite = 0;
        bool idle = true;
        while (! threadShouldExit())
        {
            if (pcm == nullptr)
            {
                if (! openPcm()) { fifo->finishedRead (fifo->getNumReady()); wait (500); continue; }
                out.resize ((size_t) period * (size_t) nch * (size_t) ss);
                integ = 0.0; fillAvg = kTarget; setPitch (0); lastPpm = 0;
            }
            // the computer is not reading (no stream selected): keep the FIFO near its target, drop the oldest
            const snd_pcm_sframes_t avail = snd_pcm_avail_update (pcm);
            if (avail < 0)
            {
                if (avail == -EPIPE) xruns.fetch_add (1, std::memory_order_relaxed);
                if (snd_pcm_recover (pcm, (int) avail, 1) < 0) { closePcm(); wait (100); }
                continue;
            }
            const int ready = fifo->getNumReady();
            if ((snd_pcm_uframes_t) avail < period || ready < (int) period)
            {
                const juce::int64 t = juce::Time::getMillisecondCounter();
                if (! idle && t - lastWrite > 300)                                         // the computer stopped reading:
                {                                                                          // the pitch loop rests (no wind-up)
                    idle = true; integ = 0.0; fillAvg = kTarget; setPitch (0); lastPpm = 0;
                    streaming.store (false, std::memory_order_relaxed);
                    logLine ("usb audio: the computer stopped reading");
                }
                if (ready > kCap - kBlock)                                                 // nobody reads: stay fresh
                {
                    fifo->finishedRead (ready - kTarget);
                    discarded.fetch_add (ready - kTarget, std::memory_order_relaxed);
                }
                snd_pcm_wait (pcm, 5);
                continue;
            }
            // one period: float -> 24 / 16-bit
            int a, as, b, bs;
            fifo->prepareToRead ((int) period, a, as, b, bs);
            uint8_t* p = out.data();
            for (int part = 0; part < 2; ++part)
            {
                const int at = part ? b : a, len = part ? bs : as;
                const float* v = buf.data() + (size_t) at * (size_t) nch;
                if (ss == 2) for (int k = 0, cnt = len * nch; k < cnt; ++k, p += 2) put16 (p, v[k]);
                else         for (int k = 0, cnt = len * nch; k < cnt; ++k, p += 3) put24 (p, v[k]);
            }
            fifo->finishedRead (as + bs);
            const snd_pcm_sframes_t w = snd_pcm_writei (pcm, out.data(), period);
            if (w < 0) { if (w == -EPIPE) xruns.fetch_add (1, std::memory_order_relaxed); snd_pcm_recover (pcm, (int) w, 1); continue; }
            lastWrite = juce::Time::getMillisecondCounter();
            if (idle) { idle = false; streaming.store (true, std::memory_order_relaxed); logLine ("usb audio: the computer is reading"); }
            // pitch loop: FIFO fill above target = the SP-16 makes more than the computer takes -> take faster
            fillAvg += 0.02 * ((double) fifo->getNumReady() - fillAvg);
            const juce::int64 now = juce::Time::getMillisecondCounter();
            if (now - lastAdj >= 100)
            {
                lastAdj = now;
                const double err = fillAvg - kTarget;                                       // frames
                integ = juce::jlimit (-2000.0, 2000.0, integ + err * 0.02);
                const int ppm = juce::jlimit (-2000, 2000, (int) (err * 0.5 + integ));
                setPitch (ppm); lastPpm = ppm;          // every time: u_audio resets the pitch to 0 when the computer restarts the stream
            }
            if (now - lastLog >= 30000)                                                     // a status line every 30 s
            {
                lastLog = now;
                logLine ("usb audio: streaming, FIFO " + juce::String ((int) fillAvg) + " frames, pitch " + juce::String (readPitch())
                         + " ppm (asked " + juce::String (lastPpm) + "), dropped " + juce::String (dropped.load()) + ", discarded "
                         + juce::String (discarded.load()) + ", xruns " + juce::String (xruns.load()));
            }
        }
        closePcm();
    }
   #else
    void run() override { while (! threadShouldExit()) { fifo->finishedRead (fifo->getNumReady()); wait (100); } }
   #endif
};
}
