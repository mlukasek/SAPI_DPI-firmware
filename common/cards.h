// Emulated SAPI cards (from step 17): one place for the main program. Each card has a section in /DPI/DPI.INI;
// without it the card is off.
//   [card.dpp]  DPP-1, 2x 8255 (common/dpp1.c), PMD32-SD on channel 1 or 2
//   [card.ide]  IDE-1, IDE disk + 8255 for a PMD32-SD (common/ide1.c)
//   [pmd32]     the PMD32-SD unit: its "SD card" folder and drives A-D; connected to the DPP-1 or the IDE-1
//   [card.dsm]  DSM-1 or DSM-1V serial card (common/dsm1.c), the PC side on the second USB serial port
//   [card.zrd]  ZRD-1V or ZRMD-1 RAM disk (common/ramdisk.c), a 4 MB image on the SD card with a cache
// The Z80 side of every card runs on core 1 (devio), files and protocols on core 0 (cards_poll).
// enable=0 in a card's section turns it off with all its keys kept (2026-10-17): it is not started, takes no
// port, and the web shows it greyed; 'card on|off <card>' writes the key, the next start of the DPI uses it.

#pragma once

#include <stdbool.h>
#include "i8255.h"
#include "dpi_lock.h"

#define CARD_MAX 2                      // pieces of one card at most (DPP-1, IDE-1, DSM-1, RAM disks), 2026-10-19
void cards_init_print(void);            // 'dpi boot': the cards that took 1 ms or more to start
void cards_init(void);                  // after config_load and devio_init, before devio_start
// The cards turned off with enable=0: i < cards_off(); name from type=, port from base= (or the default).
int cards_off(void);
const char *cards_off_name(int i);
uint8_t cards_off_port(int i);
const char *cards_off_section(int i);
// 'card on|off <card>': the card by its name (DSM-1, dsm, card.dsm, RAM disk, zrd ...); NULL = done, else why not
const char *cards_enable(const char *which, bool on, const char **section);
// A card into DPI.INI (2026-10-19): its section with type= (a type value, or the card's name: its first type), the
// base and its keys; or enable=1 when it is there but off. Checks the ports against the running cards and [bench],
// and the RAM. Messages on the console; true = DPI.INI written (the card runs after 'dpi restart').
bool cards_add(const char *which, const char *base_text);
// Its section out of DPI.INI, all its settings (the file before goes to /DPI/DPI.BAK).
bool cards_remove(const char *which);
void cards_list_print(void);            // console 'card list': the cards the DPI can emulate, in DPI.INI or not
size_t cards_catalog_json(char *buf, size_t size);     // the same for the web: GET /api/v1/catalog; 0 = no room
void cards_bench(void);                 // DPI.INI [bench]: ports of the physical cards (before anything maps ports)
void cards_port_check(const char *name);    // after a devio_card(name) and its devio_map: log, off on a collision
void cards_poll(void);                  // main loop
// Wait ms with the main loop going on in its order: the Repository API, the cards, the watchdog (firmware/commands.c;
// weak here: just a sleep). For waits of commands and web requests (2026-10-27, the stall audit), never from inside
// cards_poll or repo_service.
void dpi_serve_ms(uint32_t ms);
void cards_serve_waits(void);           // the RAM disk and RPD-1 work a waiting Z80 needs (bm_hold_refused)
void cards_reset(void);                 // SAPI reset (/RES)
void cards_print(void);                 // console 'cards'
void cards_pmd_command(char *args);     // console 'pmd [list | mount <A-D> <image> [wp] | eject <A-D>]'
void cards_bench_print(void);           // console 'bench': the physical cards of DPI.INI [bench], then 'bench check'
// DPI.INI [bench] as it is now: one entry per name and key (0 ports, 1 write, 2 other); n entries
typedef struct {
    char name[20];
    char ports[60];         // "00-02h, 10h", or "" for 'other'
    int key;                // 0 ports, 1 write, 2 other
} bench_card_t;
int cards_bench_read(bench_card_t *c, int max);
const char *cards_bench_add(const char *name, const char *ports, bool writes);  // NULL = done (DPI.INI)
bool cards_bench_remove(const char *name);  // false = not there

// The PMD32-SD unit (one, like the real one with one cable): the card whose 8255 it is connected to calls this.
// Reads [pmd32]. false if it is connected to another card already.
bool pmd32_connect(i8255_t *ppi, dpi_lock_t *lock, const char *where);
