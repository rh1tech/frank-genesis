/*
 * frank-genesis — the screen: the game's frames in frank-sdk's 320x240 mode
 * (shown 2x2 at 640x480@60), or the menus' own 640x480 in 256 colours.
 *
 * One arena of 640x480 bytes in SRAM (src/gen_arena.S) holds the menus'
 * frame buffer while they are shown; while a game runs, its two frames and,
 * past them, the 68000's RAM and the VDP's VRAM. The menus over a paused
 * game take the whole arena: gen_video_game_out() puts the game's memory
 * aside (PSRAM) first, gen_video_game_in() back.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define GEN_W 320
#define GEN_H 240
/* the palette entries: 0..63 the CRAM, 64..127 their shadowed copies (the
 * VDP's shadow/highlight mode),
 * 128..191 their highlighted copies, 192..254 the colours changed in
 * mid-frame (the VDP's raster palette), GEN_BLACK the borders */
#define GEN_BLACK 255
#define UI_W 640
#define UI_H 480

/* UI_W x UI_H bytes: the menus' frame buffer */
uint8_t *gen_video_arena(void);
/* The menus' 640x480 (true) or the game (false), from the next vertical
 * blank, through a black palette; returns once it is shown (still black:
 * the menus fade themselves in). false: the output has no 640x480 mode. */
bool gen_video_set_ui(bool on);
bool gen_video_ui(void);
/* The menus' palette: 256 RGB triplets, from the next vertical blank */
void gen_video_set_ui_palette(const uint8_t (*rgb)[3]);
/* The game's memory in the arena to PSRAM and back (around the menus) */
void gen_video_game_out(void);
void gen_video_game_in(void);
/* The game's memory back in the arena for a moment while a menu is shown
 * (a state saved or loaded): the screen's lower half black meanwhile, the
 * menu's picture put back from `screen` (UI_W x UI_H) after */
void gen_video_game_borrow(void (*fn)(void *), void *arg, const uint8_t *screen);

/* frank_video_init, the row and vsync callbacks */
void gen_video_init(void);
/* core 1 on the output; idle runs between its interrupts (the VDP's lines) */
void gen_video_start(void (*idle)(void));

/* ---- the game ---- */

/* The frame being drawn (GEN_W x GEN_H, pitch GEN_W): waits until it is
 * not on the screen any more */
uint8_t *gen_video_back(void);
bool gen_video_back_free(void);
/* The palette as it is now is the frame's: at the end of its picture, before
 * the vertical blank's writes (they are the next frame's colours) */
void gen_video_latch_palette(void);
/* The frame drawn: shown from the next vertical blank, `lines` of it (224 or
 * 240) in the middle, with the palette latched. width: 320 or 256 (the
 * picture in the middle, the sides GEN_BLACK; both frames' sides are made
 * black when it changes) */
void gen_video_post(int width, int lines);
/* the palette as the VDP has it now (gen_video_post takes a copy) */
void gen_video_color(int i, uint32_t rgb888);
uint32_t gen_video_get_color(int i);
/* The CRT look (CRT_*, scanline strength 0..10): from the next
 * gen_video_set_ui(false) for the mode, the next frame for the colours */
void gen_video_set_crt(int mode, int strength);
bool gen_video_crt(void);
/* Blank the game picture (black, palette left alone) */
void gen_video_blank(void);
/* the frame on the screen now (the paused game's picture), its height */
const uint8_t *gen_video_shown(int *lines);
/* Until the next vertical blank */
void gen_video_wait_vblank(void);
uint32_t gen_video_frames(void);
