/* Ember16 boot: our own launcher's menu program (docs/BOOT_SPEC.md, user 2026-12-08: "make our own bootloader",
 * "hold MODE at power-on for the menu, otherwise start Ember16 at once", stick and internal). Written from the
 * behaviour spec only; no code from any other launcher. Our own code.
 *
 *   ember16boot menu    --folder DIR [--embedded DIR] [--conf FILE] [--choice FILE] [--message TEXT] [--keep-stock]
 *                       [--always-menu]
 *       Shows the Ember16 boot screen at once (overlay plane fb1), stops the stock application with SIGKILL only
 *       (never SIGTERM: stock's handler can reformat a partition), opens the front panel and watches MODE for
 *       E16_MODE_MS. MODE held -> the app menu; not held -> the default app at once. Writes the choice (shell
 *       variables, E16_*) to --choice and "<id>@<source>" to DIR/bootmenu.last. Exit codes: 0 a choice was written,
 *       1 no choice (give the unit back to stock), 6 the session folder went away.
 *   ember16boot resolve --folder DIR [--embedded DIR] [--choice FILE] SPEC     SPEC = <id>[@<source>] | default
 *   ember16boot list    --folder DIR [--embedded DIR]
 *   ember16boot version
 *
 * Mac / tests (E16_HOST build): --render OUT.ppm draws the screen it would show; --keys "down,down,push" plays
 * input; --mode-held pretends MODE is held. */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "../src/sp16.h"
#ifndef E16_HOST
#include "../src/gpufb.h"
#endif
#include "wordmark.h"

#define E16_VERSION "0.1.1"
#define E16_MODE_RUN 5                   /* samples in a row (10 ms apart) MODE must read held */
#define E16_MODE_MS 500                 /* user 2026-12-08: hold MODE until the boot screen shows; checked this long */
#define E16_MAX_APPS 32
#define STOCK_EXE "/root/pdj/EP085_Main_R"
#define STOCK_COMM "EP085_Main_R"

/* ---------- colours (Ember16 brand, stock list look) ---------- */
#define C_BG     0xff15171bu
#define C_ROW    0xff1c1f24u
#define C_CURSOR 0xffe6e8ecu
#define C_TEXT   0xffcbd0dbu
#define C_DIM    0xff8b9099u
#define C_EMBER  0xffe8622cu
#define C_PAD    0xff24262au
#define C_PADLIT 0xff4b2e21u

typedef struct {
    char id[48], name[64], desc[96], source[16];   /* source: stick | embedded | official */
    char dir[384], exe[448], args[128], data[64], run_from[8], env[512], conf[96], prefix[64], preload[448];
    int official, hidden;
    long size, mtime;
} app_t;

static app_t g_apps[E16_MAX_APPS];
static int g_napps;
static char g_folder[384], g_embedded[384], g_conf[384], g_choice[384], g_message[160];
static char g_default[64];
static int g_show_official = 1;

