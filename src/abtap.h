/* SPDX-License-Identifier: AGPL-3.0-only */
/* Copyright (C) 2026 the EMBER16 authors */
/* [abcapture] A/B capture: record the exact digital audio an app sends to the SP-16's outputs, to compare our app with
 * the stock one objectively (tools/ab_compare.py on a Mac). One core, three users:
 *   - our app (src/audio.c feeds it the bytes it hands to snd_pcm_writei / gets from snd_pcm_readi),
 *   - libsp16tap.so (tools/sp16tap/sp16tap_preload.c), LD_PRELOADed into the official app by the freesp16 boot menu
 *     (exe=official, preload=), wraps snd_pcm_open / hw_params / writei / writen / readi / readn / close,
 *   - the Mac test (tools/abtap_test.c).
 * Off until a flag file sp16_capture (or sp16_capture.txt) is on the stick: then ARMED, a take starts at the first
 * MAIN sample above the threshold (with a short pre-roll), runs `seconds` (default 30, max 120), is written to
 * <stick>/sp16capture/<who>_<NN>/ (main.wav = int32 PCM: the exact 32-bit DAC word, phones / send / return / input
 * .wav = float32, info.json), and re-arms after 2 s of silence for the next take (at most `takes`, default 4).
 * The audio thread only does an atomic load (idle) or a decode + copy into a preallocated SPSC ring (armed /
 * recording). A low-priority writer thread (SCHED_OTHER) polls the flag, owns every file, drains the rings; a full
 * ring drops the period and counts it (the writer inserts the same number of zero frames, so timing stays aligned).
 * Known asymmetry: our app's silence primes / re-primes after an xrun (src/audio.c, auxfill) are not fed; the stock side
 * sees every write. Digital only: the analog filter, the volume pot and the phones amp are not in these files. */
#ifndef SP16_ABTAP_H
#define SP16_ABTAP_H

enum { ABT_MAIN, ABT_PHONES, ABT_SEND, ABT_RETURN, ABT_INPUT, ABT_N };

/* the stream id for an ALSA device name + direction (capture = 1), -1 = not one we record */
int abtap_id(const char *name, int capture);
/* start the writer thread once (idempotent; never on the audio thread). who = "stock" / "ours" */
void abtap_init(const char *who);
/* the stream's negotiated format (ALSA ids: 2 S16_LE, 6 S24_LE, 10 S32_LE, 14 FLOAT_LE), channels, access
 * (3 = interleaved, 4 = non-interleaved), rate. Not on the audio thread. */
void abtap_config(int id, int fmt, int channels, int access, unsigned rate, const char *device);
/* the audio thread: frames really written / read (call with the return value of the ALSA call; <= 0 is ignored) */
void abtap_feed(int id, const void *buf, long frames);
void abtap_feed_n(int id, void *const *bufs, long frames);
/* an ALSA error return on this stream (counted for info.json) */
void abtap_io_error(int id);
/* finish a running take (exit / standby): closes the files. Safe to call any time. */
void abtap_stop(void);
/* test / diagnostics: 0 idle, 1 armed, 2 recording, 3 finishing, 4 waiting for silence, 5 done (no takes left) */
int abtap_state(void);
int abtap_takes_done(void);
/* the decode of one MAIN frame (32-byte TDM frame: slot 12 = L high word, 13 = L low, 14 = R high, 15 = R low) */
void abtap_decode_main(const unsigned char *frame, int *l, int *r);

#endif
