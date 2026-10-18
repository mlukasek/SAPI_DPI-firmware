// DPI-1 memory window (docs/dpi1.md, step 6; docs/funkce/okno.md): 16 KB of Pico RAM that the Z80 reads and writes
// at C000h-FFFFh while it has mapped the window through port 63h (MAP1 = H, MAP2 = L: RAM-1V has a hole there and
// the CGA-1V of the author is not selected). The PIO program mem1.pio and the swap: sniffer_dpi1.c.
//
// mem1 puts the Z80 address under a base of 64 KB (Y << 16 | A15-A0) and a DMA channel reads the byte there, so the
// window lies at base + C000h with base a multiple of 64 KB: borrowed from the RAM disk cache (ramdisk_borrow).

#pragma once

#include <stdint.h>
#include <stdbool.h>

#define MEMWIN_BASE 0xC000u
#define MEMWIN_SIZE 0x4000u

void memwin_init(void);                 // once at the start (before the port framework)
uint8_t *memwin_data(void);             // core 0: fill or read it (the console, a file); NULL: no window
uint32_t memwin_base(void);             // for mem1: the address of Z80 address 0 (0: no window)

// Core 1 (devio.c), window mode only: a write of the Z80 (the PIO answers the reads itself)
void memwin_write(uint16_t a, uint8_t d);

typedef struct {
    uint32_t writes;
} memwin_counts_t;
memwin_counts_t memwin_counts(void);
