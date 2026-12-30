// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [gpu] The Shell drawn by the GPU on the unit, with no X window (UTILITY > SCREEN > GPU GRAPHICS; docs/GPU.md).
// The page walkers run as before on the UI thread, into a Graphics that only gives the damage clip; JuceRenderer in
// GPU mode passes their draw ops to src/gles.c, which turns them into one frame (vertex list + atlas uploads + damage
// rects). A GL thread (core 0) owns the Vivante fb EGL context (src/gpufb.c): it draws the frame into the kept frame
// texture under scissors, copies the changed part to the screen and swaps (vsync waits there, never on the UI thread).
// No damage = no frame, no draw, no swap. At most 60 frames/s; 30 for 3 s after an audio xrun or >= 80 % audio load
// (UiThrottle). A GL / EGL error or a frame stuck > 3 s marks it failed: the Shell then falls back to JUCE / X drawing.
#pragma once
#include "../../src/plat/plat_storage.h"        // [plat] the data / internal / stick paths
#include <JuceHeader.h>
#include <atomic>
#include <condition_variable>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include "JuceRenderer.h"
#include "Log.h"
#if ! SP16_PLAT_STOCK && SP16_GPU_GBM
#include "FbView.h"                                // [gpu612] fb612::handover(): the splash's KMS screen
extern "C" {
#include "../../src/gpufb_gbm.h"
}
#endif
extern "C" {
#include "../../src/home.h"
#include "../../src/mixer.h"
#include "../../src/gles.h"
#include "../../src/gpufb.h"
#include "../../src/frametime.h"   // [pretest] frame timing: paint = Shell::paint's op encoding, present = hand-over to
#include "../../src/threads.h"     // the GL thread until its swap is done (seen from the UI tick); thread roles
}

// [gpu] the plane in use, for signal handlers (crash, SIGTERM on a stick pull): they put the screen back with
// gpufb_restore_screen (open + ioctl + close only). -1 = none.
inline std::atomic<int>& gpuScreenInUse() { static std::atomic<int> v { -1 }; return v; }
// [gpu] user 2026-12-08: the AUTO probe draws four test colours on screen before the splash. A passed probe is
// remembered (screen, firmware, this app build) and later starts skip it; any GPU failure forgets it, so the next start
// probes again (and falls back as before).
namespace gpuprobe
{
inline juce::File record() { return juce::File (PLAT_DATA_DIR "/sp16app_gpuprobe.txt"); }
inline juce::String key (int fb, const juce::String& firmware)
{
    const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    return "fb" + juce::String (fb) + " fw " + firmware + " app " + juce::String (exe.getSize()) + " ok";
}
inline bool passedBefore (int fb, const juce::String& firmware) { return record().loadFileAsString().trim() == key (fb, firmware); }
inline void remember (int fb, const juce::String& firmware) { (void) record().replaceWithText (key (fb, firmware) + "\n"); }
inline void forget() { if (record().existsAsFile()) (void) record().deleteFile(); }
}

inline void gpuRestoreFromSignal() { const int fb = gpuScreenInUse().load(); if (fb >= 0) gpufb_restore_screen (fb); }

class GpuView
{
public:
    // [optui] the characters of the text styles the pages use (tools/optui_bench.sh glyphs), made and uploaded ahead, eight at a
    // time in frames that draw nothing: the first picture of a page then has no glyph to rasterise and send. Styles marked 1
    // show names (all of ASCII), the others capitals, digits and signs
    struct GlyphStyle { uint8_t size, xscale, all; };
    static constexpr GlyphStyle kStyles[] = { { 20, 90, 1 }, { 13, 90, 1 }, { 12, 90, 1 }, { 14, 90, 1 }, { 15, 90, 1 }, { 10, 90, 1 }, { 11, 90, 1 },
                                              { 12, 92, 1 }, { 21, 80, 1 }, { 23, 80, 0 }, { 22, 90, 0 }, { 14, 85, 0 }, { 21, 90, 0 }, { 18, 90, 0 }, { 14, 108, 0 },
                                              { 14, 100, 0 }, { 13, 100, 0 }, { 11, 100, 0 }, { 13, 92, 0 }, { 13, 110, 0 }, { 14, 92, 0 }, { 15, 80, 0 },
                                              { 16, 90, 0 }, { 12, 100, 0 }, { 11, 92, 0 }, { 10, 88, 0 }, { 21, 92, 0 }, { 13, 95, 0 } };
    using PaintFn = std::function<void (juce::Graphics&)>;
    juce::String why;                       // the failure, for the log

