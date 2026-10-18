// The cycle counter of the core itself (DWT CYCCNT, each core has its own): the time base of the loops on the path of
// the Z80 (DPI-1, sniffer_dpi1.c).
//
// time_us_32() reads the TIMER on the APB. While the other core reads a slow register there (the AON timer in
// POWMAN: the system time, the RTC card, FatFs), such a read waits up to ~1 us. 2026-10-18: core 1 let mem1 run
// again 0.5-1.3 us late after an IN of ours, and the write of INIR right after it was lost (tests/z80/iordt.asm,
// docs/mereni.md): CP/M loaded from the IDE disk with a wrong byte now and then.

#pragma once

#include <stdint.h>
#include "hardware/structs/m33.h"
#include "dpi_bus.h"

#define DPI_CYC_PER_US (DPI_SYS_KHZ_DEFAULT / 1000u)

static inline void dpi_cyc_init(void) {             // on each core that uses it, once
    m33_hw->demcr |= M33_DEMCR_TRCENA_BITS;
    m33_hw->dwt_ctrl |= M33_DWT_CTRL_CYCCNTENA_BITS;
}

static inline uint32_t dpi_cyc(void) {
    return m33_hw->dwt_cyccnt;
}