static void logf_(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void logf_(const char *fmt, ...)
{
    va_list ap;
    struct timeval tv;
    gettimeofday(&tv, NULL);
    fprintf(stderr, "[ember16boot %ld.%03ld] ", (long)tv.tv_sec, (long)(tv.tv_usec / 1000));
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
}

/* ---------- small ini reader: key=value, '#' comments, CR stripped; keys lower-case letters/digits/_ ---------- */
typedef void (*ini_fn)(void *ctx, const char *k, const char *v);
static int ini_read(const char *path, ini_fn fn, void *ctx)
{
    FILE *f = fopen(path, "r");
    char line[640];
    if (!f) return -1;
    while (fgets(line, sizeof line, f)) {
        char *e = strchr(line, '='), *p, *k = line, *v;
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        while (*k == ' ' || *k == '\t') k++;
        if (!*k || *k == '#' || !e) continue;
        *e = 0; v = e + 1;
        for (p = e - 1; p >= k && (*p == ' ' || *p == '\t'); p--) *p = 0;
        for (p = k; *p; p++) if (!(islower((unsigned char)*p) || isdigit((unsigned char)*p) || *p == '_')) break;
        if (*p) continue;                                 /* not a valid key: ignored, as the spec's 5.5 */
        while (*v == ' ' || *v == '\t') v++;
        fn(ctx, k, v);
    }
    fclose(f);
    return 0;
}
static void conf_kv(void *ctx, const char *k, const char *v)
{
    (void)ctx;
    if (!strcmp(k, "default")) snprintf(g_default, sizeof g_default, "%s", v);
    else if (!strcmp(k, "show_official") || !strcmp(k, "show_stock")) g_show_official = atoi(v) != 0;
}
static void app_kv(void *ctx, const char *k, const char *v)
{
    app_t *a = ctx;
    if (!strcmp(k, "name")) snprintf(a->name, sizeof a->name, "%s", v);
    else if (!strcmp(k, "description")) snprintf(a->desc, sizeof a->desc, "%s", v);
    else if (!strcmp(k, "args")) snprintf(a->args, sizeof a->args, "%s", v);
    else if (!strcmp(k, "data")) snprintf(a->data, sizeof a->data, "%s", v);
    else if (!strcmp(k, "run_from")) snprintf(a->run_from, sizeof a->run_from, "%s", !strcmp(v, "stick") ? "stick" : "ram");
    else if (!strcmp(k, "conf")) snprintf(a->conf, sizeof a->conf, "%s", v);
    else if (!strcmp(k, "prefix")) snprintf(a->prefix, sizeof a->prefix, "%s", v);
    else if (!strcmp(k, "hidden")) a->hidden = atoi(v) != 0;
    else if (!strcmp(k, "preload") && *v && !strchr(v, '/')) snprintf(a->preload, sizeof a->preload, "%s/%s", a->dir, v);   /* a library in the app folder */
    else if (!strcmp(k, "exe")) {
        if (!strcmp(v, "official")) a->official = 1;
        else if (!strchr(v, '/')) snprintf(a->exe, sizeof a->exe, "%s/%s", a->dir, v);
    } else if (!strcmp(k, "env")) {                        /* repeatable: one per line in E16_ENV */
        const size_t n = strlen(a->env);
        if (n + strlen(v) + 2 < sizeof a->env) { if (n) strcat(a->env, "\n"); strcat(a->env, v); }
    }
}

/* ---------- discovery ---------- */
static int is_elf_arm(const char *path, long *size, long *mtime)
{
    unsigned char h[20];
    struct stat st;
    FILE *f;
    int ok;
    if (stat(path, &st) || !S_ISREG(st.st_mode)) return 0;
    if (!(f = fopen(path, "rb"))) return 0;
    ok = fread(h, 1, sizeof h, f) == sizeof h && h[0] == 0x7f && h[1] == 'E' && h[2] == 'L' && h[3] == 'F'
         && h[4] == 1 && h[5] == 1 && h[18] == 40;          /* 32-bit, little-endian, EM_ARM */
    fclose(f);
    if (size) *size = (long)st.st_size;
    if (mtime) *mtime = (long)st.st_mtime;
    return ok;
}
static void upper_prefix(app_t *a)
{
    char *p;
    if (a->prefix[0]) return;
    snprintf(a->prefix, sizeof a->prefix, "%s_", a->id);
    for (p = a->prefix; *p; p++) *p = (char)toupper((unsigned char)*p);
}
static void scan_folder(const char *apps, const char *source)
{
    DIR *d = opendir(apps);
    struct dirent *e;
    if (!d) return;
    while ((e = readdir(d)) != NULL && g_napps < E16_MAX_APPS) {
        app_t *a = &g_apps[g_napps];
        char ini[512];
        struct stat st;
        if (e->d_name[0] == '.') continue;
        memset(a, 0, sizeof *a);
        snprintf(a->dir, sizeof a->dir, "%s/%s", apps, e->d_name);
        if (stat(a->dir, &st) || !S_ISDIR(st.st_mode)) continue;   /* folder apps only (v1) */
        snprintf(a->id, sizeof a->id, "%s", e->d_name);
        snprintf(a->name, sizeof a->name, "%s", e->d_name);
        snprintf(a->source, sizeof a->source, "%s", source);
        snprintf(a->exe, sizeof a->exe, "%s/%s", a->dir, a->id);
        snprintf(a->run_from, sizeof a->run_from, "ram");
        snprintf(ini, sizeof ini, "%s/app.ini", a->dir);
        ini_read(ini, app_kv, a);
        if (!a->data[0]) snprintf(a->data, sizeof a->data, "%s-data", a->id);
        if (!a->conf[0]) snprintf(a->conf, sizeof a->conf, "%s.conf", a->id);
        upper_prefix(a);
        if (a->official) {                                   /* exe=official: stock, with the app's preload / env */
            snprintf(a->exe, sizeof a->exe, "%s", STOCK_EXE);
            if (!is_elf_arm(a->exe, &a->size, &a->mtime)) { logf_("skip %s: no stock application", a->id); continue; }
        } else if (!is_elf_arm(a->exe, &a->size, &a->mtime)) { logf_("skip %s: no ARM program at %s", a->id, a->exe); continue; }
        if (a->hidden) continue;
        g_napps++;
    }
    closedir(d);
}
static int cmp_app(const void *x, const void *y) { return strcmp(((const app_t *)x)->name, ((const app_t *)y)->name); }
static void discover(void)
{
    char p[512];
    g_napps = 0;
    if (g_show_official && is_elf_arm(STOCK_EXE, NULL, NULL)) {   /* the official software, first */
        app_t *a = &g_apps[g_napps++];
        memset(a, 0, sizeof *a);
        snprintf(a->id, sizeof a->id, "official");
        snprintf(a->name, sizeof a->name, "PIONEER DJ OFFICIAL");
        snprintf(a->desc, sizeof a->desc, "The unit's own software");
        snprintf(a->source, sizeof a->source, "official");
        snprintf(a->exe, sizeof a->exe, "%s", STOCK_EXE);
        snprintf(a->dir, sizeof a->dir, "/root/pdj");
        snprintf(a->data, sizeof a->data, "none");
        snprintf(a->run_from, sizeof a->run_from, "stick");
        a->official = 1;
    }
    {
        const int first = g_napps;
        snprintf(p, sizeof p, "%s/apps", g_folder);
        scan_folder(p, "stick");
        if (g_embedded[0]) scan_folder(g_embedded, "embedded");
        qsort(g_apps + first, (size_t)(g_napps - first), sizeof g_apps[0], cmp_app);   /* apps by name */
        {   /* the default app first among the apps (Ember16 on top, the tools after it) */
            int d = -1, k;
            for (k = first; k < g_napps; k++) if (g_default[0] && !strncmp(g_apps[k].id, g_default, strcspn(g_default, "@"))
                                                  && strlen(g_apps[k].id) == strcspn(g_default, "@")) { d = k; break; }
            if (d > first) { app_t t = g_apps[d]; memmove(&g_apps[first + 1], &g_apps[first], sizeof(app_t) * (size_t)(d - first)); g_apps[first] = t; }
        }
    }
}
/* spec: <id>[@<source>] | default; returns the index or -1 */
static int resolve(const char *spec)
{
    char id[64], src[16] = "";
    const char *at;
    int i;
    if (!spec || !*spec || !strcmp(spec, "none")) return -1;
    if (!strcmp(spec, "default")) return g_default[0] ? resolve(g_default) : -1;
    at = strchr(spec, '@');
    snprintf(id, sizeof id, "%.*s", at ? (int)(at - spec) : (int)strlen(spec), spec);
    if (at) snprintf(src, sizeof src, "%s", at + 1);
    for (i = 0; i < g_napps; i++)
        if (!strcmp(g_apps[i].id, id) && (!src[0] || !strcmp(g_apps[i].source, src))) return i;
    return -1;
}

/* ---------- the choice ---------- */
static void shq(FILE *f, const char *k, const char *v)      /* KEY='value' with ' escaped */
{
    fprintf(f, "%s='", k);
    for (; *v; v++) { if (*v == '\'') fputs("'\\''", f); else fputc(*v, f); }
    fputs("'\n", f);
}
static int write_choice(int i)
{
    const app_t *a = &g_apps[i];
    char tmp[420], sz[32], mt[32];
    FILE *f;
    if (g_choice[0]) {
        snprintf(tmp, sizeof tmp, "%s.tmp", g_choice);
        if (!(f = fopen(tmp, "w"))) { logf_("cannot write %s: %s", tmp, strerror(errno)); return -1; }
        shq(f, "E16_KIND", a->official && !strcmp(a->source, "official") ? "official" : "app");
        shq(f, "E16_ID", a->id); shq(f, "E16_NAME", a->name); shq(f, "E16_SOURCE", a->source);
        shq(f, "E16_EXE", a->exe); shq(f, "E16_DIR", a->dir); shq(f, "E16_ARGS", a->args);
        shq(f, "E16_DATA", a->data); shq(f, "E16_CONF", a->conf); shq(f, "E16_PREFIX", a->prefix);
        shq(f, "E16_RUN_FROM", a->run_from); shq(f, "E16_ENV", a->env); shq(f, "E16_PRELOAD", a->preload);
        shq(f, "E16_OFFICIAL_EXE", a->official ? "1" : "0");
        snprintf(sz, sizeof sz, "%ld", a->size); snprintf(mt, sizeof mt, "%ld", a->mtime);
        shq(f, "E16_SIZE", sz); shq(f, "E16_MTIME", mt);
        fclose(f);
        if (rename(tmp, g_choice)) { logf_("cannot place %s", g_choice); return -1; }
    }
    if (g_folder[0]) {
        char last[420];
        snprintf(last, sizeof last, "%s/bootmenu.last", g_folder);
        if ((f = fopen(last, "w"))) { fprintf(f, "%s@%s\n", a->id, a->source); fclose(f); }
    }
    logf_("choice: %s@%s (%s)", a->id, a->source, a->exe);
    return 0;
}

/* ---------- stock: SIGKILL only (the user's rule; spec 3.1) ---------- */
static int stock_pids(int *pids, int max)
{
    DIR *d = opendir("/proc");
    struct dirent *e;
    int n = 0;
    if (!d) return 0;
    while ((e = readdir(d)) != NULL && n < max) {
        char path[64], comm[64] = "", st[256] = "";
        FILE *f;
        const int pid = atoi(e->d_name);
        if (pid <= 1) continue;
        snprintf(path, sizeof path, "/proc/%d/comm", pid);
        if (!(f = fopen(path, "r"))) continue;
        if (fgets(comm, sizeof comm, f)) comm[strcspn(comm, "\n")] = 0;
        fclose(f);
        if (strcmp(comm, STOCK_COMM)) continue;
        snprintf(path, sizeof path, "/proc/%d/stat", pid);
        if ((f = fopen(path, "r"))) {
            if (fgets(st, sizeof st, f)) { const char *p = strrchr(st, ')'); if (p && p[1] == ' ' && p[2] == 'Z') { fclose(f); continue; } }
            fclose(f);
        }
        pids[n++] = pid;
    }
    closedir(d);
    return n;
}
static int stop_stock(void)
{
    int pids[16], n = stock_pids(pids, 16), i, t;
    if (n == 0) return 0;
    for (i = 0; i < n; i++) { logf_("stock: SIGKILL pid %d", pids[i]); kill(pids[i], SIGKILL); }   /* never SIGTERM */
    for (t = 0; t < 200 && stock_pids(pids, 16) > 0; t++) usleep(10000);
    if (stock_pids(pids, 16) > 0) { logf_("stock: still there after 2 s"); return -1; }
    return n;
}

/* ---------- drawing (CPU canvas -> the overlay plane fb1, RGB565) ---------- */
static canvas_t *g_c;
static image_t *g_wm;
static uint16_t *g_fb; static int g_fd = -1, g_stride, g_nbuf = 1;
static int g_have_text;
static int g_wm_w_scaled_v;
static int g_wm_w_scaled(void) { return g_wm_w_scaled_v; }

static void pad_mark(int x, int y, int pad, int gap, int lit_all)
{
    int r, k;
    for (r = 0; r < 4; r++)
        for (k = 0; k < 4; k++) {
            const int hot = r == 0 && k == 3;
            gfx_fill(g_c, x + k * (pad + gap), y + r * (pad + gap), pad, pad, hot ? C_EMBER : lit_all ? C_PADLIT : C_PAD);
        }
}
static void txt(const char *s, int x, int y, int w, int align, int size, uint32_t rgb)
{
    if (g_have_text) text_draw(g_c, s, x, y, w, align, size, rgb & 0xffffffu);
}
static void present(void)
{
#ifndef E16_HOST
    int y, x, b;
    if (!g_fb) return;
    for (b = 0; b < g_nbuf; b++)
        for (y = 0; y < SCREEN_H; y++) {
            const uint32_t *s = g_c->px + y * g_c->w;
            uint16_t *d = g_fb + (size_t)(y + b * SCREEN_H) * (size_t)g_stride;
            for (x = 0; x < SCREEN_W; x++) {
                const uint32_t p = s[x];
                d[x] = (uint16_t)((p >> 8 & 0xf800) | (p >> 5 & 0x07e0) | (p >> 3 & 0x001f));
            }
        }
#endif
}
static void draw_boot(const char *hint)
{
    gfx_fill(g_c, 0, 0, SCREEN_W, SCREEN_H, C_BG);
    pad_mark(352, 92, 18, 6, 1);
    if (g_wm) gfx_blit(g_c, g_wm, 400 - g_wm->w / 2, 210, 100, 0);
    txt("FOR THE TORAIZ SP-16", 0, 312, SCREEN_W, 1, 17, C_DIM);
    if (hint && *hint) txt(hint, 0, 430, SCREEN_W, 1, 14, C_DIM);
}
static void draw_menu(int cur, int top, const char *msg)
{
    const int rows = 6, rh = 52, y0 = 96;
    int i;
    gfx_fill(g_c, 0, 0, SCREEN_W, SCREEN_H, C_BG);
    pad_mark(24, 24, 9, 3, 1);
    if (g_wm) gfx_blit_scaled(g_c, g_wm, 78, 28, g_wm->w * 40 / 66, 40, 100, 0);
    txt("BOOT", 78 + g_wm_w_scaled(), 62, 120, 0, 16, C_DIM);
    for (i = 0; i < rows && top + i < g_napps; i++) {
        const app_t *a = &g_apps[top + i];
        const int y = y0 + i * rh, sel = top + i == cur;
        char tag[48];
        gfx_fill(g_c, 24, y, SCREEN_W - 48, rh - 4, sel ? C_CURSOR : C_ROW);
        if (sel) gfx_fill(g_c, 24, y, 6, rh - 4, C_EMBER);
        txt(a->name, 44, y + 23, 520, 0, 20, sel ? 0xff111111u : C_TEXT);
        txt(a->desc, 44, y + 42, 520, 0, 13, sel ? 0xff444444u : C_DIM);
        snprintf(tag, sizeof tag, "%s%s", !strcmp(a->source, "official") ? "PIONEER" : !strcmp(a->source, "embedded") ? "BUILT IN"
                 : strstr(g_folder, "/media/") ? "USB STICK" : "INTERNAL", resolve(g_default) == top + i ? "  -  DEFAULT" : "");
        txt(tag, 560, y + 30, 196, 2, 13, sel ? 0xff444444u : C_DIM);
    }
    if (top > 0) txt("^", SCREEN_W - 40, y0 - 8, 20, 1, 16, C_DIM);
    if (top + rows < g_napps) txt("v", SCREEN_W - 40, y0 + rows * rh + 8, 20, 1, 16, C_DIM);
    txt(msg && *msg ? msg : "TURN TO MOVE   -   PUSH OR PLAY TO START   -   BACK: PIONEER", 0, 452, SCREEN_W, 1, 14, C_DIM);
}

/* ---------- input ---------- */
enum { IN_NONE, IN_UP, IN_DOWN, IN_GO, IN_BACK, IN_MODE };
static const char *g_keys; /* host tests: comma list */
static int host_key(void)
{
    char k[16];
    int n = 0;
    if (!g_keys || !*g_keys) return -1;
    while (*g_keys && *g_keys != ',' && n < 15) k[n++] = *g_keys++;
    k[n] = 0;
    if (*g_keys == ',') g_keys++;
    return !strcmp(k, "up") ? IN_UP : !strcmp(k, "down") ? IN_DOWN : !strcmp(k, "push") || !strcmp(k, "play") ? IN_GO
         : !strcmp(k, "back") ? IN_BACK : IN_NONE;
}
#ifndef E16_HOST
static int g_btn_mode = -1, g_btn_sel = -1, g_btn_play = -1, g_btn_back = -1;
static uint8_t g_prev[PANEL_BUTTONS];
static void find_buttons(void)
{
    int i;
    for (i = 0; i < PANEL_BUTTONS; i++) {
        const char *n = panel_button_name(i);
        if (!strcmp(n, "mode")) g_btn_mode = i;
        else if (!strcmp(n, "selector")) g_btn_sel = i;
        else if (!strcmp(n, "play")) g_btn_play = i;
        else if (!strcmp(n, "back")) g_btn_back = i;
    }
}
static int panel_input(int *mode_held)
{
    panel_state_t ps;
    int ev = IN_NONE, i;
    panel_take(&ps);
    if (mode_held) *mode_held = g_btn_mode >= 0 && ps.buttons[g_btn_mode];
    if (ps.enc_delta[6] > 0) ev = IN_DOWN; else if (ps.enc_delta[6] < 0) ev = IN_UP;
    for (i = 0; i < PANEL_BUTTONS; i++) {
        if (ps.buttons[i] && !g_prev[i]) {
            if (i == g_btn_sel || i == g_btn_play) ev = IN_GO;
            else if (i == g_btn_back) ev = IN_BACK;
        }
        g_prev[i] = ps.buttons[i];
    }
    return ev;
}
#endif

static long now_ms(void);
#ifndef E16_HOST
/* ---------- the X pointer: hidden over the official software (it draws the X cross otherwise, after we started it
 * outside its own start script). libX11 loaded at run time; the blank cursor is kept after we disconnect. ---------- */
#include <dlfcn.h>
typedef struct { unsigned long pixel; unsigned short red, green, blue; char flags, pad; } e16_xcolor;
static int cursor_off(int seconds)
{
    void *lib = dlopen("libX11.so.6", RTLD_NOW);
    void *(*open_)(const char *); int (*screen_)(void *); unsigned long (*root_)(void *, int);
    unsigned long (*pixmap_)(void *, unsigned long, unsigned, unsigned, unsigned);
    unsigned long (*pcursor_)(void *, unsigned long, unsigned long, e16_xcolor *, e16_xcolor *, unsigned, unsigned);
    int (*define_)(void *, unsigned long, unsigned long); int (*flush_)(void *); int (*close_)(void *); int (*mode_)(void *, int);
    int (*tree_)(void *, unsigned long, unsigned long *, unsigned long *, unsigned long **, unsigned *); int (*free_)(void *);
    void *d; unsigned long root, pix, cur; e16_xcolor black; long t0;
    int n = 0;
    if (!lib) { logf_("cursor: no libX11"); return 1; }
    open_ = dlsym(lib, "XOpenDisplay"); screen_ = dlsym(lib, "XDefaultScreen"); root_ = dlsym(lib, "XRootWindow");
    pixmap_ = dlsym(lib, "XCreatePixmap"); pcursor_ = dlsym(lib, "XCreatePixmapCursor"); define_ = dlsym(lib, "XDefineCursor");
    flush_ = dlsym(lib, "XFlush"); close_ = dlsym(lib, "XCloseDisplay"); mode_ = dlsym(lib, "XSetCloseDownMode");
    tree_ = dlsym(lib, "XQueryTree"); free_ = dlsym(lib, "XFree");
    if (!open_ || !screen_ || !root_ || !pixmap_ || !pcursor_ || !define_ || !flush_ || !close_ || !mode_ || !tree_ || !free_) return 1;
    if (!(d = open_(":0"))) { logf_("cursor: no X display"); return 1; }
    root = root_(d, screen_(d));
    pix = pixmap_(d, root, 1, 1, 1);
    memset(&black, 0, sizeof black);
    cur = pcursor_(d, pix, pix, &black, &black, 0, 0);
    mode_(d, 1);                                       /* RetainPermanent: the blank cursor outlives this client */
    t0 = now_ms();
    do {                                               /* the root + every top-level window (the app's appears later) */
        unsigned long r2, par, *kids = NULL; unsigned nk = 0, i;
        define_(d, root, cur);
        if (tree_(d, root, &r2, &par, &kids, &nk)) { for (i = 0; i < nk; i++) define_(d, kids[i], cur); if (kids) free_(kids); }
        flush_(d); n++;
        if (now_ms() - t0 < seconds * 1000L) usleep(500000);
    } while (now_ms() - t0 < seconds * 1000L);
    close_(d);
    logf_("cursor: hidden (%d passes)", n);
    return 0;
}
#endif
static long now_ms(void) { struct timeval tv; gettimeofday(&tv, NULL); return tv.tv_sec * 1000L + tv.tv_usec / 1000; }

static void render_out(const char *path)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f) return;
    fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
    for (i = 0; i < SCREEN_W * SCREEN_H; i++) { const uint32_t p = g_c->px[i]; const unsigned char b[3] = { p >> 16, p >> 8, p }; fwrite(b, 1, 3, f); }
    fclose(f);
}

