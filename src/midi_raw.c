/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [ember16-612] MIDI on Linux 6.12 without the ALSA sequencer (the 6.12 kernel has CONFIG_SND_SEQUENCER off; seen on
 * the unit 2026-12-17: no /proc/asound/seq). The SP-16's own DIN port is the serial-generic card "SerialMIDI0"
 * (/proc/asound/cards: "SerialMIDI - SerialMIDI-0 / Serial MIDI device at serial0"), opened as the ALSA rawmidi device
 * hw:SerialMIDI0,0 by its card id (card numbers change between boots). Raw MIDI also skips the sequencer's queue: a
 * byte read here is a byte from the UART.
 *
 * Same API as the sequencer path (src/midi_in.c + src/midi_out.c, used on stock): midi_in_* reads and parses the DIN
 * byte stream (src/midiparse.h) into midi_in_event_t, with client = PLAT_MIDI_CLIENT_DIN (a fixed id standing for
 * the DIN port, so midi_kind_of says "DIN"); midi_out_send(0, ...) writes the bytes to DIN OUT. Port 1 (USB OUT) has
 * no device on 6.12 yet (USB-B gadget: stage B6), and USB host MIDI devices are not opened yet either.
 * [usbaudio] USB-B: the configfs gadget's f_midi card (id "gmidi", juce/app/UsbAudio.h) is opened as raw MIDI too: its
 * input parses into events with client = PLAT_MIDI_CLIENT_USB (midi_kind_of "USB"), midi_out_send(1, ...) writes to
 * it. The gadget is rebuilt when USB AUDIO OUT changes (its card goes and comes back): a dead handle is closed and
 * the card opened again within ~2 s (midi_in_read / midi_out_rescan).
 * DIN hardware THRU: plat_midi_set_through (the MIDI_PASS gpio line, plat_midi_mainline.h); midi_out_close sets it
 * back to 0 (THRU off) and releases it.
 * Compiled on every backend; empty unless PLAT_MIDI_RAWMIDI (src/plat/plat_midi.h). */
#include "plat/plat_midi.h"
#if PLAT_MIDI_RAWMIDI
#include <alsa/asoundlib.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "midi_in.h"
#include "midiparse.h"

static snd_rawmidi_t *g_in, *g_out;
static midiparse_t g_parse;
static unsigned char g_buf[256];
static int g_bufn, g_bufi;
static double g_buft;
/* [usbaudio] the USB-B gadget's raw MIDI (may come and go) */
static snd_rawmidi_t *g_uin, *g_uout;
static midiparse_t g_uparse;
static unsigned char g_ubuf[256];
static int g_ubufn, g_ubufi;
static double g_ubuft, g_uin_retry, g_uout_retry;
static void usb_in_try(double now)
{
    if (g_uin || now < g_uin_retry) return;
    g_uin_retry = now + 2.0;
    if (access(PLAT_MIDI_USB_READY_PATH, F_OK) != 0) return;
    if (snd_rawmidi_open(&g_uin, NULL, PLAT_MIDI_USB_RAWMIDI, SND_RAWMIDI_NONBLOCK) < 0) { g_uin = NULL; return; }
    midiparse_init(&g_uparse);
    g_ubufn = g_ubufi = 0;
    fprintf(stderr, "[sp16-mod] app: MIDI in: USB = raw MIDI %s (USB-B gadget)\n", PLAT_MIDI_USB_RAWMIDI);
}
static void usb_in_drop(void)
{
    if (g_uin) snd_rawmidi_close(g_uin);
    g_uin = NULL; g_ubufn = g_ubufi = 0;
    fprintf(stderr, "[sp16-mod] app: MIDI in: USB gadget gone\n");
}
static pthread_mutex_t g_outm = PTHREAD_MUTEX_INITIALIZER;

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

int midi_in_port_changes(void) { return 0; }             /* the DIN port never comes or goes */

int midi_in_open(void)
{
    int e;
    if (g_in) return 0;
    if ((e = snd_rawmidi_open(&g_in, NULL, PLAT_MIDI_DIN_RAWMIDI, SND_RAWMIDI_NONBLOCK)) < 0) {
        fprintf(stderr, "[sp16-mod] app: MIDI in: %s: %s\n", PLAT_MIDI_DIN_RAWMIDI, snd_strerror(e));
        g_in = NULL;
        return -1;
    }
    midiparse_init(&g_parse);
    g_bufn = g_bufi = 0;
    fprintf(stderr, "[sp16-mod] app: MIDI in: DIN = raw MIDI %s (no sequencer on this kernel)\n", PLAT_MIDI_DIN_RAWMIDI);
    return 0;
}

