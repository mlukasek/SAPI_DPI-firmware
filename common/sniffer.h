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

// ---- DPI-1 only (sniffer_dpi1.c, sniff1.pio) ----

// I/O cycles only (the default: the framework and the trackers need these) or all cycles, memory too (more than
// a million a second at 4 MHz: core 1 may not keep up, see sniffer_counts().lost).
void sniffer_mode_all(bool all);

// PB0-7 for the ARM (status register, latches): the state machine is stopped between two cycles with every gate
// closed. A cycle that does not end within ~5 us (SAPI off: all strobes low) is cut off. Interrupts must be off.
void sniffer_pb_take(void);
void sniffer_pb_give(void);

typedef struct {
    uint32_t m1, mem_r, mem_w, io_r, io_w;  // cycles taken (memory ones in the 'all' mode only)
    uint32_t lost;                          // FIFO found full
    uint32_t broken;                        // an address without data or the other way round, or a cycle that
                                            // ended before its data were read
    uint32_t cut;                           // cycles cut off by sniffer_pb_take()
} sniffer_counts_t;
sniffer_counts_t sniffer_counts(void);

// Trace: the 'n' cycles (all kinds) from the next /M1 fetch at 'addr' on (SNIFFER_TRACE_ANY: at any address;
// n up to SNIFFER_TRACE_MAX). sniffer_trace_arm() switches to the 'all' mode, the trace switches back when full.
#define SNIFFER_TRACE_MAX 256
#define SNIFFER_TRACE_ANY 0x10000u
void sniffer_trace_arm(uint32_t addr, int n);
int sniffer_trace_get(const uint32_t **words);  // cycle words captured so far; < 0 while armed and not started
