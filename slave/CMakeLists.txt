# frank-genesis — the sound slave of FRANK Next (SL: rev A and Core 2, SB: rev B): the Z80,
# the YM2612 and the SN76489, driven by the master (NA, NB) over frank-sdk's link.
# The sound sources are the master's own (../src/gen), so the halves cannot differ.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# ./build.sh SL (or SB); ./build.sh NEXT builds NA and SL, NEXTB NB and SB
cmake_minimum_required(VERSION 3.19)

set(FRANK_BOARD "SL" CACHE STRING "Board: SL or SB")
if(NOT FRANK_SDK)
    set(FRANK_SDK ${CMAKE_CURRENT_LIST_DIR}/../frank-sdk)
endif()
include(${FRANK_SDK}/cmake/board.cmake)
if(NOT FRANK_BOARD_ROLE STREQUAL "slave")
    message(FATAL_ERROR "frank-genesis slave: FRANK_BOARD must be a slave board (SL, SB)")
endif()
include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)
project(frank_genesis_slave C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()
# both halves at the board files' 504 MHz: the link is timed against clk_sys
add_compile_definitions(FRANK_CPU_MHZ=504 FRANK_VREG=VREG_VOLTAGE_1_65 FRANK_PSRAM_MHZ=133 FRANK_FLASH_MHZ=66)
add_subdirectory(${FRANK_SDK_DIR} frank-sdk)

file(READ ${CMAKE_CURRENT_LIST_DIR}/../version.txt FW_VERSION)
string(STRIP "${FW_VERSION}" FW_VERSION)

set(ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
set(GEN ${ROOT}/src/gen)
add_executable(frank_genesis_slave
    src/main.c
    src/slave_glue.c
    src/slave_sound.c
    ${GEN}/sound/gwenesis_sn76489.c
    ${GEN}/sound/ym2612.c
    ${GEN}/sound/ym2612_opt.S
    ${GEN}/cpus/z80_core/z80.c
    ${GEN}/cpus/z80_core/z80_run_m33.S
    ${GEN}/sound/z80inst.c
    ${GEN}/sound/z80_benchmark.c
    ${GEN}/savestate/gwenesis_savestate.c
)
target_include_directories(frank_genesis_slave PRIVATE
    src ${ROOT}/src ${ROOT}/src/next ${GEN} ${GEN}/sound ${GEN}/bus ${GEN}/savestate ${GEN}/io ${GEN}/vdp
    ${GEN}/cpus/M68K ${GEN}/cpus/Z80 ${GEN}/cpus/z80_core)
target_compile_definitions(frank_genesis_slave PRIVATE
    FW_NAME="frank-genesis-slave" FW_VERSION="${FW_VERSION}"
    BUS_DISABLE_LOGGING=1 VDP_GFX_DISABLE_LOGGING=1 ENABLE_LOGGING=0 LSB_FIRST=1 PICO_ON_DEVICE=1
    GEN_SOUND_BUFFER=1152 GEN_Z80_CORE=1 Z80_CONFIG_H="z80_config.h")
target_compile_options(frank_genesis_slave PRIVATE -O2 -Wno-unused-parameter -Wno-unused-function)
target_link_libraries(frank_genesis_slave frank_link)
frank_firmware(frank_genesis_slave NAME frank-genesis-slave)
