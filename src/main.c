/*
 * frank-genesis — Sega Genesis / Mega Drive emulator for RP2350 boards with
 * PSRAM, on frank-sdk. The core is Gwenesis as murmgenesis has it (its
 * 68000, Z80, YM2612 and SN76489 with their ARM assembly, the VDP that
 * draws a line as the beam reaches it).
 *
 * Core 0 runs the menus and the emulation, a frame per vertical blank; core
 * 1 runs the video output and, between its interrupts, draws the VDP's
 * lines: one line in flight, core 1 drawing line N while core 0 emulates
 * line N+1 (core 0 draws it itself when core 1 has not taken it), and
 * between them makes the YM2612's samples from the writes core 0 queues
 * (GEN_YM_CORE1, src/gen/sound/ym2612.c). A ROM is
 * read from the SD card into PSRAM and run from there through the bus's
 * page cache. The flow: the welcome screen, then the browser; a game chosen
 * there runs until the menu is asked for (Select + Start, F12, Esc).
 *
 * Console: ~C load PATH~ runs a ROM, ~C ls [DIR]~ lists a directory,
 * ~C stat~ prints the frame timing since the last stat, ~C state save|load N~
 * the running game's save slots, ~C skip N~ the frame skip, ~C prof1 US~
 * samples core 1 (~C prof~ core 0), ~C vol N~, ~C aout OUT~;
 * frank-sdk's ~C put~ and ~C get~ copy files (frank put / frank get).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/romdb.h"
#include "app/settings.h"
#include "app/speed.h"
#include "frank/audio.h"
#include "frank/input.h"
#include "frank/platform.h"
#include "frank/storage.h"
#include "frank/video.h"
#include "gen_audio.h"
#include "gen_input.h"
#include "gen_link.h"
#include "gen_state.h"
#include "gen_video.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"
#include "ui/browser.h"
#include "ui/ingame.h"
#include "ui/settings_ui.h"
#include "ui/ui_core.h"
#include "ui/welcome.h"

/* Gwenesis */
#include "gwenesis_bus.h"
#include "gwenesis_io.h"
#include "gwenesis_sn76489.h"
#include "gwenesis_vdp.h"
#include "m68k.h"
#include "sound_backend.h"
#include "ym2612.h"
#include "z80inst.h"

#ifndef FRANK_BOARD_ID
#define FRANK_BOARD_ID "RP2350"
#endif
#define ROM_CAPACITY 0x400000u   /* 4 MB: every standard cartridge */
#ifndef Z80_SLICE_LINES
#define Z80_SLICE_LINES 16       /* the Z80 runs every N lines (murmgenesis) */
#endif
#define SAMPLES_PER_FRAME 888    /* the chips' samples a frame: 53280 Hz / 60 */

/* crumb stages: where the main loop is, kept over a watchdog reboot */
enum { STAGE_BOOT = 1, STAGE_LOAD, STAGE_EMULATE, STAGE_WAIT, STAGE_MENU };

/* ---- what the Gwenesis core reads and writes of its host's ---- */

#define AUDIO_BUFFER_SIZE GEN_SOUND_BUFFER   /* a PAL frame makes up to 1061 */
/* two of each: with GEN_YM_CORE1 a frame's sound is finished on core 1
 * while core 0 emulates the next */
static int16_t sn_bufs[2][AUDIO_BUFFER_SIZE], ym_bufs[2][AUDIO_BUFFER_SIZE];
int16_t *gwenesis_sn76489_buffer = sn_bufs[0];
int16_t *gwenesis_ym2612_buffer = ym_bufs[0];
volatile int sn76489_index, sn76489_clock, ym2612_index, ym2612_clock;
bool audio_enabled = true, sn76489_enabled = true, ym2612_enabled = true, z80_enabled = true;
extern bool ym2612_fm_enabled, ym2612_dac_enabled, ym2612_channel_enabled[6];
int system_clock;
unsigned int lines_per_frame = LINES_PER_FRAME_NTSC;
int scan_line;
unsigned int frame_counter;
extern unsigned char *ROM_DATA;
extern unsigned char M68K_RAM[], ZRAM[];
extern unsigned char gwenesis_vdp_regs[];
extern unsigned int gwenesis_vdp_status;
extern int hint_pending;
extern int screen_width, screen_height;
extern unsigned char button_state[];
extern bool vdp_palette_split_enabled;
void rom_cache_init(void);

/* the pads, read once a frame (the game reads its ports many times) */
static uint8_t pad_now[2] = {0xFF, 0xFF};
void gwenesis_io_get_buttons(void) {
    button_state[0] = pad_now[0];
    button_state[1] = pad_now[1];
    button_state[2] = 0xFF;
}

