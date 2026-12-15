/*
 * frank-genesis — the game's sound to frank-sdk's audio ring.
 *
 * The chips make about 888 samples a frame (53.3 kHz); the output plays 735
 * a video frame (44.1 kHz at 60 Hz). Each frame's samples are stretched to
 * that, plus or minus a few as the ring's fill drifts from two frames' worth:
 * the video clock and the sound clock never quite agree, and a slow frame
 * must not leave the output dry.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "gen_audio.h"

#include <stdio.h>

#include "app/settings.h"
#include "frank/audio.h"
#include "frank/video.h"

#define FRAME_OUT 735                /* 44100 / 60 */
#define MAX_IN 1280                  /* main.c's buffers */
#define LIMIT 12000                  /* murmgenesis's soft limit: 2:1 above this */

static int out = -1;
static uint32_t pushed, dropped, late;
static int peak;
static int16_t last;                 /* the last sample sent: silence fades from it */

void gen_audio_init(void) {
    out = frank_audio_init(FRANK_AUDIO_AUTO, GEN_AUDIO_RATE);   /* the board's own; the settings then */
    printf("audio: %s\n", out < 0 ? "none" : frank_audio_name());
}

/* DEL held at power-on (frank-sdk: plain DVI this boot, the sound moved off
 * HDMI): the defaults back and saved - the sound on the board's own output,
 * so the next boots start in DVI too (frank-blood's settings_dvi_check), and
 * the clocks 504 / 126 / 126 MHz from the next start */
void gen_audio_dvi_check(void) {
    static bool done;
    if (done || !frank_video_dvi_forced()) return;
    done = true;
    g_set.audio_out = AOUT_AUTO;
    settings_default_clocks();
    settings_save();
    printf("DEL at power-on: DVI, the sound on the board's output, the clocks 504 / 126 / 126 MHz: saved\n");
}

static void send(const uint32_t *buf, int n) {
    unsigned w = frank_audio_write(buf, (unsigned)n);   /* a full ring drops the rest */
    pushed += w;
    dropped += (unsigned)n - w;
}

static inline int16_t limit(int32_t v) {
    if (v > LIMIT) v = LIMIT + (v - LIMIT) / 2;
    else if (v < -LIMIT) v = -LIMIT + (v + LIMIT) / 2;
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

void gen_audio_frame(int16_t *ym, int n_ym, int16_t *sn, int n_sn) {
    if (out < 0) return;
    int16_t *mix = ym ? ym : sn;   /* mixed in place */
    if (!ym) n_ym = 0;
    if (!sn) n_sn = 0;
    int n = n_ym > n_sn ? n_ym : n_sn;
    if (n > MAX_IN) n = MAX_IN;
    if (n <= 0) {
        gen_audio_silence();
        return;
    }
    for (int i = 0; i < n; i++) {
        int32_t v = (i < n_ym ? ym[i] : 0) + (i < n_sn ? sn[i] : 0);
        mix[i] = limit(v);
        const int a = v < 0 ? -v : v;
        if (a > peak) peak = a;
    }
    /* how many to make: a frame's worth, steered towards two frames queued
     * (less on an output with a smaller ring: HDMI's holds 1024). The
     * ring's size is the most it was ever found free. */
    static int cap;
    const int f = (int)frank_audio_free();
    if (f > cap) cap = f;
    const int target = 2 * FRAME_OUT < cap * 3 / 4 ? 2 * FRAME_OUT : cap * 3 / 4;
    const int queued = cap - f;
    int m = FRAME_OUT + (target - queued) / 64;
    if (m < FRAME_OUT - 12) m = FRAME_OUT - 12;
    if (m > FRAME_OUT + 12) m = FRAME_OUT + 12;
    if (queued < FRAME_OUT / 2) late++;
    /* linear interpolation over the frame's samples, 16.16 */
    uint32_t buf[128];
    const uint32_t step = ((uint32_t)(n - 1) << 16) / (uint32_t)(m > 1 ? m - 1 : 1);
    uint32_t pos = 0;
    int k = 0;
    for (int i = 0; i < m; i++, pos += step) {
        const int j = (int)(pos >> 16), fr = (int)(pos & 0xFFFF);
        const int a = mix[j], b = j + 1 < n ? mix[j + 1] : a;
        const int16_t s = (int16_t)(a + (((b - a) * fr) >> 16));
        buf[k++] = (uint16_t)s | (uint32_t)(uint16_t)s << 16;
        if (k == 128) send(buf, k), k = 0;
    }
    if (k) send(buf, k);
    last = mix[n - 1];
}

void gen_audio_silence(void) {
    if (out < 0) return;
    uint32_t buf[128];
    int k = 0;
    for (int i = 0; i < FRAME_OUT; i++) {
        last = (int16_t)(last * 250 / 256);
        buf[k++] = (uint16_t)last | (uint32_t)(uint16_t)last << 16;
        if (k == 128) send(buf, k), k = 0;
    }
    if (k) send(buf, k);
}

void gen_audio_push(const int16_t *s, int n) {
    if (out < 0) return;
    uint32_t buf[128];
    while (n > 0) {
        int k = n < 128 ? n : 128;
        for (int i = 0; i < k; i++) buf[i] = (uint16_t)s[i] | (uint32_t)(uint16_t)s[i] << 16;
        send(buf, k);
        s += k;
        n -= k;
    }
}

void gen_audio_set_volume(int v) {
    if (v < 0) v = 0;
    if (v > 16) v = 16;
    frank_audio_set_volume((unsigned)(16 - v));
}

bool gen_audio_switch(int kind) {
    int r = frank_audio_switch((frank_audio_out_t)kind, GEN_AUDIO_RATE);
    if (r < 0) return false;
    out = r;
    return true;
}

const char *gen_audio_name(void) { return out < 0 ? "none" : frank_audio_name(); }

void gen_audio_report(void) {
    printf("audio: %s, %lu frames queued, %lu dropped, %lu played, %u free, %lu frames late, peak %d\n",
           gen_audio_name(), (unsigned long)pushed, (unsigned long)dropped, (unsigned long)frank_audio_consumed(),
           frank_audio_free(), (unsigned long)late, peak);
    peak = 0;
}