    ~GpuView() { stop(); }

    // In a fresh process (`<exe> --gpu-probe N`, see Main.cpp): open fb N, draw two frames, read the panel back.
    // Up to 10 s; a crash, a hang or a wrong pixel = false. The screen is put back in every case.
    static bool probe (int fb, juce::String& line)
    {
        int pfd[2];
        if (pipe (pfd) != 0) { line = "pipe failed"; return false; }
        char arg[8];
        std::snprintf (arg, sizeof arg, "%d", fb);
        const pid_t pid = fork();
        if (pid == 0)
        {
            dup2 (pfd[1], 1); close (pfd[0]); close (pfd[1]);
            execl ("/proc/self/exe", "sp16app", "--gpu-probe", arg, (char*) nullptr);
            _exit (127);
        }
        close (pfd[1]);
        if (pid < 0) { close (pfd[0]); line = "fork failed"; return false; }
        std::string out;
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        int status = 0; bool done = false;
        while (! done && juce::Time::getMillisecondCounterHiRes() - t0 < 10000.0)
        {
            pollfd p { pfd[0], POLLIN, 0 };
            if (poll (&p, 1, 100) > 0)
            {
                char b[512];
                const ssize_t n = read (pfd[0], b, sizeof b);
                if (n > 0) out.append (b, (size_t) n);
            }
            done = waitpid (pid, &status, WNOHANG) == pid;
        }
        if (! done) { kill (pid, SIGKILL); waitpid (pid, &status, 0); out += " (probe hung: killed)"; }
        close (pfd[0]);
        gpufb_restore_screen (fb);
        line = juce::String (out).trim();
        if (line.isEmpty()) line = "no output";
        return done && WIFEXITED (status) && WEXITSTATUS (status) == 0 && line.startsWith ("PROBE ok");
    }

    // GL thread up (fb + EGL + GL), font, every skin picture packed into the atlas. false = not usable; the screen is
    // back as it was and stop() has run. stub = TEST ONLY driver stand-in (gpufb_open_stub), "" = the real driver.
    bool start (int fbIndex, JuceRenderer& r, PaintFn paintFn, const juce::String& stub = {})
    {
        renderer = &r; paint = std::move (paintFn);
        c = std::make_shared<Core>();
        c->fb = fbIndex; c->stub = stub.toStdString();
        c->gl = gles_new (2048, 8);
        c->frames[0] = gles_frame_new(); c->frames[1] = gles_frame_new();
        if (c->gl == nullptr || c->frames[0] == nullptr || c->frames[1] == nullptr) { why = "out of memory"; stop(); return false; }
        if (text_init (skin_font_path()) != 0) logLine ("gpu: font not loaded (text will be missing)");
        if (stub.isEmpty()) gpuScreenInUse() = fbIndex;
       #if ! SP16_PLAT_STOCK && SP16_GPU_GBM
        // [gpu612] the splash left its KMS screen open for the CPU path (fb612::handover: DRM master, the mode on the
        // LCD): the GPU draws through that same DRM device. The handover stays where it is, so a run-time GPU failure
        // falls back to FbView on the same screen.
        if (const auto& ho = fb612::handover(); stub.isEmpty() && ho.mem != nullptr && ho.kind == PLAT_SW_KMS && ho.drm >= 0)
            gpufb_gbm_adopt (ho.drm, ho.crtc, ho.conn, ho.kmode);
       #endif
        auto core = c;
        thread = std::thread ([core] { glMain (*core); });
        {
            std::unique_lock<std::mutex> lk (c->m);
            c->cv.wait_for (lk, std::chrono::seconds (8), [this] { return c->initState != 0; });
        }
        if (c->initState != 1)
        {
            why = c->initState == 0 ? juce::String ("GL set-up did not answer in 8 s") : juce::String (c->why);
            stop();
            return false;
        }
        const auto& info = c->info; const auto& caps = c->caps;
        logLine ("gpu: fb" + juce::String (fbIndex) + " " + juce::String (info.w) + "x" + juce::String (info.h) + " FB_MULTI_BUFFER "
                 + juce::String (info.multi) + ", EGL " + juce::String (info.egl_major) + "." + juce::String (info.egl_minor)
                 + " buffer age " + (info.ext_buffer_age ? "yes" : "no") + ", GL " + juce::String (caps.renderer) + " / " + juce::String (caps.version)
                 + ", max texture " + juce::String (caps.max_tex) + ", atlas page " + juce::String (caps.page)
                 + ", kept frame " + (caps.fbo ? "yes" : "NO (full redraws)") + ", highp " + juce::String (caps.highp_bits)
                 + ", libs " + juce::String (info.libs) + ", " + juce::String (info.fbvar));
        fullRedraw = caps.fbo == 0;
        ft_backend ("gpu");
        sink.emit = &gles_emit; sink.ctx = c->gl; sink.dirty = [] (void* x, const image_t* im) { gles_dynamic ((gles_t*) x, im); };
        sink.part = [] (void* x, const image_t* im, int px, int py, int w, int h) { gles_dynamic_part ((gles_t*) x, im, px, py, w, h); };   // [plaits-wide]
        sink.hit = [] (void* x, int x0, int y0, int x1, int y1) { return gles_hit ((gles_t*) x, x0, y0, x1, y1) != 0; };   // [optui]
        scratch = juce::Image (juce::Image::ARGB, SCREEN_W, SCREEN_H, true, juce::SoftwareImageType());
        if (! prepack()) { stop(); return false; }
        damageAll();
        return true;
    }

