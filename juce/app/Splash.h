// [splash] Ember16 start-up splash, direction A "Ignition" (user 2026-12-08: "i like a").
// While Main::initialise loads (settings, project restore ~2 s, MIDI, ...) the screen has no window yet, so the splash
// is drawn straight onto the overlay plane fb1 (gpufb_splash_open: the same set-up the GPU path uses) by a small thread,
// and the same pad fill runs on the real pad lamps. User 2026-12-08: the animation always plays out and the finished
// screen holds: pads 1..15 over kFill, pad 16 once the load is done, then kLinger; the status line follows the real
// milestones (step()). finish(): waits for that, thread joined, fb1 left showing until the
// GPU path draws over it (fb1) or hide() blanks it (X window / fb0 GPU). Any failure = no splash, never no start.
// Not in the emulator / Mac (no fb1): lamps only where there is a panel, the screen part only on the unit.
#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <cstring>
#include <vector>
#include <mutex>
#include <thread>
#if defined (__linux__)
 #include <pthread.h>
 #include <sched.h>
#endif
#include "Log.h"
#include "SplashArt.h"
extern "C" {
#include "../../src/sp16.h"
#include "../../src/gpufb.h"
}

class Splash
{
public:
    static Splash& get() { static Splash s; return s; }

    // screen: draw on fb1 (the unit, not the emulator). font: the unit's decker.ttf (nullptr = no text lines).
    void start (bool screen, juce::Typeface::Ptr font, const juce::String& version, const juce::String& package)
    {
        if (running) return;
        typeface = font;
        try { makeBackground (version, package); } catch (...) { return; }
        if (screen)
        {
            char err[160] = "";
            fd = gpufb_splash_open (&fb, &stride, &nbuf, err, sizeof err);
            if (fd < 0) logLine ("splash: no screen (" + juce::String (err) + ")");
        }
        t0 = juce::Time::getMillisecondCounterHiRes();
        setStatus ("ready"); readyImg = statusImg;
        setStatus ("starting");
        running = true;
        worker = std::thread ([this] { run(); });
        logLine (juce::String ("splash: on") + (fd >= 0 ? " (fb1)" : " (pads only)"));
    }
    void panelReady() { lamps.store (true); }                    // panel_open succeeded: the pad lamps join in
    // a milestone: the status line, where the fill should be (0..1), and how long this step is expected to take
    // milestones only change the status line now (user 2026-12-08: the fill trailed the load); target / eta kept for
    // the call sites' record of where the time goes
    void step (const juce::String& text, float /*target*/ = 0.0f, double /*etaSec*/ = 0.0)
    {
        if (! running) return;
        setStatus (text);
    }
    // the load is done: the last pads, pad 16 ember, the thread ends (fb1 keeps the picture)
    void finish()
    {
        if (! running) return;
        // user 2026-12-08: the animation always plays out: pads 1..15 on a fixed timeline (kFill), pad 16 once the load is
        // done AND the pads are full, then kLinger on screen. A slow load holds at 15 pads until it is done.
        loaded.store (true);
        for (int i = 0; i < 400 && ! (hotAt.load() > 0.0 && now() >= hotAt.load() + kLinger); ++i) juce::Thread::sleep (10);
        done.store (true);
        if (worker.joinable()) worker.join();
        running = false;
        if (fd >= 0)
        {
            keep565().assign (fb, fb + (size_t) stride * 480);                  // the READY frame, for after_open
            keepStride() = stride;
            gpufb_after_open = &Splash::reshow;
            gpufb_splash_close (fd, fb, stride, nbuf); fd = -1; fb = nullptr; shownOnFb = true;
        }
        logLine ("splash: done after " + juce::String ((now()) * 1000.0, 0) + " ms");
    }
    // X window (or the GPU on fb0) is showing: take the overlay away
    void hide()
    {
        if (! shownOnFb) return;
        shownOnFb = false;
        gpufb_restore_screen (1);
    }
    bool onFb() const { return shownOnFb; }

    // [splash] gpufb_after_open (GL thread): EGL's set-up cleared fb1; put the READY frame back in both flip buffers so
    // it stays until the GPU's first frame (not ~1.7 s of black during the atlas). Once; any failure = black as before.
    static void reshow (int fbIndex)
    {
        gpufb_after_open = nullptr;
        auto& k = keep565();
        if (fbIndex != 1 || k.empty()) { k.clear(); return; }
        uint16_t* px = nullptr; int st = 0, nb = 1; char err[120];
        const int fd2 = gpufb_splash_open (&px, &st, &nb, err, sizeof err);
        if (fd2 >= 0 && st == keepStride())
            for (int b = 0; b < nb; ++b) std::memcpy (px + (size_t) b * 480 * (size_t) st, k.data(), k.size() * sizeof (uint16_t));
        if (fd2 >= 0) gpufb_splash_close (fd2, px, st, nb);
        k.clear(); k.shrink_to_fit();
    }
    static std::vector<uint16_t>& keep565() { static std::vector<uint16_t> v; return v; }
    static int& keepStride() { static int s = 0; return s; }

