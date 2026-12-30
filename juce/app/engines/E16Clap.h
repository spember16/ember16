// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [instruments] The engine bridge: every loaded engine is offered to the app as an IN-PROCESS CLAP instrument, so an
// INSTRUMENT track reuses all of the PLUGIN track's machinery unchanged: plug::Instance (notes with gates and channels,
// MIDI FX, CAPTURE of generated notes, NOTE THRU, BYPASS, parameter edits from the dock, remote-controls pages = the
// generated pages, Push 2 banks), the engine's track chain after it (FX1-3, PLUGIN FX, sends, MASTER).
// No file, no dlopen of a CLAP: plug::libraries()["e16:<engine id>"] is filled from the registry (libraryFor).
//
// What the CLAP side sees: one stereo output port, one note input port (CLAP + MIDI dialects), one note output port
// (generated notes, CAPTURE), clap.params (the engine's parameters + the host's VOICE page; ids as declared), clap.state
// (the key / value text of E16Instrument::saveText; the INSTRUMENT track keeps it readable in sp16xEngineState),
// clap.remote-controls (one page per engine page from the page / slot hints, then VOICE).
// What the app adds on the audio thread, outside CLAP: the MOD matrix offsets and step locks per parameter
// (instrumentOf(pin)->setMod / setLock) and the voice pass on mc::Pool (e16::hooks().run).
#pragma once
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include "../plugin/ClapHost.h"
#include "E16Instrument.h"

namespace e16clap
{
constexpr uint32_t kMagic = 0xE16C1A9u;
constexpr const char* kPrefix = "e16:";

struct Bridge
{
    clap_plugin_t plugin {};
    uint32_t magic = kMagic;
    const clap_host_t* host = nullptr;
    const e16::Engine* eng = nullptr;
    std::unique_ptr<e16::Instrument> inst;
    bool active = false;
    // [dreams-screen] the engine's own screen (e16_engine.screen) offered as org.sixteen.screen/2
    const sixteen_host_screen_t* hscreen = nullptr;
    const clap_host_remote_controls_t* hrc = nullptr;
    const e16_screen* engineScreen() const
    {
        const auto* d = inst ? inst->description() : nullptr;
        return d && d->struct_size >= offsetof (e16_engine, screen) + sizeof (void*) && d->screen && d->screen->render ? d->screen : nullptr;
    }
    struct Page { std::string name; clap_id ids[CLAP_REMOTE_CONTROLS_COUNT]; };
    std::vector<Page> pages;

