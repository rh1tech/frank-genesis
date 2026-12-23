/*
 * frank-genesis: z80-core's options (Z80_CONFIG_H; the assembler reads it too)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef GEN_Z80_CONFIG_H
#define GEN_Z80_CONFIG_H

/* 8 KB pages: the Z80's RAM twice, then the chips and the 68000's bank, which
 * take a call. Z80_LIVE: the chips are written at the Z80's time. */
#define Z80_PAGE_SHIFT  13
#define Z80_PAGE_HOLES  1
#define Z80_PAGE_TABLE  z80_pages
#define Z80_READ_TABLE  z80_pages
#define Z80_WRITE_TABLE z80_pages
#define Z80_LIVE        1
#define Z80_SMALL       1           /* SRAM is short here: 10 KB less, 5 to 10% slower */
#define Z80_READ        z80_bus_read
#define Z80_FETCH       z80_bus_read
#define Z80_OPERAND     z80_bus_read
#define Z80_WRITE       z80_bus_write
#define Z80_IN          z80_bus_in
#define Z80_OUT         z80_bus_out
#define Z80_IFF         z80_bus_iff
#define Z80_FAST        __attribute__((section(".time_critical.z80c")))

#endif