/* ---- the YM2612 on core 1 (GEN_YM_CORE1) ---- */

#ifdef GEN_YM_CORE1
/* each frame's PSG samples, for core 1 to mix with the FM when it has made it */
static struct {
    int16_t *buf;
    int n;
} sn_frames[2];
static int sn_put, sn_take;

/* core 1: a frame's FM made: mixed with its PSG and out */
void __not_in_flash_func(ym2612_core1_frame_done)(int16_t *ym, int n) {
    const int k = sn_take;
    sn_take ^= 1;
    if (audio_enabled)
        gen_audio_frame(ym2612_enabled ? ym : NULL, n, sn76489_enabled ? sn_frames[k].buf : NULL, sn_frames[k].n);
    else
        gen_audio_silence();
}
#define ym_sync() ym2612_core1_sync()
#define ym_help() ym2612_core1_poll()   /* core 0's waits: the YM2612's samples meanwhile */
#else
#define ym_sync() ((void)0)
#define ym_help() tight_loop_contents()
#endif

/* ---- the state of the firmware ---- */

static uint8_t *rom;                 /* PSRAM, ROM_CAPACITY */
static uint32_t rom_size;
static bool running;
static char pending_load[256];       /* from the console, taken in the loop */
static char game_name[128];          /* the ROM's file name without its extension */

/* the frame's timing, for ~C stat~ */
static uint32_t emu_us_last, emu_us_max, emu_us_sum, frames_run, frames_drawn, frames_late, stat_frames;
static uint32_t stat_since_us;
static uint32_t render_wait_us;      /* core 0 waiting for core 1's line, this stat period */
static uint32_t back_wait_us, post_us, end_us;   /* waiting for a free frame; posting one */

/* ---- settings to the emulator, sound and picture ---- */

static uint32_t skip_len = 1, skip_mask = 1;

static void apply_settings(void) {
    static const uint8_t patterns[SKIP_COUNT][2] = {{1, 0x01}, {6, 0x1F}, {6, 0x15}, {6, 0x09}, {6, 0x05}};
    skip_len = patterns[g_set.frameskip][0];
    skip_mask = patterns[g_set.frameskip][1];
    gen_audio_set_volume(g_set.audio_out == AOUT_OFF ? 0 : g_set.volume * 16 / 10);
    gen_video_set_crt(g_set.crt, g_set.crt_strength);
    vdp_palette_split_enabled = g_set.raster_palette;
    /* murmgenesis's settings_apply_runtime */
    audio_enabled = g_set.audio_out != AOUT_OFF;
    ym2612_enabled = audio_enabled;
    ym2612_fm_enabled = g_set.fm;
    ym2612_dac_enabled = g_set.channel[CH_FM6];
    sn76489_enabled = audio_enabled && g_set.channel[CH_PSG];
    for (int i = 0; i < 6; i++) ym2612_channel_enabled[i] = g_set.channel[i];
    z80_enabled = g_set.z80;
    gen_link_config();   /* the sound slave's copy, on a two-chip board */
}

static void apply_audio_out(void) {
    static const int kind[AOUT_COUNT] = {FRANK_AUDIO_AUTO, FRANK_AUDIO_HDMI, FRANK_AUDIO_I2S, FRANK_AUDIO_PWM,
                                         FRANK_AUDIO_HAT, -1};
    if (kind[g_set.audio_out] >= 0 && frank_audio_available((frank_audio_out_t)kind[g_set.audio_out]))
        gen_audio_switch(kind[g_set.audio_out]);
    gen_audio_set_volume(g_set.audio_out == AOUT_OFF ? 0 : g_set.volume * 16 / 10);
}

/* ---- ROM loading ---- */

/* A game's own settings, /genesis/overrides/<game>.ini (the settings file's
 * keys): for that game only. The settings as they were come back when it
 * is left, and nothing is saved while they are in force. */
static settings_t set_before;
static bool overrides_on;

static void overrides_apply(void) {
    char path[200], line[384];
    snprintf(path, sizeof path, GEN_DIR "/overrides/%s.ini", game_name);
    FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) return;
    set_before = g_set;
    int n = 0;
    while (f_gets(line, sizeof line, &f)) n += settings_apply_line(line);
    f_close(&f);
    overrides_on = n > 0;
    printf("overrides: %d from %s\n", n, path);
}

static void overrides_end(void) {
    if (!overrides_on) return;
    char dir[sizeof g_set.last_dir], file[sizeof g_set.last_file];   /* the browser's place stays */
    memcpy(dir, g_set.last_dir, sizeof dir);
    memcpy(file, g_set.last_file, sizeof file);
    g_set = set_before;
    memcpy(g_set.last_dir, dir, sizeof dir);
    memcpy(g_set.last_file, file, sizeof file);
    overrides_on = false;
}

