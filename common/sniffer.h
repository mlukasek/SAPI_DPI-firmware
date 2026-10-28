// Bus sniffer: one PIO state machine captures every /IOR and /IOW cycle (address + data) in order

#pragma once

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint32_t t_us;      // time when the ARM core took the cycle from the FIFO (time_us_32)
    uint8_t  addr;      // A0-A7
    uint8_t  data;      // D0-D7
    char     kind;      // 'R' = /IOR (IN), 'W' = /IOW (OUT)
} io_cycle_t;

// Load the PIO program and start the state machine. Call once after dpi_bus_init_passive().
void sniffer_init(void);

// Throw away whatever is waiting in the FIFO (old cycles, or our own bus master cycles).
void sniffer_flush(void);

// Polling mode: take one captured cycle if there is any.
// want_reads / want_writes: cycles of the other kind are taken from the FIFO and dropped.
bool sniffer_poll(io_cycle_t *out, bool want_reads, bool want_writes);

// Fast polling (runs from RAM, for core 1 of the port framework): one cycle word, read it with dpi_cycle_port,
// dpi_cycle_data, dpi_cycle_is_read, dpi_cycle_is_write (dpi_bus.h). Counts overflows like the interrupt mode.
bool sniffer_poll_raw(uint32_t *pins);

// Interrupt mode: from now on every captured cycle is passed to 'callback' from a PIO interrupt,
// so none is lost while the main loop is busy (USB, SD card). Do not call sniffer_poll() any more.
// The callback runs in interrupt context: keep it short.
typedef void (*sniffer_callback_t)(const io_cycle_t *cycle);
void sniffer_start_irq(sniffer_callback_t callback);

// Cycles lost because the FIFO was found full
uint32_t sniffer_overflows(void);

// ---- DPI-1 only (sniffer_dpi1.c: the PIO block of the bus, devio1.pio and sniff1.pio) ----

// The I/O mode (devio1, the default): a table decides by DMA; our reads and every write wait (WAIT) until core 1
// has answered. Core 1:
#define DPI1_EV_NONE    0
#define DPI1_EV_READ    1       // our port: *w = port; answer dpi1_bus_answer(0x100 | byte) to drive it, 0 not to
#define DPI1_EV_WRITE   2       // *w = port << 8 | data; answer (any word) once the handler has run
#define DPI1_EV_CYCLE   3       // *w = a cycle word (the 'all' mode); nothing to answer
#define DPI1_EV_READ_SEEN 4     // a foreign read, the PIO did not wait: *w = port, nothing to answer
int dpi1_bus_poll(uint32_t *w);
void dpi1_bus_port(uint8_t port, bool read_ours);  // devio_map: is a read of this port ours (the table of devio1)
bool dpi1_bus_answer(uint32_t a);   // false: too late (the watchdog answered, or the cycle was cut off)
// Core 0 main loop: a cycle has waited 50 ms for core 1 -> WAIT off without data (true when that happened);
// also ends the 'all' mode (trace full, or 1 s over).
bool dpi1_bus_watchdog(void);

// The memory window (mem1.pio, docs/funkce/okno.md): with 'bus win on', an OUT 63h with MAP1 = H, MAP2 = L makes
// core 1 load mem1 (memory at C000h-FFFFh without wait states; every IN and OUT through core 1, EV_READ for every
// IN); an OUT 63h with other bits, or U6 showing the window unmapped (a reset), loads devio1 again.
void dpi1_win_enable(bool on);
bool dpi1_win_enabled(void);
bool dpi1_win_active(void);
void dpi1_win_counts(uint32_t *swaps, uint32_t *lost, uint32_t *checks, int *st);
// RAM-1V mode (memwin.h): 63h bits 7-6 (MAP2, MAP1) the hole of mem1 follows
uint8_t dpi1_ram_map(void);
uint32_t dpi1_ram_resets(void);            // maps set back to 00 because the Z80 started at 0000h (a reset)
int dpi1_ring_last(uint32_t *out, int n);  // the last n words of the ring (diagnostics)
void dpi1_watchdog_last(uint32_t *word, uint32_t *state);  // at the last watchdog answer (diagnostics)
uint32_t dpi1_ring_backlog(bool clear);    // the most words core 1 was behind (of 256)
uint32_t dpi1_sm_state(void);              // diagnostics (see sniffer_dpi1.c)
void dpi1_poll_gaps(uint32_t *out_max, uint32_t *in_max);  // diagnostics: core 1 cycles

