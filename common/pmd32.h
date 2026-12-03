// PMD32-SD floppy drive emulator (Roman Bórik, firmware v3.2) on the peripheral side of an 8255 in mode 2, step 17.
// Ported from SAPIemu (src/chips/pmd32sd.*): the firmware main loop is a resumable state machine. Here it runs on
// core 0 in a timer interrupt every 20 us in real time, so its timeouts (15/10/30/5/500 ms) are the original ones;
// its SD card work (sectors, directories, mounting) is done by the main loop (pmd32_poll), only after the ACK of a
// command, where the BIOS waits ~15 s for the result (2026-10-19).
// The "SD card" of the PMD32-SD is a folder on our SD card (default /PMD32) with images.cfg in it.
// Docs: SAPIemu docs/desky/PMD32-SD.md, here docs/emulace_karet.md and 17_dpp1/README.md.

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "i8255.h"
#include "dpi_lock.h"
#include "ff.h"

#define PMD32_DRIVES 4

enum {
    PMD32_OK = 0, PMD32_WP = 1, PMD32_FE = 2, PMD32_RE = 3, PMD32_WE = 4, PMD32_BD = 5, PMD32_NF = 6,
    PMD32_TL = 7, PMD32_CE = 8, PMD32_CM = 9, PMD32_CR = 10, PMD32_CC = 11, PMD32_UI = 12,
};

// ppi and lock: the 8255 the Z80 sees (its lock is held around every access). root: "0:/PMD32".
void pmd32_init(i8255_t *ppi, dpi_lock_t *lock, const char *root);
int pmd32_mount(int drive, const char *path, bool wp);     // path relative to the root, UTF-8; PMD32_* result
void pmd32_eject(int drive);
void pmd32_poll(void);                  // main loop, core 0: the SD card work
void pmd32_sd_leaving(void);            // the SD card goes to the PC (USB disk): close the images
void pmd32_sd_back(void);               // ... and back: open them again
void pmd32_print(void);                 // console: drives, protocol state, counters
void pmd32_list(void);                  // console: images in the root
void pmd32_mount_default(void);         // drive A empty: the "*" image of images.cfg (as at power on)
const char *pmd32_result_text(int result);

// Called when the Z80 changes a drive with command H (insert, eject, write protect): the card keeps it in DPI.INI,
// as the real device keeps it in its EEPROM. Weak default: nothing.
void pmd32_drive_changed(int drive, const char *path, bool wp);
const char *pmd32_image(int drive);    // the open image of a drive, NULL = none (relative to pmd32_root)
const char *pmd32_root(void);          // the folder of the images, "0:/PMD32"
FIL *pmd32_image_file(int drive);    // the file of an open image, NULL = none (sdguard.c, core 0)
