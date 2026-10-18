// DPI-1 memory (docs/funkce/okno.md, docs/funkce/ram1v.md): Pico RAM that the Z80 reads and writes, served by
// mem1.pio (sniffer_dpi1.c). Two modes, chosen at the start:
//   window   16 KB at C000h-FFFFh while the Z80 has mapped it through port 63h (MAP1 = H, MAP2 = L: RAM-1V has a hole
//            there and the CGA-1V is not selected); 'bus win on'
//   RAM-1V   DPI.INI [card.ram1v] enable=1: the whole RAM-1V (64 KB) with its holes, F800h-FFFFh (AND-1V) at
//            MAP1 = L and C000h-FFFFh at MAP1 = H; mem1 runs all the time
//
// mem1 puts the Z80 address under a base of 64 KB (Y << 16 | A15-A0) and a DMA channel reads the byte there, so the
// memory lies at a multiple of 64 KB (window: at base + C000h): borrowed from the RAM disk cache (ramdisk_borrow).

#pragma once

#include <stdint.h>
#include <stdbool.h>

#define MEMWIN_BASE 0xC000u
#define MEMWIN_SIZE 0x4000u

void memwin_init(void);                 // once at the start (before the port framework): DPI.INI decides the mode
bool memwin_ram(void);                  // the RAM-1V mode
uint8_t *memwin_data(void);             // core 0: the window (C000h-FFFFh; in the RAM-1V mode its upper 16 KB)
uint8_t *memwin_image(void);            // the RAM-1V mode: all 64 KB (else NULL)
uint32_t memwin_base(void);             // for mem1: the address of Z80 address 0 (0: none)

// The hole of RAM-1V at this map (63h bits 7-6): MAP1 = L F800h-FFFFh, MAP1 = H C000h-FFFFh
static inline bool memwin_hole(uint16_t a, uint8_t map) {
    return a >= ((map & 0x40u) ? 0xC000u : 0xF800u);
}

// The bus master of the DPI (bm_dpi1.c) in the RAM-1V mode: is this address ours (then bm reads and writes the
// image, the bus has no RAM there)? map_override >= 0: the map 'bus map' has switched to for the moment.
bool memwin_owns(uint16_t a);
void memwin_bm_map(int map_override);

// Core 1 (devio.c): a write of the Z80 (the PIO answers the reads itself)
void memwin_write(uint16_t a, uint8_t d);

typedef struct {
    uint32_t writes;
} memwin_counts_t;
memwin_counts_t memwin_counts(void);