    void makePages()
    {
        pages.clear();
        const auto& d = inst->desc();
        for (uint32_t pg = 0; pg <= d.page_count; ++pg)                   // engine pages, then VOICE (host params)
        {
            Page P; P.name = pg < d.page_count ? d.page_names[pg] : "VOICE";
            for (auto& x : P.ids) x = CLAP_INVALID_ID;
            int next = 0;
            for (int i = 0; i < inst->paramCount(); ++i)
            {
                const auto& p = inst->param (i);
                if (p.flags & E16_PARAM_HIDDEN) continue;
                const bool host = inst->isHostParam (i);
                if ((pg == d.page_count) != host || (! host && p.page != pg)) continue;
                int s = p.slot != 255 ? p.slot : -1;
                if (s < 0 || s > 5 || P.ids[s] != CLAP_INVALID_ID) { while (next < 6 && P.ids[next] != CLAP_INVALID_ID) ++next; s = next < 6 ? next : -1; }
                if (s >= 0) P.ids[s] = p.id;
            }
            pages.push_back (P);
        }
    }
};
inline Bridge* self (const clap_plugin_t* p) { return p ? static_cast<Bridge*> (p->plugin_data) : nullptr; }
// the app side: the instrument behind a hosted instance (nullptr = a real CLAP plug-in, or not up)
inline e16::Instrument* instrumentOf (const clap_plugin_t* p)
{
    auto* b = self (p);
    return b != nullptr && b->magic == kMagic && b->active ? b->inst.get() : nullptr;
}

// ---- value text -------------------------------------------------------------------------------------------------------
inline void valueText (const e16_param& p, double v, char* out, uint32_t cap)
{
    if ((p.flags & E16_PARAM_STEPPED) && p.value_names != nullptr)
    {
        const int i = (int) std::lround (v - p.min);
        std::snprintf (out, cap, "%s", i >= 0 && i <= (int) (p.max - p.min) ? p.value_names[i] : "?");
        return;
    }
    const bool bip = (p.flags & E16_PARAM_BIPOLAR) != 0;
    auto sgn = [&] (double x) { return bip && x > 0.0 ? "+" : ""; };
    switch (p.unit)
    {
        case E16_UNIT_PERCENT: { const double x = std::lround (v * 100.0); std::snprintf (out, cap, "%s%.0f", sgn (x), x == 0.0 ? 0.0 : x); return; }
        case E16_UNIT_HZ: if (v >= 1000.0) std::snprintf (out, cap, "%.1f kHz", v / 1000.0); else std::snprintf (out, cap, "%.0f Hz", v); return;
        case E16_UNIT_MS: if (v >= 1000.0) std::snprintf (out, cap, "%.2f s", v / 1000.0); else std::snprintf (out, cap, "%.0f ms", v); return;
        case E16_UNIT_DB: std::snprintf (out, cap, "%s%.1f dB", sgn (v), v); return;
        case E16_UNIT_SEMITONES: std::snprintf (out, cap, "%s%.0f st", sgn (v), v); return;
        case E16_UNIT_CENTS: { const double x = std::lround (v); std::snprintf (out, cap, "%s%.0f ct", sgn (x), x == 0.0 ? 0.0 : x); return; }
        default:
            if (p.flags & E16_PARAM_STEPPED) std::snprintf (out, cap, "%s%.0f", sgn (v), v);
            else std::snprintf (out, cap, "%s%.2f", sgn (v), v);
    }
}

// ---- the plug-in ----------------------------------------------------------------------------------------------------
inline const clap_plugin_params_t* paramsExt()
{
    static const clap_plugin_params_t x {
        [] (const clap_plugin_t* p) -> uint32_t { auto* b = self (p); return b->inst ? (uint32_t) b->inst->paramCount() : 0; },
        [] (const clap_plugin_t* p, uint32_t i, clap_param_info_t* info) -> bool
        {
            auto* b = self (p);
            if (! b->inst || (int) i >= b->inst->paramCount()) return false;
            const auto& q = b->inst->param ((int) i);
            *info = {};
            info->id = q.id;
            info->flags = CLAP_PARAM_IS_AUTOMATABLE;
            if (q.flags & E16_PARAM_STEPPED) info->flags |= CLAP_PARAM_IS_STEPPED | (q.value_names ? CLAP_PARAM_IS_ENUM : 0);
            if (q.flags & E16_PARAM_HIDDEN) info->flags |= CLAP_PARAM_IS_HIDDEN;
            if (! (q.flags & E16_PARAM_NO_MOD)) info->flags |= CLAP_PARAM_IS_MODULATABLE;
            std::snprintf (info->name, sizeof info->name, "%s", q.name);
            const auto& d = b->inst->desc();
            std::snprintf (info->module, sizeof info->module, "%s", b->inst->isHostParam ((int) i) ? "VOICE" : q.page < d.page_count ? d.page_names[q.page] : "");
            info->min_value = q.min; info->max_value = q.max; info->default_value = q.def;
            info->cookie = nullptr;
            return true;
        },
        [] (const clap_plugin_t* p, clap_id id, double* v) -> bool
        {
            auto* b = self (p); const int i = b->inst ? b->inst->indexOf (id) : -1;
            if (i < 0) return false;
            *v = b->inst->base (i); return true;
        },
        [] (const clap_plugin_t* p, clap_id id, double v, char* out, uint32_t cap) -> bool
        {
            auto* b = self (p); const int i = b->inst ? b->inst->indexOf (id) : -1;
            if (i < 0) return false;
            // [dreams-screen] a parameter that does nothing with the engine's current settings (e16_engine.param_active)
            const auto* d = b->inst->description();
            if (! b->inst->isHostParam (i) && d->struct_size >= offsetof (e16_engine, param_active) + sizeof (void*) && d->param_active
                && ! d->param_active (b->inst->engineMemory(), id)) { std::snprintf (out, cap, "INACTIVE"); return true; }
            valueText (b->inst->param (i), v, out, cap); return true;
        },
        [] (const clap_plugin_t* p, clap_id id, const char* text, double* v) -> bool
        {
            auto* b = self (p); const int i = b->inst ? b->inst->indexOf (id) : -1;
            if (i < 0 || text == nullptr) return false;
            const auto& q = b->inst->param (i);
            if (q.value_names) for (int k = 0; k <= (int) (q.max - q.min); ++k) if (! strcasecmp (text, q.value_names[k])) { *v = q.min + k; return true; }
            char* end = nullptr; const double x = std::strtod (text, &end);
            if (end == text) return false;
            *v = q.unit == E16_UNIT_PERCENT ? x / 100.0 : x; return true;
        },
        [] (const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t*)
        {
            auto* b = self (p);
            if (! b->inst || in == nullptr) return;
            for (uint32_t k = 0, n = in->size (in); k < n; ++k)
            {
                const auto* h = in->get (in, k);
                if (h->space_id == CLAP_CORE_EVENT_SPACE_ID && h->type == CLAP_EVENT_PARAM_VALUE)
                {
                    const auto* e = reinterpret_cast<const clap_event_param_value_t*> (h);
                    b->inst->setByPlayer (b->inst->indexOf (e->param_id), (float) e->value);
                }
            }
        } };
    return &x;
}
inline const clap_plugin_state_t* stateExt()
{
    static const clap_plugin_state_t x {
        [] (const clap_plugin_t* p, const clap_ostream_t* os) -> bool
        {
            auto* b = self (p);
            if (! b->inst) return false;
            const std::string s = b->inst->saveText();
            size_t at = 0;
            while (at < s.size()) { const int64_t w = os->write (os, s.data() + at, s.size() - at); if (w <= 0) return false; at += (size_t) w; }
            return true;
        },
        [] (const clap_plugin_t* p, const clap_istream_t* is) -> bool
        {
            auto* b = self (p);
            if (! b->inst) return false;
            std::string s; char buf[1024];
            for (;;) { const int64_t r = is->read (is, buf, sizeof buf); if (r < 0) return false; if (r == 0) break; s.append (buf, (size_t) r); if (s.size() > (1u << 20)) return false; }
            if (s.compare (0, 6, "e16=1\n") != 0) return false;
            if (const auto e = s.find ("\nengine="); e != std::string::npos && s.compare (e + 8, s.find ('\n', e + 8) - e - 8, b->inst->description()->id) != 0) return false;   // [sndfix] another instrument's
            return b->inst->loadText (s);
        } };
    return &x;
}
inline const clap_plugin_audio_ports_t* audioPortsExt()
{
    static const clap_plugin_audio_ports_t x {
        [] (const clap_plugin_t*, bool isInput) -> uint32_t { return isInput ? 0 : 1; },
        [] (const clap_plugin_t*, uint32_t i, bool isInput, clap_audio_port_info_t* info) -> bool
        {
            if (isInput || i != 0) return false;
            *info = {}; info->id = 0; std::snprintf (info->name, sizeof info->name, "OUT");
            info->flags = CLAP_AUDIO_PORT_IS_MAIN; info->channel_count = 2; info->port_type = CLAP_PORT_STEREO; info->in_place_pair = CLAP_INVALID_ID;
            return true;
        } };
    return &x;
}
inline const clap_plugin_note_ports_t* notePortsExt()
{
    static const clap_plugin_note_ports_t x {
        [] (const clap_plugin_t*, bool) -> uint32_t { return 1; },
        [] (const clap_plugin_t*, uint32_t i, bool isInput, clap_note_port_info_t* info) -> bool
        {
            if (i != 0) return false;
            *info = {}; info->id = 0;
            info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI; info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
            std::snprintf (info->name, sizeof info->name, isInput ? "NOTES IN" : "NOTES OUT");
            return true;
        } };
    return &x;
}
inline const clap_plugin_remote_controls_t* remoteExt()
{
    static const clap_plugin_remote_controls_t x {
        [] (const clap_plugin_t* p) -> uint32_t { auto* b = self (p); return (uint32_t) b->pages.size(); },
        [] (const clap_plugin_t* p, uint32_t i, clap_remote_controls_page_t* page) -> bool
        {
            auto* b = self (p);
            if (i >= b->pages.size()) return false;
            *page = {};
            std::snprintf (page->section_name, sizeof page->section_name, "%s", b->inst->desc().name);
            page->page_id = i;
            std::snprintf (page->page_name, sizeof page->page_name, "%s", b->pages[i].name.c_str());
            for (int k = 0; k < CLAP_REMOTE_CONTROLS_COUNT; ++k) page->param_ids[k] = b->pages[i].ids[k];
            return true;
        } };
    return &x;
}

// [dreams-screen] the engine's screen as org.sixteen.screen/2 (the PLUGIN page's Screen.h drives it, UI thread)
inline uint32_t nowMs() { static const auto t0 = std::chrono::steady_clock::now(); return (uint32_t) std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now() - t0).count(); }
inline const sixteen_plugin_screen_t* screenExt()
{
    static const sixteen_plugin_screen_t x {
        sizeof (sixteen_plugin_screen_t), SIXTEEN_SCREEN_VERSION,
        [] (const void* p, uint16_t* w, uint16_t* h) -> bool
        {
            auto* b = self (static_cast<const clap_plugin_t*> (p)); const auto* s = b->engineScreen();
            if (s && s->preferred_size) return s->preferred_size (b->inst->engineMemory(), w, h) != 0;
            *w = SIXTEEN_SCREEN_DEFAULT_WIDTH; *h = SIXTEEN_SCREEN_DEFAULT_HEIGHT; return true;
        },
        [] (const void* p, uint16_t w, uint16_t h) { auto* b = self (static_cast<const clap_plugin_t*> (p)); if (const auto* s = b->engineScreen()) s->open (b->inst->engineMemory(), w, h); },
        [] (const void* p) { auto* b = self (static_cast<const clap_plugin_t*> (p)); if (const auto* s = b->engineScreen()) s->close (b->inst->engineMemory()); },
        [] (const void* p, const sixteen_screen_surface_t* sf, bool full, sixteen_screen_rect_t* d, uint32_t maxd) -> uint32_t
        {
            auto* b = self (static_cast<const clap_plugin_t*> (p)); const auto* s = b->engineScreen();
            if (! s || sf == nullptr) return 0;
            static_assert (sizeof (e16_rect) == sizeof (sixteen_screen_rect_t), "one rectangle layout");
            return s->render (b->inst->engineMemory(), sf->pixels, sf->width, sf->height, sf->stride, sf->now_ms, full ? 1 : 0, reinterpret_cast<e16_rect*> (d), maxd);
        },
        [] (const void* p, int32_t phase, int32_t x, int32_t y) -> bool { auto* b = self (static_cast<const clap_plugin_t*> (p)); const auto* s = b->engineScreen(); return s && s->touch && s->touch (b->inst->engineMemory(), phase, x, y); },
        [] (const void* p, int32_t d) -> bool { auto* b = self (static_cast<const clap_plugin_t*> (p)); const auto* s = b->engineScreen(); return s && s->selector_turn && s->selector_turn (b->inst->engineMemory(), d); },
        [] (const void* p) -> bool { auto* b = self (static_cast<const clap_plugin_t*> (p)); const auto* s = b->engineScreen(); return s && s->selector_push && s->selector_push (b->inst->engineMemory()); } };
    return &x;
}

