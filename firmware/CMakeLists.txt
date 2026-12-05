# DPI firmware for the DPI-1L and DPI-1 cards of the SAPI-1 (Raspberry Pi Pico 2 W)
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

project(dpi C CXX ASM)

# also in common/repo.h (DPI_VERSION_MAJOR/MINOR/PATCH: REV, REVD and INFO of the Repository API, console, web)
set(DPI_VERSION 0.6.1)

pico_sdk_init()

# A test build for the network update (docs/plan.md point 18): it never buys itself, the bootrom must go back to the
# old firmware 16.7 s after the restart. cmake -S . -B ../work/build-dpi1-nobuy -G Ninja -DDPI_BOARD=DPI1 -DDPI_TEST_NO_BUY=1
if(DPI_TEST_NO_BUY)
    add_compile_definitions(DPI_TEST_NO_BUY=1)
endif()
# Another test image of the same firmware (its 'dpi flash' says so): a different image for the automatic update.
if(DPI_TEST_ALT)
    add_compile_definitions(DPI_TEST_ALT=1)
endif()

# the card: DPI1L (default) or DPI1, e.g. cmake -S . -B build-dpi1 -G Ninja -DDPI_BOARD=DPI1 (docs/dpi1.md)
set(DPI_BOARD DPI1L CACHE STRING "Card: DPI1L or DPI1")
set_property(CACHE DPI_BOARD PROPERTY STRINGS DPI1L DPI1)
if(DPI_BOARD STREQUAL "DPI1L")
    add_compile_definitions(DPI_BOARD_DPI1L=1)
elseif(DPI_BOARD STREQUAL "DPI1")
    add_compile_definitions(DPI_BOARD_DPI1=1)
    message(STATUS "DPI-1: the board layer only, no ports (devio) and no bus master yet (docs/dpi1.md, steps 3-4)")
else()
    message(FATAL_ERROR "DPI_BOARD=${DPI_BOARD}: DPI1L or DPI1")
endif()
message(STATUS "DPI board: ${DPI_BOARD}")

# modules of the DPI firmware
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../common common)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../lib/no-OS-FatFS/src no-OS-FatFS)

# the web page (web/index.html) as a gzip C array, made by tools/web_embed.py at every change
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/web_assets.c
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/../tools/web_embed.py
            ${CMAKE_CURRENT_LIST_DIR}/web/index.html ${CMAKE_CURRENT_BINARY_DIR}/web_assets.c
    DEPENDS ${CMAKE_CURRENT_LIST_DIR}/web/index.html ${CMAKE_CURRENT_LIST_DIR}/../tools/web_embed.py
    VERBATIM
)

add_executable(dpi
    main.c
    commands.c             # the console commands (common/shell)
    sapimem.c              # the memory of SAPI as bus master (DPI-1): loading, NMI start, AND-1V messages
    memweb.c               # the memory of SAPI on the web and 'bus dump' (DPI-1)
    debug.c                # the light debugger: stop by NMI, registers, go on, breakpoints, steps (DPI-1)
    z80next.c              # where a Z80 instruction goes (debugger steps)
    web_api.c              # the web page and its JSON API (common/web)
    mcp.c                  # MCP server on the web: POST /mcp for AI assistants
    term.c                 # the DPI's own terminal on a serial line: the web page and the MCP tool cpm
    notice.c               # short messages of the DPI on the screen of SAPI (AND-1V), the console and the log
    button.c               # the button SW2 of the DPI-1: short = the IP address, long = the SD card to the PC and back
    benchtest.c            # bench test: a destructive test of the physical cards (DPI-1)
    ${CMAKE_CURRENT_BINARY_DIR}/web_assets.c
    hw_config.c            # microSD on SPI1
)

target_include_directories(dpi PRIVATE ${CMAKE_CURRENT_LIST_DIR})   # lwipopts.h

pico_set_program_name(dpi "DPI")
pico_set_program_version(dpi "${DPI_VERSION}")

# console over USB (virtual serial port); UART is not possible, GP0/GP1 are the data bus D0/D1
pico_enable_stdio_usb(dpi 1)
pico_enable_stdio_uart(dpi 0)

# malloc returns NULL when there is no memory, instead of panic(): FatFs asks for big buffers and takes a smaller
# one when that fails (f_mkdir: 32 KB to clear the new folder). With the SDK default the first new folder from the
# web stopped the DPI with "Out of memory" (2026-10-17).
target_compile_definitions(dpi PRIVATE PICO_MALLOC_PANIC=0)