/* the interactive part: returns the chosen index, -1 = give back to stock, -2 = the session folder went away */
static int menu_loop(const char *render)
{
    int cur = 0, top = 0, back_armed = 0, d = resolve("default");
    if (d >= 0) cur = d;
    for (;;) {
        int ev;
        struct stat st;
        if (top > cur) top = cur;
        if (cur >= top + 6) top = cur - 5;
        draw_menu(cur, top, back_armed ? "BACK AGAIN: START THE PIONEER SOFTWARE" : g_message);
        present();
#ifdef E16_HOST
        ev = host_key();
        if (ev < 0) { if (render) render_out(render); return cur; }
#else
        (void)render;
        ev = panel_input(NULL);
        if (ev == IN_NONE) { usleep(15000); if (g_folder[0] && stat(g_folder, &st)) return -2; continue; }
#endif
        if (ev == IN_UP && cur > 0) { cur--; back_armed = 0; }
        else if (ev == IN_DOWN && cur < g_napps - 1) { cur++; back_armed = 0; }
        else if (ev == IN_GO) return cur;
        else if (ev == IN_BACK) {                         /* BACK twice: the official software */
            if (back_armed) { const int o = resolve("official@official"); return o >= 0 ? o : -1; }
            back_armed = 1;
        }
    }
}

