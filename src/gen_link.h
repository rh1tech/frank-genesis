/*
 * frank-genesis — the sound on the second RP2350 of a two-chip board
 * (FRANK Next: the NA and NB masters, the SL and SB slaves).
 *
 * The master emulates the 68000 and the VDP and sends each frame's writes
 * to the sound chips and the Z80 over frank-sdk's link (src/gen/sound/
 * sound_backend.h turns them into timestamped events); the slave
 * (slave/) replays them on its own Z80, YM2612 and SN76489 and sends the
 * samples back, a frame late. Without a slave answering, or on a one-chip
 * board, the chips run here as they always do: every call below is then
 * nothing.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdint.h>

/* the link up and the slave asked for (a moment at most) */
void gen_link_init(void);
/* a ROM loaded: the slave gets its copy (its Z80 reads the cartridge) */
void gen_link_rom(const uint8_t *rom, uint32_t size);
/* the settings changed: the slave's chips muted and unmuted as here */
void gen_link_config(void);
/* the frame's samples from the slave into gwenesis's buffers and counts */
void gen_link_frame_audio(void);
/* for ~C stat~ */
void gen_link_report(void);