/* Gwenesis as murmgenesis starts it */
static void genesis_init(void) {
    ym_sync();   /* core 1 done with the chip */
    memset(M68K_RAM, 0, MAX_RAM_SIZE);
    memset(ZRAM, 0, MAX_Z80_RAM_SIZE);
    rom_cache_init();   /* the last game's pages */
    gwenesis_io_reset();   /* a cold start: not the last game's port settings */
    z80_set_memory(ZRAM);
    z80_start();
    z80_pulse_reset();
    m68k_init();
    m68k_pulse_reset();
    YM2612Init();
    YM2612ResetChip();
    YM2612Config(YM2612_DISCRETE);
    gwenesis_SN76489_Init(3579545, SAMPLES_PER_FRAME * 60, AUDIO_FREQ_DIVISOR, PSG_INTEGRATED);
    gwenesis_SN76489_Reset();
    gwenesis_vdp_reset();
    for (int i = 0; i < 240; i++) vdp_line_lut[i] = NULL;
    frame_counter = 0;
#ifdef GEN_YM_CORE1
    ym2612_core1_buffers(ym_bufs[0], ym_bufs[1]);
    sn_put = sn_take = 0;
#endif
    ym_sync();   /* the timers' copy from the chip just reset */
}

static bool load_rom(const char *path) {
    frank_crumb(STAGE_LOAD, 0);
    FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) {
        printf("load: cannot open %s\n", path);
        return false;
    }
    FSIZE_t n = f_size(&f);
    if (n < 0x200 || n > ROM_CAPACITY) {
        printf("load: %s: %lu bytes\n", path, (unsigned long)n);
        f_close(&f);
        return false;
    }
    running = false;
    if (!rom) rom = frank_psram_malloc(ROM_CAPACITY);   /* once: every game fits */
    if (!rom) {
        printf("load: no PSRAM for the ROM\n");
        f_close(&f);
        return false;
    }
    UINT got = 0;
    FRESULT r = f_read(&f, rom, (UINT)n, &got);
    f_close(&f);
    if (r != FR_OK || got != n) {
        printf("load: read %s: error %d, %u of %lu bytes\n", path, r, got, (unsigned long)n);
        return false;
    }
    /* the 68000 is big-endian: the core reads words as the host does */
    for (uint32_t i = 0; i + 1 < (uint32_t)n; i += 2) {
        uint8_t t = rom[i];
        rom[i] = rom[i + 1];
        rom[i + 1] = t;
    }
    if (n < ROM_CAPACITY) memset(rom + n, 0xFF, ROM_CAPACITY - n);
    ROM_DATA = rom;
    rom_size = (uint32_t)n;
    const char *slash = strrchr(path, '/');
    snprintf(game_name, sizeof game_name, "%s", slash ? slash + 1 : path);
    char *dot = strrchr(game_name, '.');
    if (dot) *dot = 0;
    overrides_end();     /* the last game's */
    overrides_apply();   /* this one's */
    gen_link_rom(rom, rom_size);   /* the sound slave's copy, on a two-chip board */
    genesis_init();
    apply_settings();
    printf("load: %s, %lu bytes\n", path, (unsigned long)rom_size);
    running = true;
    emu_us_max = 0;
    frames_run = 0;
    return true;
}

/* ---- the VDP's lines on both cores ----
 *
 * Core 0 posts each line as it is emulated (its palette table with it) and
 * goes on; whichever core is free draws the posted lines in order - core 1
 * between its interrupts, core 0 only when it must catch up. A line drawn
 * later than the beam would have shown it is still right as long as the
 * VDP is unchanged since: so before the 68000 or the DMA writes the VDP
 * (gwenesis_vdp_write_memory_16's data and control ports), and at the
 * frame's end, core 0 helps until every posted line is drawn
 * (gen_lines_drain). murmgenesis kept one line in flight and core 0 waited
 * for it; now neither core waits for the other while the VDP is left
 * alone, which is most of a frame. */

static volatile int lines_posted;    /* lines 0..posted-1 are ready to draw */
static volatile int lines_claimed;   /* the next to take */
static volatile int lines_done;      /* how many are drawn */
volatile int gen_lines_ahead;        /* posted, not drawn (gwenesis_vdp_mem.c looks) */