    void damage (juce::Rectangle<int> r) { r = r.getIntersection ({ 0, 0, SCREEN_W, SCREEN_H }); if (! r.isEmpty()) dirty.add (r); }
    // [picture] an engine's picture keeps its own colours under EMBER / CONTRAST (user 2026-12-22: the scenes as drawn); empty = none
    void picture (juce::Rectangle<int> r)
    {
        if (r == pictureBox || c == nullptr) return;
        damage (pictureBox); damage (r); pictureBox = r;
        gles_raw (c->gl, r.getX(), r.getY(), r.getRight(), r.getBottom());
    }
    juce::Rectangle<int> pictureBox;
    void damageAll() { dirty.clear(); dirty.add ({ 0, 0, SCREEN_W, SCREEN_H }); }

    juce::String reason()
    {
        if (why.isNotEmpty()) return why;
        if (c == nullptr) return "stopped";
        if (stuck()) return "a frame did not finish in 3 s";
        std::lock_guard<std::mutex> lk (c->m);
        return juce::String (c->why);
    }

    long framesShown() const { return c != nullptr ? c->frameCount.load() : 0L; }   // [faststart] frames swapped onto the screen
    bool failed() const { return c == nullptr || c->failed.load() || stuck(); }

    // every UI tick (5 ms)
    // mayWarm: nothing else is going on; false when everything is there
    bool warming() const { return warmAt < kWarmStyles * 95; }
    void tick (double now, int loadPct, long xruns, bool mayWarm = false)
    {
        if (now >= nextSample)                                       // UiThrottle, sampled every 250 ms
        {
            nextSample = now + 0.25;
            if (xruns > lastXruns || loadPct >= 80) { if (now >= throttleUntil) logLine ("gpu: UI throttle on (30 Hz)"); throttleUntil = now + 3.0; }
            else if (throttled && now >= throttleUntil) logLine ("gpu: UI throttle off");
            lastXruns = xruns;
            throttled = now < throttleUntil;
        }
        if (presentPending && c->frameCount.load() != presentFrom)
        {
            presentPending = false;
            ft_present_end();
        }
        if (dirty.isEmpty() && mayWarm && warming() && ! failed()) { warmGlyphs(); return; }
        if (dirty.isEmpty() || failed()) return;
        if (now - lastBuild < (throttled ? 1.0 / 30.0 : 1.0 / 60.0) - 0.002) return;
        {
            std::lock_guard<std::mutex> lk (c->m);
            if (c->queued != nullptr) return;                          // the GL thread has one waiting: later
        }
        lastBuild = now;
        build (c->frames[next]);
        presentFrom = c->frameCount.load();
        presentPending = gles_frame_stats (c->frames[next])->quads > 0;
        if (presentPending) ft_present_begin();
        {
            std::lock_guard<std::mutex> lk (c->m);
            c->queued = c->frames[next];
        }
        c->cv.notify_all();
        next ^= 1;
        logStats (now);
    }

