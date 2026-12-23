/*
Gwenesis : Genesis & megadrive Emulator.

This program is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version.
This program is distributed in the hope that it will be useful, but WITHOUT
ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
You should have received a copy of the GNU General Public License along with
this program. If not, see <http://www.gnu.org/licenses/>.

__author__ = "bzhxx"
__contact__ = "https://github.com/bzhxx"
__license__ = "GPLv3"

*/
#include <stdio.h>
#include <stdint.h>
#include <assert.h>
#include "Z80.h"
#include "z80inst.h"
#include "z80_benchmark.h"
#include "m68k.h"
#include "gwenesis_bus.h"
#include "ym2612.h"
#include "gwenesis_sn76489.h"
#include "gwenesis_savestate.h"

/* Set to 1 to use ARM assembly Z80 core, 0 for C core */
#define USE_Z80_ARM_ASM 1

#ifdef GEN_Z80_CORE            /* z80-core (cpus/z80_core), else fMSX's with the ARM assembly */
#include "z80_core.h"
#undef USE_Z80_ARM_ASM
#define USE_Z80_ARM_ASM 0
#endif

#if USE_Z80_ARM_ASM
#include "z80_arm.h"
#endif

/* Always optimize Z80 functions for speed - critical path */
#pragma GCC optimize("Ofast")

static volatile int bus_ack = 0;
static volatile int reset = 0;
static volatile int reset_once = 0;
volatile int zclk = 0;
static int initialized = 0;

unsigned char *Z80_RAM;

/* Z80 ROM bank cache (frank-genesis): 1 KB pages of the 68000's address
 * space, direct mapped (8 KB of SRAM). murmgenesis cached two
 * whole 32 KB banks (64 KB), each miss a 32 KB copy from PSRAM: a sample
 * streamed through the bank window (a fighting game's voices) changes bank
 * often, and each change cost that copy. A page miss copies 1 KB. (8 of
 * them: a sample streams through one page at a time) */
#define BANK_PAGE_SHIFT 10
#define BANK_PAGE_SIZE (1u << BANK_PAGE_SHIFT)
#define Z80_PAGES 8
static uint8_t __attribute__((aligned(4))) z80_page_cache[Z80_PAGES][BANK_PAGE_SIZE];
static int32_t z80_page_tags[Z80_PAGES];   /* the page number held, -1 none */
void z80_bank_cache_invalidate(void);

/* Make cpu and current_timeslice globally accessible for assembly optimization */
Z80 cpu;
int current_timeslice = 0;

#ifdef GEN_Z80_CORE
/* The registers are in z80-core's structure; `cpu`, fMSX's, has them only for a
 * saved state (its layout is the save files') and for the slave's checks. */
static z80_t z;
uint8_t *z80_pages[8];          /* 8 KB each: the Z80's RAM twice, NULL: a call */

static void z80_regs_store(void) {
    cpu.AF.W = z.af.w;  cpu.BC.W = z.bc.w;  cpu.DE.W = z.de.w;  cpu.HL.W = z.hl.w;
    cpu.AF1.W = z.af_alt.w;  cpu.BC1.W = z.bc_alt.w;  cpu.DE1.W = z.de_alt.w;  cpu.HL1.W = z.hl_alt.w;
    cpu.IX.W = z.ix.w;  cpu.IY.W = z.iy.w;  cpu.SP.W = z.sp.w;
    cpu.I = z.i;
    cpu.R = z.r;
    /* fMSX's PC stays at the HALT, z80-core's is past it */
    cpu.PC.W = (word)(z.pc.w - (z.state & Z80_HALTED ? 1 : 0));
    cpu.IFF = (byte)((z.state & Z80_IFF1 ? IFF_1 : 0) | (z.state & Z80_IFF2 ? IFF_2 : 0) |
                     (z.state & Z80_HALTED ? IFF_HALT : 0) |
                     (z.im == 1 ? IFF_IM1 : z.im == 2 ? IFF_IM2 : 0));
    cpu.IRequest = z.irq == Z80_IRQ_NONE ? INT_NONE : INT_IRQ;
}

