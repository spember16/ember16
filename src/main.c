/* sp16-app slice 1: take over the panel, draw the stock HOME page from the unit's skin, play a test tone.
 *   pads        select that track (tile highlight + pad lamp in the track colour)
 *   step keys   light while held (white)
 *   PLAY        test tone on/off (PLAY lamp, play icon)     knob 1 = tone level, knob 2 = tone pitch
 *   touch       a tile selects its track
 * Every input is logged to stderr ("[sp16-mod] app: ..."), which the emulator keeps in console.txt. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>
#include "sp16.h"
#include "home.h"

#define SKIN_DIR "/root/gui/Resource/skin16"
#define PAD_HIT_A 169            /* pressure word needed for a hit (1.60 profile) */
#define PAD_CONTACT 60           /* contact word needed for a hit */
#define LAMP_PLAY 7

static volatile int g_quit;
static void on_signal(int s) { (void)s; g_quit = 1; }
static double now(void) { struct timeval tv; gettimeofday(&tv, NULL); return tv.tv_sec + tv.tv_usec / 1e6; }

static void pad_lamps(const home_model_t *m)
{
    int i;
    for (i = 0; i < 16; i++) {
        uint32_t c = m->track[i].color;
        int r = (int)(c >> 16 & 255) * 74 / 255, g = (int)(c >> 8 & 255) * 74 / 255, b = (int)(c & 255) * 74 / 255;
        if (i != m->selected) { r /= 6; g /= 6; b /= 6; }   /* dim for the others, full for the selected */
        panel_set_rgb(16 + i, r, g, b);
    }
}

static void select_track(home_model_t *m, int t, int *dirty)
{
    if (t == m->selected) return;
    m->selected = t;
    *dirty = 1;
    pad_lamps(m);
    fprintf(stderr, "[sp16-mod] app: track %d selected\n", t + 1);
}

int main(void)
{
    canvas_t *c;
    home_model_t m;
    panel_state_t ps, prev;
    int have_panel, have_audio, dirty = 1, i, tone = 0, pad_down[16];
    float level = 0.1f, freq = 440.0f;
    double t_stat = now();

    signal(SIGTERM, on_signal); signal(SIGINT, on_signal); signal(SIGHUP, on_signal);
    fprintf(stderr, "[sp16-mod] app: slice 1 starting\n");
    if (skin_init(SKIN_DIR)) fprintf(stderr, "[sp16-mod] app: skin colour list missing\n");
    c = canvas_new(SCREEN_W, SCREEN_H);
    home_model_default(&m);
    if (display_open()) fprintf(stderr, "[sp16-mod] app: running without a display\n");
    have_panel = panel_open() == 0;
    have_audio = audio_open() == 0;
    memset(&prev, 0, sizeof prev);
    memset(pad_down, 0, sizeof pad_down);
    if (have_panel) pad_lamps(&m);

    while (!g_quit) {
        fd_set rf;
        struct timeval tv = {0, 5000};
        int fd = display_fd(), x, y, act;
        FD_ZERO(&rf);
        if (fd >= 0) FD_SET(fd, &rf);
        select(fd + 1, &rf, NULL, NULL, &tv);

        /* ---- touch ---- */
        while (display_poll_touch(&x, &y, &act)) {
            if (act == -1) { canvas_damage(c, 0, 0, SCREEN_W, SCREEN_H); continue; }
            if (act != 1) continue;
            fprintf(stderr, "[sp16-mod] app: touch %d,%d\n", x, y);
            for (i = 0; i < 16; i++) {                      /* tiles 4 x 4, track 1 bottom left */
                int tx = 18 + (i % 4) * 176, ty = 318 - (i / 4) * 70;
                if (x >= tx && x < tx + 170 && y >= ty && y < ty + 64) select_track(&m, i, &dirty);
            }
        }

        /* ---- panel ---- */
        if (have_panel) {
            panel_take(&ps);
            for (i = 0; i < PANEL_BUTTONS; i++) {
                const char *n = panel_button_name(i);
                if (ps.buttons[i] == prev.buttons[i] || n[0] == '?') continue;
                fprintf(stderr, "[sp16-mod] app: button %s %s\n", n, ps.buttons[i] ? "down" : "up");
                if (!strncmp(n, "step", 4)) {
                    int s = atoi(n + 4) - 1;
                    panel_set_rgb(s, ps.buttons[i] ? 74 : 0, ps.buttons[i] ? 74 : 0, ps.buttons[i] ? 74 : 0);
                } else if (!strcmp(n, "play") && ps.buttons[i]) {
                    tone = !tone;
                    m.playing = tone;
                    panel_set_mono(LAMP_PLAY, tone);
                    dirty = 1;
                    fprintf(stderr, "[sp16-mod] app: tone %s\n", tone ? "on" : "off");
                }
            }
            for (i = 0; i < 16; i++) {
                int hit = ps.pad_contact[i] >= PAD_CONTACT && ps.pad_pressure[i] >= PAD_HIT_A;
                if (hit && !pad_down[i]) {
                    fprintf(stderr, "[sp16-mod] app: pad %d hit (pressure %d)\n", i + 1, ps.pad_pressure[i]);
                    select_track(&m, i, &dirty);
                }
                pad_down[i] = hit;
            }
            if (ps.enc_delta[0]) {
                level += ps.enc_delta[0] * 0.01f;
                if (level < 0) level = 0;
                if (level > 0.5f) level = 0.5f;
                fprintf(stderr, "[sp16-mod] app: knob1 %+d -> level %.2f\n", ps.enc_delta[0], level);
            }
            if (ps.enc_delta[1]) {
                freq *= 1.0f + ps.enc_delta[1] * 0.02f;
                if (freq < 40) freq = 40;
                if (freq > 4000) freq = 4000;
                fprintf(stderr, "[sp16-mod] app: knob2 %+d -> %.0f Hz\n", ps.enc_delta[1], freq);
            }
            for (i = 2; i < 7; i++)
                if (ps.enc_delta[i]) fprintf(stderr, "[sp16-mod] app: encoder %d %+d\n", i + 1, ps.enc_delta[i]);
            prev = ps;
        }
        if (have_audio) audio_set_tone(tone, freq, level);

        if (dirty) { home_draw(c, &m); dirty = 0; }
        display_present(c);

        if (now() - t_stat >= 10.0) {
            t_stat = now();
            fprintf(stderr, "[sp16-mod] app: alive: panel frames %d, audio blocks %ld, xruns %ld\n",
                    have_panel ? ps.ok : 0, have_audio ? audio_blocks() : 0L, have_audio ? audio_xruns() : 0L);
        }
    }
    fprintf(stderr, "[sp16-mod] app: stopping\n");
    if (have_audio) audio_close();
    if (have_panel) panel_close();
    display_close();
    return 0;
}
