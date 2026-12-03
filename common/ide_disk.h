// IDE (ATA) disk behind the IDE-1 card, step 18. Ported from SAPIemu src/chips/ide_disk.*: IDENTIFY, READ/WRITE
// SECTORS (LBA28 and CHS 16 heads x 63 sectors), SRST; a raw image file on the SD card.
//
// Split between the cores: the registers and the 512-byte buffer are read and written by core 1 (the Z80 strobes
// /DIOR and /DIOW through the 8255), under the card's lock. Loading or storing a sector is a job for core 0
// (FatFs): meanwhile the status says BSY, and the BIOS waits for DRQ / not BSY without a timeout.

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "ff.h"
#include "dpi_lock.h"

// One disk (2026-10-19: a struct, so that each IDE-1 has its own; the card takes it from the RAM pool)
typedef struct {
    dpi_lock_t *lock;
    // core 0
    FIL fil;
    bool open_;                         // the image is open
    bool card_away;                     // the SD card is lent to the PC
    char path_[64];
    bool readonly;
    // shared (lock): registers, buffer, job
    volatile bool present;              // a disk is attached (an image was given and could be opened once)
    uint32_t sectors;
    int cyls;
    uint8_t error, features, count, lba0, lba1, lba2, head, status, devctl;
    uint8_t buffer[512];
    int buf_pos, xfer, remaining;
    volatile int job;
    uint32_t job_lba;
    uint32_t job_us;                    // when the job was given (time_us_32)
    uint32_t loads, stores, failures, load_us_max, store_us_max;
    uint32_t wait_us_max;               // core 0: the longest time a job waited for the main loop
    bool busy_alone;                    // core 0: BSY without a job seen (logged once)
} ide_disk_t;

void ide_disk_init(ide_disk_t *d, dpi_lock_t *lock);
bool ide_disk_open(ide_disk_t *d, const char *path, bool readonly, uint32_t create_mb);  // core 0; false = no disk

// core 1, card lock held
void ide_disk_reset(ide_disk_t *d);
uint16_t ide_disk_read_reg(ide_disk_t *d, bool cs1, int reg);
void ide_disk_write_reg(ide_disk_t *d, bool cs1, int reg, uint16_t value);

void ide_disk_poll(ide_disk_t *d);      // core 0, main loop: loads and stores sectors
void ide_disk_sd_leaving(ide_disk_t *d);    // the SD card goes to the PC: close the image
void ide_disk_sd_back(ide_disk_t *d);
void ide_disk_print(ide_disk_t *d);
const char *ide_disk_image(ide_disk_t *d);  // the open image, NULL = none
FIL *ide_disk_file(ide_disk_t *d);         // its file, NULL = none (sdguard.c, core 0)
