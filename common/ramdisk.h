// RAM disk ZRMD-1 / ZRD-1V (step 20): 4 MB behind four ports, the content in an image file on the SD card.
// Registers (SAPIemu docs/desky/ZRMD-1.md): base+0 data (each access increments A0-A7 only: the address wraps
// within 256 bytes), base+1 A0-A7, base+2 A8-A15, base+3 A16-A21 (write only).
//   ZRD-1V: reading base+1..3 gives FFh and loads FFh into that register (measured on the real rev 1.1);
//           /RES clears nothing.
//   ZRMD-1: base+1..3 are not readable (nothing answers); /RES clears the base+3 latch; write enable per MB (S1-S4).
// The image is read and written through a cache of 4 KB blocks in the Pico's RAM. Core 1 answers the Z80 from the
// cache; a block that is not there holds the Z80 in WAIT until core 0 has loaded it. Core 0 reads ahead along the
// streams the Z80 reads (Bad Apple: video and music, CP/M: sequential records) and writes changed blocks back later.
//   [card.zrd]
//   type=ZRD-1V                ; or ZRMD-1
//   base=60h                   ; multiple of 4 (the real ZRD-1V: jumpers; ZRMD-1: 60h)
//   image=/RAMDISK/RD.BIN      ; 4 MB raw (offset = A21..A0); created filled with E5h if missing
//   readonly=0
//   write_enable=1111          ; ZRMD-1: S1-S4, 1 = writes allowed in that MB

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "ff.h"

// A second piece (2026-10-19): [card.zrd.2] (base 64h, image /RAMDISK/RD2.BIN by default), [card.rmd.2] (48h).
// All the RAM disks share the cache; the web, rdhex and 'ramdisk' of zrdhw use the ZRD on the port of zrd.c.
bool ramdisk_init(const char *section, int n);  // piece n of CARD_MAX
void ramdisk_poll(void);                // main loop: misses, read-ahead, write-back
void ramdisk_reset(void);               // SAPI reset
void ramdisk_print(void);
bool ramdisk_on(void);                  // the RAM disk is emulated
uint8_t ramdisk_base(void);             // its first port
// A physical RAM disk on the ports of the ZRD piece at base (benchcheck.c): its data writes are not stored, they
// belong to the physical card (the reads are muted by devio_mute)
void ramdisk_mute(uint8_t base, bool on);

void ramdisk_flush(void);               // all changed blocks to the SD card now
void ramdisk_evict_clean(bool on, int window);  // unchanged blocks first among the oldest 1/window (default 4), or LRU
void ramdisk_sd_leaving(void);
void ramdisk_sd_back(void);
const char *ramdisk_image(int n);       // the image open in disk n (ZRD pieces, then RMD), NULL = none
FIL *ramdisk_image_file(int n);  // its file, NULL = none (sdguard.c, core 0; ramdisk_flush first)
// The cache is the rest of the RAM pool (pool.h): before the pool gives page s to a card or a job, the block in it
// leaves the cache (changed: to the SD card first). false: that write failed, the block stays.
bool ramdisk_page_taken(int s);

// RMD-1 / RMD-1Z (2026-10-17): RAM disk of 256 KB or 1 MB on 40h-45h, the image on the SD card, the same cache.
//   [card.rmd]
//   type=RMD-1                 ; or RMD-1Z
//   base=40h                   ; ports base+0 row, +1 and +5 address, +2 data, +3 prepare read
//   size=1024                  ; KB: 256 (4164) or 1024 (41256)
//   image=/RMD/RMD40.BIN       ; created filled with E5h if missing; the real card forgets all at power off
bool rmd1_init(const char *section, int n);     // piece n of CARD_MAX
void rmd1_print(void);

// The content for the web and the console (common/rdhex.c; core 0): as the Z80 sees it, the cache included.
uint32_t ramdisk_size(void);            // bytes (0 = not emulated)
bool ramdisk_writable(void);            // an image is open for writing (not readonly, the SD card here)
const char *ramdisk_main_image(void);   // its image, NULL = none
int ramdisk_read(uint32_t a, uint8_t *buf, uint32_t n);           // the count, < 0 = an error
int ramdisk_write(uint32_t a, const uint8_t *buf, uint32_t n);    // 0, < 0 = an error
