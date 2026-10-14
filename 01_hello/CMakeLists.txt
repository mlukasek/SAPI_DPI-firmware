# DPI firmware, krok 1: blikání LED a printf přes USB (Pico 2 W)
cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.2.0)
set(toolchainVersion 14_2_Rel1)
set(picotoolVersion 2.2.0-a4)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico2_w CACHE STRING "Board type")

# SDK se musí načíst před project()
include(pico_sdk_import.cmake)

project(hello C CXX ASM)

pico_sdk_init()

add_executable(hello main.c)

pico_set_program_name(hello "DPI hello")
pico_set_program_version(hello "0.1")

# printf jde přes USB (virtuální sériový port), UART nepoužíváme
pico_enable_stdio_usb(hello 1)
pico_enable_stdio_uart(hello 0)

target_link_libraries(hello
    pico_stdlib
    pico_cyw43_arch_none   # LED na Pico W je připojená k Wi-Fi čipu CYW43, Wi-Fi samotné nepotřebujeme
)

# vedle .elf vytvoří i .uf2 (pro nahrání přetažením) a .bin/.hex
pico_add_extra_outputs(hello)
