/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* MIDI input through the ALSA sequencer, the way stock does it (stock's own input ports are sequencer ports; on the
 * unit the DIN MIDI port is client 28 and the USB-B (gadget) port client 24 - names logged at start to confirm).
 * We create one input port, connect every readable hardware/app port to it, and follow ports that appear later
 * (USB plugged in) through the system announce port. Real-time messages are returned with a monotonic timestamp
 * taken when we read them. */
#include "plat/plat_midi.h"                /* [ember16-612] PLAT_MIDI_RAWMIDI: 6.12 uses src/midi_raw.c */
#if !PLAT_MIDI_RAWMIDI
#include <alsa/asoundlib.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include "midi_in.h"
#include "plat/plat_midi.h"                /* [plat] the DIN / USB-B seq client numbers */

static snd_seq_t *g_seq;
static int g_port = -1, g_self = -1;
static char g_names[256][48];                  /* client number -> name, for classifying DIN / USB */
static volatile unsigned char g_conn[256];     /* [mididetect] 1 = an input port of this client is connected now */
static volatile int g_port_changes;            /* [opt A4] announce events seen (port / client start / exit) */

int midi_in_port_changes(void) { return __atomic_load_n(&g_port_changes, __ATOMIC_RELAXED); }

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void remember(int client)
{
    snd_seq_client_info_t *ci;
    if (client < 0 || client > 255) return;
    snd_seq_client_info_alloca(&ci);
    if (snd_seq_get_any_client_info(g_seq, client, ci) == 0)
        snprintf(g_names[client], sizeof g_names[0], "%s", snd_seq_client_info_get_name(ci));
}

static void connect_port(int client, int port, unsigned caps, unsigned type)
{
    if (client == 0 || client == g_self) return;                       /* system, ourselves */
    if (!(caps & SND_SEQ_PORT_CAP_READ) || !(caps & SND_SEQ_PORT_CAP_SUBS_READ)) return;
    if (!(type & (SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_HARDWARE | SND_SEQ_PORT_TYPE_APPLICATION))) return;
    remember(client);
    if (strstr(g_names[client], "Midi Through")) return;
    if (!strncmp(g_names[client], "sp16-app", 8)) return;               /* [midi] our own out client: no loop back */
    g_conn[client] = 1;                                                 /* [mididetect] */
    if (snd_seq_connect_from(g_seq, g_port, client, port) == 0)
        fprintf(stderr, "[sp16-mod] app: MIDI in: connected %d:%d \"%s\" (%s)\n", client, port, g_names[client],
                midi_in_source_name(client));
}

int midi_in_open(void)
{
    snd_seq_client_info_t *ci;
    snd_seq_port_info_t *pi;
    if (snd_seq_open(&g_seq, "default", SND_SEQ_OPEN_INPUT, 0) < 0) { g_seq = NULL; return -1; }
    snd_seq_set_client_name(g_seq, "sp16-app");
    g_self = snd_seq_client_id(g_seq);
    g_port = snd_seq_create_simple_port(g_seq, "MIDI IN", SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
                                        SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (g_port < 0) { snd_seq_close(g_seq); g_seq = NULL; return -1; }
    snd_seq_connect_from(g_seq, g_port, SND_SEQ_CLIENT_SYSTEM, SND_SEQ_PORT_SYSTEM_ANNOUNCE);   /* new ports */
    snd_seq_client_info_alloca(&ci);
    snd_seq_port_info_alloca(&pi);
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(g_seq, ci) >= 0) {
        const int c = snd_seq_client_info_get_client(ci);
        snd_seq_port_info_set_client(pi, c);
        snd_seq_port_info_set_port(pi, -1);
        while (snd_seq_query_next_port(g_seq, pi) >= 0)
            connect_port(c, snd_seq_port_info_get_port(pi), snd_seq_port_info_get_capability(pi), snd_seq_port_info_get_type(pi));
    }
    return 0;
}

/* [mididetect] connected MIDI devices other than the SP-16's own DIN / USB-gadget ports (USB MIDI devices on the host
 * port, e.g. a controller): their names, as the device reports them. UI thread; the names are only ever overwritten
 * by the same name, so a racy read is harmless. */