/* a posted line, drawn by the calling core; false when there is none */
static bool __not_in_flash_func(line_draw_one)(void) {
    int c = __atomic_load_n(&lines_claimed, __ATOMIC_ACQUIRE);
    for (;;) {
        if (c >= __atomic_load_n(&lines_posted, __ATOMIC_ACQUIRE)) return false;
        if (__atomic_compare_exchange_n(&lines_claimed, &c, c + 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) break;
    }
    gwenesis_vdp_render_line(c);
    __atomic_fetch_add(&lines_done, 1, __ATOMIC_RELEASE);
    __atomic_fetch_sub(&gen_lines_ahead, 1, __ATOMIC_RELAXED);
    return true;
}

/* core 1, between the video interrupts */
static void __not_in_flash_func(core1_idle)(void) {
    if (line_draw_one()) return;
#ifdef GEN_YM_CORE1
    if (ym2612_core1_poll()) return;   /* the YM2612's samples, between the lines */
#endif
    sound_link_push();                 /* (two-chip boards: keep the slave abreast) */
}

/* core 0: every posted line drawn (before the VDP changes, at the frame's end) */
void __not_in_flash_func(gen_lines_drain)(void) {
    if (lines_done == lines_posted) return;
    const uint32_t t0 = time_us_32();
    while (lines_done != lines_posted) {
        if (!line_draw_one()) ym_help();   /* the last ones are on core 1: the sound meanwhile */
        if (time_us_32() - t0 > 100000) {   /* never (a line lost): say so, and go on */
            static int told;
            if (told++ < 5)
                printf("lines: stuck: posted %d claimed %d done %d ahead %d\n", lines_posted, lines_claimed,
                       lines_done, gen_lines_ahead);
            break;
        }
    }
    __dmb();
    render_wait_us += time_us_32() - t0;
}

/* the counters from 0: lines_posted first (core 1 compares the next to take
 * against it: with only `claimed` at 0 it would take a line not posted) */
static inline void lines_frame_begin(void) {
    lines_posted = 0;
    __dmb();
    lines_claimed = 0;
    lines_done = 0;
    gen_lines_ahead = 0;
    __dmb();
}

static inline void line_post(int line) {
    __dmb();
    __atomic_fetch_add(&gen_lines_ahead, 1, __ATOMIC_RELAXED);
    lines_posted = line + 1;
}

/* ---- the frame ---- */

static uint32_t frames_caught_up;   /* not drawn to catch up (~C stat) */

/* late: the frame's vertical blank has passed. Not drawn then unless a frame
 * is free at once: waiting for one would lose a whole frame of the game's
 * time (and its sound), and the next frames could never make it up */
static void run_frame(bool late) {
    frank_crumb(STAGE_EMULATE, frames_run);
    const uint32_t t0 = time_us_32();
    pad_now[0] = (uint8_t)~gen_input_player(0, frames_run);
    pad_now[1] = (uint8_t)~gen_input_player(1, frames_run);

    const bool is_pal = REG1_PAL;
    screen_width = REG12_MODE_H40 ? 320 : 256;
    screen_height = is_pal ? 240 : 224;
    lines_per_frame = is_pal ? LINES_PER_FRAME_PAL : LINES_PER_FRAME_NTSC;
    gwenesis_vdp_render_config();

    /* drawn or not (the frame skip); the game and the sound run either way */
    const uint32_t k = skip_len ? frames_run % skip_len : 0;
    bool draw = (skip_mask >> k) & 1;
    if (draw && late && !gen_video_back_free()) {
        draw = false;
        frames_caught_up++;
    }
    if (draw) {
        const uint32_t tb = time_us_32();
        while (!gen_video_back_free()) ym_help();
        gwenesis_vdp_set_buffer(gen_video_back());
        back_wait_us += time_us_32() - tb;
    }

    lines_frame_begin();
    int hint_counter = gwenesis_vdp_regs[10];
    system_clock = 0;
    scan_line = 0;
    vdp_palette_frame_begin();   /* the base palette is the truth again */
    extern volatile int zclk;
    zclk = 0;
#ifdef USE_Z80_GPX
    extern void z80_reset_timing(void);
    z80_reset_timing();
#endif
    sn76489_clock = sn76489_index = 0;
#ifdef GEN_YM_CORE1
    /* the PSG's buffer of two frames ago: core 1 has mixed it by now (else wait) */
    while (ym2612_core1_pending() >= 2) ym_help();
    gwenesis_sn76489_buffer = sn_bufs[sn_put];
#else
    ym2612_clock = ym2612_index = 0;
#endif

    while (scan_line < (int)lines_per_frame) {
        m68k_run(system_clock + VDP_CYCLES_PER_LINE);
        /* the Z80 in slices; always on the vblank IRQ's edges, so it sees the
         * IRQ while asserted (Comix Zone's and Aladdin's music tick on it) */
        if ((scan_line % Z80_SLICE_LINES) == (Z80_SLICE_LINES - 1) || scan_line == (int)lines_per_frame - 1 ||
            scan_line == screen_height - 1 || scan_line == screen_height)
            sound_z80_run(system_clock + VDP_CYCLES_PER_LINE);
        /* the line counter interrupt */
        if (scan_line == 0 || scan_line > screen_height) hint_counter = gwenesis_vdp_regs[10];
        if (--hint_counter < 0) {
            if (REG0_LINE_INTERRUPT != 0 && scan_line <= screen_height) {
                hint_pending = 1;
                if ((gwenesis_vdp_status & STATUS_VIRQPENDING) == 0) m68k_update_irq(4);
            }
            hint_counter = gwenesis_vdp_regs[10];
        }
        if (draw && scan_line < screen_height) {
            /* the palette in force for this line, before the next line's
             * emulation can split it */
            vdp_line_lut[scan_line] = vdp_palette_current_lut();
            line_post(scan_line);
        }
        scan_line++;
        if (scan_line == screen_height) {   /* the vertical blank */
            if (draw) gen_video_latch_palette();
            if (REG1_VBLANK_INTERRUPT != 0) {
                gwenesis_vdp_status |= STATUS_VIRQPENDING;
                m68k_set_irq(6);
            }
            sound_z80_irq(1);
        }
        if (scan_line == screen_height + 1) sound_z80_irq(0);
        system_clock += VDP_CYCLES_PER_LINE;
    }
    const uint32_t te = time_us_32();
#ifdef GEN_YM_CORE1
    gwenesis_SN76489_run(SAMPLES_PER_FRAME * AUDIO_FREQ_DIVISOR);
    sn_frames[sn_put].buf = gwenesis_sn76489_buffer;
    sn_frames[sn_put].n = sn76489_index;
    sn_put ^= 1;
    __dmb();
    ym2612_run(SAMPLES_PER_FRAME * AUDIO_FREQ_DIVISOR);   /* the frame's end, to core 1 */
#else
    sound_frame_end(SAMPLES_PER_FRAME * AUDIO_FREQ_DIVISOR);
#endif
    end_us += time_us_32() - te;
    if (draw) {
        gen_lines_drain();   /* the frame's last lines */
        const uint32_t tp = time_us_32();
        gen_video_post(screen_width, screen_height);
        post_us += time_us_32() - tp;
        frames_drawn++;
    }
    frame_counter++;
    m68k.cycles -= system_clock;

#ifndef GEN_YM_CORE1
    gen_link_frame_audio();   /* two-chip boards: the slave's samples into the buffers */
    if (audio_enabled)
        gen_audio_frame(ym2612_enabled ? gwenesis_ym2612_buffer : NULL, ym2612_index,
                        sn76489_enabled ? gwenesis_sn76489_buffer : NULL, sn76489_index);
    else
        gen_audio_silence();
#endif

    emu_us_last = time_us_32() - t0;
    if (emu_us_last > emu_us_max) emu_us_max = emu_us_last;
    emu_us_sum += emu_us_last;
    if (emu_us_last > 16600) frames_late++;
    frames_run++;
    stat_frames++;
}

/* the console between frames, wherever the main loop is */
static void loop_tick(void) {
    frank_prof_dump_if_done();   /* ~C prof~, ~C prof1~ */
    frank_crumb_tick();
    frank_watchdog_feed();
    frank_console_poll(NULL, NULL);
    frank_input_poll();
    gen_audio_dvi_check();
}

/* ---- the game until the menu is asked for ---- */

typedef enum { PLAY_MENU, PLAY_LOADED } play_end_t;

static play_end_t play(void) {
    gen_video_set_ui(false);
    gen_input_hold();   /* the press that closed the menu or chose the game does nothing more */
    bool combo_was = true;   /* the buttons that started the game are still down */
    uint32_t next = gen_video_frames() + 1;   /* the vertical blank the next frame starts at */
    for (;;) {
        loop_tick();
        if (pending_load[0]) {
            ym_sync();
            return PLAY_LOADED;
        }
        bool combo = gen_input_menu_combo();
        if (combo && !combo_was) {
            ym_sync();   /* the game's sound all out before the menus' */
            return PLAY_MENU;
        }
        combo_was = combo;
        /* a frame a vertical blank; behind, the next at once (and if far
         * behind, the count starts again from now) */
        frank_crumb(STAGE_WAIT, frames_run);
        while ((int32_t)(gen_video_frames() - next) < 0) ym_help();
        const int32_t behind = (int32_t)(gen_video_frames() - next);
        if (behind > 3) next = gen_video_frames();
        next++;
        run_frame(behind > 0);
    }
}

/* ---- the paused game: its picture, save states ---- */

static uint8_t *shot;              /* SHOT_W x SHOT_H colour numbers, PSRAM */
static uint8_t shot_rgb[64][3];

/* the game's last frame, as CRAM colour numbers (0..63; the borders and a
 * raster palette's colours as entry 0 and their base entry), and its
 * colours: only while the game's pixels are still there (the menus draw
 * over them) */
static void take_shot(void) {
    if (!shot) shot = frank_psram_malloc(SHOT_W * SHOT_H);
    int lines = 0;
    const uint8_t *px = gen_video_shown(&lines);
    if (!shot) return;
    memset(shot, 0, SHOT_W * SHOT_H);
    if (px) {
        const int top = (SHOT_H - lines) / 2;
        for (int y = 0; y < lines; y++)
            for (int x = 0; x < SHOT_W; x++) {
                /* (a 256-wide picture is in the middle of the frame, and as wide as the screen on it) */
                const uint8_t c = px[y * GEN_W + (screen_width == 256 ? (GEN_W - 256) / 2 + x * 256 / SHOT_W : x)];
                shot[(top + y) * SHOT_W + x] = c == GEN_BLACK ? 0 : (uint8_t)(c & 63);
            }
    }
    for (int i = 0; i < 64; i++) {
        const uint32_t c = gen_video_get_color(i);
        shot_rgb[i][0] = (uint8_t)(c >> 16), shot_rgb[i][1] = (uint8_t)(c >> 8), shot_rgb[i][2] = (uint8_t)c;
    }
}

static void slot_path(char *p, size_t n, int slot, const char *ext) {
    snprintf(p, n, GEN_DIR "/saves/%s.%d.%s", game_name, slot, ext);
}

static bool slot_thumb(int slot, uint8_t *thumb) {
    char p[200];
    FIL f;
    UINT got = 0;
    slot_path(p, sizeof p, slot, "sav");
    if (f_stat(p, NULL) != FR_OK) return false;
    slot_path(p, sizeof p, slot, "thm");
    if (f_open(&f, p, FA_READ) != FR_OK) {
        memset(thumb, 0, THUMB_W * THUMB_H);   /* a state without a picture: black */
        return true;
    }
    f_read(&f, thumb, THUMB_W * THUMB_H, &got);
    f_close(&f);
    return true;
}

typedef struct {
    int slot;
    bool ok;
} slot_job_t;

static void save_job(void *arg) {
    slot_job_t *j = arg;
    char p[200];
    FIL f;
    f_mkdir(GEN_DIR "/saves");
    slot_path(p, sizeof p, j->slot, "sav");
    if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return;
    j->ok = gen_state_save(&f);
    j->ok = f_close(&f) == FR_OK && j->ok;
}

static void load_job(void *arg) {
    slot_job_t *j = arg;
    char p[200];
    FIL f;
    slot_path(p, sizeof p, j->slot, "sav");
    if (f_open(&f, p, FA_READ) != FR_OK) return;
    j->ok = gen_state_load(&f);
    f_close(&f);
}

static bool save_slot(int slot) {
    slot_job_t j = {slot, false};
    gen_video_game_borrow(save_job, &j, ui_back);   /* the game's memory is under the menu */
    static uint8_t *thumb;   /* (19 KB: PSRAM) */
    if (!thumb) thumb = frank_psram_malloc(THUMB_W * THUMB_H);
    if (j.ok && shot && thumb) {
        char p[200];
        FIL f;
        UINT put;
        ingame_make_thumb(shot, thumb);
        slot_path(p, sizeof p, slot, "thm");
        if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
            f_write(&f, thumb, THUMB_W * THUMB_H, &put);
            f_close(&f);
        }
    }
    printf("state: saved slot %d: %s\n", slot, j.ok ? "ok" : "failed");
    return j.ok;
}

