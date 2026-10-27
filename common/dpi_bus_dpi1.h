// DPI-1 bus pins: GPIO map, latch and status register bits, the cycle word (included by dpi_bus.h when
// DPI_BOARD_DPI1)
//
// Source of truth: SAPI_DPI-1/docs/navrh.md and the nets of DPI-1.kicad_pcb (docs/dpi1.md here).
// The Pico sees the bus only through 74LVC245 buffers on the shared bus PB0-PB7:
//
//   GP0-GP7   PB0-PB7   A0-A7 (U1), A8-A15 (U2), D0-D7 (U3), status register (U6); latches U7, U8, U9 (D inputs)
//   GP8       ~OE_AL    U1 on PB (10k pull-up: off)
//   GP9       ~OE_AH    U2 on PB (10k pull-up)
//   GP10      ~OE_D     U3 on PB (10k pull-up)
//   GP11      DIR_D     U3 direction, 1 = bus -> Pico (10k pull-up)
//   GP12-GP15 /MR /MW /IOR /IOW   through U4, always visible (driven by the Pico only as bus master, MASTER = 1)
//   GP16      /M1       through U5, always visible
//   GP17      /INTA     through U5, always visible
//   GP18      WAIT      1 = RDY low on the bus (74LS05), 1k pull-down
//   GP19      CLK_AL    rising edge: PB -> U7 (A0-A7 as bus master), 4k7 pull-down
//   GP20      CLK_AH    rising edge: PB -> U8 (A8-A15), 4k7 pull-down
//   GP21      CLK_CTL   rising edge: PB -> U9 (the control latch below), 4k7 pull-down
//   GP22      ~OE_ST    U6 on PB (10k pull-up)
//
// Only one of ~OE_AL, ~OE_AH, ~OE_D, ~OE_ST may be low at a time, and none while the Pico drives PB.
// The latches U7-U9 and the 74LS05 run on +5 V of the bus: outside SAPI (USB only) they are unpowered.

#pragma once

#include <stdint.h>
#include <stdbool.h>

// --- pin numbers ---
#define DPI_PIN_PB0     0u
#define DPI_PIN_OE_AL   8u
#define DPI_PIN_OE_AH   9u
#define DPI_PIN_OE_D    10u
#define DPI_PIN_DIR_D   11u
#define DPI_PIN_MR      12u
#define DPI_PIN_MW      13u
#define DPI_PIN_IOR     14u
#define DPI_PIN_IOW     15u
#define DPI_PIN_M1      16u
#define DPI_PIN_INTA    17u
#define DPI_PIN_WAIT    18u
#define DPI_PIN_CLK_AL  19u
#define DPI_PIN_CLK_AH  20u
#define DPI_PIN_CLK_CTL 21u
#define DPI_PIN_OE_ST   22u

#define DPI_PIN_COUNT   23u                             // GP0..GP22
#define DPI_BUS_MASK    ((1u << DPI_PIN_COUNT) - 1u)

// --- the control latch U9 (74HCT273, write only; cleared only by U12 at power-on of +5 V) ---
#define DPI1_L_MASTER   0x01u   // the Pico is bus master: U7, U8 on the address bus, U4 turned outwards
#define DPI1_L_HOLD     0x02u   // /HOLD low
#define DPI1_L_RTL      0x04u   // /RTL low (reset SAPI)
#define DPI1_L_INT0     0x08u   // /INT0 low (Z80 /INT)
#define DPI1_L_INT1     0x10u   // /INT1 low (Z80 /NMI)
#define DPI1_L_MAP1     0x20u   // MAP1 low
#define DPI1_L_MAP2     0x40u   // MAP2 low
#define DPI1_L_LED      0x80u   // LED D3 on

