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

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "sniffer.h"

typedef uint8_t (*devio_read_fn)(uint8_t port);
typedef void (*devio_write_fn)(uint8_t port, uint8_t data);
typedef void (*devio_cycle_fn)(uint32_t pins);          // every captured cycle (cycle word, dpi_bus.h)

#define DEVIO_WRITE_WAIT 1u     // devio_map flag: the Z80 waits in the OUT until the write handler is done
// With DEVIO_WRITE_WAIT: the write has only to keep its order with the next cycles of ours (the RAM disk: nothing
// outside its own ports sees what the handler does). DPI-1: the Z80 goes on before the handler runs; core 1 takes
// the cycles from the ring one by one, so the next cycle of ours waits behind it. DPI-1L: as DEVIO_WRITE_WAIT.
#define DEVIO_WRITE_ORDER 2u

// PIO, DMA and the sniffer. Call once after dpi_bus_init_passive(). No port is ours yet.
void devio_init(void);

// Ports first..last: read and/or write handler (NULL = that direction is not ours), flags DEVIO_WRITE_WAIT.
void devio_map(uint8_t first, uint8_t last, devio_read_fn read, devio_write_fn write, unsigned flags);
void devio_unmap(uint8_t first, uint8_t last);

// Who answers where (DPI.INI [bench] and the emulated cards). Two drivers on the data bus must never happen: a
// card may not take a read on a port that a physical card in the rack (bench) or another emulated card answers.
// devio_map refuses such ports and devio_card_done then gives back every port of that card (it stays off the
// bus). A write to a port that someone else also takes is only reported: both latch the byte.
void devio_bench(uint8_t first, uint8_t last, bool read, const char *name);   // a physical card (read: it answers)
const char *devio_bench_name(uint8_t port);     // the physical card on that port, NULL = none ("A + B" for two)
const char *devio_owner(uint8_t port);  // the emulated card on that port (reads or writes), NULL = none
void devio_card(const char *name);      // the ports mapped from now on belong to this card
int devio_card_done(void);              // its errors (> 0: none of its ports is mapped any more)
int devio_messages(void);               // messages of that card: errors and warnings
const char *devio_message(int i);
void devio_print_ports(void);           // console 'ports': the map of all 256 ports
size_t devio_ports_json(char *buf, size_t size);   // the same for the web (JSON)
// the emulated cards in the order of their first port, each once; returns how many (at most max)
int devio_cards(const char **name, uint8_t *first_port, int max);
// the ranges of ports where the card 'name' answers reads: lo[i]..hi[i], returns how many (at most max; muted ones too)
int devio_card_reads(const char *name, uint8_t *lo, uint8_t *hi, int max);
// A physical card answers on the ports of the card 'name' (bench_check): its reads off (the handlers kept aside, the
// reads go as foreign ones), or back; the writes stay. Returns how many ports changed.
int devio_mute(const char *name, bool mute);
bool devio_muted(const char *name);
void devio_muted_map(uint8_t map[32]);  // bit p = port p muted (the warm state of benchcheck.c)
const char *devio_read_owner(uint8_t port);     // the emulated card that reads port, NULL = none

// Every cycle of the bus, ours or not, is also passed here (on core 1), e.g. for statistics. NULL = none.
void devio_set_cycle_hook(devio_cycle_fn hook);

// Start core 1 (devio_core1_loop). After this, map and unmap still work.
void devio_start(void);

// The start gate (benchcheck.c, plan 9f; DPI-1L and DPI-1 since 2026-10-26):
// devio_keep_wait(true) before devio_start: a WAIT held since the start (cold start) stays held, the SIO keeps RDY;
// devio_rdy_to_pio: RDY from the SIO to the PIO, released (while the Z80 is off the bus, or WAIT released anyway);
// devio_quiet_reads: in a bus master session our PIO must not answer our own reads of emulated ports (RDY low for a
// core 1 that stands still): their T_READ bits off meanwhile, back as they were.
void devio_keep_wait(bool on);
void devio_rdy_to_pio(void);
// flashop.c: RDY low from the SIO for one flash operation (the Z80 stops at its next bus cycle), then back to the PIO.
// Nothing happens if the start gate holds RDY already (it gives it back itself).
void devio_hold_z80(bool on);
void devio_quiet_reads(bool on);

// Call from the core 0 main loop: if the same read or waiting write of ours has waited 50 ms for core 1, the
// watchdog answers itself (a read gets FFh) and the Z80 goes on; a late answer from core 1 is then dropped.
// Returns true when it had to do that while SAPI runs (an answer while SAPI is off or held at its power-on only
// counts in recoveries_off).
bool devio_watchdog(void);
const char *devio_watchdog_detail(void);       // for the log: what waited (DPI-1; "" on the DPI-1L)

typedef struct {
    uint32_t reads;             // reads answered by core 1
    uint32_t writes;            // writes passed to a write handler (waiting and posted)
    uint32_t recoveries;        // cycles answered by the watchdog
    uint32_t overflows;         // sniffer FIFO found full (cycles may be lost)
    uint32_t loops;             // passes of the core 1 loop (does core 1 run?)
    uint32_t recoveries_off;    // ... answered by the watchdog while SAPI was off or held at its power-on
} devio_stats_t;

devio_stats_t devio_stats(void);
