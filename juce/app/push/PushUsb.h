// [push2] Home (a): Push 2 on the SP-16's own USB-A host port (Linux 6.12 line; docs/PUSH2_MAPPING.md 6.x, 8 stage 0).
// A push::Transport with no network and no heartbeats (kCapNoHeartbeat: it sees the device itself):
//   MIDI     ALSA raw MIDI (the 6.12 kernel has no sequencer in use: src/midi_raw.c), the card whose
//            /proc/asound/cardN/usbid is 2982:1967, device 0 subdevice 0 = Push's Live port (Home (a) keeps Push in
//            Live mode, as Live would). UNVERIFIED on the unit: the subdevice order (stage 0, tools/push_stage0.sh).
//   display  usbfs: /sys/bus/usb/devices/*/idVendor 2982 + idProduct 1967 -> busnum / devnum -> /dev/bus/usb/BBB/DDD
//            (devtmpfs makes the node: newkernel's stage3_init mounts devtmpfs on /dev; no mknod), claim interface 0,
//            USBDEVFS_BULK to endpoint 0x01 in 16 KB pieces. Its own thread (role "worker": nice 10, never the audio
//            cores); the newest frame wins, the last one is resent every second (Push blanks after 2 s).
// Attach / detach: a scan every 2 s while absent; a read / write error = detached (BYE to the Core, which releases
// everything Push held).
// Linux only; elsewhere this header declares nothing (the Mac tests use LoopbackTransport).
#pragma once
#if defined (__linux__)
#include <alsa/asoundlib.h>
#include <condition_variable>
#include <dirent.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <mutex>
#include <sys/ioctl.h>
#include <unistd.h>
#include "PushFrame.h"
#include "PushLink.h"

namespace push
{
class UsbHostTransport : public Transport
{
public:
    UsbHostTransport() = default;
    ~UsbHostTransport() override { stop(); }
    bool start()
    {
        if (run.load()) return true;
        run.store (true);
        midiThr = std::thread ([this] { midiLoop(); });
        dispThr = std::thread ([this] { displayLoop(); });
        return true;
    }
    void stop()
    {
        if (! run.load()) return;
        run.store (false);
        { std::lock_guard<std::mutex> l (dm); }
        dcv.notify_all();
        if (midiThr.joinable()) midiThr.join();
        if (dispThr.joinable()) dispThr.join();
        closeMidi();
    }
    unsigned caps() const override { return kCapLeds | kCapSysex | kCapChannels | kCapDisplay | kCapNoHeartbeat; }
    const char* name() const override { return "USB"; }
    bool pending() const override { return head.load (std::memory_order_acquire) != tail.load (std::memory_order_relaxed); }
    bool take (Inbound& out) override
    {
        const unsigned t = tail.load (std::memory_order_relaxed);
        if (head.load (std::memory_order_acquire) == t) return false;
        out = ring[t % kRing];
        tail.store (t + 1, std::memory_order_release);
        return true;
    }
    void send (const uint8_t* midi, int n) override
    {
        std::lock_guard<std::mutex> l (om);
        if (out != nullptr && snd_rawmidi_write (out, midi, (size_t) n) < 0) { /* the MIDI thread notices the detach */ }
    }
    bool displayReady() const override { return dispOpen.load(); }
    void sendFrame (const uint16_t* px) override
    {
        std::lock_guard<std::mutex> l (dm);
        std::memcpy (pending_, px, sizeof pending_);
        havePending = true;
        dcv.notify_one();
    }
    int framesWritten() const { return frames.load(); }

