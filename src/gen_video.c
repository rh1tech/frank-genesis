/*
 * frank-genesis — the game picture on frank-sdk's video.
 *
 * The VDP draws a frame's lines into one of two frames in the arena, each
 * line already through its palette table (gwenesis_vdp_gfx.c), so the row
 * callback hands the frame's own rows to the output: no copy. The frame is
 * posted when the emulated frame ends and shown from the next vertical
 * blank, with the palette as it was then; the VDP draws the next into the
 * other frame.
 *
 * The CRT look (frank-nes's) shows the game in 640x480 instead: each pixel
 * 2x2, the second of each pair of lines a darker copy of the first (the
 * scanline), and with the grille the columns tinted red, green, blue in
 * turn. The palette holds the frame's colours four times (three tints and
 * the dark copy, 64 entries each; entry 63 of each black), and a table from
 * the frame's pixel to two output pixels makes a line, in the line interrupt.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "gen_video.h"

#include <string.h>

#include "app/settings.h"
#include "frank/platform.h"
#include "frank/video.h"
#include "gen_host.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"

extern uint8_t gen_arena[], gen_frame0[], gen_frame1[], gen_game_mem[], gen_game_mem_end[];

#define ROW_RING 4
#ifdef GEN_NO_CRT            /* CMakeLists.txt: PIO HDMI, which has no CRT look: its 7 KB for the USB host */
#define GEN_CRT 0
#else
#define GEN_CRT 1
#endif

static uint8_t *const frames[2] = {gen_frame0, gen_frame1};
static volatile int shown = -1, pending = -1;   /* frame indices; -1 none */
static volatile int shown_voff, pending_voff;   /* the picture's first row on the screen */
static volatile int shown_lines, pending_lines; /* and how many: the rows under it are never drawn */
static volatile int shown_width, pending_width; /* 320, or 256 (H32), which is in the middle of the frame */
static int back;                                /* the frame being drawn */
static int last_width;
static volatile bool ui_want, ui_on;            /* the menus' 640x480: asked for, shown */
static volatile bool hi_want, hi_on;            /* the game in 640x480 (CRT): asked for, shown */
static volatile bool hold_lower;                /* the menus' lower half black (gen_video_game_borrow) */
static int crt_mode, crt_strength = 5;

static uint8_t pal_work[256][3];                /* the VDP's palette as it is now */
static uint8_t pal_frame[256][3];               /* as it was when the frame's picture ended */
#if GEN_CRT
static uint8_t hi_lines[ROW_RING][UI_W] __attribute__((aligned(4)));

#define CRT_SET 64   /* palette entries a set; the last one black */
typedef struct {
    uint16_t even[3][256];   /* a pixel -> two output pixels, by column % 3 */
    uint16_t odd[256];       /* the scanline */
} crt_lut_t;
#ifdef GEN_SCRATCH_TABLES    /* CMakeLists.txt: the bank is free with HSTX */
static crt_lut_t crt_luts[2] __attribute__((section(".scratch_y.crt_luts")));
#else
static crt_lut_t crt_luts[2];
#endif
static const crt_lut_t *volatile crt_shown, *volatile crt_pending;
#endif

/* ---- the output's callbacks (core 1, in the line interrupt) ---- */

/* A 256-wide picture (H32) over the line's 320, as a television shows it
 * (4:3): every fourth pixel twice */
static uint8_t wide_lines[ROW_RING][GEN_W] __attribute__((aligned(4)));
static const uint8_t *__not_in_flash_func(wide_row)(const uint8_t *s, uint32_t slot) {
    uint8_t *line = wide_lines[slot], *d = line;
    s += (GEN_W - 256) / 2;
    for (int n = 256 / 4; n; n--, d += 5, s += 4) {
        d[0] = s[0];
        d[1] = s[1];
        d[2] = s[2];
        d[3] = d[4] = s[3];
    }
    return line;
}

