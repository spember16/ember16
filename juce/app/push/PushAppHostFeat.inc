// [push2xy] AppHost (included inside push::AppHost, PushAppHost.h): the XY pad / WHO'S LISTENING, the GENERATE
// settings and the MOD tables for the Push XY / EUCLID / MOD modes. The SP-16 pages read the same model (XyPage /
// GeneratePage / ModFullPage re-read it when Push changes it).
public:
    bool xyAvailable() const override { return true; }
    void xyState (XyState& s) const override
    {
        auto& p = app.engine.xy();
        s.x = p.x.load(); s.y = p.y.load(); s.shownX = p.shownX.load(); s.shownY = p.shownY.load(); s.depth = p.depth.load();
        s.touch = p.touch.load(); s.hold = p.hold.load(); s.releaseMs = (int) std::lround (p.releaseMs.load());
    }
    void xyTouch (float x, float y, bool down, float depth, int glideMs) override
    {
        auto& p = app.engine.xy();
        if (down)
        {
            if (! pushGlide) { savedGlide = p.glideMs.load(); pushGlide = true; }   // the SP-16 finger keeps its own glide
            p.glideMs.store ((float) glideMs);
            p.x.store (juce::jlimit (0.0f, 1.0f, x)); p.y.store (juce::jlimit (0.0f, 1.0f, y));
            p.depth.store (juce::jlimit (0.0f, 1.0f, depth));
            p.touch.store (true);
        }
        else
        {
            p.touch.store (false);                                 // DEPTH stays through the RELEASE glide home
            if (pushGlide) { p.glideMs.store (savedGlide); pushGlide = false; }
        }
    }
    void xyNudge (int axis, int d) override
    {
        auto& p = app.engine.xy();
        auto& a = axis == 0 ? p.x : p.y;
        a.store (juce::jlimit (0.0f, 1.0f, (float) (std::lround ((a.load() * 2.0f - 1.0f) * 100.0f) + d) / 200.0f + 0.5f));
        p.depth.store (1.0f);
        p.hold.store (true);                                       // as the SP-16 knobs: placed and kept there
    }
    void xyNudgeRelease (int d) override
    {
        static const int ms[] = { 0, 20, 50, 100, 200, 300, 500, 750, 1000, 1500, 2000, 3000, 4000 };   // XyPage's steps
        auto& p = app.engine.xy();
        int i = 0; const int now = (int) std::lround (p.releaseMs.load());
        for (int j = 0; j < (int) std::size (ms); ++j) if (std::abs (ms[j] - now) < std::abs (ms[i] - now)) i = j;
        p.releaseMs.store ((float) ms[juce::jlimit (0, (int) std::size (ms) - 1, i + d)]);
    }
    void xySetHold (bool on) override { app.engine.xy().hold.store (on); }
    bool xyRoute (XyRouteInfo& r) const override
    {
        if (app.project == nullptr) return false;
        const double now = app.nowSec();
        if (now - routeAt > 0.25 || routeProj != app.project) { routeCache = xyroute::read (app.project->tree); routeAt = now; routeProj = app.project; }   // paint: 100 Hz
        const auto& x = routeCache;
        r.on = x.on; r.solo = x.solo; r.sel = x.sel; for (int t = 0; t < 16; ++t) r.grp[t] = x.grp[t];
        return true;
    }
    void xySetRoute (const XyRouteInfo& r) override
    {
        if (app.project == nullptr) return;
        xyroute::Route x; x.on = r.on; x.solo = r.solo; x.sel = r.sel; for (int t = 0; t < 16; ++t) x.grp[t] = r.grp[t];
        xyroute::write (app.project->tree, x);
        routeCache = x; routeAt = app.nowSec(); routeProj = app.project;
        app.engine.setXyMask (x.mask());
    }
    int xyRows (int t, char* first, int n, int& level) const override
    {
        level = 0; if (n > 0) first[0] = 0;
        const auto& tb = modTable (t);
        auto padSrc = [] (int s) { return s >= mod::mx::PadX && s <= mod::mx::PadCircle; };
        int cnt = 0, f = -1;
        for (int i = 0; i < mod::mx::kRows; ++i)
        {
            const auto& r = tb.r[i];
            if (r.dest != mod::None && (padSrc (r.src) || padSrc (r.via))) { ++cnt; if (f < 0) f = i; }
        }
        if (f < 0) return 0;
        const auto& r = tb.r[f];
        char ln[48], sn[16]; mod::destNames (r.dest, ln, sizeof ln, sn, sizeof sn);
        std::snprintf (first, (size_t) n, "%s", mod::midiSlotOf (r.dest) >= 0 ? modpg::destShort (app, t & 15, r.dest).toRawUTF8() : sn);   // [modmidi]
        // how hard that row pushes now (as XyPage's live bar)
        auto& p = app.engine.xy();
        const float X = 2.0f * p.shownX.load() - 1.0f, Y = 2.0f * p.shownY.load() - 1.0f, D = juce::jmin (1.0f, std::hypot (X, Y));
        const float C = D > 1.0e-6f ? (D >= 0.15f ? 1.0f : D / 0.15f) * 0.5f * (1.0f - X / std::hypot (X, Y)) : 0.0f;
        const float sv[4] = { X, Y, D, C }, dep = p.depth.load();
        const float lv = padSrc (r.src) ? std::fabs (sv[r.src] * r.amount) : std::fabs (r.amount) * 0.5f * (sv[r.via] + 1.0f);
        level = (int) std::lround (juce::jlimit (0.0f, 1.0f, lv * dep) * 100.0f);
        return cnt;
    }
    void xyOpen() override { app.xyFrom = PageId::Home; if (onShowPage) onShowPage (PageId::Xy); }
    int featurePage() const override
    {
        const PageId id = pageId();
        return id == PageId::Xy ? 1 : id == PageId::Generate ? 2 : id == PageId::ModFull ? 3 : 0;
    }