int midi_in_read(midi_in_event_t *out, int timeout_ms)
{
    if (!g_in) return -1;
    for (;;) {
        while (g_bufi < g_bufn)
            if (midiparse_byte(&g_parse, g_buf[g_bufi++], out)) {
                out->t = g_buft; out->client = PLAT_MIDI_CLIENT_DIN; out->port = 0;
                return 1;
            }
        while (g_ubufi < g_ubufn)                                   /* [usbaudio] USB-B */
            if (midiparse_byte(&g_uparse, g_ubuf[g_ubufi++], out)) {
                out->t = g_ubuft; out->client = PLAT_MIDI_CLIENT_USB; out->port = 0;
                return 1;
            }
        {
            struct pollfd pfd[8];
            int n, nu = 0, i;
            ssize_t r;
            const double now = now_sec();
            if (timeout_ms > 2000) timeout_ms = 2000;              /* [usbaudio] the gadget may appear: look again */
            usb_in_try(now);
            n = snd_rawmidi_poll_descriptors(g_in, pfd, 4);
            if (n <= 0) return 0;
            if (g_uin) { nu = snd_rawmidi_poll_descriptors(g_uin, pfd + n, 4); if (nu < 0) nu = 0; }
            if (poll(pfd, (nfds_t)(n + nu), timeout_ms) <= 0) return 0;
            for (i = 0; i < n; ++i) if (pfd[i].revents) break;
            if (i < n) {
                r = snd_rawmidi_read(g_in, g_buf, sizeof g_buf);
                if (r > 0) { g_bufn = (int)r; g_bufi = 0; g_buft = now_sec(); }
            }
            if (g_uin && nu > 0) {
                int any = 0, bad = 0;
                for (i = n; i < n + nu; ++i) { if (pfd[i].revents & (POLLERR | POLLHUP | POLLNVAL)) bad = 1; if (pfd[i].revents) any = 1; }
                if (any) {
                    r = snd_rawmidi_read(g_uin, g_ubuf, sizeof g_ubuf);
                    if (r > 0) { g_ubufn = (int)r; g_ubufi = 0; g_ubuft = now_sec(); }
                    else if (r != -EAGAIN || bad) usb_in_drop();   /* the gadget was rebuilt: open it again later */
                }
            }
            if (g_bufi >= g_bufn && g_ubufi >= g_ubufn) return 0;  /* -EAGAIN or an error: the caller polls again */
            timeout_ms = 0;
        }
    }
}

const char *midi_kind_of(int client, const char *n)
{
    (void)n;
    return client == PLAT_MIDI_CLIENT_DIN ? "DIN" : client == PLAT_MIDI_CLIENT_USB ? "USB" : "APP";
}
const char *midi_in_source_name(int client) { return midi_kind_of(client, ""); }
int midi_in_device_names(char (*out)[48], int max) { (void)out; (void)max; return 0; }   /* no USB host MIDI yet */

void midi_in_close(void)
{
    if (g_in) snd_rawmidi_close(g_in);
    g_in = NULL;
    if (g_uin) snd_rawmidi_close(g_uin);
    g_uin = NULL;
}

int midi_out_open(void)
{
    int e;
    if (g_out) return 0;
    if ((e = snd_rawmidi_open(NULL, &g_out, PLAT_MIDI_DIN_RAWMIDI, 0)) < 0) {
        fprintf(stderr, "[sp16-mod] app: MIDI out: %s: %s\n", PLAT_MIDI_DIN_RAWMIDI, snd_strerror(e));
        g_out = NULL;
        return -1;
    }
    fprintf(stderr, "[sp16-mod] app: MIDI out: DIN OUT -> raw MIDI %s\n", PLAT_MIDI_DIN_RAWMIDI);
    return 0;
}

/* bit 0 = DIN, bit 1 = USB-B ([usbaudio] the gadget's f_midi; opened when it appears, dropped when a write fails) */
int midi_out_rescan(void)
{
    const double now = now_sec();
    pthread_mutex_lock(&g_outm);
    if (!g_uout && now >= g_uout_retry && access(PLAT_MIDI_USB_READY_PATH, F_OK) == 0) {
        g_uout_retry = now + 2.0;
        if (snd_rawmidi_open(NULL, &g_uout, PLAT_MIDI_USB_RAWMIDI, SND_RAWMIDI_NONBLOCK) < 0) g_uout = NULL;
        else fprintf(stderr, "[sp16-mod] app: MIDI out: USB OUT -> raw MIDI %s (USB-B gadget)\n", PLAT_MIDI_USB_RAWMIDI);
    }
    pthread_mutex_unlock(&g_outm);
    return (g_out ? 1 : 0) | (g_uout ? 2 : 0);
}

int midi_out_send(int port, const unsigned char *b, int n)
{
    ssize_t r;
    if (n < 1 || port < 0 || port > 1) return -1;
    if (b[0] == 0xF0 && (n < 3 || b[n - 1] != 0xF7)) return -1;
    pthread_mutex_lock(&g_outm);                         /* one message at a time: bytes of two never interleave */
    if (port == 0) r = g_out ? snd_rawmidi_write(g_out, b, (size_t)n) : -1;
    else {                                               /* [usbaudio] USB-B: never blocks (no computer reading = dropped) */
        r = g_uout ? snd_rawmidi_write(g_uout, b, (size_t)n) : -1;
        if (g_uout && r < 0 && r != -EAGAIN) { snd_rawmidi_close(g_uout); g_uout = NULL; g_uout_retry = now_sec() + 2.0; }
    }
    pthread_mutex_unlock(&g_outm);
    return r == n ? 0 : -1;
}

int midi_out_set_through(int on) { return plat_midi_set_through(on); }

void midi_out_close(void)
{
    if (g_out) { snd_rawmidi_drain(g_out); snd_rawmidi_close(g_out); }
    g_out = NULL;
    if (g_uout) snd_rawmidi_close(g_uout);               /* [usbaudio] */
    g_uout = NULL;
    plat_midi_through_release();                         /* [hwpins] MIDI_PASS <- 0 (stock boot level), released */
}

#ifdef SP16_TEST_FAKE_CDJ
int midi_test_send_clock(double bpm, double secs) { (void)bpm; (void)secs; return -1; }
int midi_test_send_notes(void) { return -1; }
int midi_test_monitor(double secs, int *counts) { (void)secs; (void)counts; return -1; }
#endif
#endif
