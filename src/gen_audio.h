/*
 * frank-genesis — the game's sound to frank-sdk's audio ring.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define GEN_AUDIO_RATE 44100

/* the board's own output (the settings then: gen_audio_switch) */
void gen_audio_init(void);
/* One emulated frame's chip output (mono, about 888 samples each at the
 * chips' 53.3 kHz; either may be NULL): mixed, compressed past 12000 as
 * murmgenesis does (in place: into ym, or sn), made into the frames the
 * output plays in a video frame (735 at 44.1 kHz, a few more or fewer as the
 * ring runs low or full) */
void gen_audio_frame(int16_t *ym, int n_ym, int16_t *sn, int n_sn);
/* n mono samples at 44.1 kHz as they are (the menus' sounds) */
void gen_audio_push(const int16_t *s, int n);
/* a frame of silence, faded from the last sample (a paused game) */
void gen_audio_silence(void);
/* 0 (silent) .. 16 (full) */
void gen_audio_set_volume(int v);
const char *gen_audio_name(void);
/* At run time: a frank_audio_out_t; false when the board has none of it */
bool gen_audio_switch(int kind);
/* counters, for the stat command */
void gen_audio_report(void);
/* After the input poll: DEL held at power-on puts the sound setting back to
 * Board, saved (the picture DVI from then on) */
void gen_audio_dvi_check(void);