    // Stop the GL thread: wait at most 2 s for it to close the driver (it puts the screen back itself); a thread that
    // does not come back is left behind with its own reference to the shared state (nothing here is freed under it).
    void stop()
    {
        if (renderer != nullptr) renderer->setGpu (nullptr);
        if (c == nullptr) return;
        if (thread.joinable())
        {
            { std::lock_guard<std::mutex> lk (c->m); c->quit = true; }
            c->cv.notify_all();
            bool exited;
            {
                std::unique_lock<std::mutex> lk (c->m);
                exited = c->cv.wait_for (lk, std::chrono::seconds (2), [this] { return c->exited; });
            }
            if (exited) thread.join();
            else { thread.detach(); logLine ("gpu: the GL thread did not stop in 2 s: left behind"); }
        }
        gpufb_restore_screen (c->fb);                                 // also when the GL thread could not
        gpuScreenInUse() = -1;
        c.reset();
    }

private:
    static constexpr int kWarmStyles = (int) (sizeof kStyles / sizeof *kStyles);
    int warmAt = 0;                                                                  // style * 95 + character - 32
    void warmGlyphs()
    {
        {
            std::lock_guard<std::mutex> lk (c->m);
            if (c->queued != nullptr) return;
        }
        const rect_t none { 0, 0, 0, 0 };
        gles_begin (c->gl, c->frames[next], &none, 1);
        for (int n = 0; n < 8 && warming(); ++warmAt)
        {
            const auto& st = kStyles[warmAt / 95];
            const int ch = 32 + warmAt % 95;
            if (! st.all && ch > 'Z') continue;
            gles_reserve_glyph (c->gl, (unsigned) ch, st.size, st.xscale);
            ++n;
        }
        gles_end (c->gl);
        {
            std::lock_guard<std::mutex> lk (c->m);
            c->queued = c->frames[next];
        }
        c->cv.notify_all();
        next ^= 1;
        if (! warming()) logLine ("gpu: text characters preloaded");
    }
    // everything the GL thread touches: shared, so a GL thread left behind never sees freed memory
    struct Core
    {
        int fb = 1;
        std::string stub;
        gles_t* gl = nullptr;
        gles_frame_t* frames[2] {};
        std::mutex m;
        std::condition_variable cv;
        gles_frame_t* queued = nullptr;
        bool quit = false, exited = false;
        int initState = 0;                                            // 1 ok, -1 failed
        std::string why;
        gpufb_info_t info {};
        gles_caps_t caps {};
        std::atomic<bool> failed { false };
        std::atomic<double> busySince { 0.0 };                        // ms; 0 = not drawing
        std::atomic<long> frameCount { 0 };
        std::atomic<double> glMs { 0.0 }, swapMs { 0.0 }, glMax { 0.0 }, swapMax { 0.0 };
        std::string swapDetail;                                       // [gpu612] gpufb_gbm_swap_stats, under m
        ~Core()
        {
            for (auto* f : frames) gles_frame_free (f);
            gles_free (gl);
        }
    };
    std::shared_ptr<Core> c;
    std::thread thread;
    JuceRenderer* renderer = nullptr;
    PaintFn paint;
    int next = 0;
    JuceRenderer::GpuSink sink {};
    juce::Image scratch;
    juce::RectangleList<int> dirty;
    bool fullRedraw = false, throttled = false, presentPending = false;
    long presentFrom = 0;
    double lastBuild = 0, nextSample = 0, throttleUntil = 0, nextLog = 0;
    long lastXruns = 0;
    double buildMs = 0, buildMax = 0; long builds = 0, lastFrames = 0;

    bool stuck() const { const double b = c != nullptr ? c->busySince.load() : 0.0; return b > 0 && juce::Time::getMillisecondCounterHiRes() - b > 3000.0; }

