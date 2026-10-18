// DPI-1 memory window (docs/dpi1.md, step 6; docs/funkce/okno.md): 16 KB of Pico RAM that the Z80 reads and writes
// at C000h-FFFFh while it has mapped the window through port 63h (MAP1 = H, MAP2 = L: RAM-1V has a hole there and
// the CGA-1V of the author is not selected). The PIO program mem1.pio and the swap: sniffer_dpi1.c.

#pragma once

#include <stdint.h>
#include <stdbool.h>

#define MEMWIN_BASE 0xC000u
#define MEMWIN_SIZE 0x4000u

uint8_t *memwin_data(void);             // core 0: fill or read it (the console, a file)

// Core 1 (devio.c), window mode only. memwin_read: false = not ours (below C000h, or U6 says unmapped: no driving).
bool memwin_read(uint16_t a, uint8_t *d);
void memwin_write(uint16_t a, uint8_t d);

typedef struct {
    uint32_t reads, writes, refused;    // refused: a read at C000h+ while U6 said unmapped
} memwin_counts_t;
memwin_counts_t memwin_counts(void);