#if GEN_CRT
/* the game in 640x480: each pixel 2x2 through the CRT tables */
static const uint8_t *__not_in_flash_func(hi_row)(uint32_t y) {
    const int f = shown;
    const crt_lut_t *L = crt_shown;
    const int sy = (int)(y >> 1) - shown_voff;
    if (f < 0 || !L || sy < 0 || sy >= shown_lines) return NULL;
    const uint8_t *s = frames[f] + sy * GEN_W;
    if (shown_width == 256) s = wide_row(s, y & (ROW_RING - 1));
    uint16_t *d = (uint16_t *)hi_lines[y & (ROW_RING - 1)];
    if (y & 1) {
        const uint16_t *t = L->odd;
        for (int x = 0; x < GEN_W; x += 4) {
            d[x] = t[s[x]];
            d[x + 1] = t[s[x + 1]];
            d[x + 2] = t[s[x + 2]];
            d[x + 3] = t[s[x + 3]];
        }
    } else {
        const uint16_t *t0 = L->even[0], *t1 = L->even[1], *t2 = L->even[2];
        int x = 0;
        for (; x + 3 <= GEN_W; x += 3) {
            d[x] = t0[s[x]];
            d[x + 1] = t1[s[x + 1]];
            d[x + 2] = t2[s[x + 2]];
        }
        for (int p = 0; x < GEN_W; p++, x++) d[x] = (p ? t1 : t0)[s[x]];
    }
    return (const uint8_t *)d;
}

/* The frame's colours to slots (the same colour twice, one slot), the four
 * sets of them into pal, the tables into L (frank-nes's crt_build) */
static void crt_build(crt_lut_t *L, uint8_t (*pal)[3], const uint8_t (*rgb)[3], int count) {
    uint32_t col[CRT_SET - 1];
    int used = 0;
    uint8_t slot[256];
    for (int i = 0; i < count; i++) {
        const uint32_t c = (uint32_t)rgb[i][0] << 16 | (uint32_t)rgb[i][1] << 8 | rgb[i][2];
        int j = 0;
        while (j < used && col[j] != c) j++;
        if (j == used) {
            if (used < CRT_SET - 1) {
                col[used++] = c;
            } else {   /* more colours than a set holds: the nearest */
                int best = 0x7FFFFFFF;
                for (int k = 0; k < used; k++) {
                    int dr = (int)(col[k] >> 16) - rgb[i][0], dg = (int)(col[k] >> 8 & 255) - rgb[i][1],
                        db = (int)(col[k] & 255) - rgb[i][2];
                    int e = dr * dr + dg * dg + db * db;
                    if (e < best) best = e, j = k;
                }
            }
        }
        slot[i] = (uint8_t)j;
    }
    /* the sets: the line's colours brightened a little for the dark line
     * beside it; with the grille, each tint keeps its primary and dims the
     * other two */
    const int st = crt_strength;
    const int lift = 256 + st * 5, dark = 256 - st * 18;   /* /256 */
    const bool grille = crt_mode == CRT_GRILLE;
    memset(pal, 0, 256 * 3);
    for (int j = 0; j < used; j++) {
        const int c3[3] = {(int)(col[j] >> 16), (int)(col[j] >> 8 & 255), (int)(col[j] & 255)};
        for (int t = 0; t < 3; t++)
            for (int ch = 0; ch < 3; ch++) {
                int v = c3[ch] * lift >> 8;
                if (grille && ch != t) v = v * 180 >> 8;
                pal[t * CRT_SET + j][ch] = (uint8_t)(v > 255 ? 255 : v);
            }
        for (int ch = 0; ch < 3; ch++) pal[3 * CRT_SET + j][ch] = (uint8_t)(c3[ch] * dark >> 8);
    }
    /* output columns 2x and 2x + 1: tints (2p) % 3 and (2p + 1) % 3, p = x % 3 */
    for (int p = 0; p < 3; p++) {
        const int a = (2 * p) % 3 * CRT_SET, b = (2 * p + 1) % 3 * CRT_SET;
        for (int i = 0; i < 256; i++) {
            const int sl = i < count ? slot[i] : CRT_SET - 1;
            L->even[p][i] = (uint16_t)((a + sl) | (b + sl) << 8);
        }
    }
    for (int i = 0; i < 256; i++) L->odd[i] = (uint16_t)((3 * CRT_SET + (i < count ? slot[i] : CRT_SET - 1)) * 0x0101u);
}
#endif

