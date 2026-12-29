/*
 * frank-genesis — the settings, kept in /genesis/settings.ini (key = value
 * lines; the keys murmgenesis used keep their meaning).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define GEN_DIR "/genesis"
#define SETTINGS_PATH GEN_DIR "/settings.ini"

/* the picture's CRT look (frank-nes's: 640x480, HSTX boards) */
enum { CRT_OFF, CRT_SCANLINES, CRT_GRILLE, CRT_COUNT };
/* AUTO: the board's own (DAC, HAT, PWM; HDMI only on a board with none), the
 * default: the picture is plain DVI then (frank-sdk). HAT: a PCM5122 DAC HAT */
enum { AOUT_AUTO, AOUT_HDMI, AOUT_I2S, AOUT_PWM, AOUT_HAT, AOUT_OFF, AOUT_COUNT };
/* the frames drawn: all, or 5, 4, 3, 2 of every 6 (murmgenesis's levels);
 * the game runs every frame either way, the sound too */
enum { SKIP_NONE, SKIP_LOW, SKIP_MEDIUM, SKIP_HIGH, SKIP_EXTREME, SKIP_COUNT };
enum { TURBO_OFF, TURBO_10, TURBO_15, TURBO_30, TURBO_COUNT };
/* the clocks offered: CPU, and the PSRAM's and the flash's at most (the
 * board's own top speed being the last offered) */
enum { CPU_378, CPU_504, CPU_COUNT };
#ifndef GEN_CPU_SAFE
#define GEN_CPU_SAFE CPU_504   /* the image's own clock, the one a failed start falls back to
                                  (CMakeLists.txt: 504; 378 takes no HDMI on many TVs) */
#endif
#ifndef GEN_CPU_FIXED
#define GEN_CPU_FIXED 0   /* 1: the CPU clock cannot change (composite) */
#endif
#define PSRAM_STEPS 5   /* 66 84 100 126 168 */
#define FLASH_STEPS 4   /* 66 84 100 126 */
/* the sound chips' channels: YM2612 FM 1..6 (6 is also the DAC), the PSG */
enum { CH_FM1, CH_FM2, CH_FM3, CH_FM4, CH_FM5, CH_FM6, CH_PSG, CH_COUNT };
/* the inputs, each given to a player: the NES/SNES ports, the USB pads in
 * the order they were connected, the keyboards (all of them as one) */
enum { IN_NES1, IN_NES2, IN_USB1, IN_USB2, IN_USB3, IN_USB4, IN_KBD, IN_COUNT };
#define IN_USB_PADS 4
enum { PLAYER_OFF, PLAYER_1, PLAYER_2, PLAYER_COUNT };

/* the Genesis side of a mapping: what each mapped input presses (a 3-button
 * pad; the turbo buttons sit where the 6-button pad has X, Y and Z) */
enum { MAP_A, MAP_B, MAP_C, MAP_START, MAP_UP, MAP_DOWN, MAP_LEFT, MAP_RIGHT,
       MAP_TURBO_A, MAP_TURBO_B, MAP_TURBO_C, MAP_COUNT };
/* the devices that have a mapping of their own */
enum { DEV_PAD, DEV_USB, DEV_KBD, DEV_COUNT };   /* NES/SNES ports, the USB pad, keyboards */
#define MAP_NONE 0xFF

typedef struct {
    /* picture */
    uint8_t crt, crt_strength;     /* CRT_*; how dark the scanlines are, 0..10 */
    uint8_t raster_palette;        /* palette changes in mid-frame shown where they happen */
    uint8_t frameskip;             /* SKIP_* */
    /* sound */
    uint8_t audio_out, volume;     /* volume 0..10 */
    uint8_t fm, z80;               /* the YM2612's FM heard; the Z80 (the sound CPU) run */
    uint8_t channel[CH_COUNT];     /* each channel heard */
    /* system */
    uint8_t welcome;
    uint8_t cpu, psram, flash;     /* CPU_*, steps of set_psram_mhz / set_flash_mhz: from the next start */
    /* controls */
    uint8_t turbo;                 /* TURBO_*: how fast the turbo buttons press */
    uint8_t player[IN_COUNT];      /* PLAYER_*: whose buttons each input presses */
    /* map[dev][MAP_*]: pads a FRANK_PAD_* bit number (0..16), keyboards a
     * HID usage; MAP_NONE: nothing */
    uint8_t map[DEV_COUNT][MAP_COUNT];
    /* the browser: where it was */
    char last_dir[256];
    char last_file[128];
} settings_t;

extern settings_t g_set;

void settings_defaults(void);
/* the clocks back to the defaults (504 / 126 / 126 MHz), from the next start */
void settings_default_clocks(void);
/* the default mapping of one device */
void settings_default_map(int dev);
void settings_load(void);
/* true when the card took it */
bool settings_save(void);
/* One "key = value" line of the settings file (a game's overrides use the
 * same keys); true if it set something */
bool settings_apply_line(char *line);

extern const char *const set_crt_names[CRT_COUNT];
extern const char *const set_aout_names[AOUT_COUNT];
extern const char *const set_skip_names[SKIP_COUNT];
extern const char *const set_turbo_names[TURBO_COUNT];
extern const char *const set_cpu_names[CPU_COUNT];
extern const char *const set_psram_names[PSRAM_STEPS];
extern const char *const set_flash_names[FLASH_STEPS];
extern const uint16_t set_cpu_mhz[CPU_COUNT], set_psram_mhz[PSRAM_STEPS], set_flash_mhz[FLASH_STEPS];
extern const char *const set_map_names[MAP_COUNT];   /* "A", "B", "C" ... */
extern const char *const set_player_names[PLAYER_COUNT];
extern const char *const set_input_names[IN_COUNT];   /* "NES port 1" ... */
extern const char *const set_input_keys[IN_COUNT];    /* their keys in the file */