// The 'all' mode (sniff1): every cycle, memory too, as cycle words, for at most 1 s. The emulated ports do NOT
// answer meanwhile (no WAIT, no data).
void sniffer_mode_all(bool all);
bool sniffer_mode_is_all(void);

// PB0-7 for the ARM (status register, latches): the state machine is stopped between two cycles with every gate
// closed and PB goes to the SIO (inputs). A cycle that does not end within ~30 us (SAPI off: all strobes low) is
// cut off, except one that waits for core 1: then false, no PB (try again later). Interrupts must be off.
// sniffer_pb_give() only after a true.
bool sniffer_pb_take(void);
void sniffer_pb_give(void);

typedef struct {
    uint32_t m1, mem_r, mem_w, io_r, io_w;  // cycles taken (memory ones in the 'all' mode only)
    uint32_t lost;                          // FIFO found full
    uint32_t broken;                        // 'all' mode: an address without data or the other way round, or a
                                            // cycle that ended before its data were read
    uint32_t cut;                           // cycles cut off by sniffer_pb_take()
    uint32_t watchdog;                      // cycles released by the watchdog (core 1 did not answer)
    uint32_t resets;                        // /RES low seen by core 1 (resets of SAPI)
} sniffer_counts_t;
sniffer_counts_t sniffer_counts(void);
const volatile uint32_t *sniffer_cut_pcs(void);
const volatile uint32_t *sniffer_broken_kinds(void); // [12]: broken cycles by kind, the last address words (dpi1.c)     // [32]: cut-offs by the program counter of the state machine

// Trace: the 'n' cycles (all kinds) from the next /M1 fetch at 'addr' on (SNIFFER_TRACE_ANY: at any address;
// n up to SNIFFER_TRACE_MAX). sniffer_trace_arm() switches to the 'all' mode; back to the I/O mode when the trace
// is full or after max_ms (0: 1 s, at most 120 s; dpi1_bus_watchdog). A long wait is for a rare event, e.g. a fetch
// at 0030h after a bad read (2026-10-23, RAM-1V); the emulated ports do not answer meanwhile.
// SNIFFER_TRACE_OUT | port: from an OUT to that port. The trace starts with up to 32 cycles from before the trigger
// (sniffer_trace_pre() says how many).
#define SNIFFER_TRACE_MAX 256
#define SNIFFER_TRACE_ANY 0x10000u
#define SNIFFER_TRACE_OUT 0x20000u
#define SNIFFER_TRACE_LOW 0x40000u          // an /M1 fetch at 0008h-00FFh: a program that ran away (RST, zeros)
void sniffer_trace_arm(uint32_t addr, int n, uint32_t max_ms);
int sniffer_trace_pre(void);
void sniffer_start(void);           // the state machine runs from now on (devio_start, together with core 1)
void sniffer_keep_wait(bool on);    // devio_keep_wait on the DPI-1 (the start gate)
void sniffer_wait_to_pio(void);     // devio_rdy_to_pio on the DPI-1
int dpi1_status_sample(void);       // U6 from the pins while devio1 waits for a cycle; -1: not now
bool dpi1_bus_started(void);        // sniffer_start() done: devio1 runs
bool dpi1_res_seen(void);           // core 1 saw /RES low since the last call
// The bus master (bm_dpi1.c, interrupts off, /HLDA low): all pins of the board to the SIO and back
bool dpi1_bus_lend(void);
void dpi1_bus_return(void);
// IM 2: the vector in the INTA cycle (dpi_bus_int0_vector). ready: devio1 runs (not the memory window, RAM-1V, the
// 'all' mode or the bus master). answer: interrupts off, /INT0 already low; waits up to wait_cyc (dpi_cyc) for /INTA
// and drives vec onto D0-D7 until /INTA rises. false: no /INTA (*took_cyc: how long it waited for it). *late:
// /INTA was low already when the watch began (the Z80 may have read the empty bus).
bool dpi1_inta_ready(void);
bool dpi1_inta_answer(uint8_t vec, uint32_t wait_cyc, uint32_t *took_cyc, bool *late);
int sniffer_trace_get(const uint32_t **words);  // cycle words captured so far; < 0 while armed and not started
