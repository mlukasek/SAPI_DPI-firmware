// DPI-1 memory window (memwin.h)

#include "pico/stdlib.h"
#include "sniffer.h"
#include "memwin.h"

static uint8_t mem[MEMWIN_SIZE];
static volatile uint32_t n_reads, n_writes, n_refused;

uint8_t *memwin_data(void) {
    return mem;
}

bool __not_in_flash_func(memwin_read)(uint16_t a, uint8_t *d) {
    if (a < MEMWIN_BASE) return false;
    if (!dpi1_win_mapped()) {           // MAP1, MAP2, /RES from U6 in this very cycle
        n_refused++;
        return false;
    }
    *d = mem[a - MEMWIN_BASE];
    n_reads++;
    return true;
}

void __not_in_flash_func(memwin_write)(uint16_t a, uint8_t d) {
    // the program is mem1, so the Z80 has mapped the window by its last OUT 63h (or a reset has cleared the map
    // register and nobody has read at C000h since: the write went to RAM-1V as well, kept here too)
    if (a < MEMWIN_BASE || !dpi1_win_active()) return;
    mem[a - MEMWIN_BASE] = d;
    n_writes++;
}

memwin_counts_t memwin_counts(void) {
    memwin_counts_t c = {n_reads, n_writes, n_refused};
    return c;
}