static void z80_regs_load(void) {
    z.af.w = cpu.AF.W;  z.bc.w = cpu.BC.W;  z.de.w = cpu.DE.W;  z.hl.w = cpu.HL.W;
    z.af_alt.w = cpu.AF1.W;  z.bc_alt.w = cpu.BC1.W;  z.de_alt.w = cpu.DE1.W;  z.hl_alt.w = cpu.HL1.W;
    z.ix.w = cpu.IX.W;  z.iy.w = cpu.IY.W;  z.sp.w = cpu.SP.W;
    z.i = cpu.I;
    z.r = cpu.R;
    z.pc.w = (word)(cpu.PC.W + (cpu.IFF & IFF_HALT ? 1 : 0));
    z.state = (uint8_t)((cpu.IFF & (IFF_1 | IFF_EI) ? Z80_IFF1 : 0) | (cpu.IFF & IFF_2 ? Z80_IFF2 : 0) |
                        (cpu.IFF & IFF_HALT ? Z80_HALTED : 0));
    z.im = cpu.IFF & IFF_IM2 ? 2 : cpu.IFF & IFF_IM1 ? 1 : 0;
    z.irq = cpu.IRequest == INT_NONE ? Z80_IRQ_NONE : Z80_IRQ(0xFF);
}
#define RESET_CPU() z80_core_reset(&z)
#else
#define z80_regs_store() do { } while (0)
#define z80_regs_load() do { } while (0)
#define RESET_CPU() ResetZ80(&cpu)
void ResetZ80(register Z80 *R);
#endif

#define Z80_INST_DISABLE_LOGGING 1

#if !Z80_INST_DISABLE_LOGGING
#include <stdarg.h>
void z80_log(const char *subs, const char *fmt, ...) {
  extern int frame_counter;
  extern int scan_line;

  va_list va;

  printf("%06d:%03d :[%s]", frame_counter, scan_line, subs);

  va_start(va, fmt);
  vfprintf(stdout, fmt, va);
  va_end(va);
  printf("\n");
}
#else
	#define z80_log(...)  do {} while(0)
#endif

// Bank register used by Z80 to access M68K Memory space 1 BANK=32KByte
volatile int Z80_BANK;


void z80_start() {
    z80_benchmark_init();
    cpu.IPeriod = 1;
    cpu.ICount = 0;
    cpu.Trace = 0;
    cpu.Trap = 0x0009;
    RESET_CPU();
    reset=1;
    reset_once=0;
    bus_ack=0;
    zclk=0;
    /* The bank register is part of the Z80 subsystem's reset state.
     *
     * It is BSS, so on the master it happens to be zero for the first
     * game and nobody noticed it is never cleared. The C2 slave does not
     * reboot between ROM loads, so it inherited the previous game's
     * bank: its Z80 then read ROM through the wrong 32 KB window from
     * the very first frame, took a different branch, and diverged —
     * while every register and the cycle count still matched exactly,
     * which is what made this so hard to see. Loading a second game on
     * the master without a reboot has the same latent bug. */
    Z80_BANK = 0;
    z80_bank_cache_invalidate();  /* Invalidate cache on start */
}

void z80_pulse_reset() {
  RESET_CPU();
  z80_bank_cache_invalidate();  /* Invalidate cache on reset */
}

/* External Z80 enable flag from main.c */
extern bool z80_enabled;

/* Z80 cycles actually asked for and actually executed, cumulative.
 * Shared by both halves, so master-local and slave-side rates can be
 * compared directly: a slave that executes fewer cycles per frame is a
 * music driver that ticks slower. */
#ifdef SOUND_CAPTURE
uint32_t z80_cycles_req, z80_cycles_exec, z80_run_calls;
#define Z80_COUNT(x) do { x; } while (0)
#else
#define Z80_COUNT(x) do { } while (0)
#endif

volatile uint32_t z80_live[4];

