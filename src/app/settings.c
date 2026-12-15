/*
 * frank-genesis — the settings: defaults and names (settings_io.c reads and
 * writes them)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "settings.h"

#include <string.h>

settings_t g_set;

const char *const set_crt_names[CRT_COUNT] = {"Off", "Scanlines", "Scanlines + grille"};
const char *const set_skip_names[SKIP_COUNT] = {"None (60 fps)", "Low (50 fps)", "Medium (40 fps)",
                                                "High (30 fps)", "Extreme (20 fps)"};
const char *const set_cpu_names[CPU_COUNT] = {"252 MHz", "378 MHz", "504 MHz"};
const char *const set_psram_names[PSRAM_STEPS] = {"66 MHz", "84 MHz", "100 MHz", "126 MHz", "168 MHz"};
const char *const set_flash_names[FLASH_STEPS] = {"66 MHz", "84 MHz", "100 MHz", "126 MHz"};
const uint16_t set_cpu_mhz[CPU_COUNT] = {252, 378, 504};
const uint16_t set_psram_mhz[PSRAM_STEPS] = {66, 84, 100, 126, 168};   /* 126: 504 / 4 */
const uint16_t set_flash_mhz[FLASH_STEPS] = {66, 84, 100, 126};
const char *const set_aout_names[AOUT_COUNT] = {"Board", "HDMI", "I2S", "PWM", "PCM5122", "Off"};
const char *const set_turbo_names[TURBO_COUNT] = {"Off", "10 per second", "15 per second", "30 per second"};
const char *const set_player_names[PLAYER_COUNT] = {"Off", "Player 1", "Player 2"};
const char *const set_input_names[IN_COUNT] = {"NES port 1", "NES port 2", "USB pad 1", "USB pad 2",
                                               "USB pad 3", "USB pad 4", "Keyboard"};
const char *const set_input_keys[IN_COUNT] = {"player_nes1", "player_nes2", "player_usb1", "player_usb2",
                                              "player_usb3", "player_usb4", "player_keyboard"};
const char *const set_map_names[MAP_COUNT] = {"A", "B", "C", "Start", "Up", "Down", "Left", "Right",
                                              "Turbo A", "Turbo B", "Turbo C"};

/* FRANK_PAD_* bit numbers (frank/input.h) */
enum { P_UP, P_DOWN, P_LEFT, P_RIGHT, P_SOUTH, P_EAST, P_WEST, P_NORTH, P_L1, P_R1, P_L2, P_R2,
       P_START, P_SELECT };

void settings_default_map(int dev) {
    /* murmgenesis's: the bottom face button A, the right one B, the left one C;
     * the top one turbo C, the shoulders turbo A and B */
    static const uint8_t pad[MAP_COUNT] = {P_SOUTH, P_EAST, P_WEST, P_START, P_UP, P_DOWN, P_LEFT, P_RIGHT,
                                           P_L1, P_R1, P_NORTH};
    /* an NES pad has two buttons: B (SOUTH) is A, A (EAST) is B; Select is C */
    static const uint8_t nes[MAP_COUNT] = {P_SOUTH, P_EAST, P_SELECT, P_START, P_UP, P_DOWN, P_LEFT, P_RIGHT,
                                           P_L1, P_R1, P_NORTH};
    /* HID usages: A, S, D, Enter, the arrows, Q, W, E */
    static const uint8_t kbd[MAP_COUNT] = {0x04, 0x16, 0x07, 0x28, 0x52, 0x51, 0x50, 0x4F, 0x14, 0x1A, 0x08};
    memcpy(g_set.map[dev], dev == DEV_KBD ? kbd : dev == DEV_PAD ? nes : pad, MAP_COUNT);
}

/* 504 / 126 / 126 MHz (CPU / PSRAM / flash). The flash at its fastest: the
 * 68000's core and opcode table run from it (Comix Zone's busiest screen:
 * about 40 fps drawn at 66, 60 at 126) */
void settings_default_clocks(void) {
    g_set.cpu = CPU_504;
    g_set.psram = 3;
    g_set.flash = FLASH_STEPS - 1;
}

void settings_defaults(void) {
    memset(&g_set, 0, sizeof g_set);
    g_set.crt = CRT_OFF;
    g_set.crt_strength = 5;
    g_set.raster_palette = 1;
    g_set.frameskip = SKIP_NONE;
    g_set.audio_out = AOUT_AUTO;   /* the board's own: the picture plain DVI, which every display shows */
    g_set.volume = 10;
    g_set.fm = 1;
    g_set.z80 = 1;
    memset(g_set.channel, 1, sizeof g_set.channel);
    g_set.welcome = 1;
    g_set.turbo = TURBO_15;
    /* tried at every start; a start that fails drops to the safe clocks (speed.c) */
    settings_default_clocks();
    static const uint8_t players[IN_COUNT] = {PLAYER_1, PLAYER_2, PLAYER_1, PLAYER_2, PLAYER_1, PLAYER_2, PLAYER_1};
    memcpy(g_set.player, players, sizeof players);
    for (int d = 0; d < DEV_COUNT; d++) settings_default_map(d);
    strcpy(g_set.last_dir, GEN_DIR);
}