static void usage(void)
{
    fputs("usage: ember16boot menu|resolve|list|version --folder DIR [--embedded DIR] [--conf FILE] [--choice FILE]\n"
          "       [--message TEXT] [--keep-stock] [--always-menu] [SPEC]\n", stderr);
}

int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "", *spec = NULL, *render = NULL, *font = "/root/gui/pdj/fontdata/decker.ttf";
    int keep_stock = 0, always_menu = 0, fake_mode = 0, i;
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : "";
        if (!strcmp(a, "--folder")) { snprintf(g_folder, sizeof g_folder, "%s", v); i++; }
        else if (!strcmp(a, "--embedded")) { snprintf(g_embedded, sizeof g_embedded, "%s", v); i++; }
        else if (!strcmp(a, "--conf")) { snprintf(g_conf, sizeof g_conf, "%s", v); i++; }
        else if (!strcmp(a, "--choice")) { snprintf(g_choice, sizeof g_choice, "%s", v); i++; }
        else if (!strcmp(a, "--message")) { snprintf(g_message, sizeof g_message, "%s", v); i++; }
        else if (!strcmp(a, "--font")) { font = v; i++; }
        else if (!strcmp(a, "--render")) { render = v; i++; }
        else if (!strcmp(a, "--keys")) { g_keys = v; i++; }
        else if (!strcmp(a, "--mode-held")) fake_mode = 1;
        else if (!strcmp(a, "--keep-stock")) keep_stock = 1;
        else if (!strcmp(a, "--always-menu")) always_menu = 1;
        else if (a[0] != '-') spec = a;
        else { usage(); return 2; }
    }
    if (!strcmp(cmd, "version")) { printf("ember16boot %s\n", E16_VERSION); return 0; }
