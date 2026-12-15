/*
 * frank-genesis — the sound on the slave RP2350 of FRANK Next (gen_link.h):
 * murmgenesis's C2 master glue (its main.c) on frank-sdk's link.
 *
 * Not debugged on frank-sdk yet: it builds for NA and NB and follows
 * murmgenesis step by step. One difference: murmgenesis exchanged the frame
 * with the slave on core 1 while core 0 emulated the next; here the
 * exchange is at the frame's end on core 0 (core 1 draws the VDP's lines).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "gen_link.h"

#include <stdio.h>
#include <string.h>

#include "app/settings.h"
#include "next/link_master.h"

extern int16_t link_ym_samples_buf[], link_sn_samples_buf[];
extern volatile uint32_t link_ym_sample_count, link_sn_sample_count;
extern bool sound_link_exchange(void);
extern void sound_link_backend_reset(void);
extern void sound_link_set_rom(const uint8_t *rom, uint32_t bytes, const link_sound_config_t *cfg);
extern uint32_t link_frame_fails, link_fail_stage, link_upload_stage;

extern int16_t *gwenesis_ym2612_buffer, *gwenesis_sn76489_buffer;
extern volatile int ym2612_index, sn76489_index;

static link_sound_config_t config_now(void) {
    link_sound_config_t c;
    memset(&c, 0, sizeof c);
    c.z80_enabled = g_set.z80;
    c.fm_enabled = g_set.fm;
    c.dac_enabled = g_set.channel[CH_FM6];
    c.psg_enabled = g_set.channel[CH_PSG];
    for (int i = 0; i < CH_COUNT; i++) c.channel_mask |= (uint8_t)(g_set.channel[i] ? 1u << i : 0);
    c.samples_per_frame = 888;
    return c;
}

void gen_link_init(void) {
    link_master_init();
    link_node_info_t ni;
    /* a moment only: a missing slave must not stall the start */
    if (link_master_probe(200000, &ni))
        printf("link: slave up, %lu MHz, PSRAM %lu KB, %s\n", (unsigned long)(ni.sys_clk_hz / 1000000),
               (unsigned long)(ni.psram_bytes >> 10), ni.build);
    else
        printf("link: no slave answers (yet)\n");
}

void gen_link_rom(const uint8_t *rom, uint32_t size) {
    /* the slave may have started after the master: by now it is up */
    for (int i = 0; i < 5 && !link_master_connected(); i++) link_master_probe(200000, NULL);
    if (!link_master_connected()) {
        printf("link: no slave: no sound this game\n");
        return;
    }
    link_sound_config_t c = config_now();
    sound_link_set_rom(rom, size, &c);   /* to prime a slave that restarts */
    if (link_master_upload_rom(rom, size) && link_master_send_config(&c))
        printf("link: the ROM is on the slave (%lu KB)\n", (unsigned long)(size >> 10));
    else
        printf("link: the ROM upload failed at step %lu\n", (unsigned long)link_upload_stage);
    sound_link_backend_reset();
}

void gen_link_config(void) {
    if (!link_master_connected()) return;
    link_sound_config_t c = config_now();
    link_master_send_config(&c);
}

void gen_link_frame_audio(void) {
    if (sound_link_exchange()) {
        int ny = (int)link_ym_sample_count, ns = (int)link_sn_sample_count;
        if (ny > GEN_SOUND_BUFFER) ny = GEN_SOUND_BUFFER;
        if (ns > GEN_SOUND_BUFFER) ns = GEN_SOUND_BUFFER;
        memcpy(gwenesis_ym2612_buffer, link_ym_samples_buf, (size_t)ny * 2);
        memcpy(gwenesis_sn76489_buffer, link_sn_samples_buf, (size_t)ns * 2);
        ym2612_index = ny, sn76489_index = ns;
    } else {
        ym2612_index = sn76489_index = 0;   /* silence: gen_audio fades out */
    }
}

void gen_link_report(void) {
    printf("link: %s, %lu frame exchanges failed (last at step %lu)\n",
           link_master_connected() ? "connected" : "no slave", (unsigned long)link_frame_fails,
           (unsigned long)link_fail_stage);
}

/* ---- the sound chips' calls on a master: the chips are on the slave ----
 * (the core still starts and saves them; a save state on a two-chip board
 * has no sound chips in it yet) */
bool ym2612_channel_enabled[6], ym2612_dac_enabled, ym2612_fm_enabled;
volatile int zclk;
void YM2612Init(void) {}
void YM2612ResetChip(void) {}
void YM2612Config(unsigned char type) { (void)type; }
void gwenesis_ym2612_save_state(void) {}
void gwenesis_ym2612_load_state(void) {}
void gwenesis_z80inst_save_state(void) {}
void gwenesis_z80inst_load_state(void) {}
void z80_start(void) {}
void z80_pulse_reset(void) {}
void z80_set_memory(unsigned char *buffer) { (void)buffer; }
void ym2612_tables_rebuild(void) {}