static bool load_slot(int slot) {
    slot_job_t j = {slot, false};
    gen_video_game_borrow(load_job, &j, ui_back);
    ym_sync();   /* the timers' copy from the state */
    printf("state: loaded slot %d: %s\n", slot, j.ok ? "ok" : "failed");
    return j.ok;
}

/* ---- the settings screen's hooks ---- */

static bool aout_available(int aout) {
    static const int kind[AOUT_COUNT] = {FRANK_AUDIO_AUTO, FRANK_AUDIO_HDMI, FRANK_AUDIO_I2S, FRANK_AUDIO_PWM,
                                         FRANK_AUDIO_HAT, -1};
    return kind[aout] < 0 || frank_audio_available((frank_audio_out_t)kind[aout]);
}

/* not while a game's overrides are in force: they are its own */
static void save_settings(void) {
    if (!overrides_on) settings_save();
}

static int input_present(int in) {
    if (in >= IN_USB1 && in < IN_USB1 + IN_USB_PADS) return frank_input_pad_usb_id(in - IN_USB1) != 0;
    if (in == IN_KBD) return frank_input_keyboard() != FRANK_KBD_NONE;
    return -1;   /* an NES port cannot tell */
}

static void run_settings(void) {
    settings_ui_ctx_t c = {
        .board = FRANK_BOARD_ID, .version = FW_VERSION, .apply = apply_settings,
        .apply_audio_out = apply_audio_out, .aout_available = aout_available, .save = save_settings,
        .input_present = input_present, .psram_steps = speed_psram_steps(), .flash_steps = speed_flash_steps(),
        .cpu_fixed = speed_cpu_fixed(),
    };
    const uint8_t cpu = g_set.cpu, psram = g_set.psram, flash = g_set.flash;
    settings_ui_run(&c);
    /* new clocks: from a fresh start (speed_apply), the settings saved first */
    if (g_set.cpu != cpu || g_set.psram != psram || g_set.flash != flash) {
        settings_save();
        printf("clocks: changed, restarting\n");
        frank_reboot_clean(false);
    }
}

