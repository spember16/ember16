// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxapps] One-file apps: extra tools beyond stock (tuner, chopper, utilities ...) listed under UTILITY > SYSTEM > APPS.
// An app = ONE header juce/app/apps/<Name>App.h with a Page subclass and
//     SP16_REGISTER_APP (Name, "NAME", order, [] (AppContext& c) -> Page* { return new NameApp (c); });
// tools/gen_registry.sh writes apps/_All.h (every apps/*App.h not starting with '_'); no PageId, Shell or Utility edit.
// All apps share one page slot (PageId::App, apps/AppHost.h): opening one builds it, leaving destroys it.
// See docs/ADDING_APPS.md and apps/_TemplateApp.h.
#pragma once
#include <cstring>
#include "../Page.h"
#include "../Features.h"   // [package]

namespace apps
{
struct AppDef
{
    const char* name;                         // the UTILITY row text, stock style upper case ("ABOUT")
    int order;                                // row order under APPS (ties: by name)
    Page* (*make) (AppContext&);              // UI thread; the app may allocate here
};

constexpr int kMaxApps = 32;
struct AppList
{
    const AppDef* a[kMaxApps] {};
    int n = 0;
    const char* problem = nullptr;
    const AppDef* const* begin() const { return a; }
    const AppDef* const* end() const { return a + n; }
};
inline AppList& listMutable() { static AppList l; return l; }
inline const AppList& list() { return listMutable(); }

inline bool registerApp (const AppDef& d)
{
    auto& l = listMutable();
    for (int i = 0; i < l.n; ++i) if (! std::strcmp (l.a[i]->name, d.name)) { if (! l.problem) l.problem = "duplicate app name"; return false; }
    if (l.n >= kMaxApps) { if (! l.problem) l.problem = "app list full"; return false; }
    int i = l.n++;
    for (; i > 0; --i)
    {
        const AppDef* p = l.a[i - 1];
        if (p->order < d.order || (p->order == d.order && std::strcmp (p->name, d.name) <= 0)) break;
        l.a[i] = p;
    }
    l.a[i] = &d;
    return true;
}
struct Registrar { explicit Registrar (const AppDef& d) { registerApp (d); } };

// which app the App page shows next (set by the UTILITY row before app.go (PageId::App))
inline int& pending() { static int i = -1; return i; }
// [chop] open an app on a file from another page (BROWSE / FILES "OPEN IN CHOP"): the file and the page to return to
// [package] an app switched off in the package: no UTILITY row, find() does not see it, the host refuses it
inline bool hidden (int i)
{
    const auto& l = list();
    if (i < 0 || i >= l.n) return true;
    if (! std::strcmp (l.a[i]->name, "FILES")) return ! feat::on (feat::Files);
    if (! std::strcmp (l.a[i]->name, "CHOP")) return ! feat::on (feat::Chop);
    return false;
}
inline int find (const char* name) { const auto& l = list(); for (int i = 0; i < l.n; ++i) if (! std::strcmp (l.a[i]->name, name)) return hidden (i) ? -1 : i; return -1; }
inline juce::File& pendingFile() { static juce::File f; return f; }
inline int& returnPage() { static int p = -1; return p; }            // a PageId as int, -1 = UTILITY (the host's BACK)
inline int& returnApp() { static int a = -1; return a; }             // or another app (its index), -1 = none
}

#define SP16_REGISTER_APP(id, name, order, make) \
    inline const ::apps::AppDef sp16AppDef_##id { name, order, make }; \
    inline const ::apps::Registrar sp16AppRegistrar_##id { sp16AppDef_##id }
