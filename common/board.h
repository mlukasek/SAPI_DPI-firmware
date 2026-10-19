// The card the firmware is built for, and a check at the start that the Pico really sits on it
//
// The board is chosen when building: cmake -DDPI_BOARD=DPI1L (default) or DPI1 (docs/dpi1.md). The bus code differs
// (DPI-1L: the bus straight on GPIO; DPI-1: buffers, latches and the shared bus PB0-7), the rest is common.
//
// Firmware for the other board is dangerous: on the DPI-1L, the DPI-1 firmware would drive GP8-11 against A0-A3;
// on the DPI-1, the DPI-1L firmware would turn on the status register U6 onto PB with GP22. The resistors on the
// DPI-1 make it recognisable (SAPI_DPI-1 schematic):
//   GP8-11, GP22  10k pull-up to 3.3 V (~OE_AL, ~OE_AH, ~OE_D, DIR_D, ~OE_ST: the buffers stay off)
//   GP18          1k pull-down (WAIT)
//   GP19-21       4k7 pull-down (CLK_AL, CLK_AH, CLK_CTL)
// The DPI-1L has none of them: there GP18 and GP19 have 1k pull-ups on JPR-1V while SAPI is on, GP22 (/RTL) goes
// through 330 R + 100 R to a discharged 20 uF while SAPI is off, and on the desk GP18-22 float.

#pragma once

#include <stdint.h>
#include <stdbool.h>

#if defined(DPI_BOARD_DPI1L)
#define DPI_BOARD_NAME  "DPI-1L"
#define DPI_BOARD_REVD  0x01u       // REVD/INFO board byte of the Repository API: bit 0 = 1 DPI-1L, 0 DPI-1
#elif defined(DPI_BOARD_DPI1)
#define DPI_BOARD_NAME  "DPI-1"
#define DPI_BOARD_REVD  0x00u
#else
#error "No board: build with cmake -DDPI_BOARD=DPI1L or DPI1"
#endif

#define DPI1_SIGN_HIGH  ((0xFu << 8) | (1u << 22))  // DPI-1: read 1 even against the internal pull-down
#define DPI1_SIGN_LOW   (0xFu << 18)                // DPI-1: read 0 even against the internal pull-up

// Does the Pico sit on a DPI-1? Only GP8-11 and GP18-22, as inputs: each gets the internal pull (~50k) against the
// resistor the DPI-1 has, for 100 us. The pins are passive again afterwards. 'pins' (may be NULL) gets what they
// read. Call after dpi_bus_init_passive(), before anything drives the bus.
bool board_looks_like_dpi1(uint32_t *pins);

// The check at the start: is this the board the firmware was built for? Remembers the result for board_ok().
// When not, the firmware must leave the bus alone (main.c starts no bus module, /RTL refuses).
bool board_check(void);
bool board_ok(void);
uint32_t board_check_pins(void);    // what the pins read at the check (for 'dpi' and the log)

// A cold start (2026-10-19): the DPI was switched on (power on or brown-out of the Pico, not the watchdog), so SAPI
// starts just now too and must wait for the cards (dpi_bus_hold_wait, main.c); or 'dpi restart cold', to try it.
// A restart of the DPI alone ('dpi restart', picotool) is warm: SAPI runs on (warm.h). Decided at the first call.
bool board_cold_start(void);
void board_request_cold(void);      // the next restart by the watchdog counts as cold