int midi_in_device_names(char (*out)[48], int max)
{
    int n = 0;
    for (int c = 16; c < 128 && n < max; c++) {
        if (!g_conn[c] || c == g_self) continue;
        if (strcmp(midi_kind_of(c, g_names[c]), "DIN") != 0 || c == PLAT_MIDI_CLIENT_DIN || strstr(g_names[c], "din")) continue;
        snprintf(out[n++], 48, "%s", g_names[c]);
    }
    return n;
}

const char *midi_in_source_name(int client)
{
    return midi_kind_of(client, client >= 0 && client < 256 ? g_names[client] : "");
}

/* [midi] DIN / USB / APP by client name, then by the numbering seen on the unit with stock (UNVERIFIED names) */
const char *midi_kind_of(int client, const char *n)
{
    if (!n) n = "";
    if (strstr(n, "f_midi") || strstr(n, "g_midi") || strstr(n, "Gadget") || strstr(n, "gadget") || strstr(n, "USB")) return "USB";
#ifdef SP16_TEST_FAKE_CDJ
    if (client >= 128) return "DIN";           /* test builds: our internal test clock counts as DIN */
#endif
    if (client == PLAT_MIDI_CLIENT_USB) return "USB";  /* unit numbering seen with stock (to confirm by name on the unit) */
    if (client == PLAT_MIDI_CLIENT_DIN) return "DIN";
    return client >= 16 && client < 128 ? "DIN" : "APP";               /* other sound-card ports: DIN */
}

int midi_in_read(midi_in_event_t *out, int timeout_ms)
{
    snd_seq_event_t *ev;
    if (!g_seq) return -1;
    if (snd_seq_event_input_pending(g_seq, 1) == 0) {
        struct pollfd pfd[4];
        const int n = snd_seq_poll_descriptors(g_seq, pfd, 4, POLLIN);
        if (poll(pfd, (nfds_t)n, timeout_ms) <= 0) return 0;
    }
    if (snd_seq_event_input(g_seq, &ev) < 0 || !ev) return 0;
    memset(out, 0, sizeof *out);
    out->t = now_sec();
    out->client = ev->source.client;
    out->port = ev->source.port;
    switch (ev->type) {
    case SND_SEQ_EVENT_CLOCK: out->type = MIDI_EV_CLOCK; out->raw[0] = 0xF8; out->len = 1; break;
    case SND_SEQ_EVENT_START: out->type = MIDI_EV_START; out->raw[0] = 0xFA; out->len = 1; break;
    case SND_SEQ_EVENT_CONTINUE: out->type = MIDI_EV_CONTINUE; out->raw[0] = 0xFB; out->len = 1; break;
    case SND_SEQ_EVENT_STOP: out->type = MIDI_EV_STOP; out->raw[0] = 0xFC; out->len = 1; break;
    case SND_SEQ_EVENT_SONGPOS: out->type = MIDI_EV_SONGPOS; out->value = ev->data.control.value;
        out->raw[0] = 0xF2; out->raw[1] = out->value & 0x7F; out->raw[2] = (out->value >> 7) & 0x7F; out->len = 3; break;
    /* [midi] channel messages, as MIDI bytes */
    case SND_SEQ_EVENT_NOTEON: case SND_SEQ_EVENT_NOTEOFF: case SND_SEQ_EVENT_KEYPRESS:
        out->type = MIDI_EV_CHANNEL; out->len = 3;
        out->raw[0] = (ev->type == SND_SEQ_EVENT_NOTEON ? 0x90 : ev->type == SND_SEQ_EVENT_NOTEOFF ? 0x80 : 0xA0) | (ev->data.note.channel & 15);
        out->raw[1] = ev->data.note.note & 0x7F; out->raw[2] = ev->data.note.velocity & 0x7F; break;
    case SND_SEQ_EVENT_CONTROLLER:
        out->type = MIDI_EV_CHANNEL; out->len = 3; out->raw[0] = 0xB0 | (ev->data.control.channel & 15);
        out->raw[1] = ev->data.control.param & 0x7F; out->raw[2] = ev->data.control.value & 0x7F; break;
    case SND_SEQ_EVENT_PITCHBEND: {
        const int v = ev->data.control.value + 8192;
        out->type = MIDI_EV_CHANNEL; out->len = 3; out->raw[0] = 0xE0 | (ev->data.control.channel & 15);
        out->raw[1] = v & 0x7F; out->raw[2] = (v >> 7) & 0x7F; break;
    }
    case SND_SEQ_EVENT_PGMCHANGE: case SND_SEQ_EVENT_CHANPRESS:
        out->type = MIDI_EV_CHANNEL; out->len = 2;
        out->raw[0] = (ev->type == SND_SEQ_EVENT_PGMCHANGE ? 0xC0 : 0xD0) | (ev->data.control.channel & 15);
        out->raw[1] = ev->data.control.value & 0x7F; break;
    case SND_SEQ_EVENT_SYSEX: {                                        /* [mididetect] ALSA may split a long one */
        static unsigned char acc[64]; static int accn = 0, accClient = -1;
        const unsigned char *p = (const unsigned char *)ev->data.ext.ptr;
        const int len = (int)ev->data.ext.len;
        out->type = MIDI_EV_OTHER;
        for (int i = 0; i < len; i++) {
            if (p[i] == 0xF0 || accClient != ev->source.client) { accn = 0; accClient = ev->source.client; }
            if (accn < (int)sizeof acc) acc[accn++] = p[i];
            if (p[i] == 0xF7) {
                memcpy(out->sx, acc, (size_t)accn); out->sxlen = accn; out->type = MIDI_EV_SYSEX;
                accn = 0; accClient = -1;
            }
        }
        break;
    }
    case SND_SEQ_EVENT_PORT_EXIT: case SND_SEQ_EVENT_CLIENT_START: case SND_SEQ_EVENT_CLIENT_EXIT:
        if (ev->type == SND_SEQ_EVENT_CLIENT_EXIT && ev->data.addr.client < 256) g_conn[ev->data.addr.client] = 0;   /* [mididetect] */
        __atomic_add_fetch(&g_port_changes, 1, __ATOMIC_RELAXED);      /* [opt A4] the out side re-checks */
        out->type = MIDI_EV_OTHER; break;
    case SND_SEQ_EVENT_PORT_START: {                                   /* a port appeared: connect it */
        __atomic_add_fetch(&g_port_changes, 1, __ATOMIC_RELAXED);      /* [opt A4] */
        snd_seq_port_info_t *pi;
        snd_seq_port_info_alloca(&pi);
        if (snd_seq_get_any_port_info(g_seq, ev->data.addr.client, ev->data.addr.port, pi) == 0)
            connect_port(ev->data.addr.client, ev->data.addr.port, snd_seq_port_info_get_capability(pi), snd_seq_port_info_get_type(pi));
        out->type = MIDI_EV_OTHER; break;
    }
    default: out->type = MIDI_EV_OTHER; break;
    }
    return 1;
}

