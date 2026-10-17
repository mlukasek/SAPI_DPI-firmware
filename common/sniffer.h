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

// Cycles lost because the FIFO was full (interrupt mode only, counted when the FIFO was found full)
uint32_t sniffer_overflows(void);
