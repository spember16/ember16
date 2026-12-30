// [splash] EMBER16's boot-menu splash (app.ini splash=): a STILL of the app's own start-up splash (juce/app/Splash.h,
// direction A "Ignition"), its FIRST frame (progress 0, status "starting"), drawn by the same Splash code the unit
// runs, written as an 800x480 uncompressed 24-bit BMP. The menu shows it right after the choice; the app's animation
// then starts from the same picture. usage: splash_still <decker.ttf> <out.bmp> <version line> [package name]
#include <JuceHeader.h>
#include <juce_graphics/juce_graphics.h>
#include <cstdio>
extern "C" {
int gpufb_splash_open (uint16_t**, int*, int*, char*, int) { return -1; }   // no fb on the Mac
void gpufb_splash_close (int, uint16_t*, int, int) {}
int gpufb_restore_screen (int) { return 0; }
void (*gpufb_after_open)(int) = nullptr;
void panel_set_rgb (int, int, int, int) {}
}
#include "Splash.h"

static void put32 (std::FILE* f, uint32_t v) { const unsigned char b[4] = { (unsigned char) v, (unsigned char) (v >> 8), (unsigned char) (v >> 16), (unsigned char) (v >> 24) }; std::fwrite (b, 1, 4, f); }
static void put16 (std::FILE* f, uint16_t v) { const unsigned char b[2] = { (unsigned char) v, (unsigned char) (v >> 8) }; std::fwrite (b, 1, 2, f); }

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 4) { std::printf ("usage: splash_still <decker.ttf> <out.bmp> <version line> [package]\n"); return 2; }
    juce::MemoryBlock mb;
    juce::Typeface::Ptr tf;
    if (juce::File (argv[1]).loadFileAsData (mb)) tf = juce::Typeface::createSystemTypefaceFor (mb.getData(), mb.getSize());
    if (tf == nullptr) { std::printf ("splash_still: cannot load the font %s\n", argv[1]); return 1; }
    const juce::String version (argv[3]), package (argc > 4 ? argv[4] : "");
    auto& s = Splash::get();
    s.start (false, tf, version, package);                  // no screen: only sets the font up
    s.finish();
    const auto img = s.frameAt (0.0f, "starting", version, package);   // the app's first frame (Splash::start + run, t = 0)
    std::FILE* f = std::fopen (argv[2], "wb");
    if (f == nullptr) { std::printf ("splash_still: cannot write %s\n", argv[2]); return 1; }
    const int w = 800, h = 480, stride = w * 3;              // 2400: already a multiple of 4
    std::fwrite ("BM", 1, 2, f); put32 (f, (uint32_t) (54 + stride * h)); put32 (f, 0); put32 (f, 54);
    put32 (f, 40); put32 (f, (uint32_t) w); put32 (f, (uint32_t) -h);   // top-down rows
    put16 (f, 1); put16 (f, 24); put32 (f, 0); put32 (f, (uint32_t) (stride * h)); put32 (f, 2835); put32 (f, 2835); put32 (f, 0); put32 (f, 0);
    std::vector<unsigned char> row ((size_t) stride);
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            const auto c = img.getPixelAt (x, y);
            row[(size_t) x * 3] = c.getBlue(); row[(size_t) x * 3 + 1] = c.getGreen(); row[(size_t) x * 3 + 2] = c.getRed();
        }
        std::fwrite (row.data(), 1, row.size(), f);
    }
    std::fclose (f);
    std::printf ("splash_still: %s (800x480, 24-bit BMP, first frame of Splash.h, \"%s\")\n", argv[2], version.toRawUTF8());
    return 0;
}
