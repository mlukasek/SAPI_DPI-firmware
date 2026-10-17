// DPI-1L bus pins: GPIO map and passive (input only) configuration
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
// snapshot itself (bits 0-7 D0-D7, 8-15 A0-A7, 16 /IOR, 17 /IOW), the DPI-1 will put together its own in the PIO.
// Read it only with these (inline, so core 1 pays nothing for them).
static inline uint8_t dpi_cycle_port(uint32_t w) { return (uint8_t)(w >> DPI_PIN_A0); }
static inline uint8_t dpi_cycle_data(uint32_t w) { return (uint8_t)(w >> DPI_PIN_D0); }
static inline bool dpi_cycle_is_read(uint32_t w) { return !((w >> DPI_PIN_IOR) & 1u); }     // /IOR low: IN
static inline bool dpi_cycle_is_write(uint32_t w) { return !((w >> DPI_PIN_IOW) & 1u); }    // /IOW low: OUT

// Configure all bus pins as passive inputs: no pull resistors, Schmitt trigger on,
// output value 0 (so an open-drain pin is ready to be pulled low later by changing direction only).
void dpi_bus_init_passive(void);

// System clock for the port framework (from step 13d): 250 MHz with the core voltage at 1.15 V. Core 1 then answers
// a waiting Z80 within one wait state (step 13d, docs/mereni.md). Call first in main(), before the SD card (its SPI
// rate is derived from this clock) and before stdio. USB has its own PLL. Wi-Fi (CYW43) and the bus master (bm)
// were tested at 150 MHz only.
#define DPI_SYS_KHZ_DEFAULT 250000u
void dpi_clock_init(uint32_t khz);

// Read all bus pins at once (bit n = GPn), masked to GP0..GP22.
uint32_t dpi_bus_read(void);

// Is SAPI powered and out of reset? /RES alone is not enough (measured 2026-10-15, docs/mereni.md):
//  - power-off: /RES falls, but 4.5 ms later its unpowered driver (74LS125 on JPR-1V) lets it float and the
//    input reads 1; /IOR and /IOW keep reading 1 for another 1.2-2.9 s on their 10k pull-ups;
//  - power-on: /RES floats high for ~1 ms before the power-on reset pulls it low.
// The lines with 1k pull-ups on JPR-1V (/INT0|/HOLD on GP19 and RDY) fall within 4.5 ms of power-off and rise
// first at power-on. "Running" therefore means, continuously for at least 200 ms:
//   /RES high AND (GP19 high OR RDY high) AND NOT (/IOR and /IOW both low)
// The monitor samples every 1 ms (repeating timer) and additionally catches every falling edge of /RES in a GPIO
// interrupt: at power-off /RES bounces 0-1-0-1 within a fraction of a millisecond, a 1 ms sample can miss it.
// Start the monitor once; until then dpi_bus_sapi_running() returns false.
// The monitor owns the GPIO interrupt callback (the SDK has one per core). Other modules that need /RES edges
// register a listener instead of installing their own callback.
typedef void (*dpi_res_listener_t)(bool res_high);
void dpi_bus_monitor_start(void);
void dpi_bus_set_res_listener(dpi_res_listener_t listener);
bool dpi_bus_sapi_running(void);

// /RTL (reset request to SAPI): true pulls it low, false releases it. Does nothing when the board check failed
// (board.h). The DPI-1L pulls GP22 (open-drain). A pulse of 100 ms: sapi_reset_pulse() in main.c.
void dpi_bus_rtl(bool low);

// Print one line with all signals decoded, e.g.
//   D=FF A=3C /IOR=1 /IOW=1 RDY=1 /INT0|/HOLD=1 /INTA|/HLDA=1 /RES=1 /RTL=1
void dpi_bus_print(uint32_t pins);

// Short circuit test, ONLY with the card OUTSIDE SAPI (see dpi_bus.c).
// Returns the number of problems found. Leaves the pins in the passive state.
int dpi_bus_padtest(void);
