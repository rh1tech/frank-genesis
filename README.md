<a href="https://frank2350.com/"><img src="https://raw.githubusercontent.com/rh1tech/frank/master/.github/frank-banner.svg" alt="FRANK: small boards that run old computers and consoles. frank2350.com, rh1.tech, by Mikhail Matveev" width="100%"></a>

<p align="center"><a href="https://frank2350.com/"><b>frank2350.com</b></a> · <a href="https://frank2350.com/firmware">All firmware</a> · <a href="https://rh1.tech/">rh1.tech</a></p>

# frank-genesis

A Sega Genesis / Mega Drive emulator for the RP2350 boards with 8 MB of PSRAM:
Gwenesis (bzhxx) as murmgenesis, frank-genesis v1, had it (its 68000, Z80,
YM2612 and SN76489 with their ARM assembly, the VDP drawing each line as the
beam reaches it), on the menus of frank-nes in SEGA's blue. HDMI (HSTX or
PIO) at 640×480, sound over HDMI or the board's own output, NES/SNES pads, USB
pads and keyboards, the games on an SD card. The board code is
[frank-sdk](https://github.com/rh1tech/frank-sdk) (the `frank-sdk` submodule).

frank-genesis v2 is a rewrite of the firmware around the same emulation core;
v1 (murmgenesis) is kept on the `v1-archive` branch, with its releases.

Images are `<target>_frank-genesis_A_BB.uf2` for HDMI, `<target>_frank-genesis_vga_A_BB.uf2` and
`<target>_frank-genesis_composite_A_BB.uf2` for the other outputs. "Tested": run on the board, the others built
from this repository only.

| Board | Target | Outputs | Status |
|---|---|---|---|
| FRANK M2 (Murmulator 2.0 pinout), FRANK PGA rev A | `M2` | HDMI, VGA, composite | HDMI tested; VGA runs on the board, picture not seen yet; composite builds |
| FRANK PGA rev B | `PB` | HDMI, VGA | builds, not run yet |
| Murmulator 1.x with a Pico 2 | `M1` | HDMI (PIO), VGA | builds, not run yet |
| Waveshare RP2350-PiZero | `Z0` | HDMI (PIO) | tested |
| Olimex PICO-PC with a Pico 2 | `OP` (was `PC`) | HDMI, VGA | builds, not run yet |
| Olimex RP2350pc | `OL` | HDMI | builds, not run yet |
| FRANK Next rev A / rev B | `NA`, `NB` | HDMI | builds, not run yet; with the SL / SB sound slave |
| FRANK Z0 | `FZ` | | does not fit SRAM yet: no image |
| FRANK Nano | `FN` | | does not fit SRAM yet: no image |
| Adafruit Fruit Jam | `AF` | | does not fit SRAM yet: no image |

| | |
|---|---|
| CPU | RP2350 at 504 MHz (1.65 V; 378 at a cold start), both cores |
| Memory | 520 KB SRAM (the menus' frame and the game's frames, the 68000's RAM and VRAM in one 300 KB arena), 8 MB PSRAM (the ROM, run through a page cache), 16 MB flash at 126 MHz |
| Video | the VDP's 320×224/240 (or 256 wide) shown 2×2 at 640×480@60, the palette changed mid-frame where it happens; the menus in 640×480; the CRT look (scanlines, an aperture grille) |
| Sound | the YM2612's six FM channels and the SN76489 at 53.3 kHz, resampled to 44.1 kHz for HDMI or the board's DAC (I2S, a codec, PWM) |
| Input | NES and SNES pads, USB pads (up to 4) and keyboards, PS/2 keyboards; turbo A, B and C |
| Data | `.md` `.bin` `.gen` `.smd` up to 4 MB in `/genesis/` on a FAT32/exFAT card |

<p align="center">
  <img src="screenshots/welcome.png" width="45%" alt="The welcome screen" />
  <img src="screenshots/settings.png" width="45%" alt="The settings" />
</p>

## Installing

1. Copy `sdcard/` to the root of the card (`release/sdcard_A_BB.zip` of a
   release has it) and your games into `/genesis`. Box art is not included:
   `tools/mkmeta.py` makes `metadata.bin` from a ScreenScraper download of
   your own.
2. Flash your board's `<board>_frank-genesis_A_BB.uf2`: hold BOOTSEL, plug
   in, copy the UF2 to the drive.

`sdcard/README.md` has the card's layout: the settings, the save states, a
game's own settings (`/genesis/overrides/`), the box art.

## Using it

The welcome screen, then the browser: folders and games on the left, the
chosen game's box art and facts on the right. In a game, **Select + Start**
(or F12, Esc, a pad's Home) opens the menu over the paused game: resume, save
and load states (four a game, each with its picture), reset, settings, quit.

**Settings**: *Picture* (frame skip, the raster palette, the CRT look),
*Sound* (the output, volume, the FM, the Z80), *Channels* (FM 1 to 6, the
PSG), *Controls* (which input plays as which player, turbo speed, the button
mapping, drawn on a Genesis pad), *System* (the CPU, PSRAM and flash clocks,
the welcome screen). DEL held at power-on brings the picture back to plain
DVI, the sound to the board's output and the clocks to their defaults.

The keyboard: the arrows, A, S, D (A, B, C), Enter (Start), Q, W, E (turbo
A, B, C); all remappable.

## Building

Needs the Pico SDK 2.2.0 (`~/pico/pico-sdk` or `PICO_SDK_PATH`), the Arm GNU
toolchain 14, CMake, Ninja and Python 3.

```
git clone --recursive https://github.com/rh1tech/frank-genesis
./build.sh M2          # build-m2/m2_frank-genesis.uf2; M2 M1 Z0 OP PB NA NB FZ FN OL AF
./build.sh M2 -uart    # the console on the UART (the native USB free for a USB host)
./build.sh NEXT        # FRANK Next: the master (NA) and the sound slave (SL); NEXTB: NB and SB
./flash.sh M2          # ~BOOT~ over the USB console, picotool; or copy the UF2 in BOOTSEL
./release.sh [A.BB]    # every board's UF2 and the card's zip in release/
```

The release images take the native USB port as the USB host and put the
console on the UART. `FRANK_SDK=<dir>` builds against another frank-sdk
checkout; `-DGEN_DEFS="NAME=1"` adds definitions for bench variants,
`-DGEN_Z80=OLD` the Z80 in assembly made from Marat Fayzullin's,
`-DGEN_Z80=GPX` / `-DM68K_CORE=GPX` Genesis-Plus-GX's CPU cores in C.

## How it works

- **Two cores.** Core 0 runs the menus and the emulation, one frame per
  vertical blank. Core 1 runs the video output and, between its interrupts,
  draws the VDP's lines from a queue (core 0 drains it before any write to
  the VDP) and synthesises the YM2612 from the writes core 0 queues, a
  frame behind.
- **Memory.** The ROM is read from the card into PSRAM and run through the
  bus's page cache. One 640×480 arena in SRAM (`src/gen_arena.S`) holds the
  menus' frame, or while a game runs its two frames, the 68000's RAM and the
  VDP's VRAM (put aside in PSRAM around the menus).
- **FRANK Next** (two RP2350s): the master emulates the 68000 and the VDP,
  the slave (`slave/`) the Z80 and the sound chips, over frank-sdk's link
  (murmgenesis's C2 split). It builds; it is not tested on frank-sdk yet.

## Development

The dev build has a console on the native USB (CDC): `~BOOT~` reboots into
BOOTSEL (`./flash.sh`), `~C help~` lists the commands (`load PATH`, `ls`,
`stat`, `state save|load N`, `skip N`, `set KEY = VALUE`, `k NAME...` to
press pad buttons, `prof`, `prof1`, `vol`, `aout`; frank-sdk's `put`,
`get`). `frank` (frank-sdk's `mcp/` tools) wraps it: `frank cmd M2 'stat'`.
`tools/host_render.sh` renders the menus on the desktop (no board needed).

## Credits

The Genesis / Mega Drive
- **SEGA**: the Sega Genesis / Mega Drive (1988)

The emulation core
- **bzhxx**: [Gwenesis](https://github.com/bzhxx/gwenesis)
- **Karl Stenerud**: Musashi, the 68000
- [z80-core](https://github.com/rh1tech/z80-core): the Z80, in assembly
- **Marat Fayzullin**: the [Z80 emulator](https://fms.komkon.org/EMUL8/), now a build option
- **Charles MacDonald, Eke-Eke**: [Genesis-Plus-GX](https://github.com/ekeeke/Genesis-Plus-GX), its optional CPU cores and the documentation
- **xrip, DnCraptor**: [pico-megadrive](https://github.com/xrip/pico-megadrive)
- References: [ClownMDEmu](https://github.com/Clownacy/clownmdemu) (Clownacy),
  [ARMZ80](https://github.com/FluBBaOfWard/ARMZ80) (Fredrik Ahlström),
  [jgenesis](https://github.com/jsgroth/jgenesis) (James Groth),
  [yaze-ag](https://www.mathematik.uni-ulm.de/users/ag/yaze-ag/) (Frank D.
  Cringle, Andreas Gerlich)

Libraries
- **Raspberry Pi Ltd**: the [Pico SDK](https://github.com/raspberrypi/pico-sdk)
- [frank-sdk](https://github.com/rh1tech/frank-sdk): the board code (clocks,
  PSRAM, the console, recovery, HDMI and its sound, I2S and the codecs, the
  microSD, USB and PIO-USB, NES pads, PS/2, the two-chip link); its own
  credits are in its README and `docs/provenance.md`
- **Rasmus Andersson**: the [Inter](https://rsms.me/inter/) typeface of the menus

RP2350 port
- **Mikhail Matveev** ([rh1.tech](https://rh1.tech), xtreme@rh1.tech):
  murmgenesis and frank-genesis, the menus (from frank-nes). Sister
  emulators: [frank-nes](https://github.com/rh1tech/frank-nes),
  [frank-snes](https://github.com/rh1tech/frank-snes).

## Licenses

- Our code, z80-core (`src/gen/cpus/z80_core/`) and Gwenesis (`src/gen/`, its
  files' headers) are
  **GPL-3.0-or-later** (`LICENSE`).
- The other CPU cores keep their own notices, all free for non-commercial use
  only: Musashi, the 68000 (`src/gen/cpus/M68K/`, Karl Stenerud,
  `readme.txt`; he has since released Musashi under the MIT licence), the Z80 (`src/gen/cpus/Z80/`, Marat Fayzullin), and the
  optional cores from Genesis-Plus-GX (`src/gen/cpus/*_GPX/`; its Z80 is
  Juergen Buchmueller's). The firmware is distributed free of charge, for
  non-commercial use.
- `fonts/` is Inter under the SIL Open Font License 1.1 (`fonts/OFL.txt`).
- `frank-sdk` (the submodule) is MIT; its third-party code keeps its own
  licences, listed in its LICENSE.
- Genesis / Mega Drive games are their owners'; none is included.
