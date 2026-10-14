// Interrupts to the Z80: pull /INT0, wait for /INTA, release /INT0 (JP1/JP2 on DPI-1L in INT)
//
// JP1 in INT (1-2): GP19 = /INT0 (bus pin 62, Z80 /INT on JPR-1V, 1k pull-up, shared with DSM-1V).
// JP2 in INT (1-2): GP20 = /INTA (bus pin 61) = /IORQ + /M1 on JPR-1V, low during the interrupt acknowledge.
//
// The Z80 /INT is level sensitive: it is sampled at the end of every instruction while interrupts are
// enabled. The line must go high again before the handler re-enables interrupts (EI; RET), otherwise the
// same request is taken twice. Like a Z80 peripheral, we keep /INT0 low only until the acknowledge:
// the moment /INTA falls, /INT0 is released.
//
// Times with the cycle counter DWT CYCCNT (6.67 ns), interrupts off, code in RAM (see 06_hold).

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "hardware/structs/m33.h"
#include "dpi_bus.h"
#include "int_line.h"

#define INTA_TIMEOUT_US 10000

const char *__not_in_flash_func(int_raise)(uint32_t *latency_ns) {
    *latency_ns = 0;
    if (!gpio_get(DPI_PIN_RES)) {
        return "/RES is low: SAPI off or in reset";
    }
    if (!gpio_get(DPI_PIN_INTA_HLDA)) {
        return "/INTA is already low (JP2 not in INT?)";
    }
    m33_hw->demcr |= M33_DEMCR_TRCENA_BITS;
    m33_hw->dwt_ctrl |= M33_DWT_CTRL_CYCCNTENA_BITS;
    const uint32_t cycles_per_us = clock_get_hz(clk_sys) / 1000000u;
    const uint32_t timeout = INTA_TIMEOUT_US * cycles_per_us;

    uint32_t irq_state = save_and_disable_interrupts();
    uint32_t t0 = m33_hw->dwt_cyccnt;
    gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_OUT);        // /INT0 low (open-drain, output value 0)
    while (gpio_get(DPI_PIN_INTA_HLDA)) {
        if (m33_hw->dwt_cyccnt - t0 > timeout) {
            gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_IN);
            restore_interrupts(irq_state);
            return "no /INTA within 10 ms (Z80 interrupts disabled? JP1/JP2 not in INT?)";
        }
    }
    gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_IN);         // acknowledged: release /INT0 at once
    uint32_t t1 = m33_hw->dwt_cyccnt;
    restore_interrupts(irq_state);

    *latency_ns = (uint32_t)((uint64_t)(t1 - t0) * 1000u / cycles_per_us);
    return NULL;
}
