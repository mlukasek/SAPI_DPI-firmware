# DPI firmware, step 7: microSD card over SPI1 with FatFs (Pico 2 W)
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

project(sd C CXX ASM)

pico_sdk_init()

# the SD card library (git submodule); its CMakeLists defines the INTERFACE library no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../lib/no-OS-FatFS/src no-OS-FatFS)

add_executable(sd
    main.c
    dpi_bus.c
    hw_config.c
)

pico_set_program_name(sd "DPI sd")
pico_set_program_version(sd "0.1")

# console over USB (virtual serial port); UART is not possible, GP0/GP1 are the data bus D0/D1
pico_enable_stdio_usb(sd 1)
pico_enable_stdio_uart(sd 0)

target_link_libraries(sd
    pico_stdlib
    hardware_gpio
    no-OS-FatFS-SD-SDIO-SPI-RPi-Pico   # FatFs + SD card driver from lib/no-OS-FatFS (git submodule)
    pico_cyw43_arch_none   # the Pico W LED is wired to the CYW43 Wi-Fi chip; Wi-Fi itself is not needed
)

# besides .elf also produce .uf2 (drag-and-drop flashing) and .bin/.hex
pico_add_extra_outputs(sd)
