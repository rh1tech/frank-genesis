/*
 * frank-genesis — pads and keyboard to the Genesis pad's buttons.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* the Genesis pad's buttons, as Gwenesis's button_state has them (there a
 * bit is 0 while pressed) */
#define GEN_UP     0x01
#define GEN_DOWN   0x02
#define GEN_LEFT   0x04
#define GEN_RIGHT  0x08
#define GEN_B      0x10
#define GEN_C      0x20
#define GEN_A      0x40
#define GEN_START  0x80

/* HID usages the emulator reads */
#define KEY_ENTER  0x28
#define KEY_ESC    0x29
#define KEY_TAB    0x2B
#define KEY_SPACE  0x2C
#define KEY_F11    0x44
#define KEY_F12    0x45
#define KEY_RIGHT  0x4F
#define KEY_LEFT   0x50
#define KEY_DOWN   0x51
#define KEY_UP     0x52
#define KEY_A      0x04
#define KEY_S      0x16
#define KEY_X      0x1B
#define KEY_Z      0x1D
#define KEY_RSHIFT 0xE5

/* After frank_input_poll(): player n's (0, 1) GEN_* buttons in emulated
 * frame `frame` (turbo) */
int gen_input_player(int n, uint32_t frame);
/* a device's FRANK_PAD_* bits now: DEV_PAD port 0/1 (the NES/SNES ports),
 * DEV_USB port 0.. (the pads in connection order), -1 every USB pad */
uint32_t gen_input_raw(int dev, int port);
/* is the device's input m (a FRANK_PAD_* bit number, or a HID usage on a
 * keyboard) held */
bool gen_input_held(int dev, int port, uint8_t m);
/* the pad bits pressed from the console now (~C k NAME~) */
uint32_t gen_input_injected(void);
/* Nothing to the game until every input is let go (after a menu, at a
 * game's start) */
void gen_input_hold(void);
/* the menu: Select + Start, Home, F12 or Esc */
bool gen_input_menu_combo(void);