    bool prepack()
    {
        const double t0 = juce::Time::getMillisecondCounterHiRes();
       #if ! SP16_PLAT_STOCK && SP16_GPU_GBM
        // [gpu612] the decoded pictures from one file (skin_pack_load: FAT lookups were most of the 8 s start)
        const char* packFile = PLAT_DATA_DIR "/sp16app_skinpack.bin";
        const int fromPack = skin_pack_load (packFile);
        const double tPack = juce::Time::getMillisecondCounterHiRes();
       #endif
        std::vector<std::string> names;
        // [noStock] every picture of our set (the pack or the folder); the stock skin folder is not listed
        skin_own_pictures ([] (const char* n, void* v) { static_cast<std::vector<std::string>*> (v)->push_back (n); }, &names);
        std::sort (names.begin(), names.end());                        // related pictures next to each other
        names.erase (std::unique (names.begin(), names.end()), names.end());
        int packed = 0;
        gles_begin (c->gl, c->frames[0], nullptr, 0);
        // [optui] tallest first: the shelves then fill to nine tenths (in name order the 1.75 Mpx took all 2048 rows, no room for the
        // glyphs beside them: a text between two pictures then costs two draw calls)
        std::vector<const image_t*> ims;
        for (auto& n : names) if (const image_t* im = skin_picture (n.c_str()); im != nullptr && (long) im->w * im->h < 800L * 480) ims.push_back (im);   // not the boot logos
        std::stable_sort (ims.begin(), ims.end(), [] (const image_t* a, const image_t* b) { return a->h > b->h; });
        for (auto* im : ims) if (gles_reserve (c->gl, im) == 0) ++packed;
        // [optui] pictures the pages make themselves and that never change: in the page with the others (a bar per meter channel:
        // each of its own texture would cost a draw call)
        for (int th = 0; th < 3; ++th) for (auto* im : { home_meter_picture (th), mixer_meter_picture (th) }) if (im != nullptr) (void) gles_reserve (c->gl, im);
        gles_seal (c->gl);                                             // [optui]
        gles_end (c->gl);
        const double t1 = juce::Time::getMillisecondCounterHiRes();
       #if ! SP16_PLAT_STOCK && SP16_GPU_GBM
        juce::String packNote = fromPack >= 0 ? "pack " + juce::String (fromPack) + " pictures in " + juce::String (tPack - t0, 0) + " ms"
                                              : juce::String ("no pack");
        if (fromPack < 0)
        {
            const int saved = skin_pack_save (packFile);
            packNote << (saved >= 0 ? ", pack written (" + juce::String (saved) + " pictures, "
                                        + juce::String (juce::Time::getMillisecondCounterHiRes() - t1, 0) + " ms)"
                                    : juce::String (", pack NOT written"));
        }
        const double t1u = juce::Time::getMillisecondCounterHiRes();
       #else
        const double t1u = t1;
       #endif
        {
            std::lock_guard<std::mutex> lk (c->m);
            c->queued = c->frames[0];
        }
        c->cv.notify_all();
        {
            std::unique_lock<std::mutex> lk (c->m);                    // wait for the upload (the GL thread)
            if (! c->cv.wait_for (lk, std::chrono::seconds (10), [this] { return c->queued == nullptr && c->busySince.load() == 0.0; }))
            { why = "atlas upload did not finish in 10 s"; return false; }
        }
        if (c->failed.load()) { why = juce::String (c->why); return false; }
        gles_frame_free (c->frames[0]);                                 // drop its 10 MB staging buffer
        c->frames[0] = gles_frame_new();
        logLine ("gpu: atlas " + juce::String (packed) + " of " + juce::String ((int) names.size()) + " skin pictures in "
                 + juce::String (gles_pages_used (c->gl)) + " page(s), " + juce::String (gles_atlas_px (c->gl) / 1e6, 2) + " Mpx; decode + pack "
                 + juce::String (t1 - t0, 0) + " ms, upload " + juce::String (juce::Time::getMillisecondCounterHiRes() - t1u, 0) + " ms"
                #if ! SP16_PLAT_STOCK && SP16_GPU_GBM
                 + " (" + packNote + ")"
                #endif
                 );
        return true;
    }

