# Shared modules of the DPI firmware (from phase 2 on), used by the steps with
#   add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../common common)
#   target_link_libraries(<step> dpi_common)
# An INTERFACE library: its sources are compiled as part of every program that links it.

add_library(dpi_common INTERFACE)

# the bus layer and the sniffer of the board (firmware/CMakeLists.txt: DPI_BOARD)
if(DPI_BOARD STREQUAL "DPI1")
    set(DPI_BUS_C ${CMAKE_CURRENT_LIST_DIR}/dpi_bus_dpi1.c)
    set(DPI_SNIFFER_C ${CMAKE_CURRENT_LIST_DIR}/sniffer_dpi1.c)
    set(DPI_SNIFFER_PIO ${CMAKE_CURRENT_LIST_DIR}/sniff1.pio ${CMAKE_CURRENT_LIST_DIR}/devio1.pio
        ${CMAKE_CURRENT_LIST_DIR}/mem1.pio)
    set(DPI_MEMWIN_C ${CMAKE_CURRENT_LIST_DIR}/memwin.c)      # the memory window (step 6)
    set(DPI_BM_C ${CMAKE_CURRENT_LIST_DIR}/bm_dpi1.c)
    set(DPI_FDC_C ${CMAKE_CURRENT_LIST_DIR}/fdc.c)            # FDC-1, MFC-1A: DMA by bus master (2026-10-19)
else()
    set(DPI_BUS_C ${CMAKE_CURRENT_LIST_DIR}/dpi_bus_dpi1l.c)
    set(DPI_SNIFFER_C ${CMAKE_CURRENT_LIST_DIR}/sniffer.c)
    set(DPI_SNIFFER_PIO ${CMAKE_CURRENT_LIST_DIR}/io_cycle.pio)
    set(DPI_BM_C ${CMAKE_CURRENT_LIST_DIR}/bm.c)
endif()

target_sources(dpi_common INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/board.c         # the board check at the start (DPI-1L or DPI-1)
    ${CMAKE_CURRENT_LIST_DIR}/dpi_clock.c     # system clock 250 MHz
    ${DPI_BUS_C}                              # bus pins of the board: map, passive init, /RES monitor, print
    ${DPI_SNIFFER_C}                          # PIO capture of the bus cycles in their order
    ${CMAKE_CURRENT_LIST_DIR}/shell.c         # console: command table, help, line editing
    ${DPI_BM_C}                               # bus master: I/O cycles (DPI-1: memory too)
    ${CMAKE_CURRENT_LIST_DIR}/bm_wait.c       # bus master: retry while the Z80 waits for core 0, quiet UART
    ${CMAKE_CURRENT_LIST_DIR}/zrd.c           # ZRD-1V / ZRMD-1: tracking the Z80, reading as bus master
)
target_include_directories(dpi_common INTERFACE ${CMAKE_CURRENT_LIST_DIR})

# pioasm: io_cycle.pio -> io_cycle.pio.h (DPI-1L); sniff1.pio, devio1.pio, mem1.pio (DPI-1)
foreach(pio_file ${DPI_SNIFFER_PIO})
    pico_generate_pio_header(dpi_common ${pio_file})
endforeach()

target_link_libraries(dpi_common INTERFACE
    pico_stdlib
    hardware_gpio
    hardware_pio
    hardware_vreg          # dpi_clock_init: core voltage for 250 MHz
)

# Port framework (from step 13b): emulated devices on Z80 ports, PIO + DMA table + core 1.
#   target_link_libraries(<step> dpi_devio)
add_library(dpi_devio INTERFACE)
target_sources(dpi_devio INTERFACE ${CMAKE_CURRENT_LIST_DIR}/devio.c ${DPI_MEMWIN_C}
    ${CMAKE_CURRENT_LIST_DIR}/flashop.c    # the flash erased and written while SAPI runs (updates, data)
)
pico_generate_pio_header(dpi_devio ${CMAKE_CURRENT_LIST_DIR}/devio.pio)
target_link_libraries(dpi_devio INTERFACE
    dpi_common
    hardware_dma
    hardware_flash         # flashop.c
    pico_bootrom           # flashop.c: partitions, boot info, explicit buy
    pico_multicore
)

# Repository API, Unicard-compatible interface (from step 13c), on top of devio.
#   target_link_libraries(<step> dpi_repo)
add_library(dpi_repo INTERFACE)
target_sources(dpi_repo INTERFACE ${CMAKE_CURRENT_LIST_DIR}/repo.c)
target_link_libraries(dpi_repo INTERFACE
    dpi_devio
    pico_aon_timer
)

