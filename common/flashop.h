// Erasing and programming the flash of the Pico while SAPI runs (docs/plan.md point 18: firmware over the network,
// later data in the flash).
//
// While the flash is erased or programmed nothing can be read from it: a memory-mapped access then ends in a bus
// error (RP2350 QMI, DIRECT_CSR). Core 1 serves the bus and some of its handlers call code in the flash
// (tools/flashref.py: the Repository API, RAM disks, memcpy ...), so for every operation:
//   1. RDY low from the SIO (devio_hold_z80): the Z80 stops at its next bus cycle, as in the start gate; no new
//      cycle reaches the PIO, the ring of the DPI-1 cannot run over;
//   2. core 1 parks at the top of its loop, in RAM, with its interrupts off (no cycle half served);
//   3. core 0 erases or programs with its interrupts off (pico-sdk flash_range_*, from RAM);
//   4. core 1 goes on, RDY goes back to the PIO.
// The Z80 stands still for one operation: an erased sector of 4 KB (typ. ~45 ms) or a program of up to 4 KB.
// The watchdog of the bus keeps quiet meanwhile and for a moment after (flashop_quiet).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FLASHOP_SECTOR 4096u            // the unit of erasing
#define FLASHOP_PAGE   256u             // the unit of programming

// erase len bytes from the offset off in the flash (both whole sectors); err: why not
bool flashop_erase(uint32_t off, uint32_t len, const char **err);

// program len bytes from RAM to off (whole pages, erased before), in steps of at most 4 KB; err: why not
bool flashop_program(uint32_t off, const uint8_t *data, uint32_t len, const char **err);

// true while an operation runs and for 100 ms after: the bus watchdog must not release a cycle that waited for it
bool flashop_quiet(void);

// statistics: operations, the longest stop of the Z80 (us), the time of the last operation (us)
void flashop_stats(uint32_t *ops, uint32_t *max_hold_us, uint32_t *last_us);

// the end of the firmware in the flash (offset), its size is rounded up to whole sectors
uint32_t flashop_image_end(void);

// core 1 (devio.c): parks while core 0 works on the flash
extern volatile bool flashop_park_req;
void flashop_core1_park(void);
static inline void flashop_core1_check(void) {
    if (__builtin_expect(flashop_park_req, 0)) flashop_core1_park();
}
