// [push2flow] Page::pushList* for the list models the pages share: stock's list popup (fxpage_model_t pop_*: ListPop,
// BigList, the FX pages' drop-downs), the song-page popups (songui::List) and the SELECT FX grids (fxpicker_model_t,
// one cursor drawn as a white frame only while Push points at a tile). Each page calls these from its overrides.
#pragma once
#include <cstdio>
#include "../Page.h"
extern "C" {
#include "../../../src/fxpage.h"
}

namespace pushlist
{
// ---- stock list popup (fxpage_model_t) ----
inline bool fromPop (const fxpage_model_t& m, Page::PushList& l)
{
    if (! m.pop_open) return false;
    l.title = m.pop_title != nullptr ? m.pop_title : "LIST"; l.n = m.pop_n; l.cursor = m.pop_cursor;
    return true;
}
inline void popRow (const fxpage_model_t& m, int i, char* out, int n, bool& ok)
{
    ok = false; if (n > 0) out[0] = 0;
    if (i < 0 || i >= m.pop_n) return;
    const char* t = m.pop_items_ext != nullptr ? m.pop_items_ext[i] : i < FXPOP_MAX ? m.pop_items[i] : nullptr;
    std::snprintf (out, (size_t) n, "%s", t != nullptr ? t : "");
    ok = ! (m.pop_hdr != nullptr && m.pop_hdr[i]) && ! (m.pop_flag != nullptr && (m.pop_flag[i] & 1));
}
// the cursor to row i with stock's 14-row window kept round it (as the lists' own scroll())
inline void popMove (fxpage_model_t& m, int i)
{
    if (m.pop_n <= 0) return;
    m.pop_cursor = i < 0 ? 0 : i >= m.pop_n ? m.pop_n - 1 : i;
    const int vis = m.pop_n < 14 ? m.pop_n : 14;
    if (m.pop_cursor < m.pop_top) m.pop_top = m.pop_cursor;
    if (m.pop_cursor >= m.pop_top + vis) m.pop_top = m.pop_cursor - vis + 1;
}
// ---- SELECT FX grid (fxpicker_model_t): the cursor = push_cursor (starts on the committed tile) ----
inline int gridCursor (const fxpicker_model_t& pm) { return pm.push_cursor > 0 ? pm.push_cursor - 1 : pm.current >= 0 ? pm.current : 0; }
inline void fromGrid (const fxpicker_model_t& pm, const char* title, Page::PushList& l) { l.title = title; l.n = pm.n; l.cursor = gridCursor (pm); }
inline void gridRow (const fxpicker_model_t& pm, int i, char* out, int n, bool& ok)
{
    ok = i >= 0 && i < pm.n;
    std::snprintf (out, (size_t) n, "%s", ok && pm.caption[i] != nullptr ? pm.caption[i] : "");
}
inline void gridMove (fxpicker_model_t& pm, int i)
{
    if (i < 0 || i >= pm.n) return;
    pm.push_cursor = i + 1;
    pm.page = fxpicker_page_of (&pm, i);                       // the SP-16 shows the page that holds it
}
// ---- songui::List (the song pages' drop-downs) ----
template <typename L> inline bool fromSong (const L& list, Page::PushList& l)
{
    if (! list.open) return false;
    l.title = list.pop.title != nullptr ? list.pop.title : "LIST"; l.n = list.pop.n; l.cursor = list.pop.cursor;
    return true;
}
template <typename L> inline void songRow (const L& list, int i, char* out, int n, bool& ok)
{
    const bool in = list.open && i >= 0 && i < list.rows.size();
    ok = in && ! list.header[(size_t) i];
    std::snprintf (out, (size_t) n, "%s", in ? list.rows[i].toRawUTF8() : "");
}
template <typename L> inline void songMove (L& list, int i)
{
    if (! list.open || list.pop.n <= 0) return;
    list.pop.cursor = i < 0 ? 0 : i >= list.pop.n ? list.pop.n - 1 : i;
    list.scroll();
}
} // namespace pushlist

// [pushctl] the buttons of a full effect page (fxpage_model_t) for Page::pushControls. The list of buttons is the page's
// own (fxpage_focus_boxes: what the SP-16 draws and its selector walks), so a new effect needs nothing here.
namespace pushctl
{
enum { kSelectFx = 2, kSync = 3, kFreeze = 4, kMaster = 5, kSend = 6, kBox = 10 };   // 1..4, 10 + FXHIT_*: fxpage_focus_boxes' ids
inline void put (Page::PushControl& c, int id, const char* name, bool lit = false)
{
    c = {}; c.id = id; c.lit = lit;
    std::snprintf (c.name, sizeof c.name, "%s", name);
}
inline void box (Page::PushControl& c, int id, const char* name, const char* value)
{
    put (c, id, name); c.list = true;
    std::snprintf (c.value, sizeof c.value, "%s", value != nullptr ? value : "");
}
// slots 1..: the page's settings, 6 + 7: MASTER | SEND or 7: FREEZE, 8: always SELECT FX
inline bool fromFx (const fxpage_model_t& m, Page::PushControl (&c)[Page::kPushControls])
{
    int b[8][5];
    const int n = fxpage_focus_boxes (&m, b, 8);
    int k = 0;
    const bool eq = m.ctl == FXCTL_EQ, mmf = m.ctl == FXCTL_MMF, comp = m.ctl == FXCTL_COMP;
    for (int i = 0; i < n; ++i)
    {
        const int id = b[i][4];
        if (id == 1) continue;                                             // back = Push's Device button
        if (id == kSelectFx) { put (c[7], id, "SELECT FX"); c[7].list = true; continue; }
        if (id == kFreeze) { put (c[6], id, "FREEZE"); continue; }
        if (k >= (m.bus ? 5 : 6)) continue;                                // (never: at most SYNC + 4; pushown checks every effect)
        auto& o = c[k++];
        switch (id < kBox ? id : id - kBox + 100)
        {
            case kSync: put (o, id, comp ? "LOOK AHEAD" : "SYNC", m.sync_on != 0); break;   // [stockgaps] COMPRESSOR on a bus
            case 100 + FXHIT_BOX1:
                if (m.ctl == FXCTL_DUCK)
                {
                    char t[16] = "NONE"; if (m.src_track > 0) std::snprintf (t, sizeof t, "TRACK %d", m.src_track & 31);
                    box (o, id, "SOURCE", t);
                }
                else box (o, id, eq ? "BAND 1" : mmf ? "TYPE" : "FILTER", m.box1_text);
                break;
            case 100 + FXHIT_BOX2: box (o, id, eq ? "BAND 2" : "TEXTURE", m.box2_text); break;
            case 100 + FXHIT_A: put (o, id, mmf ? "12 dB/OCT" : comp ? "PEAK" : "PRE", m.sel_a != 0); break;
            case 100 + FXHIT_B: put (o, id, mmf ? "24 dB/OCT" : comp ? "RMS" : "POST", m.sel_b != 0); break;
            case 100 + FXHIT_C: put (o, id, "SOFT KNEE", m.sel_c != 0); break;
            default:
                if (const int l = id - kBox - FXHIT_L0; l >= 0 && l < m.n_list) box (o, id, m.list[l].caption, m.list[l].value);
                else --k;
        }
    }
    if (m.bus) { put (c[5], kMaster, "MASTER", m.bus_master != 0); put (c[6], kSend, "SEND", m.bus_master == 0); }
    return true;
}
} // namespace pushctl