# Repository API on the SD card (from step 13d): FatFs on core 0, names in KOI-8cs2.
# The step must add the FatFs library first:
#   add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../lib/no-OS-FatFS/src no-OS-FatFS)
#   target_link_libraries(<step> dpi_repo_fs)   (+ hw_config.c of the step)
add_library(dpi_repo_fs INTERFACE)
target_sources(dpi_repo_fs INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/repo_fs.c
    ${CMAKE_CURRENT_LIST_DIR}/koi8.c
    ${CMAKE_CURRENT_LIST_DIR}/sdhealth.c   # SD card errors and a recovery while running (2026-10-16)
)
target_link_libraries(dpi_repo_fs INTERFACE
    dpi_repo
    no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
)

# Network (from step 14): Wi-Fi (CYW43 + lwIP) and INI files on the SD card. The step needs its lwipopts.h
# (as 12_wifi) and links dpi_net instead of dpi_repo_fs.
add_library(dpi_net INTERFACE)
target_sources(dpi_net INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/ini.c
    ${CMAKE_CURRENT_LIST_DIR}/wifi.c
    ${CMAKE_CURRENT_LIST_DIR}/net.c        # repository TCP/DNS 80h-89h (step 14b)
    ${CMAKE_CURRENT_LIST_DIR}/netgame.c    # repository NET A0h-A9h, game relay (step 14c)
    ${CMAKE_CURRENT_LIST_DIR}/config.c     # /DPI/DPI.INI, /DPI/SECRET.INI, /DPI/LOG.TXT (step 15)
    ${CMAKE_CURRENT_LIST_DIR}/stackmon.c   # how deep the stacks of both cores went (2026-10-17)
    ${CMAKE_CURRENT_LIST_DIR}/vsys.c       # VSYS of the Pico (ADC on GPIO29, shared with the CYW43)
)
target_link_libraries(dpi_net INTERFACE
    dpi_repo_fs
    pico_cyw43_arch_lwip_threadsafe_background
    pico_lwip_mdns         # http://dpi.local (needs LWIP_MDNS_RESPONDER in the lwipopts.h of the step)
    hardware_adc           # vsys.c
)
# at 250 MHz (dpi_clock_init) the default divider 2 would run the CYW43 SPI at about 62 MHz, the chip allows 50
target_compile_definitions(dpi_net INTERFACE CYW43_PIO_CLOCK_DIV_INT=3)

# USB (from step 16): console + the SD card as a USB disk for the PC (MSC) + reset interface, in place of the
# default descriptors of pico_stdio_usb. common/usb/tusb_config.h turns MSC on only for the steps that link this.
#   target_link_libraries(<step> dpi_usb)
add_library(dpi_usb INTERFACE)
target_sources(dpi_usb INTERFACE ${CMAKE_CURRENT_LIST_DIR}/usb.c)
target_include_directories(dpi_usb INTERFACE ${CMAKE_CURRENT_LIST_DIR}/usb)
target_compile_definitions(dpi_usb INTERFACE
    PICO_STDIO_USB_USE_DEFAULT_DESCRIPTORS=0
    PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=0  # common/usb.c: the 1200 Bd reset only on the console, not on the DSM-1 port
)
target_link_libraries(dpi_usb INTERFACE
    dpi_net                # config_log: lending and returning the card go to /DPI/LOG.TXT
    pico_stdio_usb
    pico_unique_id
)

