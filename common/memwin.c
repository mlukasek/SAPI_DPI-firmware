// DPI-1 memory: the window, or the whole RAM-1V (memwin.h)

#include <string.h>
#include "pico/stdlib.h"
#include "config.h"
#include "sniffer.h"
#include "ramdisk.h"
#include "memwin.h"

static uint8_t *img;                    // the RAM-1V mode: 64 KB at a multiple of 64 KB
static uint8_t *mem;                    // the window: 16 KB at an address that is C000h modulo 64 KB
static bool ram;
static volatile int bm_map = -1;
static volatile uint32_t n_writes;

void memwin_init(void) {
    if (mem) return;
    char v[8];
    if (config_get("card.ram1v", "enable", v, sizeof(v)) && v[0] == '1') {
        img = ramdisk_borrow(0x10000u, 0, 0x10000u);
        if (img) {
            ram = true;
            memset(img, 0, 0x10000u);   // as RAM-1V after power-on, more or less
            mem = img + MEMWIN_BASE;
            return;
        }
        config_problem("[card.ram1v] enable=1: the RAM disk cache could not lend 64 KB, no RAM-1V");
    }
    mem = ramdisk_borrow(0x10000u, MEMWIN_BASE, MEMWIN_SIZE);
}

bool memwin_ram(void) {
    return ram;
}

uint8_t *memwin_data(void) {
    return mem;
}

uint8_t *memwin_image(void) {
    return img;
}

uint32_t memwin_base(void) {
    if (ram) return (uint32_t)(uintptr_t)img;
    return mem ? (uint32_t)(uintptr_t)mem - MEMWIN_BASE : 0u;
}

bool __not_in_flash_func(memwin_owns)(uint16_t a) {
    if (!ram) return false;
    int m = bm_map;
    return !memwin_hole(a, (uint8_t)(m >= 0 ? m : dpi1_ram_map()));
}

void memwin_bm_map(int map_override) {
    bm_map = map_override;
}

void __not_in_flash_func(memwin_write)(uint16_t a, uint8_t d) {
    if (ram) {
        img[a] = d;                     // mem1 sends only the addresses outside the hole
    } else {
        if (a < MEMWIN_BASE || !mem || !dpi1_win_active()) return;
        mem[a - MEMWIN_BASE] = d;
    }
    n_writes++;
}

memwin_counts_t memwin_counts(void) {
    memwin_counts_t c = {n_writes};
    return c;
}
