// A new firmware from a UF2 file on the SD card into the other partition of the flash, then a restart into it
// (docs/plan.md point 18; the flash operations: flashop.h).
//
// 1. check: the whole file, a few blocks per pass of the main loop (UF2 blocks, family rp2350-arm-s, addresses
//    within a partition, the mark of the board DPI-FIRMWARE;<board>;<version>; in the image, an IMAGE_DEF);
// 2. erase: the sectors of the other partition the image needs, one per pass;
// 3. write: page by page, each read back; the first page (with the IMAGE_DEF) last, with its "try before you buy"
//    flag set: a half written partition is never booted, and a new firmware that does not start properly (it buys
//    itself after 3 s, flashop_poll) is left by the bootrom after 16.7 s for the old one;
// 4. the cards as SAPI left them (dpi keep), then a FLASH_UPDATE reboot into the new partition.
// SAPI runs on; the Z80 stands for each flash operation (an erased sector ~37 ms, a page < 1 ms).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Start an update from the file; false and err: why not. hold_sapi: SAPI stands for the whole update and is reset
// afterwards; so it is anyway with [bus] dram=1, or on the DPI-1 with the memory window or the RAM-1V mapped.
bool fwupdate_start(const char *path, bool hold_sapi, const char **err);
bool fwupdate_holds_sapi(void);         // an update holds SAPI now
bool fwupdate_take_reset(void);         // a held update failed: reset SAPI now (once)
// The automatic update (as unicard.app of Unicard; the emergency way, the web is the main one): at every start,
// before the cards run, the DPI checks /DPI/UPDATE/<board>.UF2 against the running firmware and writes it when it
// differs in any byte, SAPI held, then a cold start resets SAPI. Its firmware runs (or ran already): the file is
// renamed to .OLD, so nothing writes it back later (Martin 2026-12-04). It did not start (the bootrom went back):
// .BAD. A manual update goes the same way: its file is kept under that name until the new firmware runs.
void fwupdate_boot(bool sapi_held, void (*tick)(void));     // main.c: early, sapi_held = the start gate holds SAPI
const char *fwupdate_auto_path(void);   // "/DPI/UPDATE/DPI-1.UF2"
const char *fwupdate_auto_result(uint32_t *quick_us);  // what the check at the start found, its time
void fwupdate_stop(void);
void fwupdate_poll(void);               // from the main loop
bool fwupdate_busy(void);
// the state in one line: "idle", "checking 40 %", "erasing ...", "done: ...", "error: ..."
const char *fwupdate_state(void);
// the restart into the new firmware is due: the address of its partition for the FLASH_UPDATE reboot, else 0
uint32_t fwupdate_reboot_base(void);
// the mark of this firmware: "DPI-FIRMWARE;DPI-1;0.5.3;"
const char *fwupdate_mark(void);
