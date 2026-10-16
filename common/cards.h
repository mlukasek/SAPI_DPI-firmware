// Emulated SAPI cards (from step 17): one place for the main program. Each card has a section in /DPI/DPI.INI;
// without it the card is off.
//   [card.dpp]  DPP-1, 2x 8255 (common/dpp1.c), PMD32-SD on channel 1 or 2
//   [card.ide]  IDE-1, IDE disk + 8255 for a PMD32-SD (common/ide1.c)
//   [pmd32]     the PMD32-SD unit: its "SD card" folder and drives A-D; connected to the DPP-1 or the IDE-1
//   [card.dsm]  DSM-1 or DSM-1V serial card (common/dsm1.c), the PC side on the second USB serial port
//   [card.zrd]  ZRD-1V or ZRMD-1 RAM disk (common/ramdisk.c), a 4 MB image on the SD card with a cache
// The Z80 side of every card runs on core 1 (devio), files and protocols on core 0 (cards_poll).

#pragma once

#include <stdbool.h>
#include "i8255.h"
#include "dpi_lock.h"

void cards_init(void);                  // after config_load and devio_init, before devio_start
void cards_bench(void);                 // DPI.INI [bench]: ports of the physical cards (before anything maps ports)
void cards_port_check(const char *name);    // after a devio_card(name) and its devio_map: log, off on a collision
void cards_poll(void);                  // main loop
void cards_reset(void);                 // SAPI reset (/RES)
void cards_print(void);                 // console 'cards'
void cards_pmd_command(char *args);     // console 'pmd [list | mount <A-D> <image> [wp] | eject <A-D>]'
void cards_bench_print(void);           // console 'bench': the physical cards of DPI.INI [bench]
const char *cards_bench_add(const char *name, const char *ports, bool writes);  // NULL = done (DPI.INI)
bool cards_bench_remove(const char *name);  // false = not there

// The PMD32-SD unit (one, like the real one with one cable): the card whose 8255 it is connected to calls this.
// Reads [pmd32]. false if it is connected to another card already.
bool pmd32_connect(i8255_t *ppi, dpi_lock_t *lock, const char *where);
