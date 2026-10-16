// IDE (ATA) disk behind the IDE-1 card, step 18. Ported from SAPIemu src/chips/ide_disk.*: IDENTIFY, READ/WRITE
// SECTORS (LBA28 and CHS 16 heads x 63 sectors), SRST; a raw image file on the SD card.
//
// Split between the cores: the registers and the 512-byte buffer are read and written by core 1 (the Z80 strobes
// /DIOR and /DIOW through the 8255), under the card's lock. Loading or storing a sector is a job for core 0
// (FatFs): meanwhile the status says BSY, and the BIOS waits for DRQ / not BSY without a timeout.

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "dpi_lock.h"

bool ide_disk_open(const char *path, bool readonly, uint32_t create_mb);   // core 0; false = no disk (reads FFh)
void ide_disk_init(dpi_lock_t *lock);

// core 1, card lock held
void ide_disk_reset(void);
uint16_t ide_disk_read_reg(bool cs1, int reg);
void ide_disk_write_reg(bool cs1, int reg, uint16_t value);

void ide_disk_poll(void);               // core 0, main loop: loads and stores sectors
void ide_disk_sd_leaving(void);         // the SD card goes to the PC: close the image
void ide_disk_sd_back(void);
void ide_disk_print(void);
const char *ide_disk_image(void);       // the open image, NULL = none
