// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// sp16-app JUCE 9 spike: can JUCE 9 run on the SP-16 software stack at all?
// One borderless 800x480 window: a skin picture loaded from the unit, one line of the unit's own font (decker.ttf),
// a log line the emulator exports ("[sp16-mod] ..."), and a touch log. No GL here: the emulator has no GPU.
#include <JuceHeader.h>
#include <cstdio>
#include <csignal>
#include <unistd.h>
#include <execinfo.h>

static void logLine (const juce::String& s)
{
    std::fprintf (stderr, "[sp16-mod] app: %s\n", s.toRawUTF8());
}

static const juce::File skinDir ("/root/gui/Resource/skin16");
static const juce::File fontFile ("/root/gui/pdj/fontdata/decker.ttf");

class SpikeView final : public juce::Component
{
public:
    SpikeView()
    {
        title = juce::ImageFileFormat::loadFrom (skinDir.getChildFile ("picture/p0121_titlebase.png"));
        home  = juce::ImageFileFormat::loadFrom (skinDir.getChildFile ("picture/p0082_titlehome_on.png"));
        juce::MemoryBlock mb;
        if (fontFile.loadFileAsData (mb))
            typeface = juce::Typeface::createSystemTypefaceFor (mb.getData(), mb.getSize());
        logLine (juce::SystemStats::getJUCEVersion()
                 + " picture " + (title.isValid() ? "ok" : "MISSING")
                 + " font " + (typeface != nullptr ? "ok" : "MISSING"));
        setSize (800, 480);
    }

    void paint (juce::Graphics& g) override
    {
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        g.fillAll (juce::Colours::black);
        if (title.isValid()) g.drawImageAt (title, 0, 0);
        if (home.isValid())  g.drawImageAt (home, 19, 10);
        if (typeface != nullptr)
        {
            g.setFont (juce::Font (juce::FontOptions (typeface).withHeight (21.0f).withHorizontalScale (0.8f)));
            g.setColour (juce::Colour (181, 190, 198));
            g.drawText ("JUCE 9 on the SP-16 stack: OneShot 0.0 R64", 0, 200, 800, 40, juce::Justification::centred);
        }
        ++paints;
        paintMs += juce::Time::getMillisecondCounterHiRes() - t0;
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        logLine ("touch " + juce::String (e.x) + "," + juce::String (e.y)
                 + " paints " + juce::String (paints) + " avg paint ms " + juce::String (paintMs / juce::jmax (1, paints), 2));
    }

    int paintCount() const { return paints; }

private:
    juce::Image title, home;
    juce::Typeface::Ptr typeface;
    int paints = 0;
    double paintMs = 0;
};

static void onCrash (int sig)
{
    char msg[64];
    int n = std::snprintf (msg, sizeof msg, "[sp16-mod] app: crash signal %d\n", sig);
    (void) write (2, msg, (size_t) n);
    void* bt[24];
    int k = backtrace (bt, 24);
    for (int i = 0; i < k; ++i)
    {
        n = std::snprintf (msg, sizeof msg, "[sp16-mod] app:   at %p\n", bt[i]);
        (void) write (2, msg, (size_t) n);
    }
    _exit (128 + sig);
}

class SpikeApp final : public juce::JUCEApplication, private juce::Timer
{
public:
    const juce::String getApplicationName() override    { return "sp16-app"; }
    const juce::String getApplicationVersion() override { return "0.0.1"; }

    void initialise (const juce::String&) override
    {
        for (int sig : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT }) std::signal (sig, onCrash);
        auto& d = juce::Desktop::getInstance();
        logLine ("displays " + juce::String (d.getDisplays().displays.size())
                 + " main " + (d.getDisplays().getPrimaryDisplay() != nullptr
                                 ? d.getDisplays().getPrimaryDisplay()->totalArea.toString() : juce::String ("none")));
        view = std::make_unique<SpikeView>();
        view->setOpaque (true);
        view->addToDesktop (0);                       // no title bar, no border
        view->setTopLeftPosition (0, 0);
        view->setVisible (true);
        logLine ("window up, peer " + juce::String (view->getPeer() != nullptr ? "yes" : "NO")
                 + " showing " + juce::String ((int) view->isShowing()));
        startTimer (3000);
    }

    void timerCallback() override
    {
        logLine ("tick: showing " + juce::String ((int) view->isShowing()) + " paints " + juce::String (view->paintCount()));
        view->repaint();
    }

    void shutdown() override { view.reset(); logLine ("stopping"); }

private:
    std::unique_ptr<SpikeView> view;
};

START_JUCE_APPLICATION (SpikeApp)
