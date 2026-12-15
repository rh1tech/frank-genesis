/*
 * frank-genesis — the slave of FRANK Next (the SL and SB boards): the Z80, the
 * YM2612 and the SN76489, driven by the master's event stream over
 * frank-sdk's link. murmgenesis's C2 slave (slave/src/main.c) on frank-sdk:
 * the clocks, the PSRAM, the console (UART, J4) and the link's pins come
 * from the board file; frank_link_serve answers HELLO, ECHO and REBOOT,
 * this the rest (src/next/gen_link_proto.h).
 *
 * Not debugged on frank-sdk yet: it builds and follows murmgenesis step by
 * step.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdio.h>
#include <string.h>

#include "frank/link.h"
#include "frank/platform.h"
#include "gen_link_proto.h"
#include "pico/stdlib.h"
#include "slave_sound.h"

#define LINK_CTRL_TIMEOUT_US 100000u
#define ROM_BYTES (4u << 20)   /* the master's ROM buffer: every standard cartridge */

static link_session_t *ses;
#define session (*ses)
#define ctrl_rx (ses->ctrl_rx)

static uint8_t *rom_base;      /* PSRAM */
#define PSRAM_BASE rom_base
#define PSRAM_BYTES ROM_BYTES

static link_event_t __attribute__((aligned(4))) events[LINK_MAX_EVENTS];
/* chunks land in SRAM and are copied to PSRAM: no DMA into the PSRAM window */
static uint8_t __attribute__((aligned(4))) rom_chunk[LINK_ROM_CHUNK_BYTES];

uint32_t n_hello, n_rom_begin, n_rom_chunk, n_rom_chunk_bulkfail;
uint32_t n_sync;
uint32_t n_rom_end, n_frame, n_zram_block, n_zram_bulkfail, n_ev_bulkfail;
uint32_t last_chunk_off, last_chunk_len;
uint32_t rom_crc_ours, rom_crc_master, rom_crc_mismatches;
static uint32_t rom_expected_bytes;
static uint32_t rom_received_bytes;
static uint32_t frame_overflows;

/* ---- Opcode handlers ---- */

static uint32_t __attribute__((aligned(4))) zram_bitmap[LINK_ZRAM_BYTES / 32];
static uint8_t  __attribute__((aligned(4))) zram_block[LINK_ZRAM_BYTES];

/* Applied when the replay reaches LINK_EV_ZRAM_APPLY, not on arrival. */
bool            slave_zram_pending;
const uint32_t *slave_zram_bitmap_p = zram_bitmap;
const uint8_t  *slave_zram_block_p  = zram_block;

static void handle_frame(const link_hdr_t *h) {
    uint32_t count = h->arg0;
    uint32_t audio_target = h->arg1;

    if (count > LINK_MAX_EVENTS) {
        count = LINK_MAX_EVENTS;
        frame_overflows++;
    }

    /* The master follows every FRAME with a ZRAM_BLOCK control frame
     * saying whether its 68K touched Z80 RAM this frame. Driver uploads
     * are 8 KB of byte writes; as events they would swamp the ring. */
    slave_zram_pending = false;
    if (link_s_wait_ctrl(&session, LINK_CTRL_TIMEOUT_US) != LINK_OP_ZRAM_BLOCK) {
        return;
    }
    n_zram_block++;
    bool want_snapshot = link_rx_hdr(&session)->arg1 != 0;
    if (link_rx_hdr(&session)->arg0) {
        if (!link_s_bulk_recv(&session, zram_bitmap, LINK_ZRAM_BYTES / 8) ||
            !link_s_bulk_recv(&session, zram_block, LINK_ZRAM_BYTES)) {
            n_zram_bulkfail++;
            return;
        }
        slave_zram_pending = true;
    }

    /* Events arrive as one bulk transfer straight after the header. */
    if (count) {
        if (!link_s_bulk_recv(&session, events,
                              count * sizeof(link_event_t))) {
            n_ev_bulkfail++;
            return;
        }
    }

    link_frame_reply_t reply;
    memset(&reply, 0, sizeof(reply));
    reply.seq = h->seq;

    slave_sound_run_frame(events, count, (int)audio_target, &reply);

    reply.zram_bytes = want_snapshot ? LINK_ZRAM_BYTES : 0;
    reply.overflows  = frame_overflows;

    if (!link_s_send_ctrl(&session, LINK_OP_FRAME_ACK, 0, 0,
                          &reply, sizeof(reply))) {
        return;
    }

    /* Then the payload, in the order the reply describes: YM samples,
     * PSG samples, Z80 RAM. */
    if (reply.ym_samples) {
        link_s_bulk_send(&session, slave_ym2612_buffer_mem,
                         reply.ym_samples * sizeof(int16_t));
    }
    if (reply.sn_samples) {
        link_s_bulk_send(&session, slave_sn76489_buffer_mem,
                         reply.sn_samples * sizeof(int16_t));
    }
    if (reply.zram_bytes) {
        link_s_bulk_send(&session, slave_zram(), LINK_ZRAM_BYTES);
    }
}