    // the card of a Push 2 (-1 none): /proc/asound/cardN/usbid = "2982:1967"
    static int findCard()
    {
        for (int c = 0; c < 32; ++c)
        {
            char p[64]; std::snprintf (p, sizeof p, "/proc/asound/card%d/usbid", c);
            FILE* f = std::fopen (p, "r");
            if (f == nullptr) continue;
            char id[32] = "";
            const bool ok = std::fgets (id, sizeof id, f) != nullptr && ! std::strncmp (id, "2982:1967", 9);
            std::fclose (f);
            if (ok) return c;
        }
        return -1;
    }
    // the usbfs node of a Push 2 ("" none)
    static std::string findNode()
    {
        DIR* d = ::opendir ("/sys/bus/usb/devices");
        if (d == nullptr) return {};
        std::string node;
        while (dirent* e = ::readdir (d))
        {
            const std::string base = std::string ("/sys/bus/usb/devices/") + e->d_name + "/";
            if (readHex (base + "idVendor") != kDisplayVid || readHex (base + "idProduct") != kDisplayPid) continue;
            const int bus = readInt (base + "busnum"), dev = readInt (base + "devnum");
            if (bus <= 0 || dev <= 0) continue;
            char p[64]; std::snprintf (p, sizeof p, "/dev/bus/usb/%03d/%03d", bus, dev);
            node = p;
            break;
        }
        ::closedir (d);
        return node;
    }
private:
    static constexpr int kRing = 64;
    static int readHex (const std::string& p) { FILE* f = std::fopen (p.c_str(), "r"); unsigned v = 0; if (f) { if (std::fscanf (f, "%x", &v) != 1) v = 0; std::fclose (f); } return (int) v; }
    static int readInt (const std::string& p) { FILE* f = std::fopen (p.c_str(), "r"); int v = 0; if (f) { if (std::fscanf (f, "%d", &v) != 1) v = 0; std::fclose (f); } return v; }
    void push (Inbound::Kind k, const uint8_t* p, int n)
    {
        const unsigned h = head.load (std::memory_order_relaxed);
        if (h - tail.load (std::memory_order_acquire) >= (unsigned) kRing) return;      // UI stalled: dropped
        Inbound& s = ring[h % kRing];
        s.kind = k; s.n = n;
        if (n > 0) std::memcpy (s.data, p, (size_t) n);
        head.store (h + 1, std::memory_order_release);
    }
    bool openMidi()
    {
        const int c = findCard();
        if (c < 0) return false;
        char dev[32]; std::snprintf (dev, sizeof dev, "hw:%d,0,0", c);
        std::lock_guard<std::mutex> l (om);
        if (snd_rawmidi_open (&in, &out, dev, SND_RAWMIDI_NONBLOCK) < 0) { in = out = nullptr; return false; }
        snd_rawmidi_nonblock (out, 0);                                           // writes complete (LED bursts are small)
        std::fprintf (stderr, "[sp16-mod] app: push2: Push 2 on USB, raw MIDI %s\n", dev);
        return true;
    }
    void closeMidi()
    {
        std::lock_guard<std::mutex> l (om);
        if (in != nullptr) snd_rawmidi_close (in);
        if (out != nullptr) snd_rawmidi_close (out);
        in = out = nullptr;
    }
    void midiLoop()
    {
        thread_role ("midi_in");
        uint8_t buf[256];
        while (run.load())
        {
            if (in == nullptr)
            {
                if (openMidi()) { push (Inbound::Hello, nullptr, 0); continue; }
                for (int i = 0; i < 20 && run.load(); ++i) ::usleep (100000);       // scan every 2 s
                continue;
            }
            pollfd pf[4];
            const int nf = snd_rawmidi_poll_descriptors (in, pf, 4);
            ::poll (pf, (nfds_t) nf, 200);
            const ssize_t n = snd_rawmidi_read (in, buf, sizeof buf);
            if (n > 0) { push (Inbound::Midi, buf, (int) n); continue; }
            if (n == -EAGAIN || n == 0) continue;
            std::fprintf (stderr, "[sp16-mod] app: push2: Push 2 gone (%s)\n", snd_strerror ((int) n));
            closeMidi();
            push (Inbound::Bye, nullptr, 0);
        }
    }
    bool openDisplay()
    {
        const std::string node = findNode();
        if (node.empty()) return false;
        fd = ::open (node.c_str(), O_RDWR);
        if (fd < 0) { std::fprintf (stderr, "[sp16-mod] app: push2: %s: %s\n", node.c_str(), std::strerror (errno)); return false; }
        unsigned int ifc = kDisplayInterface;
        if (::ioctl (fd, USBDEVFS_CLAIMINTERFACE, &ifc) < 0)
        {
            std::fprintf (stderr, "[sp16-mod] app: push2: claim display interface: %s\n", std::strerror (errno));
            ::close (fd); fd = -1; return false;
        }
        std::fprintf (stderr, "[sp16-mod] app: push2: display on %s\n", node.c_str());
        dispOpen.store (true);
        return true;
    }
    void closeDisplay()
    {
        if (fd >= 0) { unsigned int ifc = kDisplayInterface; ::ioctl (fd, USBDEVFS_RELEASEINTERFACE, &ifc); ::close (fd); fd = -1; }
        dispOpen.store (false);
    }
    bool bulk (const uint8_t* p, int n)
    {
        usbdevfs_bulktransfer b {};
        b.ep = kDisplayEndpoint; b.len = (unsigned) n; b.timeout = 1000; b.data = (void*) p;
        return ::ioctl (fd, USBDEVFS_BULK, &b) == n;
    }
    bool writeFrame()
    {
        if (! bulk (kFrameHeaderBytes, kFrameHeader)) return false;
        for (int off = 0; off < kFrameBytes; off += 16384)
            if (! bulk (shaped + off, std::min (16384, kFrameBytes - off))) return false;
        frames.fetch_add (1);
        return true;
    }
    void displayLoop()
    {
        thread_role ("worker");
        bool have = false;
        while (run.load())
        {
            if (fd < 0)
            {
                if (! openDisplay()) { for (int i = 0; i < 20 && run.load(); ++i) ::usleep (100000); continue; }
            }
            bool fresh = false;
            {
                std::unique_lock<std::mutex> l (dm);
                dcv.wait_for (l, std::chrono::milliseconds (1000), [this] { return havePending || ! run.load(); });
                if (havePending) { encodeFrame (pending_, shaped); havePending = false; fresh = true; have = true; }
            }
            if (! run.load()) break;
            if ((fresh || have) && ! writeFrame())                               // a new frame, or the 1 s keepalive
            {
                std::fprintf (stderr, "[sp16-mod] app: push2: display write failed (%s): detached\n", std::strerror (errno));
                closeDisplay(); have = false;
            }
        }
        closeDisplay();
    }
    std::atomic<bool> run { false }, dispOpen { false };
    std::atomic<int> frames { 0 };
    std::thread midiThr, dispThr;
    std::mutex om, dm;
    std::condition_variable dcv;
    snd_rawmidi_t* in = nullptr;
    snd_rawmidi_t* out = nullptr;
    int fd = -1;
    uint16_t pending_[kDispW * kDispH] {};
    uint8_t shaped[kFrameBytes] {};
    bool havePending = false;
    Inbound ring[kRing];
    std::atomic<unsigned> head { 0 }, tail { 0 };
};
} // namespace push
#endif