#ifndef E16_HOST
    if (!strcmp(cmd, "screen-off")) return gpufb_restore_screen(1) == 0 ? 0 : 1;   /* the overlay cleared + off */
    if (!strcmp(cmd, "cursor-off")) return cursor_off(spec ? atoi(spec) : 0);        /* SPEC = seconds to keep at it */
#endif
    if (!g_folder[0]) { usage(); return 2; }
    if (!g_conf[0]) snprintf(g_conf, sizeof g_conf, "%s/bootmenu.conf", g_folder);
    ini_read(g_conf, conf_kv, NULL);
    discover();
    if (!strcmp(cmd, "list")) {
        for (i = 0; i < g_napps; i++) printf("%s@%s\t%s\t%s\n", g_apps[i].id, g_apps[i].source, g_apps[i].name, g_apps[i].exe);
        return 0;
    }
    if (!strcmp(cmd, "resolve")) {
        const int k = resolve(spec ? spec : "default");
        if (k < 0) { logf_("resolve %s: nothing", spec ? spec : "default"); return 1; }
        return write_choice(k) ? 1 : 0;
    }
    if (strcmp(cmd, "menu")) { usage(); return 2; }

    /* ---- menu: the boot screen first, then stock away, then MODE ---- */
    g_c = canvas_new(SCREEN_W, SCREEN_H);
    g_have_text = text_init(font) == 0;
    text_set_xscale(100);
    g_wm = png_decode(e16_wordmark_png, sizeof e16_wordmark_png);
    g_wm_w_scaled_v = g_wm ? g_wm->w * 40 / 66 + 10 : 0;
