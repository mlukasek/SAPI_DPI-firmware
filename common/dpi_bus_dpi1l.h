// DPI-1L bus pins: GPIO map and the cycle word (included by dpi_bus.h when DPI_BOARD_DPI1L)
//
// Source of truth: SAPI_DPI-1L/docs/navrh.md, "Mapa GPIO" and "Pravidla pro firmware".
//
//   GP0-GP7   D0-D7          bidirectional, through RN1 (8x 100 R)
//   GP8-GP15  A0-A7          input
//   GP16      /IOR           input (10k pull-up on the backplane)
//   GP17      /IOW           input (10k pull-up on the backplane)
//   GP18      RDY            open-drain (1k pull-up on JPR-1V), low = WAIT
//   GP19      /INT0 | /HOLD  open-drain, selected by JP1 (INT: 1-2, BM: 2-3)
//   GP20      /INTA | /HLDA  input, selected by JP2
//   GP21      /RES           input, low = SAPI in reset or powered off
//   GP22      /RTL           open-drain through R1 330 R, low = request SAPI reset
//
// Open-drain on the RP2350 is emulated: the output value stays 0 forever and only the
// direction changes (input = released, output = pulled low). These pins must NEVER be driven high.

#pragma once

#include <stdint.h>
#include <stdbool.h>

// --- pin numbers ---
#define DPI_PIN_D0      0u
#define DPI_PIN_A0      8u
#define DPI_PIN_IOR     16u
#define DPI_PIN_IOW     17u
#define DPI_PIN_RDY     18u
#define DPI_PIN_INT_HOLD 19u
#define DPI_PIN_INTA_HLDA 20u
#define DPI_PIN_RES     21u
#define DPI_PIN_RTL     22u

#define DPI_PIN_COUNT   23u                             // GP0..GP22
#define DPI_BUS_MASK    ((1u << DPI_PIN_COUNT) - 1u)    // 0x007FFFFF

// --- one bus cycle in a 32-bit word (the "cycle word") ---
// The sniffer and devio pass cycles around as one word. Its layout belongs to the board: on the DPI-1L it is the pin
// snapshot itself (bits 0-7 D0-D7, 8-15 A0-A7, 16 /IOR, 17 /IOW). Read it only with these (inline, so core 1 pays
// nothing for them).
static inline uint8_t dpi_cycle_port(uint32_t w) { return (uint8_t)(w >> DPI_PIN_A0); }
static inline uint8_t dpi_cycle_data(uint32_t w) { return (uint8_t)(w >> DPI_PIN_D0); }
static inline bool dpi_cycle_is_read(uint32_t w) { return !((w >> DPI_PIN_IOR) & 1u); }     // /IOR low: IN
static inline bool dpi_cycle_is_write(uint32_t w) { return !((w >> DPI_PIN_IOW) & 1u); }    // /IOW low: OUT
static inline bool dpi_cycle_is_io(uint32_t w) { (void)w; return true; }                    // I/O cycles only
