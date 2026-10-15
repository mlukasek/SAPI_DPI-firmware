// A light lock between the two cores for the port framework (step 13d).
//
// The SDK spin_lock_blocking() also saves and disables interrupts and, on the RP2350, is a software lock with
// barriers: about 30 cycles per lock and unlock. On the path of a waiting Z80 that cost a whole wait state.
// This one is one byte with LDREXB/STREXB: interrupts stay on. Core 1 has none; if an interrupt on core 0 comes
// while core 0 holds the lock, core 1 waits that much longer (a few microseconds at most).

#pragma once

#include <stdint.h>
#include "pico/platform.h"

typedef volatile uint8_t dpi_lock_t;

static inline void dpi_lock(dpi_lock_t *l) {
    while (__atomic_test_and_set((void *)l, __ATOMIC_ACQUIRE)) {
        tight_loop_contents();
    }
}

static inline void dpi_unlock(dpi_lock_t *l) {
    __atomic_clear((void *)l, __ATOMIC_RELEASE);
}
