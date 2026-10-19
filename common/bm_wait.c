// Bus master, both boards: waiting until the Z80 can give the bus (bm.h, bm_begin_retry) and until a serial card in
// the rack is not receiving a burst of characters (bm_uart_*), 2026-10-19.

#include <string.h>
#include "pico/stdlib.h"
#include "bm.h"

void __attribute__((weak)) bm_hold_refused(void) {
}

bool bm_no_hlda(const char *err) {
    return err && !strncmp(err, "no /HLDA", 8);    // DPI-1L: "... (JP1/JP2 not in BM?)", DPI-1 without it
}

static bm_wait_stats_t st;

bm_wait_stats_t bm_wait_stats(void) {
    return st;
}

const char *bm_begin_retry(uint32_t max_ms) {
    uint32_t t0 = time_us_32();
    bool refused = false;
    for (;;) {
        bm_uart_quiet(UART_WAIT_US);
        const char *err = bm_begin();
        if (!bm_no_hlda(err)) {
            if (refused) st.retried_ok++;
            return err;
        }
        if (time_us_32() - t0 > max_ms * 1000u) {
            st.gave_up++;
            return err;
        }
        refused = true;
        bm_hold_refused();              // the Z80 waits in WAIT for core 0: serve it, it lets go of the bus then
    }
}

// ---- serial cards in the rack ----

#define UART_QUIET_US 3000u             // no character read for this long: not inside a burst (9600 Bd: 1.04 ms each)

static volatile uint32_t watched[8];    // a bit per port: data ports of the UARTs (cards.c from [bench])
static volatile uint32_t last_read_us;  // when the Z80 last read one of them
static volatile bool any;

void bm_uart_port(uint8_t port) {
    watched[port >> 5] |= 1u << (port & 31u);
    any = true;
}

void __not_in_flash_func(bm_uart_cycle)(uint8_t port) {
    if (watched[port >> 5] & (1u << (port & 31u))) last_read_us = time_us_32();
}

void bm_uart_quiet(uint32_t max_us) {
    uint32_t t0 = time_us_32();
    if (!any || t0 - last_read_us >= UART_QUIET_US) return;
    while (time_us_32() - last_read_us < UART_QUIET_US && time_us_32() - t0 < max_us) {
        tight_loop_contents();
    }
    uint32_t w = time_us_32() - t0;
    st.quiet_waits++;
    if (w > st.quiet_max_us) st.quiet_max_us = w;
}
