# DPI firmware, step 19: DSM-1 / DSM-1V serial card on the second USB serial port, with everything of step 18 (Pico 2 W)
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

project(dsm1 C CXX ASM)

pico_sdk_init()

# shared modules of the DPI firmware (phase 2)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../common common)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../lib/no-OS-FatFS/src no-OS-FatFS)

add_executable(dsm1
    main.c
    hw_config.c            # microSD on SPI1 (from step 07)
)

target_include_directories(dsm1 PRIVATE ${CMAKE_CURRENT_LIST_DIR})   # lwipopts.h

pico_set_program_name(dsm1 "DPI dsm1")
pico_set_program_version(dsm1 "0.1")

# console over USB (virtual serial port); UART is not possible, GP0/GP1 are the data bus D0/D1
pico_enable_stdio_usb(dsm1 1)
pico_enable_stdio_uart(dsm1 0)

target_link_libraries(dsm1
    pico_stdlib
    hardware_gpio
    dpi_net                # ../common: Wi-Fi, INI + Repository API with FatFs, devio, dpi_bus, sniffer, console
    dpi_usb                # ../common: USB console + SD card as a USB disk (MSC) + reset interface
    dpi_cards              # ../common: emulated cards (DPP-1, IDE-1, PMD32-SD, DSM-1)
)

# besides .elf also produce .uf2 (drag-and-drop flashing) and .bin/.hex
pico_add_extra_outputs(dsm1)
