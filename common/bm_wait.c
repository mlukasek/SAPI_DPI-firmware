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

static volatile uint32_t data_ports[8];     // a bit per port: data of the UARTs (cards.c from [bench])
static volatile uint32_t modem_ports[8];    // ... and their modem control (b0 = RTS)
static volatile uint32_t last_read_us;      // when the Z80 last read a character
static volatile uint32_t last_rts_us;       // ... or switched RTS on (a program with flow control, DOCPM10)
#define RTS_QUIET_US 1000000u               // RTS: a transfer runs, keep away until it has been off for 1 s
static volatile bool any;

void bm_uart_port(uint8_t data, uint8_t modem) {
    data_ports[data >> 5] |= 1u << (data & 31u);
    modem_ports[modem >> 5] |= 1u << (modem & 31u);
    any = true;
}

void __not_in_flash_func(bm_uart_cycle)(uint8_t port, bool read, uint8_t value) {
    uint32_t bit = 1u << (port & 31u);
    if (read) {
        if (data_ports[port >> 5] & bit) last_read_us = time_us_32();
    } else if ((modem_ports[port >> 5] & bit) && (value & 1u)) {
        last_rts_us = time_us_32();
    }
}

bool bm_uart_chars_quiet(void) {
    return !any || time_us_32() - last_read_us >= UART_QUIET_US;
}

bool bm_uart_is_quiet(void) {
    uint32_t t = time_us_32();
    return !any || (t - last_read_us >= UART_QUIET_US && t - last_rts_us >= RTS_QUIET_US);
}

void bm_uart_quiet(uint32_t max_us) {
    uint32_t t0 = time_us_32();
    if (!any || (t0 - last_read_us >= UART_QUIET_US && t0 - last_rts_us >= RTS_QUIET_US)) return;
    while ((time_us_32() - last_read_us < UART_QUIET_US || time_us_32() - last_rts_us < RTS_QUIET_US)
           && time_us_32() - t0 < max_us) {
        tight_loop_contents();
    }
    uint32_t w = time_us_32() - t0;
    st.quiet_waits++;
    if (w > st.quiet_max_us) st.quiet_max_us = w;
}