# Emulated SAPI cards (from step 17): DPP-1, IDE-1, PMD32-SD; configured in /DPI/DPI.INI (common/cards.h).
#   target_link_libraries(<step> dpi_cards)
add_library(dpi_cards INTERFACE)
target_sources(dpi_cards INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/i8255.c      # 8255 as seen by the Z80 (from SAPIemu)
    ${CMAKE_CURRENT_LIST_DIR}/warm.c       # the state of the cards over a restart of the DPI
    ${CMAKE_CURRENT_LIST_DIR}/pmd32.c      # PMD32-SD floppy emulator (from SAPIemu, firmware v3.2)
    ${CMAKE_CURRENT_LIST_DIR}/dpp1.c       # DPP-1 card: ports, DPI.INI [card.dpp]
    ${CMAKE_CURRENT_LIST_DIR}/ide_disk.c   # IDE disk (from SAPIemu): registers on core 1, sectors on core 0
    ${CMAKE_CURRENT_LIST_DIR}/ide1.c       # IDE-1 card: IDE 8255 + PMD32-SD 8255, DPI.INI [card.ide]
    ${CMAKE_CURRENT_LIST_DIR}/cards.c      # all cards: init, poll, reset, console; the PMD32-SD unit [pmd32]
    ${CMAKE_CURRENT_LIST_DIR}/dsm1.c       # DSM-1 / DSM-1V serial card, DPI.INI [card.dsm]
    ${CMAKE_CURRENT_LIST_DIR}/tcpser.c     # a serial line over TCP (telnet, raw) for the cards
    ${CMAKE_CURRENT_LIST_DIR}/serline.c    # the PC side of a card's line: USB COM port, TCP, or both
    ${CMAKE_CURRENT_LIST_DIR}/printer.c    # the printer LST: listened on the JPR port, jobs into /PRINT
    ${CMAKE_CURRENT_LIST_DIR}/tape.c       # DSM-1 cassette: .DTP tapes on the SD card
    ${CMAKE_CURRENT_LIST_DIR}/ramdisk.c    # ZRD-1V / ZRMD-1 RAM disk: image + 4 KB block cache, read-ahead
    ${CMAKE_CURRENT_LIST_DIR}/pool.c       # the RAM by what runs: heap with a reserve, pages for cards and the cache
    ${CMAKE_CURRENT_LIST_DIR}/rdhex.c      # the emulated RAM disk as Intel HEX or raw: web, console jobs
    ${CMAKE_CURRENT_LIST_DIR}/systime.c    # system time: AON timer (UTC), time zone, published for core 1
    ${CMAKE_CURRENT_LIST_DIR}/rtc72421.c   # RTC 72421 of the ZRMD-1, DPI.INI [card.rtc]
    ${CMAKE_CURRENT_LIST_DIR}/rpd1.c       # RPD-1 floppy controller (8" disks from images), DPI.INI [card.rpd]
    ${DPI_FDC_C}
    ${CMAKE_CURRENT_LIST_DIR}/rtc1.c       # RTC-1 clock board (8255 + 2x 8253, watchdog), DPI.INI [card.rtc1]
    ${CMAKE_CURRENT_LIST_DIR}/dsp1.c       # DSP-1 two channel serial board (2x 8251), DPI.INI [card.dsp]
    ${CMAKE_CURRENT_LIST_DIR}/zrdhw.c      # the real ZRD-1V as bus master: SD files (bin, HEX), PC protocol
    ${CMAKE_CURRENT_LIST_DIR}/benchcheck.c # are the cards of [bench] in the rack? (bus master reads)
    ${CMAKE_CURRENT_LIST_DIR}/sdguard.c    # which paths of the SD card the network may touch (web, MCP, copy)
    ${CMAKE_CURRENT_LIST_DIR}/filecopy.c   # a file or a folder copied on the SD card in the background
    ${CMAKE_CURRENT_LIST_DIR}/fwupdate.c   # a new firmware from the SD card into the other partition
)
target_link_libraries(dpi_cards INTERFACE
    dpi_net
    dpi_usb                # dsm1.c: the second USB serial port
    pico_aon_timer         # systime.c
)

# NTP (from step 21): the system time from a server. The step's lwipopts.h needs SNTP_SERVER_DNS and
# SNTP_SET_SYSTEM_TIME_US(sec, us) -> ntp_set_time(), see firmware/lwipopts.h.
#   target_link_libraries(<step> dpi_ntp)
add_library(dpi_ntp INTERFACE)
target_sources(dpi_ntp INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/ntp.c        # lwIP SNTP -> systime, DPI.INI [time] ntp
)
target_link_libraries(dpi_ntp INTERFACE
    dpi_cards
    pico_lwip_sntp
)

# The console over telnet and the web server (2026-10-16).
#   target_link_libraries(<step> dpi_remote)
add_library(dpi_remote INTERFACE)
target_sources(dpi_remote INTERFACE
    ${CMAKE_CURRENT_LIST_DIR}/telnet.c     # DPI.INI [console] telnet: the shell over tcpser
    ${CMAKE_CURRENT_LIST_DIR}/web.c        # HTTP/1.0 server, lwIP raw API, answers from the main loop
    ${CMAKE_CURRENT_LIST_DIR}/ftpd.c       # FTP server for the SD card (from Unicard mk4), DPI.INI [ftp]
)
target_link_libraries(dpi_remote INTERFACE
    dpi_cards              # tcpser
)
