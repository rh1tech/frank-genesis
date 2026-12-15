/*
 * frank-genesis — the sound link's protocol (FRANK Next: the master emulates
 * the 68000 and the VDP, the slave the Z80, the YM2612 and the SN76489), on
 * frank-sdk's link (frank/link.h: its frames, HELLO, bulk transfers). From
 * murmgenesis's C2 port (link/link_proto.h): its operations from
 * LINK_OP_USER up, its event stream and payloads.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "frank/link.h"

enum {
    LINK_OP_RESET         = LINK_OP_USER + 0x10,  /* M->S: reset the Z80 and the sound chips */
    LINK_OP_RESET_ACK     = LINK_OP_USER + 0x11,
    LINK_OP_CONFIG        = LINK_OP_USER + 0x12,  /* M->S: payload link_sound_config_t */
    LINK_OP_CONFIG_ACK    = LINK_OP_USER + 0x13,
    /* ROM upload: BEGIN arg0 = total bytes; CHUNK arg0 = offset, arg1 = length,
     * the chunk follows as bulk; END arg0 = CRC-32 of the whole ROM */
    LINK_OP_ROM_BEGIN     = LINK_OP_USER + 0x20,
    LINK_OP_ROM_BEGIN_ACK = LINK_OP_USER + 0x21,
    LINK_OP_ROM_CHUNK     = LINK_OP_USER + 0x22,
    LINK_OP_ROM_CHUNK_ACK = LINK_OP_USER + 0x23,
    LINK_OP_ROM_END       = LINK_OP_USER + 0x24,
    LINK_OP_ROM_END_ACK   = LINK_OP_USER + 0x25,  /* S->M: arg0 = the CRC the slave saw */
    /* steady state: FRAME arg0 = event count, arg1 = the audio target; the
     * events follow as bulk. FRAME_ACK: link_frame_reply_t, then the samples
     * (and the Z80 RAM) as bulk */
    LINK_OP_FRAME         = LINK_OP_USER + 0x30,
    LINK_OP_FRAME_ACK     = LINK_OP_USER + 0x31,
    /* right after FRAME: arg0 = 1 when a Z80 RAM block follows (the dirty
     * bitmap, then 8 KB), arg1 = 1 to ask for a Z80 RAM snapshot back */
    LINK_OP_ZRAM_BLOCK    = LINK_OP_USER + 0x32,
    /* mid-frame: the events so far replayed now; arg0 = count, arg1 = the
     * Z80 RAM byte wanted (| LINK_SYNC_NO_PEEK: none); the ack's arg0 is it */
    LINK_OP_SYNC          = LINK_OP_USER + 0x34,
    LINK_OP_SYNC_ACK      = LINK_OP_USER + 0x35,
    LINK_OP_PING          = LINK_OP_USER + 0x40,
    LINK_OP_PONG          = LINK_OP_USER + 0x41,
};
#define LINK_SYNC_NO_PEEK 0x00010000u
#define LINK_HANDSHAKE_TIMEOUT_US 2000000u

/* =====================================================================
 * The event stream
 *
 * Every master-side write that reaches the sound subsystem becomes one
 * of these, tagged with the 68K master cycle count at which it happened.
 * The slave replays them in timestamp order, which is what makes running
 * a frame late equivalent to running inline — the chips see the same
 * writes at the same emulated times either way.
 *
 * 8 bytes each. At a worst-case ~2000 events per frame that is 16 KB,
 * against a 48 MB/s link.
 * ===================================================================== */
enum {
    LINK_EV_YM_WRITE     = 0x01,  /* addr = port (0..3), val = data       */
    LINK_EV_PSG_WRITE    = 0x02,  /* val = data                           */
    LINK_EV_ZRAM_WRITE   = 0x03,  /* addr = offset & 0x1FFF, val = data   */
    LINK_EV_BANK_WRITE   = 0x04,  /* val = bank register bit              */
    LINK_EV_BUSREQ       = 0x05,  /* val = 1 request, 0 release           */
    LINK_EV_RESET_LINE   = 0x06,  /* val = 1 released, 0 asserted         */
    LINK_EV_IRQ          = 0x07,  /* val = 1 assert, 0 clear              */
    LINK_EV_RUN_UNTIL    = 0x08,  /* time marker: run the Z80 to `cycles` */
    LINK_EV_ZRAM_APPLY   = 0x09,  /* apply the frame's ZRAM block here.
                                   * Emitted at the cycle of the first
                                   * write that overflowed the event
                                   * budget, so the block's bytes land
                                   * at the point in the frame they were
                                   * actually written rather than before
                                   * the Z80 has run at all.            */
};

