// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [unitfix] The engine's hooks into src/audio.c's per-block profile (stage split, playing flag, per-track costs,
// NaN counter). The app links audio.c, whose definitions win; Mac tests that compile Engine.h without audio.c get
// these weak no-ops (same pattern as thread_role in src/threads.h).
#pragma once
extern "C" {
void audio_stage (int stage);
void audio_set_playing (int on);
int audio_profile_tracks (void);
void audio_track_cost (int track, double voice_s, double fx_s);
void audio_count_nan (int n);
int audio_loop_live (void);                                  // [unitfix3] analog filter return live (watchdog)
void audio_dsf_peaks (float out[4]);                         // [dsfprobe] MAIN / PHONES / send / return peaks (diagnostic)
double audio_block_t0 (void);                                // [blockclock] this render's start (CLOCK_MONOTONIC s), -1 = none
double audio_block_lead (void);                              // [buffer128] this render's place in the ALSA period minus its start (s; 0 = the first piece)
int audio_period_left (int n);                               // [buffer128] frames of the period left after this render (0 = its last piece)
__attribute__((weak)) double audio_block_lead (void) { return 0.0; }
__attribute__((weak)) int audio_period_left (int) { return 0; }
__attribute__((weak)) void audio_stage (int) {}
__attribute__((weak)) void audio_set_playing (int) {}
__attribute__((weak)) int audio_profile_tracks (void) { return 0; }
__attribute__((weak)) void audio_track_cost (int, double, double) {}
__attribute__((weak)) void audio_count_nan (int) {}
__attribute__((weak)) double audio_block_t0 (void) { return -1.0; }
#ifdef SP16_TEST_LOOP_LIVE                                   // [dsfprobe] Mac tests: the return "live" on demand
int sp16_test_loop_live = 0;
__attribute__((weak)) int audio_loop_live (void) { return sp16_test_loop_live; }
#else
__attribute__((weak)) int audio_loop_live (void) { return 0; }
#endif
__attribute__((weak)) void audio_dsf_peaks (float out[4]) { out[0] = out[1] = out[2] = out[3] = 0.0f; }
}
