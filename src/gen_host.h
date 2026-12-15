/*
 * frank-genesis — what the Gwenesis core calls in its host (murmgenesis's
 * HDMI driver had these): the display palette and whether the CRT look is on.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* entry i of the display palette, from the next frame posted */
void graphics_set_palette(uint8_t i, uint32_t color888);
/* the CRT look takes entries 64..127 (the dimmed copies): no raster palette then */
bool graphics_get_crt_enabled(void);