void midi_in_close(void)
{
    if (g_seq) snd_seq_close(g_seq);
    g_seq = NULL; g_port = -1;
}

#ifdef SP16_TEST_FAKE_CDJ
/* TEST BUILDS ONLY: send MIDI clock into our own input port from a second sequencer client (the emulator has no
 * MIDI ports). START, then clocks at bpm for secs, then STOP. */
int midi_test_send_clock(double bpm, double secs)
{
    snd_seq_t *s;
    snd_seq_event_t ev;
    int p, i, n;
    double t0, next;
    if (!g_seq || snd_seq_open(&s, "default", SND_SEQ_OPEN_OUTPUT, 0) < 0) return -1;
    snd_seq_set_client_name(s, "sp16-test-clock");
    p = snd_seq_create_simple_port(s, "out", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ, SND_SEQ_PORT_TYPE_MIDI_GENERIC);
    snd_seq_connect_to(s, p, g_self, g_port);
    n = (int)(secs * bpm / 60.0 * 24.0);
    t0 = now_sec();
    for (i = -1; i <= n; i++) {
        snd_seq_ev_clear(&ev);
        snd_seq_ev_set_source(&ev, p);
        snd_seq_ev_set_subs(&ev);
        snd_seq_ev_set_direct(&ev);
        ev.type = i < 0 ? SND_SEQ_EVENT_START : i == n ? SND_SEQ_EVENT_STOP : SND_SEQ_EVENT_CLOCK;
        snd_seq_event_output_direct(s, &ev);
        next = t0 + (i + 2) * 60.0 / (bpm * 24.0);
        while (now_sec() < next) { struct timespec ts = {0, 200000}; nanosleep(&ts, NULL); }
    }
    snd_seq_close(s);
    return 0;
}

