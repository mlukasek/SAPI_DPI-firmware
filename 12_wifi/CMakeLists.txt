# DPI firmware, step 12 (side step): Wi-Fi - scan, connect, DHCP, DNS (Pico 2 W)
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

project(wifi C CXX ASM)

pico_sdk_init()

# shared modules of the DPI firmware (phase 2)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../common common)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../lib/no-OS-FatFS/src no-OS-FatFS)

add_executable(wifi
    main.c
    hw_config.c            # microSD on SPI1 (from step 07)
)

pico_set_program_name(wifi "DPI wifi")
pico_set_program_version(wifi "0.1")

# console over USB (virtual serial port); UART is not possible, GP0/GP1 are the data bus D0/D1
pico_enable_stdio_usb(wifi 1)
pico_enable_stdio_uart(wifi 0)

target_link_libraries(wifi
    pico_stdlib
    hardware_gpio
    dpi_common             # ../common: dpi_bus, sniffer, console, bm
    pico_cyw43_arch_lwip_threadsafe_background   # Wi-Fi with the lwIP network stack running in the background
    no-OS-FatFS-SD-SDIO-SPI-RPi-Pico   # FatFs + SD card driver (lib/no-OS-FatFS), for DPI.INI
)

# besides .elf also produce .uf2 (drag-and-drop flashing) and .bin/.hex
pico_add_extra_outputs(wifi)

# lwipopts.h (lwIP configuration, from the Pico VS Code extension templates) is next to main.c
target_include_directories(wifi PRIVATE ${CMAKE_CURRENT_LIST_DIR})