    // Mac / tests: the frame as it is drawn (progress 0..1)
    juce::Image frameAt (float progress, const juce::String& status, const juce::String& version, const juce::String& package)
    {
        makeBackground (version, package);
        setStatus (status);
        juce::Image img (juce::Image::RGB, 800, 480, true, juce::SoftwareImageType());
        drawFrame (img, progress);
        return img;
    }

    // geometry (800 x 480): the 4 x 4 mark, pad 16 (top right) glows; rows top to bottom = pads 13-16 ... 1-4
    static constexpr double kFill = 2.4, kLinger = 2.0;         // pads 1..15 over kFill s; the finished screen holds this long
    static constexpr int kMarkX = 325, kMarkY = 58, kPad = 31, kGap = 9;
    static juce::Rectangle<int> padRect (int pad)                // pad 0..15 = pads 1..16
    {
        const int col = pad % 4, row = 3 - pad / 4;
        return { kMarkX + col * (kPad + kGap), kMarkY + row * (kPad + kGap), kPad, kPad };
    }

private:
    juce::Typeface::Ptr typeface;
    juce::Image bg, statusImg;
    juce::String statusText;
    juce::Image readyImg;
    std::mutex mx;
    std::thread worker;
    std::atomic<bool> done { false }, lamps { false }, loaded { false };
    std::atomic<double> hotAt { 0.0 };
    bool running = false, shownOnFb = false;
    int fd = -1, stride = 0, nbuf = 1;
    uint16_t* fb = nullptr;
    double t0 = 0.0;
    double now() const { return (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0; }

    static juce::Colour col (uint32_t rgb) { return juce::Colour (0xff000000u | rgb); }
    juce::Font font (float px) const
    {
        return typeface != nullptr ? juce::Font (juce::FontOptions (typeface).withPointHeight (px).withFeatureDisabled ("kern"))
                                   : juce::Font (juce::FontOptions (px));
    }

    void makeBackground (const juce::String& version, const juce::String& package)
    {
        bg = juce::Image (juce::Image::RGB, 800, 480, true, juce::SoftwareImageType());
        juce::Graphics g (bg);
        g.setGradientFill (juce::ColourGradient (col (0x2b1a11), 400.0f, 211.0f, col (0x0c0b0b), 400.0f + 330.0f, 211.0f, true));
        g.fillAll();
        const auto wm = juce::ImageFileFormat::loadFrom (splashart::wordmark, sizeof splashart::wordmark);
        if (wm.isValid()) g.drawImageAt (wm, 400 - wm.getWidth() / 2, 236);
        if (typeface != nullptr)
        {
            g.setColour (col (0x8B9099));
            g.setFont (font (19.0f).withExtraKerningFactor (0.22f));
            g.drawText ("FOR THE TORAIZ SP-16", 0, 312, 800, 24, juce::Justification::centred);
            g.setFont (font (12.0f));
            g.setColour (col (0x4e535a));
            g.drawText ("Unofficial. Not made by Pioneer DJ / AlphaTheta.", 18, 452, 400, 18, juce::Justification::centredLeft);
            g.setColour (col (0x5f646c));
            g.drawText (version + (package.isNotEmpty() ? juce::String (juce::CharPointer_UTF8 ("  \xc2\xb7  ")) + package : juce::String()), 380, 452, 402, 18, juce::Justification::centredRight);
        }
    }
    void setStatus (const juce::String& text)
    {
        juce::Image im (juce::Image::ARGB, 400, 22, true, juce::SoftwareImageType());
        if (typeface != nullptr)
        {
            juce::Graphics g (im);
            g.setColour (col (0x9aa0a8));
            g.setFont (font (15.0f));
            g.drawText (text.toUpperCase(), 0, 0, 400, 22, juce::Justification::centred);
        }
        std::lock_guard<std::mutex> l (mx);
        statusImg = im; statusText = text;
    }

    // one frame: background, the pads (1..15 fade in one after another by progress, pad 16 = a glowing coal whose
    // heat flickers), the status line, the bar. full = whole screen; else only the mark and the status / bar rows.
    static juce::Colour mixc (uint32_t a, uint32_t b, float k)
    {
        k = juce::jlimit (0.0f, 1.0f, k);
        auto ch = [k] (uint32_t x, uint32_t y, int sh) { return (juce::uint8) juce::roundToInt ((float) (x >> sh & 255) * (1.0f - k) + (float) (y >> sh & 255) * k); };
        return juce::Colour (ch (a, b, 16), ch (a, b, 8), ch (a, b, 0));
    }
    void drawFrame (juce::Image& img, float p, float heat = 1.0f, bool full = true)
    {
        juce::Graphics g (img);
        if (! full)
        {
            juce::RectangleList<int> rl (juce::Rectangle<int> (0, 30, 800, 202));
            rl.add (juce::Rectangle<int> (0, 400, 800, 40));
            g.reduceClipRegion (rl);
        }
        g.drawImageAt (bg, 0, 0);
        const float f = p * 15.0f;                                         // pads 1..15: each fades in over its slot
        const bool hot = p >= 0.999f;
        for (int i = 0; i < 16; ++i)
        {
            const auto r = padRect (i).toFloat();
            if (i == 15 && hot)
            {
                for (int k = 6; k >= 1; --k)                                       // glow, breathing with the heat
                {
                    g.setColour (col (0xE8622C).withAlpha (0.03f + 0.06f * heat));
                    g.fillRoundedRectangle (r.expanded ((float) k * (2.5f + 2.0f * heat)), 7.0f + (float) k * 3.0f);
                }
                g.setColour (mixc (0x8E2F12, 0xFF8A45, heat));                       // coal: deep red .. bright ember
            }
            else g.setColour (mixc (0x24262a, 0x4b2e21, f - (float) i));
            g.fillRoundedRectangle (r, 7.0f);
        }
        juce::Image st;
        { std::lock_guard<std::mutex> l (mx); st = statusImg; }
        if (st.isValid()) g.drawImageAt (st, 200, 404);
        g.setColour (col (0x24262a)); g.fillRect (300, 434, 200, 3);
        g.setColour (col (0xE8622C)); g.fillRect (300, 434, juce::roundToInt (200.0f * p), 3);
    }

    void setLamps (float p, float heat = 1.0f)
    {
        if (! lamps.load()) return;
        const float f = p * 15.0f;
        const bool hot = p >= 0.999f;
        for (int i = 0; i < 16; ++i)
        {
            if (i == 15 && hot) panel_set_rgb (16 + i, juce::roundToInt (30.0f + 44.0f * heat), juce::roundToInt (4.0f + 17.0f * heat), 0);   // coal
            else
            {
                const float k = juce::jlimit (0.0f, 1.0f, f - (float) i);
                panel_set_rgb (16 + i, juce::roundToInt (18.0f * k), juce::roundToInt (5.0f * k), 0);
            }
        }
    }
    // a hot coal: a slow glow with quicker flickers on top, never fully dark (0.35 .. 1)
    static float coal (double t)
    {
        const double v = 0.55 + 0.22 * std::sin (t * 2.0 * 3.14159 * 0.9) + 0.14 * std::sin (t * 2.0 * 3.14159 * 2.7 + 1.3)
                       + 0.09 * std::sin (t * 2.0 * 3.14159 * 6.1 + 0.4) + 0.06 * std::sin (t * 2.0 * 3.14159 * 11.3 + 2.1);
        return (float) juce::jlimit (0.35, 1.0, v);
    }

    // RGB565 with a 4 x 4 ordered dither (the glow's gradient bands into rings without it: unit capture 2026-12-08)
    static uint16_t to565 (juce::PixelRGB px, int x, int y)
    {
        static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
        const int b = bayer[(y & 3) * 4 + (x & 3)];
        const int r = juce::jmin (255, px.getRed() + b / 2), g = juce::jmin (255, px.getGreen() + b / 4), bl = juce::jmin (255, px.getBlue() + b / 2);
        return (uint16_t) ((r & 0xf8) << 8 | (g & 0xfc) << 3 | bl >> 3);
    }
    // full = every row; else only the rows that change (the mark with its glow, the status line + bar)
    void blit (const juce::Image& img, bool full)
    {
        if (fb == nullptr) return;
        juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < 480; ++y)
        {
            if (! full && ! ((y >= 30 && y < 232) || (y >= 400 && y < 440))) continue;
            const auto* sp = bd.getLinePointer (y);
            uint16_t* dp = fb + (size_t) y * (size_t) stride;
            for (int x = 0; x < 800; ++x, sp += bd.pixelStride) dp[x] = to565 (*reinterpret_cast<const juce::PixelRGB*> (sp), x, y);
            if (nbuf > 1) std::memcpy (fb + (size_t) (y + 480) * (size_t) stride, dp, 800 * sizeof (uint16_t));   // the other flip buffer
        }
    }