/* [midi] TEST BUILDS ONLY: a few notes into our own input (notes 0..3 = tracks 1..4 on any channel), one every 300 ms */
int midi_test_send_notes(void)
{
    snd_seq_t *s;
    snd_seq_event_t ev;
    int p, i;
    if (!g_seq || snd_seq_open(&s, "default", SND_SEQ_OPEN_OUTPUT, 0) < 0) return -1;
    snd_seq_set_client_name(s, "sp16-test-notes");
    p = snd_seq_create_simple_port(s, "out", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ, SND_SEQ_PORT_TYPE_MIDI_GENERIC);
    snd_seq_connect_to(s, p, g_self, g_port);
    for (i = 0; i < 8; i++) {
        snd_seq_ev_clear(&ev);
        snd_seq_ev_set_source(&ev, p);
        snd_seq_ev_set_subs(&ev);
        snd_seq_ev_set_direct(&ev);
        if (i % 2 == 0) snd_seq_ev_set_noteon(&ev, 0, i / 2, 100);
        else snd_seq_ev_set_noteoff(&ev, 0, i / 2, 0);
        snd_seq_event_output_direct(s, &ev);
        { struct timespec ts = {0, 150000000}; nanosleep(&ts, NULL); }
    }
    snd_seq_close(s);
    return 0;
}

/* [midi] TEST BUILDS ONLY: subscribe to our "sp16-app-out" ports for secs and log what arrives: per port the counts
 * (counts[0..3] = DIN clocks, DIN other, USB clocks, USB other) and DIN clock interval mean / sd / worst. */
int midi_test_monitor(double secs, int *counts)
{
    snd_seq_t *s;
    snd_seq_client_info_t *ci;
    int p, outc = -1, n = 0;
    double t0, last = -1, sum = 0, sq = 0, worst = 0;
    if (snd_seq_open(&s, "default", SND_SEQ_OPEN_INPUT, 0) < 0) return -1;
    snd_seq_set_client_name(s, "sp16-test-mon");
    p = snd_seq_create_simple_port(s, "in", SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE, SND_SEQ_PORT_TYPE_MIDI_GENERIC);
    snd_seq_client_info_alloca(&ci);
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(s, ci) >= 0)
        if (!strcmp(snd_seq_client_info_get_name(ci), "sp16-app-out")) outc = snd_seq_client_info_get_client(ci);
    if (outc < 0) { snd_seq_close(s); return -1; }
    snd_seq_connect_from(s, p, outc, 0);
    snd_seq_connect_from(s, p, outc, 1);
    counts[0] = counts[1] = counts[2] = counts[3] = 0;
    t0 = now_sec();
    while (now_sec() - t0 < secs) {
        snd_seq_event_t *ev;
        struct pollfd pfd[4];
        const int k = snd_seq_poll_descriptors(s, pfd, 4, POLLIN);
        if (snd_seq_event_input_pending(s, 1) == 0 && poll(pfd, (nfds_t)k, 100) <= 0) continue;
        if (snd_seq_event_input(s, &ev) < 0 || !ev) continue;
        {
            const int port = ev->source.port, clk = ev->type == SND_SEQ_EVENT_CLOCK;
            const double t = now_sec();
            counts[(port == 1 ? 2 : 0) + (clk ? 0 : 1)]++;
            if (port == 0 && clk) {
                if (last > 0) { const double d = t - last; sum += d; sq += d * d; n++; }
                last = t;
            } else if (!clk && n < 1000000)
                fprintf(stderr, "[sp16-mod] app: TEST monitor: %s type %d ch %d data %d %d\n", port == 1 ? "USB" : "DIN",
                        ev->type, ev->data.note.channel + 1, ev->data.note.note, ev->data.note.velocity);
        }
    }
    if (n > 1) {
        const double mean = sum / n, sd = sqrt(sq / n - mean * mean);
        (void)worst;
        fprintf(stderr, "[sp16-mod] app: TEST monitor: DIN clocks %d, interval mean %.3f ms (%.2f BPM), sd %.3f ms\n",
                counts[0], mean * 1000, 60.0 / (mean * 24.0), sd * 1000);
    }
    fprintf(stderr, "[sp16-mod] app: TEST monitor: DIN clocks %d other %d, USB clocks %d other %d\n", counts[0], counts[1], counts[2], counts[3]);
    snd_seq_close(s);
    return 0;
}
#endif
#endif /* !PLAT_MIDI_RAWMIDI */
