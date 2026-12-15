/*
 * frank-genesis — the 640x480 arena (gen_video.h): the menus' frame buffer,
 * or while a game runs its two frames, the 68000's RAM, the VDP's VRAM and
 * the YM2612's LFO table.
 * Laid out here, not in C, so the order is fixed and the Gwenesis core (its
 * assembly too) finds M68K_RAM and VRAM as the plain arrays it expects.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
    .section .bss.gen_arena, "aw", %nobits
    .balign 8
    .global gen_arena, gen_frame0, gen_frame1, gen_game_mem, M68K_RAM, VRAM, lfo_pm_table, ym_queue
gen_arena:
gen_frame0:   .space 320 * 240
gen_frame1:   .space 320 * 240
gen_game_mem:                     /* from here to the end: put aside around the menus */
M68K_RAM:     .space 0x10000
VRAM:         .space 0x10000
lfo_pm_table: .space 128 * 8 * 16 /* the YM2612's (made by YM2612Init) */
ym_queue:     .space 1536 * 4     /* its writes on their way to core 1 (GEN_YM_CORE1) */
gen_arena_free:
    .space 640 * 480 - (gen_arena_free - gen_arena)
gen_arena_end:

/* the YM2612's tables, one block: lent to the PIO video's 640x480 mode while
 * the menus are shown (frank_video_hires_memory), made again after them */
    .section .bss.gen_ym_tables, "aw", %nobits
    .balign 16
    .global gen_ym_tables, gen_ym_tables_end, tl_tab, sin_tab
gen_ym_tables:
tl_tab:       .space 13 * 2 * 256 * 4
sin_tab:      .space 1024 * 4
gen_ym_tables_end:
    .global gen_game_mem_end
    .set gen_game_mem_end, gen_arena_free
