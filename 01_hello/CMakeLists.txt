# DPI firmware, step 1: blink the LED and printf over USB (Pico 2 W)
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

project(hello C CXX ASM)

pico_sdk_init()

add_executable(hello main.c)

pico_set_program_name(hello "DPI hello")
pico_set_program_version(hello "0.1")

# printf goes over USB (virtual serial port), UART is not used
pico_enable_stdio_usb(hello 1)
pico_enable_stdio_uart(hello 0)

target_link_libraries(hello
    pico_stdlib
    pico_unique_id         # pico_get_unique_board_id_string()
    pico_cyw43_arch_none   # the Pico W LED is wired to the CYW43 Wi-Fi chip; Wi-Fi itself is not needed
)

# besides .elf also produce .uf2 (drag-and-drop flashing) and .bin/.hex
pico_add_extra_outputs(hello)
