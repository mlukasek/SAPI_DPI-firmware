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

// Configure all bus pins as passive inputs: no pull resistors, Schmitt trigger on,
// output value 0 (so an open-drain pin is ready to be pulled low later by changing direction only).
void dpi_bus_init_passive(void);

// Read all bus pins at once (bit n = GPn), masked to GP0..GP22.
uint32_t dpi_bus_read(void);

// true if SAPI is powered and out of reset: /RES high AND not both /IOR and /IOW low.
// /RES alone is not enough (measured 2026-10-15): with SAPI powered off its driver (74LS125 on JPR-1V) is
// unpowered, the input floats and on our RP2350 A2 (erratum E9) it can read 1. The strobes have 10k pull-ups
// that are unpowered then, they read 0; a running Z80 never pulls both low at once.
bool dpi_bus_sapi_running(void);

// Print one line with all signals decoded, e.g.
//   D=FF A=3C /IOR=1 /IOW=1 RDY=1 /INT0|/HOLD=1 /INTA|/HLDA=1 /RES=1 /RTL=1
void dpi_bus_print(uint32_t pins);

// Short circuit test, ONLY with the card OUTSIDE SAPI (see dpi_bus.c).
// Returns the number of problems found. Leaves the pins in the passive state.
int dpi_bus_padtest(void);