#ifndef E16_HOST
    {
        char err[160] = "";
        g_fd = gpufb_splash_open(&g_fb, &g_stride, &g_nbuf, err, sizeof err);
        if (g_fd < 0) logf_("no screen: %s (the choice still works)", err);
    }
#endif
    draw_boot("");
    present();
    if (!keep_stock) {
        const int n = stop_stock();
        if (n < 0) logf_("stock did not stop");
    }
    {
        int held = fake_mode;
#ifndef E16_HOST
        long t0;
        if (panel_open() != 0) logf_("panel: not opened (MODE cannot be read: the default starts)");
        else {
            find_buttons();
            draw_boot("HOLD MODE FOR THE MENU");
            present();
            /* MODE counts only once the panel sends good frames, and only when it reads held in E16_MODE_RUN samples in a
             * row (unit 2026-12-08: a first reading right after opening the panel said "held") */
            {
                int run = 0, good = 0;
                t0 = now_ms();
                while (now_ms() - t0 < E16_MODE_MS + 300 && !held) {
                    panel_state_t ps;
                    panel_take(&ps);
                    if (ps.ok < 3) { usleep(10000); continue; }          /* not yet 3 frames with a good checksum */
                    if (!good) { good = 1; t0 = now_ms(); }              /* the window starts with real data */
                    run = (g_btn_mode >= 0 && ps.buttons[g_btn_mode]) ? run + 1 : 0;
                    if (run >= E16_MODE_RUN) held = 1;
                    if (now_ms() - t0 >= E16_MODE_MS) break;
                    usleep(10000);
                }
                if (!good) logf_("panel: no good frames in time (MODE not read)");
            }
        }
#endif
        if (!held && !always_menu) {
            const int k = resolve("default");
            if (k >= 0 && g_apps[k].official) {
#ifndef E16_HOST
                gpufb_restore_screen(1);
#endif
            }
            if (k >= 0) {
                logf_("MODE not held: %s at once", g_apps[k].id);
                if (render) render_out(render);
                return write_choice(k) ? 1 : 0;
            }
            logf_("no default app: the menu");
        } else logf_(held ? "MODE held: the menu" : "the menu (--always-menu)");
    }
    {
        const int k = g_napps > 0 ? menu_loop(render) : -1;
        /* the official software draws underneath the overlay: take our picture away before handing over (an app
         * takes the overlay over itself) */
        const int off = k < 0 || g_apps[k].official;
#ifndef E16_HOST
        if (off) gpufb_restore_screen(1);
#endif
        (void)off;
        if (k == -2) return 6;
        if (k < 0) return 1;
        return write_choice(k) ? 1 : 0;
    }
}