static const uint8_t *__not_in_flash_func(row_cb)(uint32_t y) {
    if (ui_on) return y < UI_H && !(hold_lower && y >= UI_H / 2) ? gen_arena + y * UI_W : NULL;
#if GEN_CRT
    if (hi_on) return hi_row(y);
#endif
    const int f = shown;
    const int sy = (int)y - shown_voff;
    if (f < 0 || sy < 0 || sy >= shown_lines) return NULL;
    const uint8_t *s = frames[f] + sy * GEN_W;
    return shown_width == 256 ? wide_row(s, y & (ROW_RING - 1)) : s;
}

static void __not_in_flash_func(vsync_cb)(void) {
    ui_on = ui_want;   /* the same vblank as frank-sdk's mode change */
    hi_on = hi_want;
    const int p = pending;
    if (p >= 0) {
        shown_voff = pending_voff;
        shown_lines = pending_lines;
        shown_width = pending_width;
#if GEN_CRT
        if (crt_pending) crt_shown = crt_pending;
        crt_pending = NULL;
#endif
        shown = p;
        pending = -1;
    }
}

static void (*core1_idle)(void);

static void core1_main(void) {
    frank_prof_core1_init();   /* ~C prof1~: its timer interrupt on this core */
    frank_video_run(core1_idle);
}

void gen_video_init(void) {
    static const uint8_t black[256][3];
    frank_video_init();
    frank_video_set_palette(&black[0][0], 3);
    frank_video_set_row_callback(row_cb);
    frank_video_set_vsync_callback(vsync_cb);
}

void gen_video_start(void (*idle)(void)) {
    core1_idle = idle;
    frank_launch_core1(core1_main);
}

/* ---- the game ---- */

bool gen_video_back_free(void) { return pending < 0; }

uint8_t *gen_video_back(void) {
    while (pending >= 0) tight_loop_contents();   /* the other frame not on the screen yet */
    return frames[back];
}

void graphics_set_palette(uint8_t i, uint32_t c) {
    pal_work[i][0] = (uint8_t)(c >> 16);
    pal_work[i][1] = (uint8_t)(c >> 8);
    pal_work[i][2] = (uint8_t)c;
}

bool graphics_get_crt_enabled(void) { return crt_mode != CRT_OFF; }

void gen_video_color(int i, uint32_t rgb) { graphics_set_palette((uint8_t)i, rgb); }

uint32_t gen_video_get_color(int i) {
    return (uint32_t)pal_work[i][0] << 16 | (uint32_t)pal_work[i][1] << 8 | pal_work[i][2];
}

void gen_video_latch_palette(void) { memcpy(pal_frame, pal_work, sizeof pal_frame); }

void gen_video_post(int width, int lines) {
    if (width != last_width) {   /* the sides of both frames black: an H32 picture leaves them */
        memset(frames[back ^ 1], GEN_BLACK, GEN_W * GEN_H);
        last_width = width;
    }
    static uint8_t pal[256][3];
    memcpy(pal, pal_frame, sizeof pal);
    /* the shadowed copies (half) and the highlighted (half, plus half of full) */
    for (int i = 0; i < 64; i++)
        for (int c = 0; c < 3; c++) {
            pal[64 + i][c] = (uint8_t)(pal[i][c] / 2);
            pal[128 + i][c] = (uint8_t)(pal[i][c] / 2 + 127);
        }
    pal[GEN_BLACK][0] = pal[GEN_BLACK][1] = pal[GEN_BLACK][2] = 0;
#if GEN_CRT
    if (hi_want) {   /* the CRT look: its tables (the ones not on the screen) and its palette */
        static uint8_t crt_pal[256][3];
        crt_lut_t *L = &crt_luts[crt_shown == &crt_luts[0]];
        crt_build(L, crt_pal, (const uint8_t (*)[3])pal, GEN_BLACK);
        frank_video_set_palette(&crt_pal[0][0], 3);
        crt_pending = L;
    } else
#endif
    {
        frank_video_set_palette(&pal[0][0], 3);   /* (waits for the last one to be taken) */
    }
    pending_voff = (GEN_H - lines) / 2;
    pending_lines = lines;
    pending_width = width;
    __dmb();
    pending = back;
    back ^= 1;
}