/* ---- console ---- */

static bool load_pending(void) { return pending_load[0] != 0; }

static void cmd_load(const char *a) {
    while (*a == ' ') a++;
    snprintf(pending_load, sizeof pending_load, "%s", a);
}

static void cmd_ls(const char *a) {
    while (*a == ' ') a++;
    FFDIR d;
    FILINFO fi;
    if (f_opendir(&d, *a ? a : GEN_DIR) != FR_OK) {
        printf("ls: cannot open %s\n", *a ? a : GEN_DIR);
        return;
    }
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0])
        printf("%s%s %lu\n", fi.fname, fi.fattrib & AM_DIR ? "/" : "", (unsigned long)fi.fsize);
    f_closedir(&d);
}

static void cmd_aout(const char *a) {
    while (*a == ' ') a++;
    int k = !strcmp(a, "hdmi") ? FRANK_AUDIO_HDMI : !strcmp(a, "i2s") ? FRANK_AUDIO_I2S
          : !strcmp(a, "pwm") ? FRANK_AUDIO_PWM : FRANK_AUDIO_AUTO;
    printf("aout: %s\n", gen_audio_switch(k) ? gen_audio_name() : "not on this board");
}

static void cmd_vol(const char *a) { gen_audio_set_volume(atoi(a)); }