    void build (gles_frame_t* f)
    {
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        if (fullRedraw) damageAll();
        if (dirty.getNumRectangles() > 1) dirty.consolidate();         // [optui] neighbours as one (MIXER's meter bands): fewer draws
        rect_t rs[16]; int n = 0;
        if (dirty.getNumRectangles() > 16)                             // too many: their bounding box (none lost)
        {
            const auto b = dirty.getBounds();
            rs[n++] = { b.getX(), b.getY(), b.getRight(), b.getBottom() };
        }
        else for (auto& r : dirty) rs[n++] = { r.getX(), r.getY(), r.getRight(), r.getBottom() };
        juce::Graphics g (scratch);
        g.reduceClipRegion (dirty);
        dirty.clear();
        gles_begin (c->gl, f, rs, n);
        renderer->setGpu (&sink);
        paint (g);
        renderer->setGpu (nullptr);
        gles_end (c->gl);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        buildMs += ms; buildMax = std::max (buildMax, ms); ++builds;
        upl += gles_frame_stats (f)->uploads; uplPx += gles_frame_stats (f)->upload_px;   // [fxanim] dynamic re-uploads
    }
    long upl = 0, uplPx = 0;                                                                // [fxanim]

    void logStats (double now)
    {
        if (now < nextLog) return;
        if (nextLog == 0) { nextLog = now + kStatsSec; return; }
        const long fc = c->frameCount.load(), df = fc - lastFrames;
        lastFrames = fc;
       #if SP16_PLAT_STOCK
        logLine ("gpu: " + juce::String (df) + " frames in 10 s, per frame build " + juce::String (builds ? buildMs / builds : 0.0, 2)
                 + " ms (max " + juce::String (buildMax, 2) + "), GL " + juce::String (df ? c->glMs.load() / (double) df : 0.0, 2) + " (max "
                 + juce::String (c->glMax.load(), 2) + "), swap " + juce::String (df ? c->swapMs.load() / (double) df : 0.0, 2) + " (max "
                 + juce::String (c->swapMax.load(), 2) + ")" + (throttled ? ", throttled" : "") + ", temperature "
                 + juce::String (gpufb_temp_mc() / 1000.0, 1) + " C, uploads " + juce::String ((juce::int64) upl)   // [fxanim]
                 + " (" + juce::String ((juce::int64) uplPx) + " px)");
       #else
        // [gpu612] user 2026-12-18: watch the SoC temperature whenever the GPU runs (thermal_zone0, in every stats
        // line, every 5 s); from 85 C the UI runs at 30 frames/s (as the audio-load throttle) until below 80 C again
        const int tmc = gpufb_temp_mc();
        if (tmc >= 85000 && ! hot) { hot = true; logLine ("gpu: SoC " + juce::String (tmc / 1000.0, 1) + " C: HOT, UI throttled to 30 Hz"); }
        else if (hot && tmc >= 0 && tmc < 80000) { hot = false; logLine ("gpu: SoC " + juce::String (tmc / 1000.0, 1) + " C: hot throttle off"); }
        if (hot) throttleUntil = now + kStatsSec + 1.0;
        logLine ("gpu: " + juce::String (df) + " frames in 5 s, per frame build " + juce::String (builds ? buildMs / builds : 0.0, 2)
                 + " ms (max " + juce::String (buildMax, 2) + "), GL " + juce::String (df ? c->glMs.load() / (double) df : 0.0, 2) + " (max "
                 + juce::String (c->glMax.load(), 2) + "), swap " + juce::String (df ? c->swapMs.load() / (double) df : 0.0, 2) + " (max "
                 + juce::String (c->swapMax.load(), 2) + ")" + (throttled ? ", throttled" : "") + ", SoC "
                 + (tmc < 0 ? juce::String ("n/a") : juce::String (tmc / 1000.0, 1) + " C") + " (thermal_zone0), uploads " + juce::String ((juce::int64) upl)
                 + " (" + juce::String ((juce::int64) uplPx) + " px)" + swapDetail());
       #endif
        buildMs = buildMax = 0; builds = 0; upl = uplPx = 0;
        c->glMs = 0.0; c->swapMs = 0.0; c->glMax = 0.0; c->swapMax = 0.0;
        nextLog = now + kStatsSec;
    }
    // [gpu612] the GL thread's last swap split (eglSwapBuffers / flip ioctl / flip wait), "" elsewhere
    juce::String swapDetail()
    {
       #if ! SP16_PLAT_STOCK && SP16_GPU_GBM
        std::lock_guard<std::mutex> lk (c->m);
        return c->swapDetail.empty() ? juce::String() : ", swap " + juce::String (c->swapDetail);
       #else
        return {};
       #endif
    }
   #if SP16_PLAT_STOCK
    static constexpr double kStatsSec = 10.0;
   #else
    static constexpr double kStatsSec = 5.0;                         // [gpu612] the 6.12 GPU: every 5 s, with the frame line
    bool hot = false;
   #endif

