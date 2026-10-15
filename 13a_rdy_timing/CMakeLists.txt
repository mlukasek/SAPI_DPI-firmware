# DPI firmware, step 13a: RDY (WAIT) deadline (Pico 2 W)
cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
# build/compile_commands.json tells IntelliSense in VS Code the include paths and defines
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico2_w CACHE STRING "Board type")

# the SDK must be included before project()
include(pico_sdk_import.cmake)

project(rdy_timing C CXX ASM)

pico_sdk_init()

# shared modules of the DPI firmware (phase 2)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../common common)

add_executable(rdy_timing
    main.c
)

# pioasm: rdy_timing.pio -> rdy_timing.pio.h
pico_generate_pio_header(rdy_timing ${CMAKE_CURRENT_LIST_DIR}/rdy_timing.pio)

pico_set_program_name(rdy_timing "DPI rdy_timing")
pico_set_program_version(rdy_timing "0.1")

# console over USB (virtual serial port); UART is not possible, GP0/GP1 are the data bus D0/D1
pico_enable_stdio_usb(rdy_timing 1)
pico_enable_stdio_uart(rdy_timing 0)

target_link_libraries(rdy_timing
    pico_stdlib
    hardware_gpio
    hardware_pio
    hardware_clocks
    dpi_common             # ../common: dpi_bus, console
)

# besides .elf also produce .uf2 (drag-and-drop flashing) and .bin/.hex
pico_add_extra_outputs(rdy_timing)