typedef struct __attribute__((packed)) {
    uint32_t cycles;   /* m68k_cycles_master() when this happened */
    uint8_t  type;     /* LINK_EV_*                               */
    uint8_t  val;
    uint16_t addr;
} link_event_t;

/* ---- Payload: emulation settings the slave needs ----
 *
 * Mirrors the master's settings so muting and the Z80 enable flag behave
 * identically on both halves. Sent on ROM load and whenever settings
 * change. */
typedef struct __attribute__((packed)) {
    uint8_t  z80_enabled;
    uint8_t  fm_enabled;
    uint8_t  dac_enabled;
    uint8_t  psg_enabled;
    uint8_t  channel_mask;     /* bit per FM channel, as g_settings   */
    uint8_t  region_pal;
    uint16_t reserved;
    uint32_t samples_per_frame;  /* 888 for NTSC                      */
    uint32_t audio_freq_divisor;
} link_sound_config_t;

/* ---- Payload: what came back with LINK_OP_FRAME_ACK ----
 *
 * The slave returns the two chip buffers raw and mono, exactly as the
 * chips rendered them, rather than a mixed stereo frame.
 *
 * Mixing on the slave looked cheaper but is wrong here: audio.c's
 * audio_submit() mixes, applies master_volume, time-stretches the frame
 * to 888 samples against the *measured* wall-clock interval between
 * submissions, duplicates to stereo and applies the startup mute. All of
 * that is master-side state — the slave has no idea how long the
 * master's last frame took. Returning raw buffers leaves audio.c
 * untouched and costs the same bytes on the wire. */
typedef struct __attribute__((packed)) {
    uint32_t seq;              /* which frame these samples belong to  */
    uint32_t ym_samples;       /* mono int16 samples that follow       */
    uint32_t sn_samples;       /* mono int16 samples, after the YM set  */
    uint32_t zram_bytes;       /* 8192, or 0 if unchanged this frame   */
    uint32_t z80_cycles;       /* how far the slave's Z80 actually ran */
    uint32_t foreign_reads;    /* Z80 reads into 68K space we can't serve */
    uint32_t foreign_writes;
    uint32_t overflows;        /* frames whose event list was truncated */
    uint32_t ym_status;        /* the real chip's status byte, for auditing
                                * the master's timer shadow against it   */
    /* Where the Z80 reached outside anything the slave can serve. The
     * region decides the fix: 68K work RAM wants a mirror, I/O or VDP
     * would want something else entirely. */
    /* Packed Z80 registers for the differential test: pc|sp, af|bc,
     * de|hl, ix|iy, bank, zclk. A hash says the two diverged; this says
     * which register did. */
    uint32_t z80_dbg[6];
    uint32_t z80_sig;          /* per-frame Z80 state signature, for the
                                * differential test against the master  */
    uint32_t foreign_last_addr;
    uint32_t foreign_min_addr;
    uint32_t foreign_max_addr;
} link_frame_reply_t;

/* Z80 RAM is 8 KB; the snapshot is the whole thing. */
#define LINK_ZRAM_BYTES     8192u

/* NTSC is 888 samples per frame per chip. The bulk audio payload is two
 * mono int16 buffers, YM first then PSG. */
#define LINK_MAX_SAMPLES    1024u
#define LINK_AUDIO_BYTES    (LINK_MAX_SAMPLES * 2u * sizeof(int16_t))

/* Upper bound on events in one frame. A frame that would exceed this is
 * truncated rather than dropped, and the overflow is counted — losing
 * the tail of a frame's writes degrades sound, whereas losing frame
 * alignment desynchronises the whole stream. */
#define LINK_MAX_EVENTS     2048u   /* frank-genesis: 4096 in murmgenesis; the master's SRAM is the arena's */
#define LINK_EVENT_BYTES    (LINK_MAX_EVENTS * sizeof(link_event_t))

/* ROM upload chunk.
 *
 * 16 KiB, not the Z80 bank size of 32 KiB: both halves now stage chunks
 * through SRAM rather than letting DMA touch the PSRAM XIP window, and
 * the master cannot spare 32 KiB of static buffer on top of the
 * emulator's own footprint. Only affects how many handshakes a one-time
 * upload costs. */
#define LINK_ROM_CHUNK_BYTES (4u * 1024u)   /* frank-genesis: 16 KB in murmgenesis (SRAM) */

/* The PIO FIFOs are 32 bits wide and autopull/autopush are word-sized,
 * so every bulk length must be a whole number of words. Sample counts
 * are not naturally aligned, so both sides round the same way from the
 * same count in the reply and stay in step. Buffers therefore need two
 * bytes of slack past the largest count they will ever carry. */