static void handle_rom_chunk(const link_hdr_t *h) {
    uint32_t offset = h->arg0;
    uint32_t len    = h->arg1;

    if (len > LINK_ROM_CHUNK_BYTES) len = LINK_ROM_CHUNK_BYTES;

    n_rom_chunk++;
    last_chunk_off = offset;
    last_chunk_len = len;

    bool ok = link_s_bulk_recv(&session, rom_chunk, LINK_ALIGN4(len));
    if (!ok) n_rom_chunk_bulkfail++;

    if (ok && offset + len <= PSRAM_BYTES) {
        memcpy(PSRAM_BASE + offset, rom_chunk, len);
        rom_received_bytes = offset + len;
    }

    link_s_send_ctrl(&session, LINK_OP_ROM_CHUNK_ACK,
                     rom_received_bytes, ok ? 0 : 1, NULL, 0);
}

static void serve_one(void) {
    /* frank-sdk answers HELLO, ECHO and REBOOT itself */
    const uint16_t op = frank_link_serve(ses, 1000000, FW_NAME " " FW_VERSION);
    if (op < LINK_OP_USER) return;
    const link_hdr_t *h = link_rx_hdr(&session);
    switch (op) {
    case LINK_OP_PING:
        link_s_send_ctrl(&session, LINK_OP_PONG, h->arg0, 0, NULL, 0);
        break;

    case LINK_OP_RESET:
        slave_sound_reset();
        frame_overflows = 0;
        link_s_send_ctrl(&session, LINK_OP_RESET_ACK, 0, 0, NULL, 0);
        break;

    case LINK_OP_CONFIG: {
        link_sound_config_t cfg;
        memcpy(&cfg, ctrl_rx + sizeof(link_hdr_t), sizeof(cfg));
        slave_sound_config(&cfg);
        link_s_send_ctrl(&session, LINK_OP_CONFIG_ACK, 0, 0, NULL, 0);
        break;
    }

    case LINK_OP_ROM_BEGIN:
        n_rom_begin++;
        rom_expected_bytes = h->arg0;
        rom_received_bytes = 0;
        slave_sound_reset();
        link_s_send_ctrl(&session, LINK_OP_ROM_BEGIN_ACK,
                         PSRAM_BYTES, 0, NULL, 0);
        break;

    case LINK_OP_ROM_CHUNK:
        handle_rom_chunk(h);
        break;

    case LINK_OP_ROM_END: {
        n_rom_end++;
        slave_rom_set(PSRAM_BASE, rom_received_bytes);
        /* CRC the image as stored, so a corrupted upload is caught here
         * rather than as mysteriously wrong music later. */
        uint32_t crc = link_crc32(PSRAM_BASE, rom_received_bytes);

        /* The master rejects the upload if this disagrees with its own
         * CRC, and retries — so a CRC that is intermittently wrong shows
         * up as an endless re-upload loop rather than as a bad ROM.
         * Record both values to tell a transfer fault from a PSRAM
         * readback fault. */
        rom_crc_ours   = crc;
        rom_crc_master = h->arg0;
        if (crc != h->arg0) rom_crc_mismatches++;

        slave_sound_reset();
        link_s_send_ctrl(&session, LINK_OP_ROM_END_ACK, crc,
                         rom_received_bytes, NULL, 0);
        break;
    }

    case LINK_OP_FRAME:
        n_frame++;
        handle_frame(h);
        break;

    case LINK_OP_SYNC: {
        /* Mid-frame: replay what the master has emitted so far, then
         * answer with the Z80 RAM byte it is about to read. Keeps the
         * 68K's view of the sound driver's replies in step with the
         * single-chip build, where the Z80 has already run this far. */
        uint32_t count   = h->arg0;
        bool     no_peek = (h->arg1 & LINK_SYNC_NO_PEEK) != 0;
        uint16_t offset  = (uint16_t)(h->arg1 & (LINK_ZRAM_BYTES - 1));
        n_sync++;

        if (count > LINK_MAX_EVENTS) count = LINK_MAX_EVENTS;
        if (count && !link_s_bulk_recv(&session, events,
                                       count * sizeof(link_event_t))) {
            n_ev_bulkfail++;
            break;
        }

        if (no_peek) {
            /* The master only wants these replayed, so let it go before
             * doing the work: on a DAC-heavy game the replay is most of
             * a millisecond and it was blocking the master's core 1. */
            link_s_send_ctrl(&session, LINK_OP_SYNC_ACK, 0, 0, NULL, 0);
            slave_sound_chunk(events, count);
        } else {
            slave_sound_chunk(events, count);
            link_s_send_ctrl(&session, LINK_OP_SYNC_ACK,
                             slave_zram_peek(offset), 0, NULL, 0);
        }
        break;
    }

    default:
        break;
    }
}

