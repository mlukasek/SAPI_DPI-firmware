// The bus of the DPI card: the common interface; the pins and the cycle word belong to the board
//
//   DPI-1L  dpi_bus_dpi1l.h, dpi_bus_dpi1l.c   the bus straight on GPIO
//   DPI-1   dpi_bus_dpi1.h,  dpi_bus_dpi1.c    buffers on the shared bus PB0-7, latches, status register
//
// The board is chosen when building (board.h, docs/dpi1.md).

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "board.h"

#if defined(DPI_BOARD_DPI1)
#include "dpi_bus_dpi1.h"
#else
#include "dpi_bus_dpi1l.h"
#endif

// Configure all bus pins as passive inputs: no pull resistors, Schmitt trigger on, output value 0 (so an open-drain
// pin of the DPI-1L is ready to be pulled low later by changing direction only). Safe on either board: call first,
// then board_check().
void dpi_bus_init_passive(void);

// After a good board check: the idle state of the board. DPI-1L: nothing (the pins stay passive). DPI-1: the gates
// and clocks driven at the level their resistors hold anyway, the control latch U9 cleared (it survives a reset of
// the Pico, docs/dpi1.md point 1).
void dpi_bus_init_board(void);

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
// DPI-1L: the lines with 1k pull-ups on JPR-1V (/INT0|/HOLD on GP19 and RDY) fall within 4.5 ms of power-off and
// rise first at power-on. "Running" therefore means, continuously for at least 200 ms:
//   /RES high AND (GP19 high OR RDY high) AND NOT (/IOR and /IOW both low)
// The monitor samples every 1 ms (repeating timer) and additionally catches every falling edge of /RES in a GPIO
// interrupt: at power-off /RES bounces 0-1-0-1 within a fraction of a millisecond, a 1 ms sample can miss it.
// DPI-1: /RES only in the status register, so no edge: /RES high AND NOT (all four strobes low), sampled every 1 ms.
// Start the monitor once; until then dpi_bus_sapi_running() returns false.
// The monitor owns the GPIO interrupt callback (the SDK has one per core). Other modules that need /RES edges
// register a listener instead of installing their own callback.
typedef void (*dpi_res_listener_t)(bool res_high);
void dpi_bus_monitor_start(void);
void dpi_bus_set_res_listener(dpi_res_listener_t listener);
bool dpi_bus_sapi_running(void);

// /RTL (reset request to SAPI): true pulls it low, false releases it. Does nothing when the board check failed
// (board.h). DPI-1L: GP22 (open-drain); DPI-1: bit RTL of the latch U9. A pulse of 100 ms: sapi_reset_pulse() in
// main.c.
void dpi_bus_rtl(bool low);

// SAPI switched on with the DPI (board_cold_start, 2026-10-19): the Z80 waits (RDY low) from the first ms of the
// DPI until the cards run. GP18 stays a SIO pin meanwhile; devio_start hands it to the PIO, released (devio.c,
// sniffer_dpi1.c). main.c then resets SAPI once: the Z80 may have run a few ms before the WAIT. At most
// DPI_COLD_WAIT_MS, then WAIT goes anyway (a start that hangs must not stop SAPI for good).
#define DPI_COLD_WAIT_MS 5000u
void dpi_bus_hold_wait(bool on);
bool dpi_bus_wait_held(void);

