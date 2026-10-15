// Port framework (step 13b): emulated devices answer Z80 I/O on their ports.
//
// Reads (IN): devio.pio + DMA look up a table of 256 ports; on our ports the PIO pulls RDY low and core 1 calls
// the device's read handler, the PIO drives the byte. Other ports are never touched (no WAIT, no data).
// Writes (OUT): core 1 takes every cycle from the sniffer and calls the write handler of our ports.
// Core 1 does only this (devio_core1_loop). Handlers run on core 1: short, from RAM (__not_in_flash_func), no
// printf, no SD, no USB. Anything slow goes to core 0 (later steps).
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

// PIO, DMA and the sniffer. Call once after dpi_bus_init_passive(). No port is ours yet.
void devio_init(void);

// Ports first..last: read and/or write handler (NULL = that direction is not ours).
void devio_map(uint8_t first, uint8_t last, devio_read_fn read, devio_write_fn write);
void devio_unmap(uint8_t first, uint8_t last);

// Every cycle of the bus, ours or not, is also passed here (on core 1), e.g. for statistics. NULL = none.
void devio_set_cycle_hook(devio_cycle_fn hook);

// Start core 1 (devio_core1_loop). After this, map and unmap still work.
void devio_start(void);

// Hold the Z80: RDY low now, the Z80 stops at its next machine cycle (memory or I/O). For a device whose posted
// writes must wait (e.g. the repository writing a file while core 0 loads a page). Release with false; if a read of
// ours is just being answered, the PIO releases RDY itself after the answer. The watchdog releases a hold after 1 s.
void devio_hold(bool on);

// Call from the core 0 main loop: if the same read of our port has waited 50 ms for core 1, the watchdog answers
// FFh itself and the Z80 goes on (a late answer from core 1 is then dropped). Returns true when it had to do that.
bool devio_watchdog(void);

typedef struct {
    uint32_t reads;             // reads answered by core 1
    uint32_t writes;            // writes passed to a write handler
    uint32_t recoveries;        // reads answered by the watchdog
    uint32_t overflows;         // sniffer FIFO found full (cycles may be lost)
    uint32_t loops;             // passes of the core 1 loop (does core 1 run?)
} devio_stats_t;

devio_stats_t devio_stats(void);