    static void glMain (Core& k)
    {
        thread_role ("gpu");                                           // [pretest] role map: core 0 with the UI
        gl_api_t api {};
        gpufb_t* f = nullptr;
        char err[700] = "";
        const bool opened = k.stub.empty() ? gpufb_open (&f, k.fb, &k.info, &api, err, sizeof err) == 0
                                           : gpufb_open_stub (&f, k.stub.c_str(), &k.info, &api) == 0;
        if (! opened || gles_gl_init (k.gl, &api, k.info.w, k.info.h, GLES_FBO, &k.caps, err, sizeof err) != 0)
        {
            if (f != nullptr) gpufb_close (f);
            { std::lock_guard<std::mutex> lk (k.m); k.why = std::string ("set-up: ") + err; k.initState = -1; k.exited = true; }
            k.cv.notify_all();
            return;
        }
        { std::lock_guard<std::mutex> lk (k.m); k.initState = 1; }
        k.cv.notify_all();
        double nextSplit = 0.0;                                        // [gpu612]
        (void) nextSplit;
        for (;;)
        {
            gles_frame_t* fr = nullptr;
            {
                std::unique_lock<std::mutex> lk (k.m);
                k.cv.wait (lk, [&k] { return k.quit || k.queued != nullptr; });
                if (k.quit) break;
                fr = k.queued;
                k.busySince = juce::Time::getMillisecondCounterHiRes();
            }
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            const int rc = gles_gl_draw (k.gl, fr, gpufb_age (f));
            const double t1 = juce::Time::getMillisecondCounterHiRes();
            const bool drew = gles_frame_stats (fr)->quads > 0;
            const int sc = rc == 0 && drew ? gpufb_swap (f) : 0;
            const double t2 = juce::Time::getMillisecondCounterHiRes();
            if (drew) { k.glMs = k.glMs.load() + (t1 - t0); k.swapMs = k.swapMs.load() + (t2 - t1); ++k.frameCount;
                        if (t1 - t0 > k.glMax.load()) k.glMax = t1 - t0;
                        if (t2 - t1 > k.swapMax.load()) k.swapMax = t2 - t1; }
           #if ! SP16_PLAT_STOCK && SP16_GPU_GBM
            if (k.stub.empty() && t2 >= nextSplit)                     // [gpu612] the swap split, every 5 s
            {
                char b[480];
                gpufb_gbm_swap_stats (b, 160);
                gles_glprof_t gp {};
                gles_glprof_take (k.gl, &gp);
                if (gp.frames > 0)
                {
                    const double n = (double) gp.frames;
                    const size_t l = std::strlen (b);
                    std::snprintf (b + l, sizeof b - l, "; GL split upload %.2f vbo %.2f kept %.2f copy %.2f finish %.2f ms, per frame %.0f quads %.1f batches %.1f rects %.1f draws %.0f copy px",
                                   gp.upload_ms / n, gp.vbo_ms / n, gp.fbo_ms / n, gp.copy_ms / n, gp.finish_ms / n,
                                   gp.quads / n, gp.batches / n, gp.rects / n, gp.draws / n, gp.copy_px / n);
                }
                nextSplit = t2 + 5000.0;
                std::lock_guard<std::mutex> lk (k.m);
                k.swapDetail = b;
            }
           #endif
            {
                std::lock_guard<std::mutex> lk (k.m);
                k.queued = nullptr;
                k.busySince = 0.0;
                if (rc != 0 || sc != 0)
                {
                    char b[64];
                    std::snprintf (b, sizeof b, rc != 0 ? "GL error 0x%x" : "eglSwapBuffers error 0x%x", rc != 0 ? rc : sc);
                    k.why = b;
                    k.failed = true;
                }
            }
            k.cv.notify_all();
            if (k.failed.load()) break;
        }
        gles_gl_release (k.gl);
        gpufb_close (f);                                               // the screen back as it was
        { std::lock_guard<std::mutex> lk (k.m); k.exited = true; }
        k.cv.notify_all();
    }
};