inline clap_process_status process (const clap_plugin_t* p, const clap_process_t* pr)
{
    auto* b = self (p);
    auto& I = *b->inst;
    if (pr->transport != nullptr)
        I.setTransport ((pr->transport->flags & CLAP_TRANSPORT_IS_PLAYING) != 0, pr->transport->tempo,
                        (double) pr->transport->song_pos_beats / (double) CLAP_BEATTIME_FACTOR);
    if (const auto* in = pr->in_events)
        for (uint32_t k = 0, n = in->size (in); k < n; ++k)
        {
            const auto* h = in->get (in, k);
            if (h->space_id != CLAP_CORE_EVENT_SPACE_ID) continue;
            switch (h->type)
            {
                case CLAP_EVENT_NOTE_ON:
                {
                    const auto* e = reinterpret_cast<const clap_event_note_t*> (h);
                    if (e->velocity > 0.0) I.noteOn (e->key, e->channel < 0 ? 0 : e->channel, (float) e->velocity, h->time, e->note_id, e->note_id < 0);   // [voice-end] one gate a key
                    else I.noteOff (e->key, e->channel < 0 ? 0 : e->channel, e->note_id);
                    break;
                }
                case CLAP_EVENT_NOTE_OFF: case CLAP_EVENT_NOTE_CHOKE:
                {
                    const auto* e = reinterpret_cast<const clap_event_note_t*> (h);
                    if (e->key < 0) I.allNotesOff(); else I.noteOff (e->key, e->channel < 0 ? 0 : e->channel, e->note_id);
                    break;
                }
                case CLAP_EVENT_NOTE_EXPRESSION:
                {
                    const auto* e = reinterpret_cast<const clap_event_note_expression_t*> (h);
                    if (e->expression_id == CLAP_NOTE_EXPRESSION_PRESSURE) I.pressure (e->channel, (float) e->value, e->key);   // channel -1 = all
                    // the host's pitch bend (CLAP dialect): channel-wide TUNING in semitones, +-2 = full scale; BEND RANGE scales it
                    else if (e->expression_id == CLAP_NOTE_EXPRESSION_TUNING && e->key < 0) I.bend (e->channel < 0 ? 0 : e->channel, (float) (e->value / 2.0));
                    break;
                }
                case CLAP_EVENT_PARAM_VALUE:
                {
                    const auto* e = reinterpret_cast<const clap_event_param_value_t*> (h);
                    I.setByPlayer (I.indexOf (e->param_id), (float) e->value);
                    break;
                }
                case CLAP_EVENT_MIDI:
                {
                    const auto* e = reinterpret_cast<const clap_event_midi_t*> (h);
                    const int st = e->data[0] & 0xf0, ch = e->data[0] & 0x0f;
                    if (st == 0x90 && e->data[2] > 0) I.noteOn (e->data[1], ch, e->data[2] / 127.0f, h->time);
                    else if (st == 0x80 || st == 0x90) I.noteOff (e->data[1], ch);
                    else if (st == 0xd0) I.pressure (ch, e->data[1] / 127.0f);
                    else if (st == 0xa0) I.pressure (ch, e->data[2] / 127.0f, e->data[1]);
                    else if (st == 0xe0) I.bend (ch, (float) (((e->data[2] << 7) | e->data[1]) - 8192) / 8192.0f);
                    else if (st == 0xb0 && (e->data[1] == 123 || e->data[1] == 120)) { if (e->data[1] == 120) I.killAll(); else I.allNotesOff(); }
                    break;
                }
                default: break;
            }
        }
    float* L = pr->audio_outputs[0].data32[0];
    float* R = pr->audio_outputs[0].channel_count > 1 ? pr->audio_outputs[0].data32[1] : L;
    float tmpR[E16_MAX_FRAMES];
    I.process (L, R == L ? tmpR : R, pr->frames_count);
    if (pr->out_events != nullptr)
    {
        e16::Instrument::OutNote o[64];
        const int n = I.takeOutNotes (o, 64);
        for (int i = 0; i < n; ++i)
        {
            clap_event_note_t e {};
            e.header.size = sizeof e; e.header.time = o[i].at < pr->frames_count ? o[i].at : 0; e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            e.header.type = o[i].on ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF;
            e.note_id = -1; e.port_index = 0; e.channel = (int16_t) o[i].ch; e.key = (int16_t) o[i].key; e.velocity = o[i].vel;
            pr->out_events->try_push (pr->out_events, &e.header);
        }
    }
    return I.activeVoices() > 0 ? CLAP_PROCESS_CONTINUE : CLAP_PROCESS_CONTINUE_IF_NOT_QUIET;
}

