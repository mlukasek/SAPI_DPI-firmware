// A light lock between the two cores for the port framework (step 13d).
//
// The SDK spin_lock_blocking() also saves and disables interrupts and, on the RP2350, is a software lock with
// barriers: about 30 cycles per lock and unlock. On the path of a waiting Z80 that cost a whole wait state.
// This one is one byte with LDREXB/STREXB: interrupts stay on. Core 1 has none; if an interrupt on core 0 comes
// while core 0 holds the lock, core 1 waits that much longer (a few microseconds at most).
//
// Test and test-and-set: a core that waits only reads the byte and tries LDREXB/STREXB once it reads 0. The first
// version spun on the test-and-set itself, so a waiting core 1 stored to the byte all the time; every such store
// clears the exclusive monitor of core 0, whose STREXB then never succeeded. 2026-10-20 the night soak hung after
// 35 min: the main loop held the lock of DPP-1 (warm.c saving the 8255), the PMD32 timer interrupt on top of it
// tried the lock (a try, it would have given up at once) and looped in its LDREXB/STREXB for ever, core 1 waited
// in dpp_read: USB, the web and the Z80 stood (found by SWD: both cores halted at those places, again and again).

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "pico/platform.h"

typedef volatile uint8_t dpi_lock_t;

static inline void dpi_lock(dpi_lock_t *l) {
    while (*l || __atomic_test_and_set((void *)l, __ATOMIC_ACQUIRE)) {
        tight_loop_contents();
    }
}

// one try: false when it is taken (an interrupt must not wait for the code it interrupted)
static inline bool dpi_trylock(dpi_lock_t *l) {
    return !*l && !__atomic_test_and_set((void *)l, __ATOMIC_ACQUIRE);
}

static inline void dpi_unlock(dpi_lock_t *l) {
    __atomic_clear((void *)l, __ATOMIC_RELEASE);
}