void gen_video_set_crt(int mode, int strength) {
    crt_mode = mode;
    crt_strength = strength < 0 ? 0 : strength > 10 ? 10 : strength;
}

bool gen_video_crt(void) { return hi_want; }

void gen_video_blank(void) {
    pending = -1;
    shown = -1;
}

const uint8_t *gen_video_shown(int *lines) {
    const int f = shown;
    if (lines) *lines = shown_lines;
    return f < 0 ? NULL : frames[f];
}

void gen_video_wait_vblank(void) {
    uint32_t f = frank_video_frame_count();
    while (frank_video_frame_count() == f) tight_loop_contents();
}

uint32_t gen_video_frames(void) { return frank_video_frame_count(); }

/* ---- the menus ---- */

uint8_t *gen_video_arena(void) { return gen_arena; }

bool gen_video_set_ui(bool on) {
    if (on == ui_want) return true;
    /* black first: the frame of the change shows the other mode's rows */
    static const uint8_t black[256][3];
    frank_video_set_palette(&black[0][0], 3);
    gen_video_wait_vblank();
    shown = pending = -1;   /* the game's frames are in the arena: gone either way */
#if GEN_CRT
    crt_shown = crt_pending = NULL;
#endif
    last_width = 0;
    /* the CRT look is 640x480 in the game: not on PIO, whose 640x480 memory
     * is the YM2612's tables (frank_video_hires_memory) */
    const bool hi = on || (crt_mode != CRT_OFF && strcmp(frank_video_backend(), "pio") != 0);
    ui_want = on;
    hi_want = !on && hi;
    if (!frank_video_set_mode(hi ? UI_W : FRANK_VIDEO_W, hi ? UI_H : FRANK_VIDEO_H)) {
        hi_want = false;
        if (on || !frank_video_set_mode(FRANK_VIDEO_W, FRANK_VIDEO_H)) {   /* no 640x480: no CRT look */
            ui_want = !on;
            return false;
        }
    }
    gen_video_wait_vblank();   /* (the row callback follows at that vblank at the latest) */
    return true;
}

bool gen_video_ui(void) { return ui_on; }

void gen_video_set_ui_palette(const uint8_t (*rgb)[3]) { frank_video_set_palette(&rgb[0][0], 3); }

/* ---- the PIO back-end's 640x480 memory: the YM2612's tables, lent ---- */

extern uint8_t gen_ym_tables[], gen_ym_tables_end[];

void *frank_video_hires_memory(size_t n) {
    return n <= (size_t)(gen_ym_tables_end - gen_ym_tables) ? gen_ym_tables : NULL;
}

/* ---- the game's memory around the menus ---- */

#define GAME_MEM_BYTES ((size_t)(gen_game_mem_end - gen_game_mem))
static uint8_t *game_mem_aside;   /* PSRAM */
static bool game_mem_out;

void gen_video_game_out(void) {
    if (game_mem_out) return;
    if (!game_mem_aside) game_mem_aside = frank_psram_malloc(GAME_MEM_BYTES);
    if (!game_mem_aside) return;
    memcpy(game_mem_aside, gen_game_mem, GAME_MEM_BYTES);
    game_mem_out = true;
}

void gen_video_game_in(void) {
    if (!game_mem_out) return;
    memcpy(gen_game_mem, game_mem_aside, GAME_MEM_BYTES);
    game_mem_out = false;
}

void gen_video_game_borrow(void (*fn)(void *), void *arg, const uint8_t *screen) {
    if (!game_mem_out) {
        fn(arg);
        return;
    }
    hold_lower = true;   /* the game's memory is where the menus' lower half was */
    gen_video_wait_vblank();
    gen_video_game_in();
    fn(arg);
    gen_video_game_out();
    const size_t at = (size_t)(gen_game_mem - gen_arena);
    if (screen) memcpy(gen_arena + at, screen + at, (size_t)UI_W * UI_H - at);
    hold_lower = false;
}
