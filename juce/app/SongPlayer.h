// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [song] Playing the arrangement (ARRANGER > ARRANGEMENT on = ProjectData bPlayArrangement): PLAY starts at the first
// section; each section plays its scene / pattern REPEAT times, then the next one; a section with a fixed BPM sets the
// tempo when it starts (0 = keep the tempo). After the last section: stop (UNVERIFIED stock: stop vs loop - the stock run ended
// before the last section did; the first step of one extra pass may sound before our UI-side stop). The sequencer does the timing: every pass of a queued pattern calls onPassStart, where we queue the next
// pass (the same section again while repeats remain, else the next section) - the same mechanism as pattern chains.
// Owned by the shell; UI thread only (Sequencer::tick runs on it).
#pragma once
#include "Arrangement.h"
#include "Sequencer.h"
#include "Log.h"

class SongPlayer
{
public:
    explicit SongPlayer (Sequencer& s) : seq (s)
    {
        seq.onPassStart = [this] (int sc, int pt) { passStarted (sc, pt); };
        // stock (emulator, Demo 01): while the arrangement plays the header counts the song position (006:01:02 in
        // section 2 = bar 5 + the pass)
        seq.positionOffset = [this]
        {
            if (playing < 0) return 0;
            auto len = [this] (int s, int p) { return seq.patternLengthOf (s, p); };
            return arrangement.startStep (playing, len) + (passes - 1) * len (arrangement.s[(size_t) playing].scene, arrangement.s[(size_t) playing].pattern);
        };
    }

    arr::Arrangement arrangement;
    std::function<void (double)> setTempo;       // a section's fixed BPM (the shell: AppContext::editBpm-like, not saved)
    std::function<void()> stopTransport;
    std::function<void()> changed;               // the playing section moved (ARRANGER repaints)
    // [lookahead] ON DEMAND: the sections coming next as (scene, seconds until it starts) + 2 bars in seconds (Shell:
    // ProjectService::setLookahead source 0); empty = the arrangement is not what plays next
    std::function<void (const std::vector<std::pair<int, double>>&, double)> onLookahead;
    std::function<double()> getTempo;
    std::function<bool()> transportRunning;      // the engine plays (a pattern, not the arrangement: no look-ahead)
    // Sent at each pass start (cheap: the service ignores an unchanged choice), at load / ON / OFF / PLAY / STOP / END.
    // Stopped with the arrangement on: from section 1 (PLAY adopts it at once). Up to 64 sections or 120 s ahead.
    void lookahead()
    {
        if (! onLookahead) return;
        std::vector<std::pair<int, double>> c;
        double bpm = getTempo ? getTempo() : 120.0;
        if (bpm <= 1.0) bpm = 120.0;
        const double twoBars = 8.0 * 60.0 / bpm;
        const bool songPlays = startPending || playing >= 0;
        if (on && arrangement.size() > 0 && (songPlays || ! transportRunning || ! transportRunning()))
        {   // (switched ON while a pattern plays: nothing until the arrangement plays - STOP / PLAY)
            auto passSec = [this] (const arr::Section& x, double b) { return std::max (1, seq.patternLengthOf (x.scene, x.pattern)) * 15.0 / b; };
            double t = 0.0;
            int i = 0;
            if (playing >= 0 && playing < arrangement.size())
            {
                const auto& cur = arrangement.s[(size_t) playing];
                t = std::max (1, cur.repeat - passes + 1) * passSec (cur, bpm);
                i = playing + 1;
            }
            for (; i < arrangement.size() && (int) c.size() < 64 && t < 120.0; ++i)
            {
                const auto& x = arrangement.s[(size_t) i];
                if (x.bpm > 0.0f) bpm = x.bpm;
                c.emplace_back (x.scene, t);
                t += x.repeat * passSec (x, bpm);
            }
            if (i >= arrangement.size() && (int) c.size() < 64) c.emplace_back (arrangement.s[0].scene, t);   // END re-cues section 1
        }
        onLookahead (c, twoBars);
    }

    // [uipolish] the whole arrangement's length in seconds from the start at `bpm` (sections with their own BPM change
    // it as they start, as the player does): RENDER AUDIO's progress and its safety stop
    double totalSeconds (double bpm) const
    {
        if (bpm <= 1.0) bpm = 120.0;
        double t = 0.0;
        for (int i = 0; i < arrangement.size(); ++i)
        {
            const auto& x = arrangement.s[(size_t) i];
            if (x.bpm > 0.0f) bpm = x.bpm;
            t += std::max (1, x.repeat) * std::max (1, seq.patternLengthOf (x.scene, x.pattern)) * 15.0 / bpm;
        }
        return t;
    }

    void load (ProjectInfo* p)
    {
        project = p;
        arrangement = {};
        on = false; playing = -1; jumpTo = -1; passes = 0; startPending = false; handOver();
        if (p == nullptr) return;
        arrangement.load (p->tree);
        on = (bool) p->tree.getProperty ("bPlayArrangement", false);
        logLine ("song: " + juce::String (arrangement.size()) + " sections, arrangement " + (on ? "ON" : "OFF"));
        lookahead();                                                       // [lookahead]
    }
    // before SAVE: the edited list + the ARRANGEMENT switch into the tree (stock's format)
    void flushToTree()
    {
        if (project == nullptr) return;
        arrangement.save (project->tree);
        if (onDirty) { onDirty = false; project->tree.setProperty ("bPlayArrangement", on, nullptr); }
    }

