// Bus master mode, part 1: request the bus with /HOLD, wait for /HLDA, give it back. Nothing is driven yet.

#pragma once

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    const char *error;      // NULL = OK
    uint32_t grant_ns;      // /HOLD low -> /HLDA low (the Z80 has finished its machine cycle and let the bus go)
    uint32_t held_ns;       // how long we really had the bus
    uint32_t release_ns;    // /HOLD high -> /HLDA high (the Z80 runs again)
    uint32_t pins_held;     // all bus pins read while we had the bus
} hold_result_t;

// Take the bus for 'hold_us' microseconds (max 500) and give it back. Interrupts are off meanwhile.
bool bm_hold(uint32_t hold_us, hold_result_t *r);
