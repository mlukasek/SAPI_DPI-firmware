// Bus master mode, part 1: request the bus with /HOLD, wait for /HLDA, give it back. Nothing is driven yet.
//
// JP1/JP2 on DPI-1L in BM (2-3): GP19 = /HOLD (bus pin 2, goes to Z80 /BUSRQ on JPR-1V, 1k pull-up),
// GP20 = /HLDA (bus pin 5, Z80 /BUSAK through a 74LS125). With /HLDA low the Z80 floats its buses, JPR-1V's
// 74LS245 and (JP3 on ARB-1C in AEN) the 8282 address buffers are off; /IOR, /IOW, /MR, /MW stay high
// on their pull-ups. Rules from navrh.md (BM 1-8) used here:
//  1. start only with /RES high and /HLDA high (low /HLDA = another bus master, e.g. MFC-1A)
//  2. pull /HOLD and wait for /HLDA with a timeout
//  4. release /HOLD only after everything we drove is released (nothing yet in this step)
//  5. keep it short: no Z80 refresh, interrupts and serial reception are delayed (max 500 us here)
//  8. check /RES first: in reset /HLDA reads low as well
//
// Times are measured with the Cortex-M33 cycle counter DWT CYCCNT: one count per CPU clock, 6.67 ns at 150 MHz.

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "hardware/structs/m33.h"
#include "dpi_bus.h"
#include "bm_hold.h"

#define GRANT_TIMEOUT_US 2000

static inline uint32_t cycles(void) {
    return m33_hw->dwt_cyccnt;
}

static inline uint32_t cycles_to_ns(uint32_t c) {
    return (uint32_t)((uint64_t)c * 1000000000u / clock_get_hz(clk_sys));
}

static void cycle_counter_on(void) {
    m33_hw->demcr |= M33_DEMCR_TRCENA_BITS;          // enable the debug/trace block (DWT lives there)
    m33_hw->dwt_ctrl |= M33_DWT_CTRL_CYCCNTENA_BITS; // start counting
}

// __not_in_flash_func: this function is copied to RAM at startup. Code normally runs from the external
// QSPI flash through a cache (XIP); the first run of a function not in the cache waits for the flash,
// which made the first hold measurably longer (12.5 us instead of 10 us). Inside the critical part only
// inline functions are used (gpio_get, gpio_get_all, the cycle counter), nothing that lives in flash.
bool __not_in_flash_func(bm_hold)(uint32_t hold_us, hold_result_t *r) {
    *r = (hold_result_t){0};
    if (hold_us > 500) {
        hold_us = 500;
    }
    if (!gpio_get(DPI_PIN_RES)) {
        r->error = "/RES is low: SAPI off or in reset";
        return false;
    }
    if (!gpio_get(DPI_PIN_INTA_HLDA)) {
        r->error = "/HLDA is already low: another bus master has the bus (or JP2 not in BM)";
        return false;
    }
    cycle_counter_on();
    const uint32_t cycles_per_us = clock_get_hz(clk_sys) / 1000000u;
    const uint32_t timeout = GRANT_TIMEOUT_US * cycles_per_us;

    // no interrupts while we have the bus: exact times, and nothing can make the hold longer
    uint32_t irq_state = save_and_disable_interrupts();

    uint32_t t0 = cycles();
    gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_OUT);        // /HOLD low (open-drain, output value 0)
    while (gpio_get(DPI_PIN_INTA_HLDA)) {
        if (cycles() - t0 > timeout) {
            gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_IN);
            restore_interrupts(irq_state);
            r->error = "no /HLDA within 2 ms (Z80 held in WAIT? JP1/JP2 not in BM?)";
            return false;
        }
    }
    uint32_t t_grant = cycles();
    r->pins_held = gpio_get_all() & DPI_BUS_MASK;

    // we have the bus; this is where a later step will drive A0-A7, /IOR, /IOW and D0-D7
    const uint32_t hold_cycles = hold_us * cycles_per_us;
    while (cycles() - t_grant < hold_cycles) {
    }

    uint32_t t_free = cycles();
    gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_IN);         // /HOLD released, the 1k pull-up on JPR-1V takes it high
    while (!gpio_get(DPI_PIN_INTA_HLDA)) {
        if (cycles() - t_free > timeout) {
            restore_interrupts(irq_state);
            r->error = "/HLDA did not go high again within 2 ms";
            return false;
        }
    }
    uint32_t t_back = cycles();
    restore_interrupts(irq_state);

    r->grant_ns = cycles_to_ns(t_grant - t0);
    r->held_ns = cycles_to_ns(t_free - t_grant);
    r->release_ns = cycles_to_ns(t_back - t_free);
    return true;
}