    void run()
    {
       #if defined (__linux__)
        {   // off the UI core (0): the project load runs there and made the fill skip (unit 2026-12-08)
            cpu_set_t set; CPU_ZERO (&set); CPU_SET (2, &set); CPU_SET (3, &set);
            (void) pthread_setaffinity_np (pthread_self(), sizeof set, &set);
        }
       #endif
        juce::Image img (juce::Image::RGB, 800, 480, true, juce::SoftwareImageType());
        bool first = true;
        while (! done.load())
        {
            const double t = now();
            float p = (float) juce::jlimit (0.0, 1.0, t / kFill) * (14.999f / 15.0f);   // 15 pads by time
            if (p >= 14.99f / 15.0f && loaded.load())
            {
                p = 1.0f;                                                                // pad 16: load done
                if (hotAt.load() <= 0.0) { hotAt.store (t); std::lock_guard<std::mutex> l (mx); statusImg = readyImg; }   // made in start(): no font work here
            }
            const float heat = p >= 0.999f ? coal (t - hotAt.load()) : 1.0f;
            drawFrame (img, p, heat, first);
            blit (img, first);
            setLamps (p, heat);
            first = false;
            std::this_thread::sleep_for (std::chrono::milliseconds (33));
        }
        drawFrame (img, 1.0f, 1.0f, first); blit (img, first); setLamps (1.0f, 1.0f);   // left on screen: full heat
    }
};
