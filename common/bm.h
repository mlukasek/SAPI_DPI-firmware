// Bus master: the Pico takes the bus from the Z80 (/HOLD, /HLDA) and runs its own I/O cycles
// (JP1/JP2 on DPI-1L in BM, JP3 on ARB-1C in AEN). Rules BM 1-8 from SAPI_DPI-1L/docs/navrh.md.
//
// Usage, everything between begin and end runs with interrupts off and must stay short (rule 5):
//   const char *err = bm_begin();
//   if (!err) { bm_out(0xB1, 0x5A); uint8_t s = bm_in(0x11); err = bm_end(); }

#pragma once

#include <stdint.h>
#include <stdbool.h>

// Once after dpi_bus_init_passive(): drive strength of A0-A7, /IOR, /IOW, cycle counter.
void bm_init(void);

// Take the bus: checks /RES and /HLDA, pulls /HOLD, waits for /HLDA (timeout 2 ms), then drives
// /IOR and /IOW high and A0-A7. Returns NULL or an error text (then the bus is already given back).
const char *bm_begin(void);

// One I/O cycle as bus master (only between bm_begin and bm_end).
void bm_out(uint8_t port, uint8_t data);
uint8_t bm_in(uint8_t port);
// A read with D0-D7 charged to 'charge' just before it (driven 100 ns without a strobe, then let go): no card on the
// port, and the lines keep the charge, so an empty bus reads it back; a card drives its own value ('bench check').
// The Z80 sees the same on an empty bus: the last byte on it (SAPIemu JPR-1V.md: IN A,(n) gives n).
uint8_t bm_in_charged(uint8_t port, uint8_t charge);

// DPI-1 only (bm_dpi1.c): one memory cycle, 16-bit address (A8-A15 of the I/O cycles are 0).
void bm_mem_write(uint16_t addr, uint8_t data);
uint8_t bm_mem_read(uint16_t addr);
// A memory read on the bus with D0-D7 charged first, as bm_in_charged (also where the DPI is RAM-1V: the bus itself)
uint8_t bm_mem_read_charged(uint16_t addr, uint8_t charge);
// Memory cycles with a strobe of 1.5 us instead of 600 ns, for cards that serve the CPU only in a window of their
// own and need RDY for it (AND-1V: once per 397 ns; the DPI-1 does not see RDY as bus master). Kept until changed.
void bm_mem_slow(bool on);

// Release A0-A7, /IOR, /IOW (and D0-D7), then /HOLD, wait for /HLDA high. Returns NULL or an error text.
const char *bm_end(void);

// The start gate (benchcheck.c, plan 9f): the DPI holds the Z80 in WAIT; /HOLD low, then WAIT released
// (dpi_bus_wait_release): the Z80 ends its machine cycle and gives /HLDA at once, it runs no instruction. NULL = the
// session is open (bm_end ends it); else WAIT may be released already and the Z80 runs: the caller releases anyway.
const char *bm_begin_from_wait(void);
#if defined(DPI_BOARD_DPI1)
const char *bm_begin_soon(void);       // bm_begin 10 ms after a reset already (not the 200 ms of 'running')
#endif
// Experiment (plan 9f): WAIT held, /HOLD low, WAIT released: the time to /HLDA (bm.c)
const char *bm_hold_from_wait(uint32_t wait_us, uint32_t *grant_ns);

// The port framework (devio) owns D0-D7 and core 1 answers the Z80 there. bm_begin calls bm_bus_taken() once
// /HLDA is low (the Z80 is off the bus, no cycle of it waits), bm_end calls bm_bus_giving_back() before /HOLD
// goes high; devio.c has the real ones (core 1 paused, D0-D7 lent, our cycles flushed from the sniffer), the
// weak defaults here do nothing. bm_port_emulated(): the DPI answers this port itself (do not run cycles there).
void bm_bus_taken(void);
void bm_bus_giving_back(void);
bool bm_port_emulated(uint8_t port);

// bm_begin for console commands and 'bench check' (bm_wait.c): when the Z80 does not give the bus ("no /HLDA": it
// waits in WAIT for core 0, a Repository command, a RAM disk block, a track of RPD-1), bm_hold_refused() serves core
// 0's side (main.c) and it tries again, for up to max_ms. Each try waits first for a quiet serial line
// (bm_uart_quiet, at most UART_WAIT_US). A RAM disk job retries from the main loop itself (zrdhw.c).
#define UART_WAIT_US 2000000u
const char *bm_begin_retry(uint32_t max_ms);
bool bm_no_hlda(const char *err);       // the error of bm_begin is "no /HLDA ..." (both boards)
void bm_hold_refused(void);             // weak, empty

// Serial cards in the rack (DSM-1V in [bench]): their UART keeps one received character (1.04 ms at 9600 Bd, 87 us at
// 115200). Two in one session are one too many (2026-10-19: "DR D:" for a pasted "DIR D:" during 'ramdisk save';
// XMODEM DOCPM10 at 115200 under 'ramdisk save' sent 3-32 of 128 packets again). The sniffer notes each Z80 read
// of their data ports and each write of RTS on to their modem control (bm_uart_cycle, core 1). Quiet: no character
// read for 3 ms (not inside a pasted line) and RTS not switched on for 1 s (DOCPM10 and DOPC10 raise it while they
// look for a byte: a transfer runs). bm_uart_quiet waits for that, at most max_us; a RAM disk job does not wait but
// tries again later (zrd.c, zrdhw.c). Typing by hand does not hold anything up.
void bm_uart_port(uint8_t data, uint8_t modem);     // a channel to watch (cards.c from [bench], at the start)
void bm_uart_cycle(uint8_t port, bool read, uint8_t value);     // core 1: each I/O cycle of the Z80
bool bm_uart_is_quiet(void);
bool bm_uart_chars_quiet(void);         // only no character read for 3 ms (the RTS rule left out: fdc.c, 2026-10-19)
void bm_uart_quiet(uint32_t max_us);

typedef struct {
    uint32_t retried_ok, gave_up;       // bm_begin_retry: got the bus after "no /HLDA", or not within max_ms
    uint32_t quiet_waits, quiet_max_us; // bm_uart_quiet: how often it waited for the serial line, the longest wait
} bm_wait_stats_t;
bm_wait_stats_t bm_wait_stats(void);    // since the start ('ramdisk' in expert mode)

// Times of the last session in ns: /HOLD -> /HLDA, bus held, /HOLD released -> /HLDA high
typedef struct {
    uint32_t grant_ns, held_ns, release_ns;
} bm_times_t;
bm_times_t bm_last_times(void);
