// The board check at the start (board.h)

#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/watchdog.h"
#include "hardware/structs/powman.h"
#include "board.h"

#define COLD_MAGIC 0x434F4C44u          // "COLD" in watchdog scratch 0 (the SDK's watchdog_reboot uses 4-7)
#define RAN_MARK 0xD1C1u                // in POWMAN scratch 0: the DPI has run since the power came

// The reset bits do not tell it: POWMAN CHIP_RESET still says POR after picotool (2026-10-19: a new firmware held
// SAPI and reset it). A POWMAN scratch register keeps its value over every reset but a power cut, so a mark there
// means "not the first start since the power came". Writes may need the POWMAN password (16 bits of data).
static bool ran_before(void) {
    bool was = (powman_hw->scratch[0] & 0xFFFFu) == RAN_MARK;
    powman_hw->scratch[0] = RAN_MARK;
    if ((powman_hw->scratch[0] & 0xFFFFu) != RAN_MARK) powman_hw->scratch[0] = 0x5AFE0000u | RAN_MARK;
    return was;
}

bool board_cold_start(void) {
    static int cold = -1;
    if (cold < 0) {
        bool asked = watchdog_hw->scratch[0] == COLD_MAGIC;
        watchdog_hw->scratch[0] = 0;
        cold = !ran_before() || asked;
    }
    return cold;
}

void board_request_cold(void) {
    watchdog_hw->scratch[0] = COLD_MAGIC;
}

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