inline const clap_plugin_t* create (const clap_host_t* host, const e16::Engine& eng, const clap_plugin_descriptor_t* desc)
{
    auto* b = new Bridge();
    b->host = host; b->eng = &eng;
    b->plugin.desc = desc;
    b->plugin.plugin_data = b;
    b->plugin.init = [] (const clap_plugin_t* p) -> bool
    {
        auto* b = self (p);
        b->inst.reset (new e16::Instrument (*b->eng, 44100.0f));
        if (! b->inst->ok()) { e16::log ("engine " + b->eng->id + ": " + b->inst->why()); b->inst.reset(); return false; }
        b->makePages();
        // [dreams-screen] the engine's screen talks to the host through the bridge
        if (b->host && b->host->get_extension)
        {
            b->hscreen = static_cast<const sixteen_host_screen_t*> (b->host->get_extension (b->host, SIXTEEN_EXT_SCREEN_HOST));
            b->hrc = static_cast<const clap_host_remote_controls_t*> (b->host->get_extension (b->host, CLAP_EXT_REMOTE_CONTROLS));
        }
        b->inst->uiCtx = b;
        b->inst->uiRedraw = [] (void* c) { auto* b = static_cast<Bridge*> (c); if (b->hscreen && b->hscreen->request_redraw) b->hscreen->request_redraw (b->host); };
        b->inst->uiSuggest = [] (void* c, uint32_t page) { auto* b = static_cast<Bridge*> (c); if (b->hrc && b->hrc->suggest_page) b->hrc->suggest_page (b->host, page); };
        return true;
    };
    b->plugin.destroy = [] (const clap_plugin_t* p) { delete self (p); };
    b->plugin.activate = [] (const clap_plugin_t* p, double sr, uint32_t, uint32_t maxFrames) -> bool
    {
        auto* b = self (p);
        if (! b->inst || sr != 44100.0 || maxFrames > 64) return false;
        b->active = true; return true;
    };
    b->plugin.deactivate = [] (const clap_plugin_t* p) { self (p)->active = false; };
    b->plugin.start_processing = [] (const clap_plugin_t*) -> bool { return true; };
    b->plugin.stop_processing = [] (const clap_plugin_t*) {};
    b->plugin.reset = [] (const clap_plugin_t* p) { if (auto* b = self (p); b->inst) b->inst->killAll(); };
    b->plugin.process = &process;
    // [dreams-screen] only an engine with a screen offers one
    b->plugin.get_extension = [] (const clap_plugin_t* p, const char* id) -> const void*
    {
        if (! std::strcmp (id, CLAP_EXT_PARAMS)) return paramsExt();
        if (! std::strcmp (id, CLAP_EXT_STATE)) return stateExt();
        if (! std::strcmp (id, CLAP_EXT_AUDIO_PORTS)) return audioPortsExt();
        if (! std::strcmp (id, CLAP_EXT_NOTE_PORTS)) return notePortsExt();
        if (! std::strcmp (id, CLAP_EXT_REMOTE_CONTROLS)) return remoteExt();
        if (! std::strcmp (id, SIXTEEN_EXT_SCREEN) && self (p)->engineScreen() != nullptr) return screenExt();
        return nullptr;
    };
    b->plugin.on_main_thread = [] (const clap_plugin_t*) {};
    return &b->plugin;
}