static void cmd_skip(const char *a) {
    g_set.frameskip = (uint8_t)(atoi(a) < 0 ? 0 : atoi(a) >= SKIP_COUNT ? SKIP_COUNT - 1 : atoi(a));
    apply_settings();
    printf("frameskip: %s\n", set_skip_names[g_set.frameskip]);
}

/* ~C state save N~ / ~C state load N~: the running game's slot N, from the
 * console (between frames, the game's memory where it runs) */
static bool in_menu;
static void cmd_state(const char *a) {
    while (*a == ' ') a++;
    const bool save = !strncmp(a, "save", 4);
    if (!running || in_menu || (!save && strncmp(a, "load", 4))) {
        printf("state: save N | load N, while a game runs\n");
        return;
    }
    slot_job_t j = {atoi(a + 4) - 1, false};   /* 1..4, as the menu numbers them */
    if (j.slot < 0 || j.slot >= INGAME_SLOTS) {
        printf("state: slots 1..%d\n", INGAME_SLOTS);
        return;
    }
    ym_sync();
    if (save) save_job(&j);
    else load_job(&j);
    ym_sync();   /* the timers' copy from the state */
    printf("state: %s slot %d: %s\n", save ? "saved" : "loaded", j.slot + 1, j.ok ? "ok" : "failed");
}

/* ~C set KEY = VALUE~: one line of the settings file, put to work and saved
 * (the clocks from the next start: ~RST~) */
static void cmd_set(const char *a) {
    char line[128];
    snprintf(line, sizeof line, "%s", a);
    if (!settings_apply_line(line)) {
        printf("set: KEY = VALUE, as /genesis/settings.ini has them\n");
        return;
    }
    apply_settings();
    printf("set: %s\n", settings_save() ? "saved" : "not saved");
}

static void cmd_prof1(const char *a) { frank_prof_start_core1((uint32_t)atoi(a)); }

