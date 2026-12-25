# SPDX-License-Identifier: Apache-2.0
# The ProbeCraft firmware, for an RP2350 (Pico 2 W or Pico 2).
#   cmake -S . -B build -G Ninja -DPICO_SDK_PATH=/path/to/pico-sdk [-DPROBE_WIRING=pico]
#   ninja -C build      -> probecraft.uf2
cmake_minimum_required(VERSION 3.13)

set(PICO_BOARD pico2_w CACHE STRING "Board type")
set(PROBE_WIRING probecraft CACHE STRING "probecraft: the board, revision A. pico: a bare Pico 2 with wires (src/board.h)")
if(NOT PICO_SDK_PATH)
    set(PICO_SDK_PATH $ENV{PICO_SDK_PATH})
endif()
if(NOT PICO_SDK_PATH)
    message(FATAL_ERROR "Set PICO_SDK_PATH to a Pico SDK checkout")
endif()
include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)

project(probecraft C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()
if(NOT PICO_PLATFORM STREQUAL "rp2350-arm-s")
    message(FATAL_ERROR "This firmware needs an RP2350: its DMA rings and buffers do not fit an RP2040")
endif()

set(PROBE_VERSION "0.1.0" CACHE STRING "Firmware version")

# craftcore's line protocol and identity (common/), fetched at a pinned commit; -DCRAFTCORE_PATH=/path/to/craftcore uses
# a local checkout. Its Pico part (Wi-Fi, Bluetooth, the update bootloader) is not used yet.
set(CRAFTCORE_COMMIT "267f4265ca5f0aaee2a9e11cff0e9b415ad709c8" CACHE STRING "craftcore commit to build against")
if(NOT CRAFTCORE_PATH)
    include(FetchContent)
    FetchContent_Declare(craftcore GIT_REPOSITORY https://github.com/hardcraft-ai/craftcore.git GIT_TAG ${CRAFTCORE_COMMIT})
    FetchContent_MakeAvailable(craftcore)
    set(CRAFTCORE_PATH ${craftcore_SOURCE_DIR})
endif()

add_executable(probecraft src/main.c src/dap.c src/lines.c src/serial.c src/supply.c src/control.c src/usb.c
    ${CRAFTCORE_PATH}/common/line.c ${CRAFTCORE_PATH}/common/id.c)
target_include_directories(probecraft PRIVATE src ${CRAFTCORE_PATH}/common)
if(PROBE_WIRING STREQUAL "probecraft")
    set(WIRED 1)
    set(PRODUCT "ProbeCraft CMSIS-DAP")
elseif(PROBE_WIRING STREQUAL "pico")
    set(WIRED 0)
    set(PRODUCT "ProbeCraft CMSIS-DAP (Pico)")
else()
    message(FATAL_ERROR "PROBE_WIRING is probecraft or pico")
endif()
target_compile_definitions(probecraft PRIVATE
    WIRING_PROBECRAFT=${WIRED}
    PROBE_PRODUCT="${PRODUCT}"
    PROBE_VERSION="${PROBE_VERSION}"
    CRAFT_VERSION="${PROBE_VERSION}"
    CRAFT_FW="fw-probe"
    CRAFT_TARGET="${PICO_BOARD}"
)
target_compile_options(probecraft PRIVATE -Wall -Wextra -Wno-unused-parameter -O2)
target_link_libraries(probecraft pico_stdlib pico_unique_id hardware_watchdog hardware_adc hardware_dma hardware_i2c
    hardware_uart tinyusb_device tinyusb_board)
pico_add_extra_outputs(probecraft)
