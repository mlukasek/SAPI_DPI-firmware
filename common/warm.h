// The state of the emulated cards over a restart of the DPI (2026-10-17). A new firmware, 'dpi restart' after a
// change of DPI.INI: SAPI goes on running, but the emulated chips used to start again from their reset state. The
// BIOS of CP/M programs the 8255 of DPP-1 and IDE-1 once, at its start, so after a restart of the DPI the drives
// B: (IDE) and D:, E: (PMD32-SD) hung until SAPI was reset; RPD-1 would lose where its heads are.
//
// So the cards hand over their register state: the main loop keeps a copy in RAM that the start does not clear
// (__uninitialized_ram, 10 times a second, a few hundred bytes), and the next start gives it back to a card of
// the same name on the same port (the tag), if the copy is whole (checksum) and of this layout (WARM_VERSION).
// After a power cut the copy is gone (the checksum fails) and SAPI starts from its reset anyway.
// It is an attempt, not a guarantee (a reset of SAPI is): not kept is an operation in progress (a sector being
// moved, a PMD32-SD command, a character on a line), RAM disk changes not yet on the SD card when the restart
// came without warning (new firmware), and any state a card does not hand over.

#pragma once

#include <stdbool.h>
#include <stddef.h>

#define WARM_VERSION 1                  // + 1 when what a card hands over changes its layout

// tag: unique per card and port ("8255 DPP-1 28h"), up to 23 characters; save fills buf with len bytes (core 0,
// the card takes its lock), restore takes them back (at the start, before core 1 runs)
void warm_keep(const char *tag, size_t len, void (*save)(void *buf), void (*restore)(const void *buf));
void warm_restore(void);                // after the cards started, before devio_start
void warm_poll(void);                   // main loop
void warm_save_now(void);               // before an intentional restart
// New firmware over USB (picotool): the boot ROM in BOOTSEL mode overwrites that RAM (2026-10-17, measured), so
// tools/load.py first asks 'dpi keep', which writes the copy to /DPI/WARM.BIN as well. The start takes it from
// RAM, else from the file, and always deletes the file: an old one is never used.
bool warm_save_file(void);
