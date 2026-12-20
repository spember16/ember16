/* [midi] MIDI output through the ALSA sequencer: client "sp16-app-out", port 0 "DIN OUT" and port 1 "USB OUT".
 * Each port is subscribed to the hardware port of its kind (DIN = snd-din-midi, client 28 on the unit; USB = the
 * gadget f_midi, client 24 - kinds by name as in midi_in.c, UNVERIFIED names). Events are sent direct (not queued):
 * the app's sender thread already waits until each event's time. Stock's MIDI OUT MODE (DIN) THRU (MIDI IN) is the
 */
#include <alsa/asoundlib.h>
#include <stdio.h>
#include <string.h>
#include "midi_in.h"

static snd_seq_t *g_out;
static int g_ports[2] = { -1, -1 };
static int g_dest[2][2] = { { -1, -1 }, { -1, -1 } };   /* port kind -> connected client:port */

int midi_out_open(void)
{
#ifdef SP16_UNIT_DJS1000
    fprintf(stderr, "[djs] MIDI out: off in the DJS test build (nothing is sent on DIN or USB)\n");   /* [djs-test] */
    return -1;
#endif
    if (snd_seq_open(&g_out, "default", SND_SEQ_OPEN_OUTPUT, 0) < 0) { g_out = NULL; return -1; }
    snd_seq_set_client_name(g_out, "sp16-app-out");
    g_ports[0] = snd_seq_create_simple_port(g_out, "DIN OUT", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ,
                                            SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    g_ports[1] = snd_seq_create_simple_port(g_out, "USB OUT", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ,
                                            SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (g_ports[0] < 0 || g_ports[1] < 0) { snd_seq_close(g_out); g_out = NULL; return -1; }
    midi_out_rescan();
    return 0;
}

/* Subscribe each port to the first writable hardware port of its kind (a USB cable plugged in later appears here). */
int midi_out_rescan(void)
{
    snd_seq_client_info_t *ci;
    snd_seq_port_info_t *pi;
    int mask = 0, k;
    if (!g_out) return 0;
    for (k = 0; k < 2; k++)                               /* still there? */
        if (g_dest[k][0] >= 0) {
            snd_seq_port_info_alloca(&pi);
            if (snd_seq_get_any_port_info(g_out, g_dest[k][0], g_dest[k][1], pi) < 0) g_dest[k][0] = g_dest[k][1] = -1;
            else mask |= 1 << k;
        }
    if (mask == 3) return mask;
    snd_seq_client_info_alloca(&ci);
    snd_seq_port_info_alloca(&pi);
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(g_out, ci) >= 0) {
        const int c = snd_seq_client_info_get_client(ci);
        const char *name = snd_seq_client_info_get_name(ci);
        const char *kind;
        if (c == 0 || c == snd_seq_client_id(g_out) || strstr(name, "Midi Through") || !strncmp(name, "sp16-", 5)) continue;
        if (c >= 128) continue;                                       /* applications: not an output jack */
        kind = midi_kind_of(c, name);
        k = !strcmp(kind, "USB") ? 1 : !strcmp(kind, "DIN") ? 0 : -1;
        if (k < 0 || g_dest[k][0] >= 0) continue;
        snd_seq_port_info_set_client(pi, c);
        snd_seq_port_info_set_port(pi, -1);
        while (snd_seq_query_next_port(g_out, pi) >= 0) {
            const unsigned caps = snd_seq_port_info_get_capability(pi);
            const int p = snd_seq_port_info_get_port(pi);
            if (!(caps & SND_SEQ_PORT_CAP_WRITE) || !(caps & SND_SEQ_PORT_CAP_SUBS_WRITE)) continue;
            if (snd_seq_connect_to(g_out, g_ports[k], c, p) == 0) {
                g_dest[k][0] = c; g_dest[k][1] = p; mask |= 1 << k;
                fprintf(stderr, "[sp16-mod] app: MIDI out: %s OUT -> %d:%d \"%s\"\n", k ? "USB" : "DIN", c, p, name);
                break;
            }
        }
    }
    return mask;
}

int midi_out_send(int port, const unsigned char *b, int n)
{
    snd_seq_event_t ev;
    if (!g_out || port < 0 || port > 1 || n < 1) return -1;
    snd_seq_ev_clear(&ev);
    snd_seq_ev_set_source(&ev, g_ports[port]);
    snd_seq_ev_set_subs(&ev);
    snd_seq_ev_set_direct(&ev);
    switch (b[0] & 0xF0) {
    case 0x80: if (n < 3) return -1; snd_seq_ev_set_noteoff(&ev, b[0] & 15, b[1], b[2]); break;
    case 0x90: if (n < 3) return -1; snd_seq_ev_set_noteon(&ev, b[0] & 15, b[1], b[2]); break;
    case 0xA0: if (n < 3) return -1; snd_seq_ev_set_keypress(&ev, b[0] & 15, b[1], b[2]); break;
    case 0xB0: if (n < 3) return -1; snd_seq_ev_set_controller(&ev, b[0] & 15, b[1], b[2]); break;
    case 0xC0: if (n < 2) return -1; snd_seq_ev_set_pgmchange(&ev, b[0] & 15, b[1]); break;
    case 0xD0: if (n < 2) return -1; snd_seq_ev_set_chanpress(&ev, b[0] & 15, b[1]); break;
    case 0xE0: if (n < 3) return -1; snd_seq_ev_set_pitchbend(&ev, b[0] & 15, (b[1] | (b[2] << 7)) - 8192); break;
    default:
        switch (b[0]) {
        case 0xF8: ev.type = SND_SEQ_EVENT_CLOCK; break;
        case 0xFA: ev.type = SND_SEQ_EVENT_START; break;
        case 0xFB: ev.type = SND_SEQ_EVENT_CONTINUE; break;
        case 0xFC: ev.type = SND_SEQ_EVENT_STOP; break;
        case 0xF2: if (n < 3) return -1; ev.type = SND_SEQ_EVENT_SONGPOS; ev.data.control.value = b[1] | (b[2] << 7); break;
        case 0xF0: if (n < 3 || b[n - 1] != 0xF7) return -1; snd_seq_ev_set_sysex(&ev, (unsigned)n, (void *)b); break;   /* [mididetect] */
        default: return -1;
        }
    }
    return snd_seq_event_output_direct(g_out, &ev) < 0 ? -1 : 0;
}

int midi_out_set_through(int on)
{
#ifdef SP16_UNIT_DJS1000
    (void)on;                                       /* [djs-test] the DJS DIN THRU switch is left as the unit set it */
    return -1;
#endif
    FILE *f = fopen("/proc/midi_through", "w");
    if (!f) return -1;
    fprintf(f, "%d\n", on ? 1 : 0);
    return fclose(f) == 0 ? 0 : -1;
}

void midi_out_close(void)
{
    if (g_out) snd_seq_close(g_out);
    g_out = NULL;
    g_ports[0] = g_ports[1] = -1;
    g_dest[0][0] = g_dest[0][1] = g_dest[1][0] = g_dest[1][1] = -1;
}
