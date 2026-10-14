// Bus sniffer: two PIO state machines capture every /IOR and /IOW cycle (address + data)

#pragma once

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint32_t t_us;      // time when the ARM core took the cycle from the FIFO (time_us_32)
    uint8_t  addr;      // A0-A7
    uint8_t  data;      // D0-D7
    char     kind;      // 'R' = /IOR (IN), 'W' = /IOW (OUT)
} io_cycle_t;

// Load the PIO program and start both state machines. Call once after dpi_bus_init_passive().
void sniffer_init(void);

// Throw away whatever is waiting in the FIFOs (old cycles).
void sniffer_flush(void);

// Take one captured cycle if there is any. Reads first, then writes.
// want_reads / want_writes: cycles of the other kind are taken from the FIFO and dropped.
bool sniffer_poll(io_cycle_t *out, bool want_reads, bool want_writes);
