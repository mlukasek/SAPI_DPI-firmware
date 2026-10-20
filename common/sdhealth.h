// SD card health (2026-10-16): errors, the first one kept, and a recovery of the card while the DPI runs.
//
// The card stopped answering twice in a running DPI (FatFs 1, hundreds of thousands of failed writes of the RAM
// disk), only switching everything off helped. Its CS is tied to GND on the DPI-1L, so the driver can not deselect
// the card to resynchronise it, and FatFs keeps the error in every open FIL (fp->err) for good.
//
// Core 0 only (FatFs runs there). The modules report failures with sd_health_error() and register their long-lived
// FILs with sd_health_track(); sd_health_service() in the main loop then restarts the card (stop token, idle
// clocks, deinit + init, a test read of sector 0) and clears the error of every tracked FIL.

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "ff.h"

void sd_health_init(void);                      // after the card is mounted: from now on errors count
void sd_health_error(const char *where, FRESULT fr);
void sd_health_track(FIL *f);                   // a FIL that stays open (RAM disk image, IDE disk, ...)
void sd_health_service(void);                   // main loop: a recovery when needed, the written sectors saved
void sd_health_written(uint32_t sectors);       // sectors written past FatFs (the PC through USB)
void sd_health_wear_save(void);                 // the written sectors to /DPI/SDWEAR.TXT now (the card goes away)
bool sd_health_recover_now(void);               // a module after a failure: recover now (unless just tried);
                                                // true = recovered, try again at once
bool sd_health_restart(void);                   // console: restart the card now; true = it answers again
void sd_health_spi_mhz(float mhz);              // SPI clock after the card init (default 25 MHz)
void sd_health_print(void);
uint32_t sd_health_errors(void);                // errors since the start
bool sd_health_trouble(void);                   // the card does not answer (a recovery is running)
void sd_health_probe(void);                     // console: the raw answers of the card (CMD0, CMD12)
void sd_health_stress(unsigned seconds);         // console: random 4 KB writes and reads of /SDSTRESS.BIN
void sd_health_test(void);                      // console test: a FatFs disk error in the tracked FILs

// the mounted volume for the console: label, type, size, free space
typedef struct {
    char label[36];                             // UTF-8, "" = none
    const char *type;                           // "FAT32", "exFAT", ...
    uint64_t size, free;                        // bytes; free = UINT64_MAX: not known
} sd_volume_t;
bool sd_volume(sd_volume_t *v, bool count_free);    // count_free: count it when FatFs does not know it (FAT32: s)