static void cmd_stat(const char *a) {
    (void)a;
    const uint32_t now = time_us_32(), dt = now - stat_since_us;
    const uint32_t n = stat_frames ? stat_frames : 1;
    printf("video %s, frame %lu; %s; %lu frames, %lu.%lu fps (%lu drawn), frame avg %lu us, last %lu, worst %lu, "
           "%lu late, %lu not drawn to catch up; core 0 drew or waited for lines %lu us/frame, %lu for a free frame, %lu posting, %lu ending the sound; audio %s\n",
           frank_video_backend(), (unsigned long)gen_video_frames(), running ? game_name : "idle",
           (unsigned long)stat_frames, (unsigned long)(stat_frames * 10000000ull / (dt ? dt : 1) / 10),
           (unsigned long)(stat_frames * 10000000ull / (dt ? dt : 1) % 10), (unsigned long)frames_drawn,
           (unsigned long)(emu_us_sum / n), (unsigned long)emu_us_last, (unsigned long)emu_us_max,
           (unsigned long)frames_late, (unsigned long)frames_caught_up, (unsigned long)(render_wait_us / n), (unsigned long)(back_wait_us / n),
           (unsigned long)(post_us / n), (unsigned long)(end_us / n), gen_audio_name());
    emu_us_max = emu_us_sum = stat_frames = frames_drawn = frames_late = render_wait_us = back_wait_us = post_us = end_us = frames_caught_up = 0;
    stat_since_us = now;
    gen_audio_report();
    gen_link_report();
    frank_heap_report();
}

int main(void) {
    frank_init(FW_NAME, FW_VERSION);
    frank_crumb(STAGE_BOOT, 0);
    frank_console_add("load", cmd_load, "PATH: run a ROM from the card");
    frank_console_add("ls", cmd_ls, "[DIR]: list a directory (default /genesis)");
    frank_console_add("stat", cmd_stat, "frame timing, video and audio (since the last stat)");
    frank_console_add("vol", cmd_vol, "0..16: the volume");
    frank_console_add("aout", cmd_aout, "hdmi|i2s|pwm|auto: the sound output");
    frank_console_add("set", cmd_set, "KEY = VALUE: a setting (as settings.ini), saved");
    frank_console_add("state", cmd_state, "save N | load N: the running game's save slot N (1..4)");
    frank_console_add("prof1", cmd_prof1, "[us] sample core 1's PC (the video and the VDP's lines)");
    frank_console_add("skip", cmd_skip, "0..4: the frame skip (none, 5/6, 4/6, 3/6, 2/6 drawn)");

    /* the settings first: the clocks they choose come before everything
     * that sets its dividers from clk_sys (the video, the sound) */
    FRESULT sd = frank_sd_mount();
    printf("sd: %s (%s)\n", sd == FR_OK ? "mounted" : "no card", frank_sd_driver());
    settings_load();
    frank_watchdog_start(4000);   /* a hang at the new clocks restarts, and speed_apply goes back */
    speed_apply();

    gen_video_init();
    gen_audio_init();
    gen_video_start(core1_idle);
    frank_input_init();
    gen_link_init();   /* the sound slave, on a two-chip board */
    romdb_init();
    apply_audio_out();
    apply_settings();

    frank_boot_ok();

    gen_video_set_ui(true);
    ui_init();
    if (g_set.welcome) {
        char clocks[48];
        speed_text(clocks, sizeof clocks);
        welcome_run(FRANK_BOARD_ID, FW_VERSION, clocks);
    }
    speed_boot_done();
    stat_since_us = time_us_32();
    char path[300];
    for (;;) {
        frank_crumb(STAGE_MENU, 0);
        if (pending_load[0]) {
            snprintf(path, sizeof path, "%s", pending_load);
            pending_load[0] = 0;
        } else {
            gen_video_set_ui(true);
            browser_result_t r = browser_run(path, sizeof path, FRANK_BOARD_ID, FW_VERSION, load_pending);
            if (r == BROWSER_SETTINGS) run_settings();
            if (r != BROWSER_PLAY) continue;
        }
        settings_save();   /* where the browser was */
        gen_video_set_ui(false);   /* the arena is the game's from here */
        if (!load_rom(path)) continue;

        /* the game, and its menu whenever it is asked for */
        bool quit = false;
        while (!quit) {
            if (play() == PLAY_LOADED) {
                snprintf(path, sizeof path, "%s", pending_load);
                pending_load[0] = 0;
                if (!load_rom(path)) break;
                continue;
            }
            frank_crumb(STAGE_MENU, 1);
            in_menu = true;
            take_shot();
            gen_audio_silence();
            gen_video_game_out();   /* the menus take the whole arena */
            gen_video_set_ui(true);
            ingame_ctx_t ic = {
                .shot = shot, .rgb = (const uint8_t (*)[3])shot_rgb, .title = game_name,
                .slot_thumb = slot_thumb, .save = save_slot, .load = load_slot,
            };
            for (;;) {
                ig_result_t r = ingame_menu(&ic);
                if (r == IG_SETTINGS) {
                    run_settings();
                    continue;
                }
                gen_video_set_ui(false);
                gen_video_game_in();
                ym2612_tables_rebuild();   /* (lent to PIO video's menus) */
                in_menu = false;
                if (r == IG_RESET) genesis_init();
                if (r == IG_QUIT) quit = true;
                break;
            }
        }
        running = false;
        overrides_end();   /* the settings as they were before this game */
    }
}
