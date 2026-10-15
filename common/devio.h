// Port framework (steps 13b, 13d): emulated devices answer Z80 I/O on their ports.
//
// Reads (IN): devio.pio + DMA look up a table of 256 ports; on our ports the PIO pulls RDY low and core 1 calls
// the device's read handler, the PIO drives the byte. Other ports are never touched (no WAIT, no data).
// Writes (OUT), two kinds per port:
//   - DEVIO_WRITE_WAIT: the PIO holds the Z80 in the OUT (RDY) until core 1 has run the write handler, as the
//     Unicard and MZPico do. A quick handler is done before the Z80 samples /WAIT, then the Z80 does not wait.
//   - otherwise posted: the write goes on at once, core 1 takes it from the sniffer a little later.
// Core 1 does only this (devio_core1_loop). Handlers run on core 1: short, from RAM (__not_in_flash_func), no
// printf, no SD, no USB. A handler may wait for core 0 while the Z80 waits (repository).
//
// D0-D7 and RDY belong to the devio PIO after devio_init(); the bus master module (bm) cannot run together
// with devio yet.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "sniffer.h"

typedef uint8_t (*devio_read_fn)(uint8_t port);
typedef void (*devio_write_fn)(uint8_t port, uint8_t data);
typedef void (*devio_cycle_fn)(uint32_t pins);          // every captured cycle (raw sniffer snapshot)

#define DEVIO_WRITE_WAIT 1u     // devio_map flag: the Z80 waits in the OUT until the write handler is done

// PIO, DMA and the sniffer. Call once after dpi_bus_init_passive(). No port is ours yet.
void devio_init(void);

// Ports first..last: read and/or write handler (NULL = that direction is not ours), flags DEVIO_WRITE_WAIT.
void devio_map(uint8_t first, uint8_t last, devio_read_fn read, devio_write_fn write, unsigned flags);
void devio_unmap(uint8_t first, uint8_t last);

// Every cycle of the bus, ours or not, is also passed here (on core 1), e.g. for statistics. NULL = none.
void devio_set_cycle_hook(devio_cycle_fn hook);

// Start core 1 (devio_core1_loop). After this, map and unmap still work.
void devio_start(void);

// Call from the core 0 main loop: if the same read or waiting write of ours has waited 50 ms for core 1, the
// watchdog answers itself (a read gets FFh) and the Z80 goes on; a late answer from core 1 is then dropped.
// Returns true when it had to do that.
bool devio_watchdog(void);

typedef struct {
    uint32_t reads;             // reads answered by core 1
    uint32_t writes;            // writes passed to a write handler (waiting and posted)
    uint32_t recoveries;        // cycles answered by the watchdog
    uint32_t overflows;         // sniffer FIFO found full (cycles may be lost)
    uint32_t loops;             // passes of the core 1 loop (does core 1 run?)
} devio_stats_t;

devio_stats_t devio_stats(void);
