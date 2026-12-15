/*
 * frank-genesis — one chip: the sound chips run on it (gen_link.h).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "gen_link.h"

void gen_link_init(void) {}
void gen_link_rom(const uint8_t *rom, uint32_t size) {
    (void)rom;
    (void)size;
}
void gen_link_config(void) {}
void gen_link_frame_audio(void) {}
void gen_link_report(void) {}