// ---- the library the rack opens ("e16:<id>") ------------------------------------------------------------------------
struct LibData
{
    clap_plugin_descriptor_t desc {};
    std::string id, name, version;
    const e16::Engine* eng = nullptr;
    clap_plugin_factory_t factory {};
    clap_plugin_entry_t entry {};
};
inline std::map<std::string, std::unique_ptr<LibData>>& libData() { static std::map<std::string, std::unique_ptr<LibData>> m; return m; }
inline std::string pathOf (const std::string& engineId) { return kPrefix + engineId; }
inline bool isEnginePath (const std::string& p) { return p.compare (0, 4, kPrefix) == 0; }

// main thread: the plug::Library for an engine (made once; the rack's plug::openLibrary (path) then finds it)
inline plug::Library& libraryFor (const e16::Engine& eng)
{
    const std::string path = pathOf (eng.id);
    auto& slot = plug::libraries()[path];
    if (slot) return *slot;
    slot = std::make_unique<plug::Library>();
    auto& L = *slot;
    L.path = path;
    auto& D = libData()[path];
    D = std::make_unique<LibData>();
    D->id = eng.id; D->name = eng.name; D->version = eng.d ? eng.d->version : ""; D->eng = &eng;
    static const char* const feats[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, "ember16-engine", nullptr };
    D->desc.clap_version = CLAP_VERSION; D->desc.id = D->id.c_str(); D->desc.name = D->name.c_str(); D->desc.vendor = "EMBER16";
    D->desc.version = D->version.c_str(); D->desc.features = feats; D->desc.url = ""; D->desc.manual_url = ""; D->desc.support_url = ""; D->desc.description = "EMBER16 engine";
    if (! eng.ok()) { L.error = eng.error.empty() ? "engine not usable" : eng.error; return L; }
    struct F { clap_plugin_factory_t f; LibData* d; };
    D->factory.get_plugin_count = [] (const clap_plugin_factory_t*) -> uint32_t { return 1; };
    D->factory.get_plugin_descriptor = [] (const clap_plugin_factory_t* f, uint32_t i) -> const clap_plugin_descriptor_t*
    {
        for (auto& [k, v] : libData()) if (&v->factory == f) return i == 0 ? &v->desc : nullptr;
        return nullptr;
    };
    D->factory.create_plugin = [] (const clap_plugin_factory_t* f, const clap_host_t* host, const char* id) -> const clap_plugin_t*
    {
        for (auto& [k, v] : libData()) if (&v->factory == f && v->id == id) return create (host, *v->eng, &v->desc);
        return nullptr;
    };
    L.factory = &D->factory;
    L.entry = nullptr;                                                     // nothing to init / deinit
    plug::Desc x; x.id = eng.id; x.name = eng.name; x.vendor = "EMBER16"; x.version = D->version; x.instrument = true; x.features = "instrument,synthesizer,ember16-engine";
    L.descs.push_back (x);
    return L;
}
}
