# DPI firmware, step 3: first PIO program, passive sniffer of SAPI I/O cycles (Pico 2 W)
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

project(sniffer C CXX ASM)

pico_sdk_init()

add_executable(sniffer
    main.c
    dpi_bus.c
    sniffer.c
)

# pioasm translates io_cycle.pio into build/io_cycle.pio.h (program + the c-sdk init function)
pico_generate_pio_header(sniffer ${CMAKE_CURRENT_LIST_DIR}/io_cycle.pio)

pico_set_program_name(sniffer "DPI sniffer")
pico_set_program_version(sniffer "0.1")

# console over USB (virtual serial port); UART is not possible, GP0/GP1 are the data bus D0/D1
pico_enable_stdio_usb(sniffer 1)
pico_enable_stdio_uart(sniffer 0)

target_link_libraries(sniffer
    pico_stdlib
    hardware_gpio
    hardware_pio
    pico_cyw43_arch_none   # the Pico W LED is wired to the CYW43 Wi-Fi chip; Wi-Fi itself is not needed
)

# besides .elf also produce .uf2 (drag-and-drop flashing) and .bin/.hex
pico_add_extra_outputs(sniffer)
