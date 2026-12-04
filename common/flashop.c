// Erasing and programming the flash while SAPI runs (flashop.h, docs/plan.md point 18).

#include "flashop.h"

#include "pico/stdlib.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "devio.h"
#if defined(DPI_BOARD_DPI1)
#include "sniffer.h"
#endif

#define PARK_WAIT_US 20000u             // core 1 ends the cycle it serves; a handler takes microseconds
#define QUIET_US     100000u            // the bus watchdog stays quiet this long after an operation

volatile bool flashop_park_req;
static volatile bool parked;
static volatile bool busy, ran;
static uint32_t n_ops, max_hold_us, last_op_us, last_end;
extern char __flash_binary_end;

// Core 1, from its loop (flashop_core1_check): stand still in RAM until core 0 is done with the flash. Interrupts
// off: a handler of core 1 in the flash would end in a bus error now.
void __not_in_flash_func(flashop_core1_park)(void) {
    uint32_t s = save_and_disable_interrupts();
    parked = true;
    while (flashop_park_req) tight_loop_contents();
    parked = false;
    restore_interrupts(s);
}

// Core 0, interrupts off: nothing may run from the flash while it is busy (the SDK functions are in RAM)
static void __not_in_flash_func(op_now)(uint32_t off, const uint8_t *data, uint32_t len) {
    uint32_t s = save_and_disable_interrupts();
    if (data) flash_range_program(off, data, len);
    else flash_range_erase(off, len);
    restore_interrupts(s);
}

// one operation with the Z80 held and core 1 parked
static const char *one(uint32_t off, const uint8_t *data, uint32_t len) {
    busy = true;
    uint32_t t0 = time_us_32();
    devio_hold_z80(true);
    busy_wait_us(3);                    // the Z80 ends the bus cycle it is in, the next one waits
    flashop_park_req = true;
    while (!parked && time_us_32() - t0 < PARK_WAIT_US) tight_loop_contents();
    const char *err = NULL;
    if (parked) {
        uint32_t t1 = time_us_32();
        op_now(off, data, len);
        last_op_us = time_us_32() - t1;
        n_ops++;
    } else {
        err = "core 1 did not stop";
    }
    flashop_park_req = false;
    devio_hold_z80(false);
    uint32_t held = time_us_32() - t0;
    if (held > max_hold_us) max_hold_us = held;
    last_end = time_us_32();
    ran = true;
    busy = false;
    return err;
}

static const char *check(uint32_t off, uint32_t len, uint32_t unit) {
    if (off % unit || len % unit) return "not whole sectors or pages";
    if (off < flashop_image_end()) return "that is the running firmware";
    if (off + len > PICO_FLASH_SIZE_BYTES || off + len < off) return "beyond the end of the flash";
#if defined(DPI_BOARD_DPI1)
    // core 1 keeps the memory window and the RAM-1V in step with the map of SAPI (win_check): not while it stands
    if (dpi1_win_active()) return "not while the memory window or the RAM-1V of the DPI-1 is mapped";
#endif
    return NULL;
}

bool flashop_erase(uint32_t off, uint32_t len, const char **err) {
    const char *e = check(off, len, FLASHOP_SECTOR);
    for (uint32_t a = off; !e && a < off + len; a += FLASHOP_SECTOR) e = one(a, NULL, FLASHOP_SECTOR);
    if (err) *err = e;
    return !e;
}

bool flashop_program(uint32_t off, const uint8_t *data, uint32_t len, const char **err) {
    const char *e = check(off, len, FLASHOP_PAGE);
    if (!e && (uintptr_t)data < SRAM_BASE) e = "the data must be in RAM";
    for (uint32_t done = 0; !e && done < len;) {
        uint32_t n = len - done > FLASHOP_SECTOR ? FLASHOP_SECTOR : len - done;
        e = one(off + done, data + done, n);
        done += n;
    }
    if (err) *err = e;
    return !e;
}

bool flashop_quiet(void) {
    return busy || (ran && time_us_32() - last_end < QUIET_US);
}

void flashop_stats(uint32_t *ops, uint32_t *max_hold, uint32_t *last_us) {
    *ops = n_ops;
    *max_hold = max_hold_us;
    *last_us = last_op_us;
}

uint32_t flashop_image_end(void) {
    uint32_t end = (uint32_t)(uintptr_t)&__flash_binary_end - XIP_BASE;
    return (end + FLASHOP_SECTOR - 1u) & ~(FLASHOP_SECTOR - 1u);
}