# The RAM (common/pool.h, 2026-10-19): the linker keeps 128 KB above the static data free, for the heap (32 KB), the
# RAM-1V (64 KB) and the smallest cache of the RAM disk (32 KB); a build whose static data leave less fails ("region
# RAM overflowed") instead of a DPI whose heap runs out. FatFs asks for its buffers through common/pool.c.
target_compile_definitions(dpi PRIVATE PICO_HEAP_SIZE=0x20000)
target_link_options(dpi PRIVATE -Wl,--wrap=ff_memalloc)
# The stack of core 0 (2026-10-25, common/stackmon.h): the top 16 KB of the main RAM instead of SCRATCH_Y; the
# pool ends below it (HEAP_LIMIT = __HeapLimit), our copy of section_end.incl puts __StackTop at the end of RAM.
# PICO_USE_STACK_GUARDS: MSPLIM at the bottom of each stack; an overflow stops that core with a HardFault (no reboot,
# the handler of lib/no-OS-FatFS crash.c ends in bkpt) instead of quietly overwriting the stack of the other core.
pico_set_linker_script_var(dpi HEAP_LIMIT 0x2007C000)
pico_add_linker_script_override_path(dpi ${CMAKE_CURRENT_LIST_DIR}/ld FILES section_end.incl)
target_compile_definitions(dpi PRIVATE PICO_USE_STACK_GUARDS=1)
# Every sector FatFs writes is counted (common/sdhealth.c, /DPI/SDWEAR.TXT: what the card got over its life).
target_link_options(dpi PRIVATE -Wl,--wrap=disk_write)
# FTP MFMT sets the time of a file (common/ftpd.c, 2026-12-03): FatFs has f_utime off, it takes the time of a
# changed file from get_fattime when it closes it.
target_link_options(dpi PRIVATE -Wl,--wrap=get_fattime)

target_link_libraries(dpi
    pico_stdlib
    hardware_gpio
    dpi_net                # ../common: Wi-Fi, INI + Repository API with FatFs, devio, dpi_bus, sniffer, shell
    dpi_usb                # ../common: USB console + SD card as a USB disk (MSC) + reset interface
    dpi_cards              # ../common: emulated cards (DPP-1, IDE-1, PMD32-SD, DSM-1, ZRD-1V, RTC 72421)
    dpi_ntp                # ../common: system time from NTP
    dpi_remote             # ../common: telnet console, web server, mDNS
)

# besides .elf also produce .uf2 (drag-and-drop flashing) and .bin/.hex
pico_add_extra_outputs(dpi)

# The partition table as a UF2, SAPI_DPI_partitions.uf2 (the same for both cards): the first loading over USB puts
# it into the Pico in BOOTSEL before the firmware (docs/funkce/aktualizace.md). --abs-block checks the table allows
# the block of RP2350-E10 (the SDK adds that block to the firmware UF2 for chips A2).
if(TARGET picotool)
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/SAPI_DPI_partitions.uf2
        COMMAND picotool partition create --quiet ${CMAKE_CURRENT_LIST_DIR}/partitions.json
                ${CMAKE_CURRENT_BINARY_DIR}/SAPI_DPI_partitions.uf2 --abs-block
        DEPENDS ${CMAKE_CURRENT_LIST_DIR}/partitions.json
        VERBATIM)
    add_custom_target(dpi_partitions ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/SAPI_DPI_partitions.uf2)
else()
    message(WARNING "no picotool: SAPI_DPI_partitions.uf2 is not made")
endif()

# named copies for a release, SAPI_DPI-1L_v0.5.4.uf2 and .elf (release_name.cmake); runs at every build, so the
# name follows a new commit or tag even when dpi itself is up to date
if(DPI_BOARD STREQUAL "DPI1L")
    set(DPI_CARD_NAME DPI-1L)
else()
    set(DPI_CARD_NAME DPI-1)
endif()
add_custom_target(dpi_release_name ALL
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_LIST_DIR}/.. -DBIN=${CMAKE_CURRENT_BINARY_DIR}
            -DCARD=${DPI_CARD_NAME} -DVERSION=${DPI_VERSION} -P ${CMAKE_CURRENT_LIST_DIR}/release_name.cmake
    VERBATIM)
add_dependencies(dpi_release_name dpi)
