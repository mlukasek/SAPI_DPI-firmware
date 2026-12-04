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

// Hold the Z80 for all the operations from now on (an update with DRAM or a mapped memory window / RAM-1V of the
// DPI-1: SAPI stands still and is reset afterwards, docs/funkce/aktualizace.md), or let it go again
void flashop_hold_sapi(bool on);
// true while an operation runs and for 100 ms after: the bus watchdog must not release a cycle that waited for it
bool flashop_quiet(void);

// statistics: operations, the longest stop of the Z80 (us), the time of the last operation (us)
void flashop_stats(uint32_t *ops, uint32_t *max_hold_us, uint32_t *last_us);

// the size of the firmware image (from the start of its partition), rounded up to whole sectors
uint32_t flashop_image_end(void);

// The partitions of the flash (firmware/partitions.json: the table, firmware A and B of 1.5 MB, data ~1 MB) and the
// boot, as the bootrom saw them. Offsets are physical (from the start of the flash); with a partition table the
// running firmware appears at XIP_BASE whichever partition it is in.
#define FLASHOP_PARTS  4
#define FLASHOP_PT_END 0x2000u          // the partition table sits in the first 8 KB
typedef struct {
    int count;                          // partitions in the table (0: no table, the firmware from the start)
    uint32_t first[FLASHOP_PARTS], end[FLASHOP_PARTS];  // physical offsets, end exclusive
    int boot;                           // the partition the firmware runs from (-1: none)
    uint8_t boot_type;                  // BOOT_TYPE_NORMAL, BOOT_TYPE_FLASH_UPDATE ...
    uint8_t tbyb;                       // BOOT_TBYB_AND_UPDATE_FLAG_BUY_PENDING ...
    uint32_t run_start, run_end;        // the running firmware: never erased nor written
} flashop_layout_t;
void flashop_init(void);                // from main, early: read the boot and the partition table
const flashop_layout_t *flashop_layout(void);
void flashop_poll(void);                // from the main loop: buy a firmware started by an update (after 3 s)
bool flashop_buy_pending(void);         // a firmware started by an update is not bought yet
bool flashop_bought(void);              // it bought itself in this run
void flashop_buy_in_gate(void);         // main.c: buy in the start gate of a cold start (SAPI held, reset after)
bool flashop_take_reset(void);          // a buy with SAPI held wants a reset of SAPI (once)
// The error of an operation that did not run because core 1 waits for core 0 (a block of a RAM disk, a file of the
// Repository API): the same operation again on a later pass of the main loop.
extern const char flashop_err_core1[];
void flashop_core1_started(void);       // devio_start: from now on core 1 parks for every operation
uint32_t flashop_crc32(const void *src, uint32_t len);  // CRC32 as zip, by the DMA sniffer
const uint8_t *flashop_phys(uint32_t off);      // the flash at a physical offset, not translated nor cached

// core 1 (devio.c): parks while core 0 works on the flash
extern volatile bool flashop_park_req;
void flashop_core1_park(void);
static inline void flashop_core1_check(void) {
    if (__builtin_expect(flashop_park_req, 0)) flashop_core1_park();
}