private:
    bool pushGlide = false; float savedGlide = 20.0f;
    mutable xyroute::Route routeCache; mutable double routeAt = -1e9; mutable const void* routeProj = nullptr;
    // the tracks' MOD tables, parsed at most every 0.5 s or when a MOD edit saved one (paint runs at 100 Hz)
    mutable mod::mx::Table modCache[16] {};
    mutable double modCacheAt = -1e9; mutable unsigned modCacheGen = ~0u;
    const mod::mx::Table& modTable (int t) const
    {
        const double now = app.nowSec();
        if (now - modCacheAt > 0.5 || modCacheGen != modpg::gen())
        {
            for (int k = 0; k < 16; ++k) modCache[k] = modpg::load (app, k);
            modCacheAt = now; modCacheGen = modpg::gen();
        }
        return modCache[t & 15];
    }
public:
    // ---- [push2euclid] GENERATE (Sequencer euclid*, as pages/GeneratePage.h)
    bool genAvailable (int t) const override { return app.project != nullptr && trackKind (t) != TrackKind::Thru && (feat::on (feat::Euclid) || seq.euclidOn (t & 15)); }
    bool genInfo (int t, GenInfo& g) const override
    {
        if (app.project == nullptr) return false;
        t &= 15;
        const auto e = seq.euclidOf (t);
        g.on = seq.euclidOn (t); g.live = e.live; g.source = e.source; g.hits = e.hits; g.steps = seq.trackLength (t);
        g.rotate = e.rotate; g.accent = e.accent; g.ghost = e.ghost; g.roll = e.roll; g.mutate = e.mutate; g.seed = e.seed;
        g.combine = e.combine; g.reset = seq.patternReset();
        if (const auto mv = seq.moveOf (t); g.on && mv.on()) { g.sqHits = mv.hits; g.sqSteps = mv.steps; }   // [eucsq] (shown; set on the SP-16)
        if (e.source == 1) std::snprintf (g.rhythm, sizeof g.rhythm, "%s", e.custom ? seq.userRhythmName (t).toRawUTF8() : seq::kRhythms[e.rhythm % seq::kNumRhythms].name);
        std::snprintf (g.rollName, sizeof g.rollName, "%s", seq::kRollNames[juce::jlimit (0, 5, e.roll)]);
        std::snprintf (g.resetName, sizeof g.resetName, "%s", seq::kResets[juce::jlimit (0, 6, g.reset)].name);
        return true;
    }
    int genCycle (int t, uint8_t* out, int max) const override
    {
        if (app.project == nullptr || ! seq.euclidOn (t & 15)) return 0;
        bool rolls[256];
        uint8_t c[256];
        const int n = seq.genCycleOf (t & 15, c, rolls, 256);
        const int m = juce::jmin (n, max);
        for (int i = 0; i < m; ++i) out[i] = c[i];
        return m;
    }
    int genPosition (int t) const override { return app.engine.isPlaying() && app.project != nullptr ? (int) std::lround (seq.trackPosition (t & 15) * 100.0) : -1; }
    void genSetOn (int t, bool on) override { if (genAvailable (t)) seq.setEuclidOn (t & 15, on); }
    void genKnob (int t, int k, int d) override
    {
        if (! genAvailable (t) || d == 0) return;
        if (k == 8) { seq.setPatternReset (seq.patternReset() + d); return; }
        if ((k == 3 || k == 4) && d > 0) genVelocityOn (t & 15);
        seq.euclidKnob (t & 15, k, d);
    }
    void genSetSource (int t, int s) override
    {
        if (! genAvailable (t)) return;
        const auto e = seq.euclidOf (t & 15);
        if (s == 1) seq.setGenSource (t & 15, 1, e.rhythm % seq::kNumRhythms);
        else seq.setGenSource (t & 15, 0);
    }
    bool genWrite (int t) override
    {
        if (! genAvailable (t) || ! seq.euclidOn (t & 15) || ! seq.euclidOf (t & 15).live) return false;
        seq.writeGenerated (t & 15);
        return true;
    }
    void genUndoPoint() override { if (app.project != nullptr) seq.editUndoPoint (sc(), seq.currentPattern()); }
    int genStep (int t, int s) const override
    {
        t &= 15;
        if (app.project == nullptr || ! seq.euclidOn (t)) return -1;
        const auto e = seq.euclidOf (t);
        if (! e.live) return -1;
        auto& c = genMemo[t];
        const double now = app.nowSec();
        if (now - c.at > 0.05) { bool rolls[256]; c.n = seq.genCycleOf (t, c.cyc, rolls, 256); c.at = now; }   // 64 pads x 100 Hz
        if (c.n <= 0) return 0;
        const int a = seq.trackStart (t), rel = s - a, i = ((rel % c.n) + c.n) % c.n;
        const int g = c.cyc[i];
        const bool stored = seq.stepIsOn (t, s);
        int play = g;
        if (e.combine == seq::Euclid::Add && g == seq::kGenRest && stored) play = seq::kGenHit;
        if (e.combine == seq::Euclid::Mask && ! stored) play = seq::kGenRest;
        return play == seq::kGenRest && stored ? 4 : play;
    }
    void genOpen() override { if (onShowPage) onShowPage (PageId::Generate); }
