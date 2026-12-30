/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* MIDI input and output (ALSA sequencer). See midi_in.c / midi_out.c. */
#ifndef MIDI_IN_H
#define MIDI_IN_H
enum { MIDI_EV_OTHER = 0, MIDI_EV_CLOCK, MIDI_EV_START, MIDI_EV_CONTINUE, MIDI_EV_STOP, MIDI_EV_SONGPOS,
       MIDI_EV_CHANNEL,                                /* [midi] CHANNEL: a channel message, bytes in raw[] */
       MIDI_EV_SYSEX };                                /* [mididetect] a whole SysEx message F0 .. F7 in sx[] (sxlen) */
typedef struct {
    int type;          /* MIDI_EV_* */
    int client, port;  /* sender */
    int value;         /* SONGPOS: position in 16th notes */
    double t;          /* monotonic seconds when read */
    unsigned char raw[3]; int len;                     /* [midi] CHANNEL / realtime: the MIDI bytes */
    unsigned char sx[64]; int sxlen;                   /* [mididetect] SYSEX (longer messages are cut, sxlen = 64) */
} midi_in_event_t;
int midi_in_open(void);                                 /* 0 ok, -1 no sequencer */
int midi_in_read(midi_in_event_t *out, int timeout_ms); /* 1 event, 0 timeout, -1 not open */
const char *midi_in_source_name(int client);            /* "DIN", "USB" or "APP" */
int midi_in_device_names(char (*out)[48], int max);    /* [mididetect] USB MIDI devices on the host port, by name */
int midi_in_port_changes(void);                         /* [opt A4] count of announce port/client start/exit events */
void midi_in_close(void);
#ifdef SP16_TEST_FAKE_CDJ
int midi_test_send_clock(double bpm, double secs);      /* test builds only */
int midi_test_send_notes(void);                         /* [midi] test builds: notes into our input */
int midi_test_monitor(double secs, int *counts);        /* [midi] test builds: log what our OUT ports send */
#endif

/* [midi] MIDI out: one client "sp16-app-out" with ports "DIN OUT" (0) and "USB OUT" (1), each subscribed to the
 * matching hardware port. Sending is direct (immediate); timing is done by the caller's sender thread. */
int midi_out_open(void);                                /* 0 ok, -1 no sequencer */
int midi_out_rescan(void);                              /* connect to DIN / USB ports that appeared; returns mask */
int midi_out_send(int port, const unsigned char *b, int n);
int midi_out_set_through(int on);                       /* /proc/midi_through (stock THRU (MIDI IN)); 0 ok */
void midi_out_close(void);
const char *midi_kind_of(int client, const char *name); /* "DIN" / "USB" / "APP" for a sequencer client */
#endif
