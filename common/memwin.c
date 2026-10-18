// DPI-1 memory window (memwin.h)

#include "pico/stdlib.h"
#include "sniffer.h"
#include "ramdisk.h"
#include "memwin.h"

static uint8_t *mem;                    // MEMWIN_SIZE bytes, at an address that is C000h modulo 64 KB
static volatile uint32_t n_writes;

void memwin_init(void) {
    if (!mem) mem = ramdisk_borrow(0x10000u, MEMWIN_BASE, MEMWIN_SIZE);
}

uint8_t *memwin_data(void) {
    return mem;
}

uint32_t memwin_base(void) {
    return mem ? (uint32_t)(uintptr_t)mem - MEMWIN_BASE : 0u;
}

void __not_in_flash_func(memwin_write)(uint16_t a, uint8_t d) {
    if (a < MEMWIN_BASE || !mem || !dpi1_win_active()) return;
    mem[a - MEMWIN_BASE] = d;
    n_writes++;
}

memwin_counts_t memwin_counts(void) {
    memwin_counts_t c = {n_writes};
    return c;
}
