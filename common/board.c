// The board check at the start (board.h)

#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "board.h"

static bool ok;
static uint32_t check_pins;

bool board_looks_like_dpi1(uint32_t *pins) {
    const uint32_t mask = DPI1_SIGN_HIGH | DPI1_SIGN_LOW;
    for (uint pin = 0; pin < 32; pin++) {
        if (DPI1_SIGN_HIGH & (1u << pin)) gpio_set_pulls(pin, false, true);
        if (DPI1_SIGN_LOW & (1u << pin)) gpio_set_pulls(pin, true, false);
    }
    // ~50k * ~20 pF = 1 us; 100 us is plenty. The pull-down is unreliable on the RP2350 A2 (erratum E9) and may leave
    // a floating pin at ~2.2 V: it only makes the DPI-1 pins read 1, which their 10k does anyway. The pull-ups work.
    sleep_us(100);
    uint32_t in = gpio_get_all() & mask;
    for (uint pin = 0; pin < 32; pin++) {
        if (mask & (1u << pin)) gpio_disable_pulls(pin);
    }
    if (pins) *pins = in;
    return (in & DPI1_SIGN_HIGH) == DPI1_SIGN_HIGH && (in & DPI1_SIGN_LOW) == 0;
}

bool board_check(void) {
    bool dpi1 = board_looks_like_dpi1(&check_pins);
#if defined(DPI_BOARD_DPI1)
    ok = dpi1;
#else
    ok = !dpi1;
#endif
    return ok;
}

bool board_ok(void) {
    return ok;
}

uint32_t board_check_pins(void) {
    return check_pins;
}