// SAPI switched on while the DPI runs (the DPI-1 powered over USB, 2026-10-19): the monitor sees the bus get power
// (the strobes leave "all low" after at least DPI_POWER_OFF_MS of it) and holds RDY low at once by a pad override of
// GP18 (the PIO keeps the pin), long before the power-on reset of JPR-1V ends (289 ms). The Z80 then stops in its
// first fetch. main.c lets it go once SAPI runs (dpi_bus_power_on_release) and clears the ECMON signature first.
// Only with dpi_bus_power_on_watch(true). DPI-1L (2026-10-26, plan 9f: the start gate): the bus is without power when
// GP19 and RDY (1k pull-ups on JPR-1V) are both low for DPI_POWER_OFF_MS while the DPI does not hold RDY; one of them
// high again and then /RES low within 10 ms (the power-on reset of JPR-1V) = power: RDY low by a pad override, as on
// the DPI-1. (/RES alone cannot say "off": it floats high 4.5 ms after a power-off, see above.)
#define DPI_POWER_OFF_MS 100u
// A power-on also when /RES stays low for DPI_PON_RES_MS with the bus powered (2026-10-26, both boards): only the
// power-on reset of JPR-1V is that long (MCP100, 289 ms whatever the power-off took, measured after 0.58 s off too);
// the RESET button and /RTL give one pulse of 6 us. Catches a power-off too short for the strobes to fall. 150 ms:
// far from both, and still 139 ms before the reset ends (stage 2 review: a false start costs the ECMON signature
// of a running program on the DPI-1). Every hold of a power-on goes after DPI_PON_LIMIT_US anyway (the 1 ms timer).
// Once per low /RES: it must go high again before the next one. Else a /RES low for good (SAPI held in reset, or the
// rev 1.2 pull-down R2 of the DPI-1L on the desk with GP19 floating high) held RDY again every 3 s (2026-11-18).
#define DPI_PON_RES_MS 150u
#define DPI_PON_LIMIT_US 4000000u
void dpi_bus_power_on_watch(bool on);
bool dpi_bus_power_on_held(void);
uint32_t dpi_bus_power_on_us(void);     // time_us_32() when it began to hold
void dpi_bus_power_on_release(void);
// Release whatever WAIT the DPI holds (the cold start one, the power-on one): the start gate (bm_begin_from_wait)
void dpi_bus_wait_release(void);
// Out of reset for us microseconds without a break (/RES high, power): the start gate needs no 200 ms of "running"
// (2026-10-26: those 200 ms held the Z80 and so the beep of the keyboard; the power-on reset is 289 ms in one piece)
#define DPI_GATE_RES_US 10000u
bool dpi_bus_out_of_reset(uint32_t us);
// SAPI switched on (dpi_bus_power_on_held) and its power-on reset (/RES low) seen since: the gate may run
bool dpi_bus_power_on_reset_seen(void);

// The user LED of the card: the DPI-1 has D3 (latch U9, needs +5 V of the bus). Returns false on a board without
// one (DPI-1L) or before the board check.
bool dpi_bus_led(bool on);

// A pulse on /INT1 = Z80 /NMI (DPI-1: bit INT1 of the latch U9, on and off; the Z80 takes the falling edge and
// jumps to 0066h). Returns false on a board without it (DPI-1L) or before the board check.
bool dpi_bus_nmi(void);
bool dpi_bus_nmi_hold(bool low);                // /INT1 low (an NMI on its falling edge) or back high (DPI-1)

// One interrupt on /INT0 = Z80 /INT (DPI-1: bit INT0 of the latch U9): /INT0 low until the Z80 answers with /INTA
// (GP17), at most timeout_us, then released (the level would interrupt again after EI). Returns the microseconds
// to /INTA, -1 when no /INTA came (interrupts off: DI), -2 on a board without it (DPI-1L: JP1/JP2, not here).
// The byte of the INTA cycle is not driven: right for IM 1 (RST 38h), IM 0 reads FFh = RST 38h too.
int dpi_bus_int0(uint32_t timeout_us);
// The same with the byte of the INTA cycle (IM 2: the vector; vector < 0: none, as dpi_bus_int0). DPI-1 only (-2 on
// the DPI-1L), and only while devio1 runs (-3: the memory window, RAM-1V, the 'all' mode). The wait for /INTA runs
// with the interrupts of core 0 off (at most timeout_us). -4: /INTA came before the DPI watched for it (the vector
// was late; dpi_bus_inta_late() counts these).
int dpi_bus_int0_vector(uint32_t timeout_us, int vector);

// Print all signals decoded (DPI-1: also the status register and the latch as written), e.g. on the DPI-1L
//   D=FF A=3C /IOR=1 /IOW=1 RDY=1 /INT0|/HOLD=1 /INTA|/HLDA=1 /RES=1 /RTL=1
void dpi_bus_print(uint32_t pins);

// Short circuit test, ONLY with the card OUTSIDE SAPI (DPI-1L only, see dpi_bus_dpi1l.c).
// Returns the number of problems found. Leaves the pins in the passive state.
int dpi_bus_padtest(void);
