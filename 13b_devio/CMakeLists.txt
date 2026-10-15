# DPI firmware, step 13b: port framework (PIO + DMA table, core 1) (Pico 2 W)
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

project(devio_test C CXX ASM)

pico_sdk_init()

# shared modules of the DPI firmware (phase 2)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../common common)

add_executable(devio_test
    main.c
)

pico_set_program_name(devio_test "DPI devio_test")
pico_set_program_version(devio_test "0.1")

# console over USB (virtual serial port); UART is not possible, GP0/GP1 are the data bus D0/D1
pico_enable_stdio_usb(devio_test 1)
pico_enable_stdio_uart(devio_test 0)

target_link_libraries(devio_test
    pico_stdlib
    hardware_gpio
    dpi_devio              # ../common: port framework (devio) + dpi_bus, sniffer, console
)

# besides .elf also produce .uf2 (drag-and-drop flashing) and .bin/.hex
pico_add_extra_outputs(devio_test)

# experiment: system clock in kHz (cmake -DDPI_SYS_KHZ=250000), default 150000 (main.c)
if(DEFINED DPI_SYS_KHZ)
    target_compile_definitions(devio_test PRIVATE DPI_SYS_KHZ=${DPI_SYS_KHZ})
endif()