static void cmd_stat(const char *a) {
    (void)a;
    printf("slave: %lu frames, %lu syncs, %lu overflows; ROM %lu of %lu bytes, CRC ours %08lx master %08lx; "
           "bulk fails: ROM %lu, ZRAM %lu, events %lu\n",
           (unsigned long)n_frame, (unsigned long)n_sync, (unsigned long)frame_overflows,
           (unsigned long)rom_received_bytes, (unsigned long)rom_expected_bytes, (unsigned long)rom_crc_ours,
           (unsigned long)rom_crc_master, (unsigned long)n_rom_chunk_bulkfail, (unsigned long)n_zram_bulkfail,
           (unsigned long)n_ev_bulkfail);
}

int main(void) {
    frank_init(FW_NAME, FW_VERSION);
    frank_console_add("stat", cmd_stat, "the link's counters");
    rom_base = frank_psram_malloc(ROM_BYTES);
    printf("slave: PSRAM ROM buffer %s\n", rom_base ? "ok" : "MISSING");
    ses = frank_link_init();   /* bus A in, bus B out, FS an input on this side */
    /* fail fast: the master gives each step 100 ms, the slave the same, so a
     * glitch costs one frame, not seconds */
    session.handshake_timeout_us = LINK_CTRL_TIMEOUT_US;
    slave_sound_init();
    frank_watchdog_start(8000);
    frank_boot_ok();
    printf("slave: serving, %lu KiB/s\n", (unsigned long)(link_byte_rate(ses->link) / 1024));
    for (;;) {
        frank_crumb_tick();
        frank_watchdog_feed();
        frank_console_poll(NULL, NULL);
        if (link_fs_get(ses->link)) {   /* the master asks for a fresh start */
            printf("slave: FS reset from the master\n");
            frank_reboot_clean(false);
        }
        serve_one();
    }
}