// The latch bits for a map of RAM-1V (port 63h: bit 6 MAP1, bit 7 MAP2; 1 = H): a line at L is pulled by the 74LS05,
// a line at H is released (the TTL inputs of the cards hold it high; measured 2026-10-18 without RAM-1V).
static inline uint8_t dpi1_map_bits(uint8_t map) {
    return (uint8_t)(((map & 0x40u) ? 0u : DPI1_L_MAP1) | ((map & 0x80u) ? 0u : DPI1_L_MAP2));
}

// --- the status register U6 (74LVC245, read with ~OE_ST low) ---
#define DPI1_S_RES      0x01u   // /RES
#define DPI1_S_HLDA     0x02u   // /HLDA
#define DPI1_S_AEN      0x04u   // /AEN
#define DPI1_S_MAP1     0x08u   // MAP1
#define DPI1_S_MAP2     0x10u   // MAP2
#define DPI1_S_BTN      0x20u   // ~BTN: 0 = SW2 pressed
#define DPI1_S_CFG1     0x40u   // CFG1: 0 = JP1 fitted
#define DPI1_S_CFG2     0x80u   // CFG2: 0 = JP2 fitted

// The bus has power and SAPI is out of reset, at the last sample of the monitor (1 ms; without the 200 ms of
// dpi_bus_sapi_running()). Core 1 drives D0-D7 only then.
extern volatile bool dpi1_alive;

// Read the status register: ~OE_ST low for about 100 ns, interrupts off meanwhile. 0xFF before the board check.
uint8_t dpi1_status(void);
// The last one read from the pins (the monitor reads it every 1 ms while SAPI has power), no read of its own: false
// when older than max_age_us (SAPI off: the monitor does not read it then)
bool dpi1_status_recent(uint8_t *s, uint32_t max_age_us);
// 'bus pins': the single bad samples of the monitor that were not believed (2026-10-21)
void dpi1_monitor_print(void);

// Write the control latch U9 (PB out for about 400 ns, a pulse on CLK_CTL), interrupts off meanwhile. Nothing
// before the board check. dpi1_latch() is what was written last (U9 can not be read back).
void dpi1_latch_write(uint8_t value);
// One try only (~20 us): false when PB is busy because the Z80 waits for core 1, which may wait for core 0 (the
// stall audit of 2026-10-27: dpi1_latch_write then spun up to 100 ms with the main loop standing)
bool dpi1_latch_write_try(uint8_t value);
uint8_t dpi1_latch(void);

// The same with PB, CLK_CTL and ~OE_ST already the SIO's (the bus lent to the ARM, bm_dpi1.c): no borrowing.
void dpi1_latch_raw(uint8_t value);
uint8_t dpi1_status_raw(void);

// --- one bus cycle in a 32-bit word (the "cycle word") ---
// Put together by sniffer_dpi1.c from the two words of sniff1.pio:
//   bits 0-4 /MR /MW /IOR /IOW /M1 (0 = active), 8-15 A0-A7, 16-23 A8-A15, 24-31 D0-D7
#define DPI1_CYC_MR     0x01u
#define DPI1_CYC_MW     0x02u
#define DPI1_CYC_IOR    0x04u
#define DPI1_CYC_IOW    0x08u
#define DPI1_CYC_M1     0x10u
static inline uint8_t dpi_cycle_port(uint32_t w) { return (uint8_t)(w >> 8); }
static inline uint16_t dpi_cycle_addr(uint32_t w) { return (uint16_t)(w >> 8); }
static inline uint8_t dpi_cycle_data(uint32_t w) { return (uint8_t)(w >> 24); }
static inline bool dpi_cycle_is_read(uint32_t w) { return !(w & DPI1_CYC_IOR); }        // /IOR low: IN
static inline bool dpi_cycle_is_write(uint32_t w) { return !(w & DPI1_CYC_IOW); }       // /IOW low: OUT
static inline bool dpi_cycle_is_io(uint32_t w) { return (w & (DPI1_CYC_IOR | DPI1_CYC_IOW)) != (DPI1_CYC_IOR | DPI1_CYC_IOW); }