private:
    struct GenMemo { double at = -1e9; int n = 0; uint8_t cyc[256] {}; };
    mutable GenMemo genMemo[16];
    // ACCENT / GHOST: the sample track's AMP ENVELOPE VELOCITY on (GeneratePage::velocityOn), else they are not heard
    void genVelocityOn (int tr)
    {
        auto* p = app.project;
        if (p == nullptr) return;
        auto td = tracks::track (app, tr);
        if (! td.isValid() || td.getProperty ("trackMode", "Sample").toString() != "Sample") return;
        auto amp = td.getChildWithName ("AmpEnvelopeData");
        if ((bool) amp.getProperty ("bVelocityEffective", true)) return;
        amp.setProperty ("bVelocityEffective", true, nullptr);
        p->tracks[tr].velocityEffective = true;
        app.engine.trackChanged (tr);
    }
public:
    // ---- [push2mod] the MOD matrix (modpg::load / save, as pages/ModPages.h; the pages re-read on modpg::gen)
    bool modAvailable (int t) const override
    {
        if (app.project == nullptr) return false;
        const auto& m = app.model.track[t & 15];
        return feat::on (feat::ModMatrix) && ! m.plugin && (m.type == 0 || m.type == 2);   // SAMPLE + [modmidi] MIDI / AS-1 tracks (TRACK MENU mod_split)
    }
    bool modRow (int t, int i, ModRowInfo& o) const override
    {
        if (! modAvailable (t) || i < 0 || i >= mod::mx::kRows) return false;
        const auto& r = modTable (t).r[i];
        o = ModRowInfo {};
        o.src = r.src; o.dest = r.dest; o.via = r.via;
        o.amount = (int) std::lround (r.amount * 100.0f); o.viaDepth = (int) std::lround (r.viaDepth * 100.0f);
        std::snprintf (o.srcName, sizeof o.srcName, "%s", r.src >= 0 ? mod::mx::srcName (r.src) : "-");
        std::snprintf (o.viaName, sizeof o.viaName, "%s", r.via >= 0 ? mod::mx::srcName (r.via) : "-");
        if (r.dest != mod::None) { char ln[64]; mod::destNames (r.dest, ln, sizeof ln, o.destName, sizeof o.destName); }
        if (mod::midiSlotOf (r.dest) >= 0) std::snprintf (o.destName, sizeof o.destName, "%s", modpg::destShort (app, t & 15, r.dest).toRawUTF8());   // [modmidi]
        // NOW: the XY rows' live value (the other sources live in the voice; shown as the amount alone)
        auto& p = app.engine.xy();
        const float X = 2.0f * p.shownX.load() - 1.0f, Y = 2.0f * p.shownY.load() - 1.0f, D = juce::jmin (1.0f, std::hypot (X, Y));
        const float C = D > 1.0e-6f ? (D >= 0.15f ? 1.0f : D / 0.15f) * 0.5f * (1.0f - X / std::hypot (X, Y)) : 0.0f;
        float sv[mod::mx::kSrcCount] {}; sv[0] = X; sv[1] = Y; sv[2] = D; sv[3] = C;
        const bool pad = r.src >= mod::mx::PadX && r.src <= mod::mx::PadCircle;
        o.now = pad ? (int) std::lround (juce::jlimit (-1.0f, 1.0f, mod::mx::rowAmount (r, sv) * p.depth.load()) * 100.0f) : 0;
        return true;
    }
    void modNudge (int t, int i, int what, int d) override
    {
        if (! modAvailable (t) || i < 0 || i >= mod::mx::kRows) return;
        auto tb = modpg::load (app, t & 15);
        auto& r = tb.r[i];
        if (r.src == mod::mx::SNone) return;
        if (what == 0) r.amount = juce::jlimit (-1.0f, 1.0f, (std::lround (r.amount * 100.0f) + d) / 100.0f);
        else if (r.via != mod::mx::SNone) r.viaDepth = juce::jlimit (0.0f, 1.0f, (std::lround (r.viaDepth * 100.0f) + d) / 100.0f);
        modpg::save (app, t & 15, tb);
    }
    void modClear (int t, int i) override
    {
        if (! modAvailable (t) || i < 0 || i >= mod::mx::kRows) return;
        auto tb = modpg::load (app, t & 15);
        tb.r[i] = mod::mx::Row {};
        modpg::save (app, t & 15, tb);
    }
    ModFullPage* modPage (int t)
    {
        if (! modAvailable (t) || ! onShowPage) return nullptr;
        if (pageId() != PageId::ModFull) { app.modFrom = PageId::TmMod; app.xyFrom = PageId::Home; onShowPage (PageId::ModFull); }
        return pageId() == PageId::ModFull ? dynamic_cast<ModFullPage*> (onPage ? onPage() : nullptr) : nullptr;
    }
    bool modOpenList (int t, int i, int kind) override
    {
        auto* p = modPage (t);
        if (p == nullptr) return false;
        p->pushOpenList (i, kind, false);
        return true;
    }
    void modOpen (int t) override { modPage (t); }
    const std::vector<std::string>* modDestNames() const override { return &mod::shortNameSet(); }
    int modQuickAssign (int k, char* what, int n) override
    {
        const int t = app.model.selected & 15;
        if (! modAvailable (t)) { std::snprintf (what, (size_t) n, "no MOD table on track %d (SAMPLE tracks only)", t + 1); return -1; }
        Dock d;
        if (k < 0 || k > 5 || ! dock (d) || ! d.name[k][0]) { std::snprintf (what, (size_t) n, "no knob %d on this page", k + 1); return -1; }
        const int dest = dockDest (d.name[k]);
        if (dest == mod::None) { std::snprintf (what, (size_t) n, "%s is not a MOD destination", d.name[k]); return -1; }
        if (modPage (t) == nullptr) { std::snprintf (what, (size_t) n, "the MOD page did not open"); return -1; }   // before any row is written
        auto tb = modpg::load (app, t);
        int row = -1;
        for (int i = 0; i < mod::mx::kRows && row < 0; ++i) if (tb.r[i].src == mod::mx::SNone && tb.r[i].dest == mod::None) row = i;
        if (row < 0) { std::snprintf (what, (size_t) n, "all 8 MOD rows used"); return -1; }
        auto& r = tb.r[row];
        r.dest = (int16_t) dest; r.src = mod::mx::PadX; r.amount = 0.5f;   // a placeholder source (a row needs one), as the page
        modpg::save (app, t, tb);
        modPage (t)->pushOpenList (row, 1, true);
        char ln[64]; mod::destNames (dest, ln, sizeof ln, what, n);
        return row;
    }