    bool isOn() const { return on; }
    void setOn (bool v)
    {
        if (v == on) return;
        on = v; onDirty = true;
        if (! on) { playing = -1; jumpTo = -1; handOver(); if (changed) changed(); }
        logLine (juce::String ("song: arrangement ") + (on ? "ON" : "OFF"));
        lookahead();                                                       // [lookahead]
    }
    int playingSection() const { return playing; }
    // [push2nav] the ARRANGER cursor (the page and Push share it) and Push's jump: the cursor moves there; while the
    // arrangement plays, that section plays from the end of the current pass (its BPM with it), then the list goes
    // on from there. Stopped: only the cursor (PLAY starts at section 1, as stock).
    int uiCursor = 0;
    bool jump (int i)
    {
        if (i < 0 || i >= arrangement.size()) return false;
        uiCursor = i;
        if (! on || playing < 0 || startPending) return true;
        const auto& s = arrangement.s[(size_t) i];
        jumpTo = i; endQueued = false;
        seq.queueSection (s.scene, s.pattern, s.bpm);
        logLine ("song: jump to section " + juce::String (i + 1) + " at the end of this pass");
        lookahead();
        return true;
    }
    int jumpQueued() const { return jumpTo; }

    // PLAY pressed (before the engine starts): with the arrangement on and sections in it, start at section 1 (stock,
    // emulator: also with the cursor on another row)
    void aboutToPlay()
    {
        playing = -1; jumpTo = -1; passes = 0; startPending = false; handOver();
        if (! on || arrangement.size() == 0) return;
        startPending = true; handOver();
        const auto& s = arrangement.s[0];
        if (s.bpm > 0.0f && setTempo) setTempo (s.bpm);
        seq.queueSection (s.scene, s.pattern);            // stopped: at once (this adoption = pass 1 of section 0)
        lookahead();                                      // [lookahead]
    }
    // stock (emulator): after STOP with the arrangement on, the header is back on section 1's scene / pattern
    void stopped()
    {
        playing = -1; jumpTo = -1; passes = 0; startPending = false; handOver();
        if (on && arrangement.size() > 0) seq.queueSection (arrangement.s[0].scene, arrangement.s[0].pattern);
        lookahead();                                                       // [lookahead]
        if (changed) changed();
    }

private:
    Sequencer& seq;
    ProjectInfo* project = nullptr;
    bool on = false, onDirty = false, startPending = false;
    int playing = -1, passes = 0, jumpTo = -1;

    void passStarted (int sc, int pt)
    {
        if (! on || arrangement.size() == 0) return;
        if (startPending) { startPending = false; playing = 0; passes = 1; handOver(); queueAfter(); lookahead(); if (changed) changed(); return; }   // [lookahead]
        if (playing < 0) return;                                   // the arrangement is not what plays
        if (jumpTo >= 0 && jumpTo < arrangement.size())
        {   // [push2nav] Push jumped here
            playing = jumpTo; jumpTo = -1; passes = 1;
            const auto& s = arrangement.s[(size_t) playing];
            if (s.bpm > 0.0f && setTempo) setTempo (s.bpm);
            logLine ("song: section " + juce::String (playing + 1) + " (jump) scene " + juce::String (s.scene + 1) + " pattern " + juce::String (s.pattern + 1));
            if (changed) changed();
            queueAfter(); lookahead();
            return;
        }
        jumpTo = -1;
        const auto& cur = arrangement.s[(size_t) juce::jmin (playing, arrangement.size() - 1)];
        if (passes < cur.repeat && sc == cur.scene && pt == cur.pattern) ++passes;
        else
        {
            ++playing; passes = 1;
            if (playing >= arrangement.size()) { finish(); return; }
            const auto& s = arrangement.s[(size_t) playing];
            if (s.bpm > 0.0f && setTempo) setTempo (s.bpm);
            logLine ("song: section " + juce::String (playing + 1) + " scene " + juce::String (s.scene + 1) + " pattern "
                     + juce::String (s.pattern + 1) + " x" + juce::String (s.repeat));
            if (changed) changed();
        }
        queueAfter();
        lookahead();                                                       // [lookahead] each pass: depth follows the time left
    }
    // the pass after the current one: this section again, the next section, or (after the last) nothing more
    void queueAfter()
    {
        const auto& cur = arrangement.s[(size_t) playing];
        if (passes < cur.repeat) { seq.queueSection (cur.scene, cur.pattern); return; }
        if (playing + 1 < arrangement.size()) { const auto& n = arrangement.s[(size_t) playing + 1]; seq.queueSection (n.scene, n.pattern, n.bpm); return; }   // [scenecut] its BPM at the hand-over
        endQueued = true;
        seq.queueSection (cur.scene, cur.pattern);                 // one more pass is cut by finish() at its start
    }
    bool endQueued = false;
    // [integrate] while the arrangement plays, its passes hand over at the pattern end (PATTERN QUANTIZE aside)
    void handOver() { seq.arrangementActive = startPending || playing >= 0; }
    void finish()
    {
        logLine ("song: END OF ARRANGEMENT");
        playing = -1; jumpTo = -1; endQueued = false; handOver();
        if (onLookahead) onLookahead ({}, 0.0);                            // [lookahead] the end: nothing more ahead
        if (stopTransport) stopTransport();
        if (changed) changed();
    }
};