void z80_run(int target) {
    Z80_COUNT(z80_run_calls++);

  // Skip Z80 execution if disabled (for performance)
  if (!z80_enabled) {
    zclk = target;  // Advance clock without execution
    return;
  }

  // we are in advance,nothind to do
  current_timeslice = 0;
  if (zclk >= target) {
 // z80_log("z80_skip time","%1d%1d%1d||zclk=%d,tgt=%d",reset_once,bus_ack,reset, zclk, target);
    return;
  }

  current_timeslice = target - zclk;

  /* If we have less than one Z80 cycle worth of time, do nothing and
     accumulate until we can run at least 1 cycle. This avoids calling the
     core with RunCycles=0 on very small sync deltas. */
  if (current_timeslice < Z80_FREQ_DIVISOR) {
    return;
  }

  int rem = 0;
  if ((reset_once == 1) && (bus_ack == 0) && (reset == 0)) {

    /* If Z80 is HALTed and no interrupt is pending, it effectively just burns
       cycles until an interrupt arrives. Fast-forward time without executing. */
#ifdef GEN_Z80_CORE
    if ((z.state & Z80_HALTED) && z.irq == Z80_IRQ_NONE) {
#else
    if ((cpu.IFF & IFF_HALT) && (cpu.IRequest == INT_NONE)) {
#endif
      zclk = target;
      return;
    }

    int cycles_to_run = current_timeslice / Z80_FREQ_DIVISOR;
    Z80_COUNT(z80_cycles_req += (uint32_t)cycles_to_run);
    Z80_COUNT(z80_cycles_exec += (uint32_t)cycles_to_run);
#if Z80_BENCHMARK
    uint64_t bench_start = z80_benchmark_start();
#endif

   // z80_log("z80_run", "%1d%1d%1d||zclk=%d,tgt=%d",reset_once, bus_ack, reset, zclk, target);
#ifdef GEN_Z80_CORE
    rem = z80_core_run(&z, cycles_to_run);
#elif USE_Z80_ARM_ASM
    rem = z80_arm_exec(cycles_to_run);
#else
    rem = ExecZ80(&cpu, cycles_to_run);
#endif

#if Z80_BENCHMARK
    z80_benchmark_end(bench_start, cycles_to_run - rem);
#endif
  }

  Z80_COUNT(z80_cycles_exec -= (uint32_t)rem);
  /* Live snapshot for diagnosis: where the driver is, and whether it can
   * take the 60 Hz interrupt an SMPS driver ticks on. */
#ifdef GEN_Z80_CORE
  z80_live[0] = z.pc.w;
  z80_live[1] = z.state;
  z80_live[2] = z.irq;
#else
  z80_live[0] = cpu.PC.W;
  z80_live[1] = cpu.IFF;
  z80_live[2] = (uint32_t)cpu.IRequest;
#endif
  z80_live[3] = (uint32_t)(bus_ack | (reset << 1) | (reset_once << 2));

  zclk = target - rem * Z80_FREQ_DIVISOR;
}

/* Per-frame signature of the Z80's architectural state.
 *
 * The point is differential testing: the same ROM run with the Z80 on
 * the master (known good) and on the slave must produce the same
 * sequence of these. The first frame where they differ localises the
 * divergence exactly, instead of inferring a cause from how the audio
 * sounds. Registers plus the bank register only — no host pointers or
 * cycle counters, which legitimately differ between the two builds. */
uint32_t z80_state_signature(void) {
    uint32_t h = 2166136261u;
    z80_regs_store();
#define SIGMIX(v) do { h ^= (uint32_t)(v); h *= 16777619u; } while (0)
    SIGMIX(cpu.PC.W);  SIGMIX(cpu.SP.W);
    SIGMIX(cpu.AF.W);  SIGMIX(cpu.BC.W);
    SIGMIX(cpu.DE.W);  SIGMIX(cpu.HL.W);
    SIGMIX(cpu.IX.W);  SIGMIX(cpu.IY.W);
    SIGMIX(cpu.AF1.W); SIGMIX(cpu.BC1.W);
    SIGMIX(cpu.DE1.W); SIGMIX(cpu.HL1.W);
    SIGMIX(cpu.IFF);   SIGMIX(cpu.I);
    SIGMIX(Z80_BANK);
#undef SIGMIX
    return h;
}

void z80_state_regs(uint32_t out[6]) {
    z80_regs_store();
    out[0] = (uint32_t)cpu.PC.W | ((uint32_t)cpu.SP.W << 16);
    out[1] = (uint32_t)cpu.AF.W | ((uint32_t)cpu.BC.W << 16);
    out[2] = (uint32_t)cpu.DE.W | ((uint32_t)cpu.HL.W << 16);
    out[3] = (uint32_t)cpu.IX.W | ((uint32_t)cpu.IY.W << 16);
    out[4] = (uint32_t)Z80_BANK;
    out[5] = (uint32_t)zclk;
}

void z80_sync(void) {
  /*
  get M68K cycles 
  Execute cycles on z80 to sync with m68K
  */

  z80_run(m68k_cycles_master());
}

void z80_set_memory(unsigned char *buffer)
{
    Z80_RAM = buffer;
#ifdef GEN_Z80_CORE
    z80_pages[0] = z80_pages[1] = buffer;
#endif
    initialized = 1;
}

uint32_t z80_ctrl_busreq, z80_ctrl_busrel, z80_ctrl_reset_assert, z80_ctrl_reset_release;

void z80_write_ctrl(unsigned int address, unsigned int value) {
  z80_sync();

  if (address == 0x1100) { if (value) z80_ctrl_busreq++; else z80_ctrl_busrel++; }
  else if (address == 0x1200) { if (value == 0) z80_ctrl_reset_assert++; else z80_ctrl_reset_release++; }


  if (address == 0x1100) // BUSREQ
  {
    // Bus request. Z80 bus on hold.
    if (value) {
      bus_ack = 1;


    // Bus request cancel. Z80 runs.
    } else {
            bus_ack = 0;
    }

  } else if (address == 0x1200) // RESET
  {
    /* The Z80 is held in reset while this line is low and starts from its
     * reset state when it goes high. Only the low->high edge restarts it.
     *
     * Pulsing on every write instead meant a game that keeps writing 1 —
     * which is normal, it is part of the usual sound handshake — restarted
     * the Z80 continuously. Measured on Ultimate Mortal Kombat 3: 1656
     * writes in 15 seconds, so the sound driver was reset 110 times a
     * second and never ran long enough to play anything. Its YM traffic
     * was 985 writes and 116 DAC writes in 20 s against Comix Zone's
     * 375884 and 88684. */
    if (value == 0) {
      reset = 1;
    } else {
      if (reset) {
        z80_pulse_reset();
        reset_once = 1;
      }
      reset = 0;
    }
  }
}

unsigned int z80_read_ctrl(unsigned int address) {

  z80_sync();

  if (address == 0x1100) {

    z80_log(__FUNCTION__,"RUNNING = %d ", bus_ack ? 0 : 1);
    return bus_ack == 1 ? 0 : 1;

  } else if (address == 0x1101) {
    return 0x00;

  } else if (address == 0x1200) {

    z80_log(__FUNCTION__,"RESET = %d ", reset );
    return reset;

  } else if (address == 0x1201) {
    return 0x00;
  }
  return 0xFF;
}

void z80_irq_line(unsigned int value)
{
    if (reset_once == 0) return;
#ifdef GEN_Z80_CORE
    z.irq = value ? Z80_IRQ(0xFF) : Z80_IRQ_NONE;
    return;
#endif

    if (value)
        cpu.IRequest = INT_IRQ;
    else
        cpu.IRequest = INT_NONE;

    z80_log(__FUNCTION__,"Interrupt = %d ", value);

}

#if 0

word z80_get_reg(int reg_i) {
    switch(reg_i) {
        case 0: return cpu.AF.W; break;
        case 1: return cpu.BC.W; break;
        case 2: return cpu.DE.W; break;
        case 3: return cpu.HL.W; break;
        case 4: return cpu.IX.W; break;
        case 5: return cpu.IY.W; break;
        case 6: return cpu.PC.W; break;
        case 7: return cpu.SP.W; break;
    }
}
#endif

/********************************************
 * Z80 Bank
 ********************************************/

/* Invalidate the Z80 bank cache (call on reset or DMA) */
void z80_bank_cache_invalidate(void) {
    for (int i = 0; i < Z80_PAGES; i++) z80_page_tags[i] = -1;
}

unsigned int zbankreg_mem_r8(unsigned int address)
{
      z80_log(__FUNCTION__,"Z80 bank read pointer : %06x", Z80_BANK);

    return Z80_BANK;
}

/* Make this function non-inline and non-static so assembly can call it */
void zbankreg_mem_w8(unsigned int value) {
  Z80_BANK >>= 1;
  Z80_BANK |= (value & 1) << 8;
  z80_log(__FUNCTION__,"Z80 bank points to: %06x", Z80_BANK << 15);
  /* No need to invalidate - 2-way cache handles bank switching */
  return;
}

/* Make these functions non-inline and non-static so assembly can call them */
unsigned int zbank_mem_r8(unsigned int address)
{
    address &= 0x7FFF;
    
    /* Check if we're reading from ROM (bank in ROM range) */
    unsigned int full_addr = address | (Z80_BANK << 15);
    if (full_addr < 0x400000) {
        /* ROM read (frank-genesis's ROM buffer is 4 MB) - the page cache,
         * filled from PSRAM on a miss */
        extern unsigned char* ROM_DATA;
        const int32_t page = (int32_t)(full_addr >> BANK_PAGE_SHIFT);
        uint8_t *line = z80_page_cache[page & (Z80_PAGES - 1)];
        if (z80_page_tags[page & (Z80_PAGES - 1)] != page) {
            const uint32_t *src = (const uint32_t *)(ROM_DATA + ((uint32_t)page << BANK_PAGE_SHIFT));
            uint32_t *dst = (uint32_t *)line;
            for (unsigned i = 0; i < BANK_PAGE_SIZE / 4; i++) dst[i] = src[i];
            z80_page_tags[page & (Z80_PAGES - 1)] = page;
        }
        /* Read from cache with byte swap for big-endian ROM */
        return line[(full_addr & (BANK_PAGE_SIZE - 1)) ^ 1];
    }
    
    /* Non-ROM access (RAM mirror, etc) - use slow path */
    z80_log(__FUNCTION__,"Z80 bank read: %06x", full_addr);
    return m68k_read_memory_8(full_addr);
}

void zbank_mem_w8(unsigned int address, unsigned int value) {
  address &= 0x7FFF;
  address |= (Z80_BANK << 15);

  z80_log(__FUNCTION__,"Z80 bank write %06x: %02x", address, value);
  m68k_write_memory_8(address, value);

}

// TODO ??
/*
unsigned int zvdp_mem_r8(unsigned int address)
{
    if (address >= 0x7F00 && address < 0x7F20)
        return vdp_mem_r8(address);
    return 0xFF;
}

void zvdp_mem_w8(unsigned int address, unsigned int value)
{
    if (address >= 0x7F00 && address < 0x7F20)
        vdp_mem_w8(address, value);
}

*/

word LoopZ80(register Z80 *R)
{
    return 0;
}

#ifdef GEN_Z80_CORE
/* What is not the Z80's RAM (z80_pages), in SRAM. The time of an access is its
 * instruction's start, in the 68000's master clocks. */
#define BUS_FAST __attribute__((section(".time_critical.z80bus")))
#define Z80_NOW() (zclk + current_timeslice - (z.left + z.hold) * Z80_FREQ_DIVISOR)

BUS_FAST uint8_t z80_bus_read(uint16_t a) {
    if (a >= 0x8000) return (uint8_t)zbank_mem_r8(a);
    if (a < 0x4000) return Z80_RAM[a & 0x1FFF];
    if (a < 0x6000) return (uint8_t)YM2612Read(Z80_NOW());
    return 0xFF;
}

BUS_FAST void z80_bus_write(uint16_t a, uint8_t v) {
    if (a >= 0x8000) zbank_mem_w8(a, v);
    else if (a < 0x4000) Z80_RAM[a & 0x1FFF] = v;
    else if (a < 0x6000) YM2612Write(a & 3, v, Z80_NOW());
    else if (a == 0x6000) zbankreg_mem_w8(v);
    else if (a == 0x7F11) gwenesis_SN76489_Write(v, Z80_NOW());
}

uint8_t z80_bus_in(uint16_t port) { (void)port; return 0; }
void z80_bus_out(uint16_t port, uint8_t v) { (void)port; (void)v; }
BUS_FAST void z80_bus_iff(z80_t *c) { (void)c; }
#else
/* 
 * Z80 memory access functions now implemented in assembly (z80_mem_opt.S)
 * for maximum performance. These functions are called thousands of times
 * per frame and are critical bottlenecks.
 */
extern byte RdZ80(register word Addr);
extern void WrZ80(register word Addr, register byte Value);

extern int system_clock;

byte InZ80(register word Port) {return 0;}
void OutZ80(register word Port, register byte Value) {;}
void PatchZ80(register Z80 *R) {;}
void DebugZ80(register Z80 *R) {;}
#endif

void gwenesis_z80inst_save_state() {
    SaveState* state;
    state = saveGwenesisStateOpenForWrite("z80inst");
    z80_regs_store();
    saveGwenesisStateSetBuffer(state, "cpu", &cpu, sizeof(Z80));
    saveGwenesisStateSet(state, "bus_ack", bus_ack);
    saveGwenesisStateSet(state, "reset", reset);
    saveGwenesisStateSet(state, "reset_once", reset_once);
    saveGwenesisStateSet(state, "zclk", zclk);
    saveGwenesisStateSet(state, "initialized", initialized);
    saveGwenesisStateSet(state, "Z80_BANK", Z80_BANK);
    saveGwenesisStateSet(state, "current_timeslice",current_timeslice);
}

void gwenesis_z80inst_load_state() {
    SaveState* state = saveGwenesisStateOpenForRead("z80inst");
    saveGwenesisStateGetBuffer(state, "cpu", &cpu, sizeof(Z80));
    z80_regs_load();
    bus_ack = saveGwenesisStateGet(state, "bus_ack");
    reset = saveGwenesisStateGet(state, "reset");
    reset_once = saveGwenesisStateGet(state, "reset_once");
    zclk = saveGwenesisStateGet(state, "zclk");
    initialized = saveGwenesisStateGet(state, "initialized");
    Z80_BANK = saveGwenesisStateGet(state, "Z80_BANK");
    current_timeslice = saveGwenesisStateGet(state, "current_timeslice");

}