private:
    // the shown page's dock knob name -> its MOD destination: the destination whose long name is "<block> > <knob>"
    // (PLAYBACK > PITCH, AMP ENVELOPE > ATTACK, MIXER > PAN ...) or, on FX1-3, "FX<n> > <effect> <knob>"
    int dockDest (const char* knob) const
    {
        const int f = blockOfShown();
        if (f < 0) return mod::None;
        const juce::String blk = juce::String (blockName (f)).toUpperCase(), kn = juce::String (knob).toUpperCase().trim();
        juce::String effect;                                       // FX1-3: the effect IN the slot (RATE / MIX are on many)
        if (blk.startsWith ("FX") && blk.length() == 3)
        {
            const int slot = blk.getLastCharacter() - '1';
            const auto tn = fxtree::typeName (fxtree::node (app, app.model.selected & 15, slot));
            const auto* d = ::fx::extra (tn.toRawUTF8());
            if (d == nullptr || d->type == nullptr) return mod::None;
            effect = juce::String (d->type->displayName).toUpperCase();
        }
        static int ids[mod::kMaxDests];
        const int cnt = mod::destList (0, ids, mod::kMaxDests);
        int prefix = mod::None;
        for (int i = 1; i < cnt; ++i)
        {
            char l[64], sh[16]; mod::destNames (ids[i], l, sizeof l, sh, sizeof sh);
            const juce::String ln (l);
            const juce::String sec = ln.upToFirstOccurrenceOf (" > ", false, false).toUpperCase(), par = ln.fromFirstOccurrenceOf (" > ", false, false).toUpperCase();
            const bool fx = blk.startsWith ("FX");
            const bool secOk = fx ? sec == blk : (sec == blk || (blk == "AMP" && sec == "AMP ENVELOPE") || (blk == "PLAYBACK" && (sec == "GRAIN" || sec == "WAVE")));
            if (! secOk) continue;
            if (fx ? par == effect + " " + kn : par == kn) return ids[i];
            if (prefix == mod::None && ! fx && (par.startsWith (kn) || kn.startsWith (par))) prefix = ids[i];   // SEND / SEND AMOUNT
        }
        return prefix;
    }
public:
