# frank-genesis — Sega Genesis / Mega Drive emulator for RP2350 boards (Gwenesis, as murmgenesis has it)
# SPDX-License-Identifier: GPL-3.0-or-later
#
# ./build.sh BOARD   (BOARD: M2 M1 Z0 OP PB NA NB FZ FN OL AF; FRANK_SDK may point at another frank-sdk)
# NA and NB (FRANK Next) are two chips: this is the master; the sound slave is slave/ (./build.sh NEXT).
cmake_minimum_required(VERSION 3.19)

set(FRANK_BOARD "M2" CACHE STRING "Board: M2 M1 Z0 OP PB NA NB FZ FN OL AF")
# Z0: both its USB ports are hosts, the console on the UART (GPIO 0/1: no PS/2 mouse here anyway)
if(FRANK_BOARD STREQUAL "Z0")
    if(NOT DEFINED FRANK_USB_HOST)
        set(FRANK_USB_HOST both CACHE STRING "USB host: native, pio, both or none")
    endif()
    if(NOT DEFINED FRANK_CONSOLE)
        set(FRANK_CONSOLE uart CACHE STRING "Console: usb, uart or none")
    endif()
endif()
if(NOT FRANK_SDK)
    set(FRANK_SDK ${CMAKE_CURRENT_LIST_DIR}/frank-sdk)
endif()
include(${FRANK_SDK}/cmake/board.cmake)
include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)

