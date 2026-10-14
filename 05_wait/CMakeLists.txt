# DPI firmware, step 5: RDY (WAIT), the ARM answers Z80 reads (Pico 2 W)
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

project(wait C CXX ASM)

pico_sdk_init()

add_executable(wait
    main.c
    dpi_bus.c
    sniffer.c
    port_wait.c
)

# pioasm translates every .pio file into build/<name>.pio.h (program + the c-sdk init function)
pico_generate_pio_header(wait ${CMAKE_CURRENT_LIST_DIR}/io_cycle.pio)
pico_generate_pio_header(wait ${CMAKE_CURRENT_LIST_DIR}/port_wait.pio)

pico_set_program_name(wait "DPI wait")
pico_set_program_version(wait "0.1")

# console over USB (virtual serial port); UART is not possible, GP0/GP1 are the data bus D0/D1
pico_enable_stdio_usb(wait 1)
pico_enable_stdio_uart(wait 0)

target_link_libraries(wait
    pico_stdlib
    hardware_gpio
    hardware_pio
    pico_cyw43_arch_none   # the Pico W LED is wired to the CYW43 Wi-Fi chip; Wi-Fi itself is not needed
)

# besides .elf also produce .uf2 (drag-and-drop flashing) and .bin/.hex
pico_add_extra_outputs(wait)