project(frank_genesis C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()

# every board starts at 378 / 66 / 66 MHz, the safe clocks; the settings move it on (504
# by default) and a start that fails drops back here (src/app/speed.c). A two-chip board runs at
# 504 from the start: the slave's link is timed against the master's clock.
if(FRANK_HDMI_BACKEND)
    set(GEN_VIDEO_BACKEND ${FRANK_HDMI_BACKEND})
else()
    set(GEN_VIDEO_BACKEND ${FRANK_BOARD_VIDEO_BACKEND})
endif()
# HSTX leaves SCRATCH_Y empty and 2.5 KB of SCRATCH_X (PIO HDMI fills both): the CRT look's
# tables and the menus' palettes go there, so that the SRAM holds the USB host as well
if(GEN_VIDEO_BACKEND STREQUAL "hstx")
    add_compile_definitions(GEN_SCRATCH_TABLES=1)
elseif(GEN_VIDEO_BACKEND STREQUAL "pio" AND NOT FRANK_VIDEO_OUT MATCHES "vga|composite|cvbs")
    add_compile_definitions(GEN_NO_CRT=1)   # (its 640x480 is the menus' only)
endif()
if(FRANK_VIDEO_OUT STREQUAL "composite" OR FRANK_BOARD_ROLE STREQUAL "master")
    # composite is 504 MHz only (frank-sdk docs/gotchas/composite-504-only.md); so is the link
    add_compile_definitions(FRANK_CPU_MHZ=504 FRANK_VREG=VREG_VOLTAGE_1_65 GEN_CPU_SAFE=CPU_504 GEN_CPU_FIXED=1)
else()
    add_compile_definitions(FRANK_CPU_MHZ=378 FRANK_VREG=VREG_VOLTAGE_1_50 GEN_CPU_SAFE=CPU_378)
endif()
add_compile_definitions(FRANK_PSRAM_MHZ=66 FRANK_FLASH_MHZ=66)
# core 1 runs the line interrupt and draws the VDP's lines: 3 KB of stack (~C core1 shows its use: 816 bytes)
add_compile_definitions(FRANK_CORE1_STACK=3072)
# a frame's sound comes at once (735 frames, from core 1): HDMI's ring as big as the analog one's
add_compile_definitions(FRANK_HDMI_AUDIO_RING=2048)
# no PS/2 mouse (a Genesis has none): on M2 its pins, GPIO 0/1, are the UART console's
add_compile_definitions(FRANK_INPUT_NO_MOUSE=1)

add_subdirectory(${FRANK_SDK_DIR} frank-sdk)

file(READ ${CMAKE_CURRENT_LIST_DIR}/version.txt FW_VERSION)
string(STRIP "${FW_VERSION}" FW_VERSION)

# ---- the Gwenesis core (murmgenesis's, its ARM assembly too) ----
set(GEN ${CMAKE_CURRENT_LIST_DIR}/src/gen)
# Z80: CORE = z80-core, in assembly; OLD = Marat Fayzullin's with murmgenesis's ARM assembly;
# GPX = Genesis-Plus-GX's in C (slower, for debugging). The 68000: OLD or GPX
set(GEN_Z80 "CORE" CACHE STRING "Z80 core: CORE, OLD or GPX")
set(M68K_CORE "OLD" CACHE STRING "M68K core: OLD or GPX")
set(Z80_SLICE_LINES "16" CACHE STRING "Run the Z80 every N scanlines")
set(GEN_SOURCES
    ${GEN}/bus/gwenesis_bus.c
    ${GEN}/io/gwenesis_io.c
    ${GEN}/sound/gwenesis_sn76489.c
    ${GEN}/sound/ym2612.c
    ${GEN}/sound/ym2612_opt.S
    ${GEN}/vdp/gwenesis_vdp_gfx.c
    ${GEN}/vdp/gwenesis_vdp_mem.c
    ${GEN}/vdp/gwenesis_vdp_gfx_opt.S
    ${GEN}/vdp/gwenesis_vdp_sprite_opt.S
    ${GEN}/vdp/gwenesis_vdp_line_opt.S
    ${GEN}/savestate/gwenesis_savestate.c
)
if(GEN_Z80 STREQUAL "GPX")
    list(APPEND GEN_SOURCES ${GEN}/cpus/Z80_GPX/z80_gpx.c ${GEN}/sound/z80inst_gpx.c ${GEN}/sound/z80_benchmark.c)
    set(Z80_INCLUDE_DIR ${GEN}/cpus/Z80_GPX)
    add_compile_definitions(USE_Z80_GPX=1)
elseif(GEN_Z80 STREQUAL "CORE")
    list(APPEND GEN_SOURCES ${GEN}/cpus/z80_core/z80.c ${GEN}/cpus/z80_core/z80_run_m33.S ${GEN}/sound/z80inst.c
                            ${GEN}/sound/z80_benchmark.c)
    set(Z80_INCLUDE_DIR ${GEN}/cpus/Z80 ${GEN}/cpus/z80_core)
    add_compile_definitions(GEN_Z80_CORE=1 Z80_CONFIG_H="z80_config.h")
else()
    list(APPEND GEN_SOURCES ${GEN}/cpus/Z80/Z80.c ${GEN}/cpus/Z80/z80_arm.S ${GEN}/sound/z80inst.c
                            ${GEN}/sound/z80_mem_opt.S ${GEN}/sound/z80_benchmark.c)
    set(Z80_INCLUDE_DIR ${GEN}/cpus/Z80)
endif()
if(M68K_CORE STREQUAL "GPX")
    list(APPEND GEN_SOURCES ${GEN}/cpus/M68K_GPX/m68kcpu.c)
    set(M68K_INCLUDE_DIR ${GEN}/cpus/M68K_GPX)
else()
    list(APPEND GEN_SOURCES ${GEN}/cpus/M68K/m68kcpu.c ${GEN}/cpus/M68K/m68k_memory_opt.S)
    set(M68K_INCLUDE_DIR ${GEN}/cpus/M68K)
endif()
set_source_files_properties(${GEN}/cpus/M68K/m68kcpu.c ${GEN}/cpus/M68K_GPX/m68kcpu.c ${GEN}/cpus/Z80_GPX/z80_gpx.c
    PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math;-funroll-loops;-finline-functions")

# a two-chip board's master: the sound chips are on the slave (src/gen_link.c, slave/)
if(FRANK_BOARD_ROLE STREQUAL "master")
    list(FILTER GEN_SOURCES EXCLUDE REGEX "/(ym2612|ym2612_opt|Z80|z80|z80_run_m33|z80_arm|z80inst|z80_mem_opt|z80_benchmark|z80_gpx|z80inst_gpx)\\.(c|S)$")
    set(GEN_LINK_SOURCES src/gen_link.c src/next/link_master.c src/next/sound_backend_link.c)
    set(GEN_LINK_DEFS GEN_SOUND_LINK=1)
    set(GEN_LINK_LIBS frank_link)
else()
    set(GEN_LINK_SOURCES src/gen_link_none.c)
    # one chip: the YM2612's synthesis on core 1, between the VDP's lines
    set(GEN_LINK_DEFS GEN_YM_CORE1=1)
endif()

add_executable(frank_genesis
    src/main.c
    src/gen_arena.S
    src/gen_video.c
    src/gen_audio.c
    src/gen_input.c
    src/gen_state.c
    src/ui_hal_pico.c
    src/ui/gfx.c
    src/ui/palette.c
    src/ui/fonts.c
    src/ui/pixfont.c
    src/ui/theme.c
    src/ui/ui_core.c
    src/ui/art.c
    src/ui/browser_view.c
    src/ui/browser.c
    src/ui/settings_ui.c
    src/ui/padview.c
    src/ui/padart.c
    src/ui/ingame.c
    src/ui/welcome.c
    src/app/settings.c
    src/app/speed.c
    src/app/settings_io.c
    src/app/romdb.c
    ${GEN_SOURCES}
    ${GEN_LINK_SOURCES}
)
target_include_directories(frank_genesis PRIVATE
    src
    src/ui
    ${GEN}
    ${GEN}/bus
    ${GEN}/io
    ${GEN}/sound
    ${GEN}/vdp
    ${GEN}/savestate
    ${M68K_INCLUDE_DIR}
    ${Z80_INCLUDE_DIR}
)
target_compile_definitions(frank_genesis PRIVATE
    FW_NAME="frank-genesis" FW_VERSION="${FW_VERSION}"
    GEN_ARENA_MEMORY=1          # M68K_RAM and VRAM in the arena (src/gen_arena.S)
    # Gwenesis as murmgenesis configures it
    ROM_SWAP=0
    BUS_DISABLE_LOGGING=1
    VDP_GFX_DISABLE_LOGGING=1
    ENABLE_LOGGING=0
    LSB_FIRST=1
    PICO_ON_DEVICE=1
    Z80_SLICE_LINES=${Z80_SLICE_LINES}
    GEN_SOUND_BUFFER=1152       # main.c's sample buffers (a PAL frame: 1061)
    ${GEN_LINK_DEFS}
)
# bench variants: cmake -DGEN_DEFS="NAME=1;OTHER=2"
set(GEN_DEFS "" CACHE STRING "Extra compile definitions (bench variants)")
if(GEN_DEFS)
    target_compile_definitions(frank_genesis PRIVATE ${GEN_DEFS})
endif()
target_link_libraries(frank_genesis frank_video frank_audio frank_input frank_storage ${GEN_LINK_LIBS})
frank_firmware(frank_genesis NAME frank-genesis)
# a 16 KB main stack: the SRAM is the arena's and the core's
frank_linker_script(frank_genesis STACK_KB 16)
